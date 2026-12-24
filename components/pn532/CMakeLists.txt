idf_component_register(SRCS "pn532.c" "pn532_frame.c" "pn532_chain.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_uart
                       PRIV_REQUIRES esp_timer)
