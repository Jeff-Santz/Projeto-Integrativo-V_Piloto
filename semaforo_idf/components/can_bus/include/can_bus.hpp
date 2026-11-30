#pragma once
#include <cstdint>
#include "driver/gpio.h"
#include "driver/twai.h"
#include "esp_err.h"

// Pinos do transceiver CAN. Padrao GPIO5 (TX) / GPIO4 (RX); cada projeto pode
// trocar definindo CAN_TX_GPIO / CAN_RX_GPIO no CMakeLists (ver semaforo_idf/CMakeLists.txt).
#ifndef CAN_TX_GPIO
#define CAN_TX_GPIO 5
#endif
#ifndef CAN_RX_GPIO
#define CAN_RX_GPIO 4
#endif

// Camada fina sobre o driver TWAI legado (500 kbps).
namespace can_bus {

constexpr gpio_num_t TX_GPIO = static_cast<gpio_num_t>(CAN_TX_GPIO);
constexpr gpio_num_t RX_GPIO = static_cast<gpio_num_t>(CAN_RX_GPIO);

esp_err_t iniciar();
esp_err_t enviar(uint32_t id, const uint8_t* dados, uint8_t dlc);
bool receber(twai_message_t* out, uint32_t timeout_ms);
void tratar_alertas(const char* tag);

} // namespace can_bus
