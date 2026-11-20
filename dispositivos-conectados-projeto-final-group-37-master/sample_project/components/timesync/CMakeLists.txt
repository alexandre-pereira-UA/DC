idf_component_register(SRCS "timesync.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_netif esp_event esp_timer lwip config oplog system_status)