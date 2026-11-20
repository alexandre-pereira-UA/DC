idf_component_register(SRCS "oplog.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos
                       PRIV_REQUIRES esp_timer system_status)