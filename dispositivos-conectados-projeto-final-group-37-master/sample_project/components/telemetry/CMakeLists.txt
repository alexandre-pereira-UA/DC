idf_component_register(SRCS "telemetry.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES mqtt cjson esp_event esp_netif sample_data storage system_status config oplog)