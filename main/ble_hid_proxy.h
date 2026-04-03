#pragma once

#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "host/ble_gatt.h"
#include "host/ble_gap.h"

/* HID Service UUID: 0x1812 */
#define BLE_SVC_HID_UUID16              0x1812

/* HID Characteristics */
#define BLE_CHR_HID_REPORT_UUID16       0x2A4D  /* Report */
#define BLE_CHR_HID_REPORT_MAP_UUID16   0x2A4B  /* Report Map */
#define BLE_CHR_HID_INFO_UUID16         0x2A4A  /* HID Information */

/* Client Characteristic Configuration Descriptor */
#define BLE_DSC_CCCD_UUID16             0x2902
/* Report Reference Descriptor */
#define BLE_DSC_REPORT_REF_UUID16       0x2908

/* Máximo de report characteristics a rastrear */
#define MAX_HID_REPORTS     8

/* Estructura para un report HID descubierto */
struct hid_report_info {
    uint16_t val_handle;
    uint16_t cccd_handle;
    uint8_t  report_id;
    uint8_t  report_type;  /* 1=Input, 2=Output, 3=Feature */
    bool     subscribed;
};

/* Estado de la conexión HID */
struct hid_conn {
    uint16_t conn_handle;
    struct hid_report_info reports[MAX_HID_REPORTS];
    int num_reports;
    bool connected;
};

extern struct hid_conn g_hid_conn;

/* ble_hid_scan.c */
void ble_hid_scan_start(void);
int  ble_hid_gap_event(struct ble_gap_event *event, void *arg);

/* ble_hid_connect.c */
void ble_hid_on_connect(uint16_t conn_handle);
int  ble_hid_notify_cb(uint16_t conn_handle,
                       const struct ble_gatt_error *error,
                       struct ble_gatt_attr *attr, void *arg);
