idf_component_register(SRCS "backlight.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_adc esp_driver_ledc config log)