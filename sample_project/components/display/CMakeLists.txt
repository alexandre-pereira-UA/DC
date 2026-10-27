idf_component_register(SRCS "display_mgr.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_spi esp_driver_gpio esp_driver_ledc esp_adc esp_timer freertos)