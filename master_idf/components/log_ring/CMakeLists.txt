idf_component_register(SRCS "src/log_ring.cpp"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_timer log freertos)
