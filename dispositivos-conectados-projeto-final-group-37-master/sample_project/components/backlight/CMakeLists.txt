idf_component_register(SRCS "backlight.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_adc esp_driver_ledc esp_driver_gpio esp_pm esp_hw_support config system_status log)
