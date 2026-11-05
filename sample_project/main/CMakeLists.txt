idf_component_register(SRCS "app_main.c"
                       INCLUDE_DIRS "."
                       REQUIRES fatfs sdmmc esp_driver_gpio esp_driver_spi esp_driver_sdspi esp_timer esp_driver_i2c sensor status_led display config dispatcher storage network ble)