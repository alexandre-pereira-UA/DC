idf_component_register(SRCS "telemetry.c" "transport_mqtt.c" "transport_coap.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES mqtt cjson esp_event esp_netif esp_wifi esp_timer esp_driver_gpio
                                     sample_data storage system_status config oplog board power_source espressif__coap)
