idf_component_register(SRCS "sample_hub.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos
                       PRIV_REQUIRES sample_data oplog)
