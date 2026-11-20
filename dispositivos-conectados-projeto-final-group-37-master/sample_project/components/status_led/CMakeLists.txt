idf_component_register(SRCS "status_led.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES led_strip log system_status)