#include <string.h>
#include "ble_hid_proxy.h"

static const char *TAG = "HID_CONN";

/* Forward declarations */
static int on_svc_disc(uint16_t conn_handle,
                       const struct ble_gatt_error *error,
                       const struct ble_gatt_svc *service, void *arg);
static int on_chr_disc(uint16_t conn_handle,
                       const struct ble_gatt_error *error,
                       const struct ble_gatt_chr *chr, void *arg);
static int on_dsc_disc(uint16_t conn_handle,
                       const struct ble_gatt_error *error,
                       uint16_t chr_val_handle,
                       const struct ble_gatt_dsc *dsc, void *arg);
static int on_report_map_read(uint16_t conn_handle,
                              const struct ble_gatt_error *error,
                              struct ble_gatt_attr *attr, void *arg);
static void subscribe_next_report(uint16_t conn_handle, int idx);

/* Rango del servicio HID descubierto */
static uint16_t hid_svc_start;
static uint16_t hid_svc_end;
/* Handle del chr actual durante descubrimiento de descriptors */
static int disc_chr_idx;

void ble_hid_on_connect(uint16_t conn_handle)
{
    ESP_LOGI(TAG, "Discovering HID service (0x1812)...");

    ble_uuid16_t svc_uuid = BLE_UUID16_INIT(BLE_SVC_HID_UUID16);

    int rc = ble_gattc_disc_svc_by_uuid(conn_handle,
                                         &svc_uuid.u,
                                         on_svc_disc, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "svc discovery failed, rc=%d", rc);
    }
}

/* Callback: servicio HID encontrado */
static int on_svc_disc(uint16_t conn_handle,
                       const struct ble_gatt_error *error,
                       const struct ble_gatt_svc *service, void *arg)
{
    if (error->status == 0) {
        ESP_LOGI(TAG, "HID service found: handles %d-%d",
                 service->start_handle, service->end_handle);
        hid_svc_start = service->start_handle;
        hid_svc_end   = service->end_handle;
    } else if (error->status == BLE_HS_EDONE) {
        /* Descubrimiento de servicio terminado, buscar characteristics */
        ESP_LOGI(TAG, "Discovering HID characteristics...");
        ble_uuid16_t chr_uuid = BLE_UUID16_INIT(BLE_CHR_HID_REPORT_UUID16);
        int rc = ble_gattc_disc_chrs_by_uuid(conn_handle,
                                              hid_svc_start, hid_svc_end,
                                              &chr_uuid.u,
                                              on_chr_disc, NULL);
        if (rc != 0) {
            ESP_LOGE(TAG, "chr discovery failed, rc=%d", rc);
        }
    } else {
        ESP_LOGE(TAG, "svc discovery error, status=%d", error->status);
    }
    return 0;
}

/* Callback: Report characteristic encontrada */
static int on_chr_disc(uint16_t conn_handle,
                       const struct ble_gatt_error *error,
                       const struct ble_gatt_chr *chr, void *arg)
{
    if (error->status == 0) {
        int idx = g_hid_conn.num_reports;
        if (idx < MAX_HID_REPORTS) {
            g_hid_conn.reports[idx].val_handle = chr->val_handle;
            g_hid_conn.reports[idx].cccd_handle = 0;
            g_hid_conn.reports[idx].report_id = 0;
            g_hid_conn.reports[idx].report_type = 0;
            g_hid_conn.reports[idx].subscribed = false;
            g_hid_conn.num_reports++;
            ESP_LOGI(TAG, "Report chr[%d] val_handle=%d def_handle=%d",
                     idx, chr->val_handle, chr->def_handle);
        }
    } else if (error->status == BLE_HS_EDONE) {
        ESP_LOGI(TAG, "Found %d report characteristics", g_hid_conn.num_reports);

        /* También leer el Report Map para debug */
        ble_uuid16_t map_uuid = BLE_UUID16_INIT(BLE_CHR_HID_REPORT_MAP_UUID16);
        ble_gattc_read_by_uuid(conn_handle,
                                hid_svc_start, hid_svc_end,
                                &map_uuid.u,
                                on_report_map_read, NULL);

        /* Descubrir descriptores del primer report */
        if (g_hid_conn.num_reports > 0) {
            disc_chr_idx = 0;
            uint16_t start = g_hid_conn.reports[0].val_handle + 1;
            uint16_t end;
            if (g_hid_conn.num_reports > 1)
                end = g_hid_conn.reports[1].val_handle - 1;
            else
                end = hid_svc_end;

            if (start <= end) {
                ble_gattc_disc_all_dscs(conn_handle, start, end,
                                         on_dsc_disc, NULL);
            }
        }
    } else {
        ESP_LOGE(TAG, "chr discovery error, status=%d", error->status);
    }
    return 0;
}

