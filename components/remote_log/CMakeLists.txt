idf_component_register(SRCS "remote_log.c" "remote_log_format.c" INCLUDE_DIRS "include"
                       REQUIRES log PRIV_REQUIRES esp_timer lwip)
