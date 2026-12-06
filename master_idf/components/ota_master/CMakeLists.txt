idf_component_register(SRCS "src/ota_master.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_http_server
                       PRIV_REQUIRES app_update esp_app_format esp_system log_ring log freertos)
