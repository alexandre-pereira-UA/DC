idf_component_register(SRCS "network.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_wifi esp_event nvs_flash mqtt sensor config)
