idf_component_register(SRCS "src/telemetria.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES wifi_sta log_ring
                       PRIV_REQUIRES esp_http_client esp-tls esp_wifi esp_netif esp_timer esp_app_format log freertos)
