idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES fatfs sdmmc esp_driver_gpio esp_driver_spi esp_driver_sdspi esp_timer esp_driver_i2c sensor status_led display)