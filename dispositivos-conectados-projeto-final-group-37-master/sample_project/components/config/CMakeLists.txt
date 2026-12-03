idf_component_register(SRCS "config.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos cjson esp_event
                       PRIV_REQUIRES log oplog esp_timer)
