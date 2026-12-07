#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "driver/twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "protocolo.hpp"

// Porte do master_py (main.py + monitor.py) pra ESP32-S3. Mesmo
// comportamento: SYNC a cada 2 s, watchdog de nos mudos, deteccao de
// conflito de verdes, RESET/FAIL-SAFE do operador. O "terminal" virou a
// pagina web (comandoReset / comandoFailsafe).
//
// O CAN (can_bus::iniciar) deve ter sido iniciado antes de iniciar().
class Master {
public:
    void iniciar();

    // Equivalentes dos comandos "reset" e "failsafe" do master_py.
    // `quem` e' so' texto pro log (ex.: IP de quem clicou no site).
    void comandoReset(const char* quem);
    void comandoFailsafe(const char* quem);

    // Estado atual em JSON: nos vistos + contadores do CAN. Devolve bytes escritos.
    size_t estadoJson(char* buf, size_t cap);

    // true se o controlador CAN esta em RUNNING (nao bus-off / parado).
    bool canOperacional() const;

private:
    struct EstadoNo {
        bool visto = false;
        uint8_t fase = 0;
        uint32_t tempo_na_fase_ms = 0;
        uint8_t flags_mismatch = 0;
        uint8_t motivo = 0;  // por que o no esta em fail-safe (0 nenhum, 1 local, 2 remoto, 3 sync perdido, 4 par silencioso)
        uint32_t ultimo_status_ms = 0;
        // Tensoes (mV) que o no mediu nos pinos de feedback (so' mostra na pagina).
        uint8_t mv_validos = 0;  // bit0 verde, bit1 amarelo, bit2 vermelho
        uint16_t mv[3] = {0, 0, 0};  // verde, amarelo, vermelho
    };

    static void taskRxTramp(void* self);
    static void taskSyncTramp(void* self);
    static void taskWatchdogTramp(void* self);
    void taskRx();
    void taskSync();
    void taskWatchdog();

    void tratarFrame(const twai_message_t& msg);
    void tratarAlertas();
    void registrarStatus(const can_proto::StatusMsg& s);
    void registrarAnalogico(const can_proto::AnalogMsg& a);
    void verificarConflito();
    uint16_t mudosAgora(uint32_t agora_ms);

    EstadoNo nos_[16];
    SemaphoreHandle_t mutex_ = nullptr;

    // Instante (tempo local) em que o "ciclo oficial" comecou. O epoch do
    // SYNC e' agora - isso. Reinicia a cada RESET visto/mandado.
    std::atomic<uint32_t> epoch_inicio_ms_{0};
    uint32_t boot_ms_ = 0;
    uint32_t ultimo_conflito_ms_ = 0;
    bool conflito_ja_disparou_ = false;

    // Limita o log do FAIL-SAFE (os nos o repetem a cada ~1 s).
    uint32_t ultimo_failsafe_log_ms_ = 0;
    int ultimo_failsafe_origem_ = -1;

    // Contadores de uma janela de ~5 s: sinal de interferencia no barramento.
    std::atomic<uint32_t> bus_errors_janela_{0};
    std::atomic<uint32_t> tx_falhos_janela_{0};
};
