# O certificado e a chave TLS vao DENTRO do firmware (EMBED_TXTFILES). Gere com:
#   python tools/gerar_certificado.py
set(CERT_DIR "${CMAKE_CURRENT_LIST_DIR}/../../certs")
if(NOT EXISTS "${CERT_DIR}/servidor.crt.pem" OR NOT EXISTS "${CERT_DIR}/servidor.key.pem")
    message(FATAL_ERROR
        "Faltam certs/servidor.crt.pem e certs/servidor.key.pem.\n"
        "Gere com:  python tools/gerar_certificado.py   (a partir da pasta master_idf)")
endif()

idf_component_register(SRCS "src/web_server.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES master_core
                       PRIV_REQUIRES esp_https_server esp_http_server ota_master log_ring esp_timer lwip log
                       EMBED_TXTFILES "${CERT_DIR}/servidor.crt.pem" "${CERT_DIR}/servidor.key.pem")
