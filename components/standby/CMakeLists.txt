idf_component_register(SRCS "standby.c" "standby_logic.c" INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_gpio esp_driver_usb_serial_jtag esp_hw_support esp_system esp_timer
                                     esp_event esp_netif esp_wifi remote_log)
