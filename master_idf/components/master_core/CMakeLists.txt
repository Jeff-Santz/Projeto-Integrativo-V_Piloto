idf_component_register(SRCS "src/master_core.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES can_bus protocolo log_ring telemetria
                       PRIV_REQUIRES esp_timer esp_system esp_rom log freertos)
