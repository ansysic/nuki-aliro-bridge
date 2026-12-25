idf_component_register(SRCS "nuki_proto.c" "nuki_ble.c" INCLUDE_DIRS "include"
                       PRIV_REQUIRES bt nvs_flash esp_timer remote_log)
