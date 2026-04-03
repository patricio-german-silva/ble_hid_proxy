set(srcs "main.c"
         "ble_hid_scan.c"
         "ble_hid_connect.c")

idf_component_register(SRCS "${srcs}"
                       INCLUDE_DIRS "."
                       REQUIRES bt nvs_flash driver)
