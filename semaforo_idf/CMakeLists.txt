cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# ESP-IDF 6.x marca o driver TWAI legado (driver/twai.h) como deprecated com
# #warning, e o projeto compila com -Werror. Mantem como aviso, nao erro.
# (Migrar pra esp_twai.h e uma tarefa separada.)
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=cpp" APPEND)

# Placa oficial (PCB): o modulo CAN "burro" ficou nos furos do MISO/MOSI do modulo
# com SPI. Descoberto com tests: TX = GPIO18, RX = GPIO17.
idf_build_set_property(COMPILE_DEFINITIONS "CAN_TX_GPIO=18;CAN_RX_GPIO=17" APPEND)

# BANCADA sem cargas nos bornes: descomente a linha abaixo para o no nao entrar em
# fail-safe por falta de feedback (testar CAN/SYNC). Deixar COMENTADA na versao final.
# idf_build_set_property(COMPILE_DEFINITIONS "SEMAFORO_IGNORAR_FEEDBACK" APPEND)

project(semaforo_idf)
