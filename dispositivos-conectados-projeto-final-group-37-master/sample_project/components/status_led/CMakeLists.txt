idf_component_register(SRCS "status_led.c"
                       INCLUDE_DIRS "include"
                       REQUIRES led_strip log
                       PRIV_REQUIRES system_status esp_driver_gpio)
