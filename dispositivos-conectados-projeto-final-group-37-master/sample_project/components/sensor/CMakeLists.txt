idf_component_register(SRCS "sensor_dht20.c" "seq_counter.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_i2c esp_timer esp_event nvs_flash log
                                     sample_data system_status oplog config timesync board)