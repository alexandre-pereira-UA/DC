idf_component_register(SRCS "ble_config.c" "ble_gap.c" "ble_ess.c" "ble_task.c" "ble_battery.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos
                       PRIV_REQUIRES bt nvs_flash esp_hw_support sample_data system_status config oplog board power_source)