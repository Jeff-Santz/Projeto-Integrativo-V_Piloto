#include "wifi_sta.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "log_ring.hpp"

using log_ring::Nivel;

namespace wifi_sta {
namespace {

constexpr const char* TAG = "wifi";
constexpr uint64_t RETRY_US = 3000000;  // 3 s entre tentativas

std::atomic<bool> g_conectado{false};
esp_timer_handle_t g_timer_retry = nullptr;

void retryCb(void*) { esp_wifi_connect(); }

void onEvento(void*, esp_event_base_t base, int32_t id, void* dados)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        auto* d = static_cast<wifi_event_sta_disconnected_t*>(dados);
        g_conectado = false;
        log_ring::adicionar(Nivel::AVISO, "Wi-Fi sem conexao (motivo %d); nova tentativa em 3 s", d->reason);
        esp_timer_start_once(g_timer_retry, RETRY_US);  // erro se ja estava armado: tudo bem
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto* d = static_cast<ip_event_got_ip_t*>(dados);
        g_conectado = true;
        log_ring::adicionar(Nivel::INFO, "Wi-Fi conectado, IP " IPSTR, IP2STR(&d->ip_info.ip));
    }
}

}  // namespace

bool conectado() { return g_conectado.load(); }

esp_err_t iniciar(const char* ssid, const char* senha, bool exige_wpa3)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvento, nullptr, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvento, nullptr, nullptr));

    esp_timer_create_args_t ta = {};
    ta.callback = retryCb;
    ta.name = "wifi_retry";
    ESP_ERROR_CHECK(esp_timer_create(&ta, &g_timer_retry));

    wifi_config_t wc = {};
    strlcpy(reinterpret_cast<char*>(wc.sta.ssid), ssid, sizeof wc.sta.ssid);
    strlcpy(reinterpret_cast<char*>(wc.sta.password), senha, sizeof wc.sta.password);
    wc.sta.threshold.authmode = exige_wpa3 ? WIFI_AUTH_WPA3_PSK : WIFI_AUTH_WPA2_PSK;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = exige_wpa3;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "Wi-Fi iniciado (WPA3 exigido: %s)", exige_wpa3 ? "sim" : "nao");
    return ESP_OK;
}

}  // namespace wifi_sta
