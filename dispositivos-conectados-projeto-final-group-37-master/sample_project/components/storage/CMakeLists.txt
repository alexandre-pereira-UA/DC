idf_component_register(SRCS "storage.c" "storage_queue.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos sample_data
                       PRIV_REQUIRES fatfs sdmmc esp_driver_sdspi esp_driver_spi esp_rom oplog system_status config)