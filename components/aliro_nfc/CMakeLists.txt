idf_component_register(SRCS "aliro_nfc.c" INCLUDE_DIRS "include"
                       REQUIRES pn532
                       PRIV_REQUIRES ecp esp_timer remote_log)
