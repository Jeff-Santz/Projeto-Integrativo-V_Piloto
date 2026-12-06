#pragma once
#include "esp_err.h"

// Wi-Fi como cliente (station). NVS (nvs_flash_init) precisa estar iniciado.
//
// exige_wpa3 = true : so conecta em rede WPA3-SAE e EXIGE PMF (protected
//                     management frames). Isso derruba o ataque de
//                     "deauth" falsificado. Se o roteador nao for WPA3,
//                     nao conecta (e o log da master diz o motivo).
// exige_wpa3 = false: aceita WPA2-PSK (PMF so se o roteador oferecer).
//
// OBS: nenhum software impede jamming de RF. Se o Wi-Fi cair, a master
// tenta reconectar sozinha a cada 3 s e o CAN (fail-safe, SYNC) segue
// funcionando, porque nao depende do Wi-Fi.
namespace wifi_sta {

esp_err_t iniciar(const char* ssid, const char* senha, bool exige_wpa3);
bool conectado();

}  // namespace wifi_sta
