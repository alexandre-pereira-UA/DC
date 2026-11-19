idf_component_register(SRCS "config.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos cjson
                       PRIV_REQUIRES log)