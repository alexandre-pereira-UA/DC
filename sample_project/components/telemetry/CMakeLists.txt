idf_component_register(SRCS "telemetry.c"
                       INCLUDE_DIRS "include"
                       REQUIRES mqtt config system_status oplog sample_data freertos log)