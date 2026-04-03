#include "nvs_flash.h"
#include "ble_hid_proxy.h"

static const char *TAG = "HID_PROXY";

struct hid_conn g_hid_conn;

static void ble_host_task(void *param)
{
    ESP_LOGI(TAG, "BLE host task started");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void on_sync(void)
{
    int rc;

    /* Asegurar que tenemos una dirección válida */
    rc = ble_hs_util_ensure_addr(0);
    assert(rc == 0);

    ESP_LOGI(TAG, "BLE stack synced, starting scan...");
    ble_hid_scan_start();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "BLE host reset, reason=%d", reason);
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ret = nimble_port_init();
    ESP_ERROR_CHECK(ret);

    ble_hs_cfg.sync_cb  = on_sync;
    ble_hs_cfg.reset_cb = on_reset;

    /* Seguridad mínima: sin bonding por ahora */
    ble_hs_cfg.sm_bonding = 0;
    ble_hs_cfg.sm_sc      = 0;

    memset(&g_hid_conn, 0, sizeof(g_hid_conn));

    nimble_port_freertos_init(ble_host_task);

    ESP_LOGI(TAG, "BLE HID Proxy initialized");
}
