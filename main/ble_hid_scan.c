#include <string.h>
#include "ble_hid_proxy.h"

static const char *TAG = "HID_SCAN";

void ble_hid_scan_start(void)
{
    struct ble_gap_disc_params disc_params = {
        .filter_duplicates = 1,
        .passive           = 0,
        .itvl              = 0,  /* usar default */
        .window            = 0,
        .filter_policy     = 0,
        .limited           = 0,
    };

    int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER,
                          &disc_params, ble_hid_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "scan start failed, rc=%d", rc);
    } else {
        ESP_LOGI(TAG, "Scanning for HID devices...");
    }
}

/* Parsear advertisement data buscando servicio HID (0x1812) */
static bool adv_has_hid_service(const uint8_t *data, uint8_t len)
{
    uint8_t pos = 0;
    while (pos < len) {
        uint8_t field_len = data[pos];
        if (field_len == 0 || pos + field_len >= len)
            break;

        uint8_t type = data[pos + 1];

        /* Complete/Incomplete List of 16-bit UUIDs */
        if (type == 0x02 || type == 0x03) {
            for (int i = pos + 2; i + 1 <= pos + field_len; i += 2) {
                uint16_t uuid = data[i] | (data[i + 1] << 8);
                if (uuid == BLE_SVC_HID_UUID16)
                    return true;
            }
        }

        pos += field_len + 1;
    }
    return false;
}

/* Extraer nombre del dispositivo del advertisement */
static bool adv_get_name(const uint8_t *data, uint8_t len,
                         char *out, size_t out_len)
{
    uint8_t pos = 0;
    while (pos < len) {
        uint8_t field_len = data[pos];
        if (field_len == 0 || pos + field_len >= len)
            break;

        uint8_t type = data[pos + 1];

        /* Complete/Short Local Name */
        if (type == 0x08 || type == 0x09) {
            int name_len = field_len - 1;
            if (name_len >= (int)out_len)
                name_len = out_len - 1;
            memcpy(out, &data[pos + 2], name_len);
            out[name_len] = '\0';
            return true;
        }

        pos += field_len + 1;
    }
    return false;
}

int ble_hid_gap_event(struct ble_gap_event *event, void *arg)
{
    struct ble_gap_disc_desc *disc;
    int rc;

    switch (event->type) {
    case BLE_GAP_EVENT_DISC:
        disc = &event->disc;

        /* Mostrar todos los dispositivos encontrados con nombre */
        {
            char name[32] = {0};
            bool has_name = adv_get_name(disc->data, disc->length_data,
                                         name, sizeof(name));

            /* Solo loguear dispositivos con nombre para no saturar */
            if (has_name) {
                ESP_LOGI(TAG, "Found: %02x:%02x:%02x:%02x:%02x:%02x "
                         "rssi=%d name='%s'",
                         disc->addr.val[5], disc->addr.val[4],
                         disc->addr.val[3], disc->addr.val[2],
                         disc->addr.val[1], disc->addr.val[0],
                         disc->rssi, name);
            }

            /* Conectar si anuncia servicio HID */
            if (adv_has_hid_service(disc->data, disc->length_data)) {
                ESP_LOGI(TAG, ">>> HID device found! Connecting to %s...",
                         has_name ? name : "(unknown)");

                /* Parar scan antes de conectar */
                ble_gap_disc_cancel();

                rc = ble_gap_connect(BLE_OWN_ADDR_PUBLIC, &disc->addr,
                                     30000, NULL,
                                     ble_hid_gap_event, NULL);
                if (rc != 0) {
                    ESP_LOGE(TAG, "connect failed, rc=%d", rc);
                    ble_hid_scan_start();
                }
            }
        }
        return 0;

    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ESP_LOGI(TAG, "Connected! conn_handle=%d",
                     event->connect.conn_handle);
            g_hid_conn.conn_handle = event->connect.conn_handle;
            g_hid_conn.connected = true;
            ble_hid_on_connect(event->connect.conn_handle);
        } else {
            ESP_LOGE(TAG, "Connection failed, status=%d",
                     event->connect.status);
            ble_hid_scan_start();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGW(TAG, "Disconnected, reason=%d",
                 event->disconnect.reason);
        g_hid_conn.connected = false;
        g_hid_conn.num_reports = 0;
        /* Reconectar automáticamente */
        ble_hid_scan_start();
        return 0;

    case BLE_GAP_EVENT_NOTIFY_RX:
        /* Reporte HID recibido via notificación */
        ESP_LOGI(TAG, "NOTIFY handle=%d len=%d",
                 event->notify_rx.attr_handle,
                 OS_MBUF_PKTLEN(event->notify_rx.om));

        /* Volcar bytes crudos del reporte */
        {
            uint8_t buf[64];
            uint16_t len = OS_MBUF_PKTLEN(event->notify_rx.om);
            if (len > sizeof(buf))
                len = sizeof(buf);
            os_mbuf_copydata(event->notify_rx.om, 0, len, buf);

            /* Formato: HID_RPT handle=XXXX data=XX XX XX ... */
            char hex[200];
            int pos = 0;

            /* Buscar report_id para este handle */
            uint8_t rpt_id = 0;
            for (int i = 0; i < g_hid_conn.num_reports; i++) {
                if (g_hid_conn.reports[i].val_handle ==
                    event->notify_rx.attr_handle) {
                    rpt_id = g_hid_conn.reports[i].report_id;
                    break;
                }
            }

            for (int i = 0; i < len && pos < (int)sizeof(hex) - 4; i++)
                pos += snprintf(hex + pos, sizeof(hex) - pos,
                                "%02X ", buf[i]);

            ESP_LOGI(TAG, "HID_RPT id=%d handle=%04X data=[%s]",
                     rpt_id, event->notify_rx.attr_handle, hex);

            /* Enviar por serial en formato parseable:
             * RPT:<id>:<hex bytes>\n */
            printf("RPT:%d:", rpt_id);
            for (int i = 0; i < len; i++)
                printf("%02X", buf[i]);
            printf("\n");
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU updated: conn=%d, mtu=%d",
                 event->mtu.conn_handle, event->mtu.value);
        return 0;

    default:
        return 0;
    }
}
