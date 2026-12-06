cmake_minimum_required(VERSION 3.16)

# A master reaproveita os componentes de CAN e de protocolo do firmware dos
# nos (semaforo_idf), sem copiar codigo. Por padrao espera a pasta
# semaforo_idf AO LADO desta (mesmo layout do repo). Se estiver em outro
# lugar, defina a variavel de ambiente SEMAFORO_IDF_DIR.
set(SEMAFORO_IDF_DIR "${CMAKE_CURRENT_LIST_DIR}/../semaforo_idf")
if(DEFINED ENV{SEMAFORO_IDF_DIR})
    set(SEMAFORO_IDF_DIR "$ENV{SEMAFORO_IDF_DIR}")
endif()

if(NOT EXISTS "${SEMAFORO_IDF_DIR}/components/can_bus")
    message(FATAL_ERROR
        "Nao achei os componentes de CAN em:\n"
        "  ${SEMAFORO_IDF_DIR}/components/can_bus\n"
        "Coloque a pasta semaforo_idf ao lado de master_idf ou defina SEMAFORO_IDF_DIR.")
endif()

# As pastas components/ deste projeto sao achadas sozinhas; aqui entram so os
# dois componentes compartilhados.
set(EXTRA_COMPONENT_DIRS
    "${SEMAFORO_IDF_DIR}/components/can_bus"
    "${SEMAFORO_IDF_DIR}/components/protocolo"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# ESP-IDF 6.x marca o driver TWAI legado (driver/twai.h) como deprecated com
# #warning, e o projeto compila com -Werror. Mantem como aviso, nao erro.
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=cpp" APPEND)

# Pinos do transceiver CAN da PCB oficial (descobertos no teste de bancada):
# TX = GPIO18, RX = GPIO17. Mesmos valores do firmware dos nos.
idf_build_set_property(COMPILE_DEFINITIONS "CAN_TX_GPIO=18;CAN_RX_GPIO=17" APPEND)

project(master_idf)
