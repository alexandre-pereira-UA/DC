idf_component_register(SRCS "app_main.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_gpio esp_driver_spi nvs_flash esp_event
                       PRIV_REQUIRES sensor status_led display backlight storage oplog sample_hub
                                     system_status config sample_data board ble wifi_manager
                                     timesync telemetry)