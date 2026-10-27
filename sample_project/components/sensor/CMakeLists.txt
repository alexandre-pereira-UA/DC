idf_component_register(SRCS "dht20_sensor.c"
                       INCLUDE_DIRS "include" "."
                       REQUIRES esp_driver_i2c esp_timer log)