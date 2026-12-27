idf_component_register(SRC_DIRS "." "lock"
                       PRIV_INCLUDE_DIRS "." "lock"
                       PRIV_REQUIRES aliro_nfc nuki updater nvs_flash bootloader_support esp_app_format esp_driver_gpio
                                     esp_timer esp_wifi esp_netif mbedtls remote_log standby)

target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
# Otherwise the linker picks the empty lock functions from the Matter library
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u retain_ember_door_lock_callbacks")
