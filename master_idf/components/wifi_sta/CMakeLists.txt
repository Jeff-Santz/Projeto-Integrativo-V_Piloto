idf_component_register(SRCS "src/wifi_sta.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_wifi esp_netif esp_event
                       PRIV_REQUIRES log_ring esp_timer log)
