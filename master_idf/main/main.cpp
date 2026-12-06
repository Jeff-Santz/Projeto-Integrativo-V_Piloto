#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "can_bus.hpp"
#include "log_ring.hpp"
#include "master_core.hpp"
#include "ota_master.hpp"
#include "segredos.h"
#include "web_server.hpp"
#include "wifi_sta.hpp"

using log_ring::Nivel;

static const char* TAG = "main";
static Master g_master;

// Depois de um OTA a imagem nova sobe "pendente". Ela so se confirma se, em
// ate 90 s, o CAN esta RUNNING e o Wi-Fi conectou. Senao o bootloader volta
// pra versao anterior. (Se a imagem ja foi confirmada, a task termina na hora.)
static void taskValidacao(void*)
{
    if (ota_master::aguardandoValidacao()) {
        for (int s = 0; s < 90; s += 5) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            if (s >= 10 && g_master.canOperacional() && wifi_sta::conectado()) {
                ota_master::validarImagem(true);
                vTaskDelete(nullptr);
            }
        }
        ota_master::validarImagem(false);  // reinicia e volta pra anterior
    }
    vTaskDelete(nullptr);
}

extern "C" void app_main(void)
{
    // NVS: o Wi-Fi guarda calibracao nele.
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);

    log_ring::iniciar();
    log_ring::adicionar(Nivel::INFO, "boot da master");

    // O CAN vem antes de tudo: o semaforo nao depende de Wi-Fi.
    ESP_ERROR_CHECK(can_bus::iniciar());
    g_master.iniciar();

    wifi_sta::iniciar(WIFI_SSID, WIFI_SENHA, WIFI_EXIGE_WPA3 != 0);
    web_server::iniciar(&g_master, WEB_USUARIO, WEB_SENHA);

    xTaskCreate(taskValidacao, "validacao", 3072, nullptr, 3, nullptr);
    ESP_LOGI(TAG, "master no ar");
}