/* Callback: descriptor encontrado */
static int on_dsc_disc(uint16_t conn_handle,
                       const struct ble_gatt_error *error,
                       uint16_t chr_val_handle,
                       const struct ble_gatt_dsc *dsc, void *arg)
{
    int idx = disc_chr_idx;

    if (error->status == 0) {
        uint16_t uuid16 = ble_uuid_u16(&dsc->uuid.u);

        if (uuid16 == BLE_DSC_CCCD_UUID16) {
            g_hid_conn.reports[idx].cccd_handle = dsc->handle;
            ESP_LOGI(TAG, "  Report[%d] CCCD handle=%d", idx, dsc->handle);
        } else if (uuid16 == BLE_DSC_REPORT_REF_UUID16) {
            ESP_LOGI(TAG, "  Report[%d] ReportRef handle=%d", idx, dsc->handle);
            /* Leer Report Reference para obtener report_id y type */
            ble_gattc_read(conn_handle, dsc->handle,
                           ble_hid_notify_cb,
                           (void *)(intptr_t)idx);
        }
    } else if (error->status == BLE_HS_EDONE) {
        /* Pasar al siguiente report characteristic */
        disc_chr_idx++;
        if (disc_chr_idx < g_hid_conn.num_reports) {
            uint16_t start = g_hid_conn.reports[disc_chr_idx].val_handle + 1;
            uint16_t end;
            if (disc_chr_idx + 1 < g_hid_conn.num_reports)
                end = g_hid_conn.reports[disc_chr_idx + 1].val_handle - 1;
            else
                end = hid_svc_end;

            if (start <= end) {
                ble_gattc_disc_all_dscs(conn_handle, start, end,
                                         on_dsc_disc, NULL);
            } else {
                /* No hay rango para descriptores, pasar al siguiente */
                disc_chr_idx++;
                if (disc_chr_idx >= g_hid_conn.num_reports) {
                    subscribe_next_report(conn_handle, 0);
                }
            }
        } else {
            /* Todos los descriptores descubiertos, suscribirse */
            ESP_LOGI(TAG, "All descriptors discovered, subscribing...");
            subscribe_next_report(conn_handle, 0);
        }
    }
    return 0;
}

/* Callback para lectura del Report Reference y Report Map */
int ble_hid_notify_cb(uint16_t conn_handle,
                      const struct ble_gatt_error *error,
                      struct ble_gatt_attr *attr, void *arg)
{
    if (error->status != 0)
        return 0;

    int idx = (int)(intptr_t)arg;
    uint8_t buf[2];
    uint16_t len = OS_MBUF_PKTLEN(attr->om);

    if (len >= 2 && idx >= 0 && idx < g_hid_conn.num_reports) {
        os_mbuf_copydata(attr->om, 0, 2, buf);
        g_hid_conn.reports[idx].report_id   = buf[0];
        g_hid_conn.reports[idx].report_type = buf[1];
        ESP_LOGI(TAG, "Report[%d] id=%d type=%d (%s)",
                 idx, buf[0], buf[1],
                 buf[1] == 1 ? "Input" :
                 buf[1] == 2 ? "Output" :
                 buf[1] == 3 ? "Feature" : "?");
    }
    return 0;
}

/* Callback: Report Map leído (volcado para análisis) */
static int on_report_map_read(uint16_t conn_handle,
                              const struct ble_gatt_error *error,
                              struct ble_gatt_attr *attr, void *arg)
{
    if (error->status != 0) {
        ESP_LOGW(TAG, "Report Map read error, status=%d", error->status);
        return 0;
    }

    uint16_t len = OS_MBUF_PKTLEN(attr->om);
    uint8_t *buf = malloc(len);
    if (!buf) return 0;

    os_mbuf_copydata(attr->om, 0, len, buf);

    ESP_LOGI(TAG, "Report Map (%d bytes):", len);

    /* Volcar en formato hex para análisis offline */
    printf("REPORT_MAP:%d:", len);
    for (int i = 0; i < len; i++)
        printf("%02X", buf[i]);
    printf("\n");

    /* También log legible en bloques de 16 bytes */
    for (int i = 0; i < len; i += 16) {
        char line[64];
        int pos = 0;
        for (int j = i; j < len && j < i + 16; j++)
            pos += snprintf(line + pos, sizeof(line) - pos, "%02X ", buf[j]);
        ESP_LOGI(TAG, "  %s", line);
    }

    free(buf);
    return 0;
}

/* Escribir CCCD para suscribirse a notificaciones */
static void on_subscribe_write(uint16_t conn_handle, int idx);

static int on_subscribe_cb(uint16_t conn_handle,
                           const struct ble_gatt_error *error,
                           struct ble_gatt_attr *attr, void *arg)
{
    int idx = (int)(intptr_t)arg;

    if (error->status == 0) {
        ESP_LOGI(TAG, "Subscribed to report[%d] (handle=%d)",
                 idx, g_hid_conn.reports[idx].val_handle);
        g_hid_conn.reports[idx].subscribed = true;
    } else {
        ESP_LOGW(TAG, "Subscribe report[%d] failed, status=%d",
                 idx, error->status);
    }

    /* Suscribirse al siguiente */
    subscribe_next_report(conn_handle, idx + 1);
    return 0;
}

static void subscribe_next_report(uint16_t conn_handle, int idx)
{
    /* Buscar el próximo report Input con CCCD */
    while (idx < g_hid_conn.num_reports) {
        struct hid_report_info *rpt = &g_hid_conn.reports[idx];
        /* Suscribirse a todos los que tienen CCCD (Input reports) */
        if (rpt->cccd_handle != 0 && !rpt->subscribed) {
            on_subscribe_write(conn_handle, idx);
            return;
        }
        idx++;
    }

    /* Todos suscritos */
    int count = 0;
    for (int i = 0; i < g_hid_conn.num_reports; i++)
        if (g_hid_conn.reports[i].subscribed)
            count++;
    ESP_LOGI(TAG, "=== Subscribed to %d/%d reports. Ready! ===",
             count, g_hid_conn.num_reports);
}

static void on_subscribe_write(uint16_t conn_handle, int idx)
{
    uint8_t val[2] = { 1, 0 };  /* Enable notifications */
    int rc = ble_gattc_write_flat(conn_handle,
                                  g_hid_conn.reports[idx].cccd_handle,
                                  val, sizeof(val),
                                  on_subscribe_cb,
                                  (void *)(intptr_t)idx);
    if (rc != 0) {
        ESP_LOGE(TAG, "write CCCD failed for report[%d], rc=%d", idx, rc);
        subscribe_next_report(conn_handle, idx + 1);
    }
}
