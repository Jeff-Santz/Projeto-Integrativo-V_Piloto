if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/segredos.h")
    message(FATAL_ERROR
        "Falta main/segredos.h. Copie main/segredos.exemplo.h para main/segredos.h "
        "e preencha (Wi-Fi e login da pagina). Esse arquivo nao vai pro git.")
endif()

idf_component_register(SRCS "main.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES master_core wifi_sta web_server ota_master log_ring can_bus telemetria
                       PRIV_REQUIRES nvs_flash esp_event freertos log)
