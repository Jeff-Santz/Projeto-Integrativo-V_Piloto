#include "log_ring.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace log_ring {
namespace {

constexpr const char* TAG = "evento";
constexpr int CAPACIDADE = 128;
constexpr int TAM_MSG = 112;

struct Entrada {
    uint32_t seq;
    uint32_t t_ms;
    uint8_t nivel;
    char msg[TAM_MSG];
};

Entrada g_anel[CAPACIDADE];
uint32_t g_proximo_seq = 1;  // seq que o PROXIMO evento vai ter (comeca em 1)
SemaphoreHandle_t g_mutex = nullptr;

const char* nome_nivel(uint8_t n)
{
    switch (n) {
        case 0: return "info";
        case 1: return "aviso";
        case 2: return "erro";
        default: return "seguranca";
    }
}

// Escapa aspas/barra e troca tudo que nao e' ASCII imprimivel por '?',
// pra o JSON ser sempre valido (inclusive se TAM_MSG cortar um UTF-8 no meio).
void escapar(const char* in, char* out, size_t cap)
{
    size_t j = 0;
    for (size_t i = 0; in[i] != '\0' && j + 3 < cap; i++) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == '"' || c == '\\') {
            out[j++] = '\\';
            out[j++] = static_cast<char>(c);
        } else if (c < 0x20 || c >= 0x7F) {
            out[j++] = '?';
        } else {
            out[j++] = static_cast<char>(c);
        }
    }
    out[j] = '\0';
}

}  // namespace

void iniciar()
{
    if (g_mutex == nullptr) g_mutex = xSemaphoreCreateMutex();
}

void adicionar(Nivel nivel, const char* fmt, ...)
{
    char tmp[TAM_MSG];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);

    switch (nivel) {
        case Nivel::INFO:      ESP_LOGI(TAG, "%s", tmp); break;
        case Nivel::AVISO:     ESP_LOGW(TAG, "%s", tmp); break;
        case Nivel::ERRO:      ESP_LOGE(TAG, "%s", tmp); break;
        case Nivel::SEGURANCA: ESP_LOGW(TAG, "[SEG] %s", tmp); break;
    }

    if (g_mutex == nullptr) return;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    Entrada& e = g_anel[(g_proximo_seq - 1) % CAPACIDADE];
    e.seq = g_proximo_seq;
    e.t_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    e.nivel = static_cast<uint8_t>(nivel);
    snprintf(e.msg, sizeof e.msg, "%s", tmp);
    g_proximo_seq++;
    xSemaphoreGive(g_mutex);
}

size_t serializar_json(char* buf, size_t cap, uint32_t desde_seq)
{
    constexpr size_t RESERVA = 48;  // espaco pro fechamento "],\"ultimo\":N}"
    if (cap < 96) {
        if (cap > 0) buf[0] = '\0';
        return 0;
    }
    size_t len = static_cast<size_t>(snprintf(buf, cap, "{\"eventos\":["));
    uint32_t ultimo = desde_seq;

    if (g_mutex != nullptr) {
        xSemaphoreTake(g_mutex, portMAX_DELAY);

        // Cliente com seq de antes de um reboot da master (seq recomecou em 1):
        // reenvia desde o comeco.
        if (desde_seq >= g_proximo_seq) {
            desde_seq = 0;
            ultimo = 0;
        }
        uint32_t mais_antigo = g_proximo_seq > CAPACIDADE ? g_proximo_seq - CAPACIDADE : 1;
        uint32_t seq = desde_seq + 1 > mais_antigo ? desde_seq + 1 : mais_antigo;
        bool primeiro = true;

        for (; seq < g_proximo_seq; seq++) {
            const Entrada& e = g_anel[(seq - 1) % CAPACIDADE];
            char esc[TAM_MSG * 2 + 1];
            escapar(e.msg, esc, sizeof esc);
            char item[TAM_MSG * 2 + 96];
            int n = snprintf(item, sizeof item, "%s{\"seq\":%lu,\"t\":%lu,\"n\":\"%s\",\"m\":\"%s\"}",
                             primeiro ? "" : ",", (unsigned long)e.seq, (unsigned long)e.t_ms,
                             nome_nivel(e.nivel), esc);
            if (n < 0 || len + static_cast<size_t>(n) + RESERVA >= cap) break;  // nao cabe: fica pro proximo pedido
            memcpy(buf + len, item, static_cast<size_t>(n));
            len += static_cast<size_t>(n);
            buf[len] = '\0';
            ultimo = seq;
            primeiro = false;
        }
        xSemaphoreGive(g_mutex);
    }

    len += static_cast<size_t>(snprintf(buf + len, cap - len, "],\"ultimo\":%lu}", (unsigned long)ultimo));
    return len;
}

}  // namespace log_ring
