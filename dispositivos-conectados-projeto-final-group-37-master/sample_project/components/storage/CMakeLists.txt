idf_component_register(SRCS "storage.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos
                       PRIV_REQUIRES fatfs sdmmc esp_driver_sdspi esp_driver_spi esp_timer sample_data oplog system_status)
