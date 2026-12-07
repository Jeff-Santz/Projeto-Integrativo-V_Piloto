#include "master_core.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "can_bus.hpp"
#include "config_cruzamento.hpp"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "log_ring.hpp"
#include "telemetria.hpp"

using can_proto::Fase;
using log_ring::Nivel;

namespace {

constexpr const char* TAG = "master";

// Mesmos valores do master_py/main.py
constexpr uint32_t WATCHDOG_INTERVALO_MS = 1000;
constexpr uint32_t WATCHDOG_TIMEOUT_MS = 3000;   // 3x o periodo de status esperado (1 s)
constexpr uint32_t SYNC_INTERVALO_MS = 2000;
constexpr uint32_t CONFLITO_COOLDOWN_MS = 3000;  // nao refloodar FAIL-SAFE enquanto o conflito persistir
constexpr uint32_t CONFLITO_IDADE_MAX_MS = 2000; // status mais velho que isso nao conta
constexpr uint32_t BOOT_GRACE_MS = 10000;        // tempo pra um no esperado aparecer 1a vez
constexpr uint32_t LOG_FAILSAFE_MIN_MS = 10000;  // 1 linha de FAIL-SAFE por origem a cada 10 s
constexpr int JANELA_TICKS = 5;                  // resumo de erros de barramento a cada 5 s

Master* g_master = nullptr;

uint32_t agora_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

// Diferenca segura contra a volta do contador de 32 bits (~49 dias).
int32_t diff_ms(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

const char* nome_fase(uint8_t f)
{
    switch (f) {
        case 0: return "VERMELHO";
        case 1: return "AMARELO";
        case 2: return "VERDE";
        case 3: return "FAIL_SAFE";
        default: return "?";
    }
}

// Roda em qualquer esp_restart() (inclusive o do OTA): avisa os nos agora,
// sem esperar o timeout do SYNC. Equivale ao Ctrl+C do master_py.
void aoDesligar()
{
    uint8_t origem = 0xFF;
    can_bus::enviar(can_proto::ID_FAILSAFE, &origem, 1);
    esp_rom_delay_us(3000);  // da tempo do frame sair antes do reset
}

// Acrescenta texto formatado em buf[len..cap). Devolve false se nao coube.
bool anexar(char* buf, size_t cap, size_t& len, const char* fmt, ...)
{
    if (len >= cap) return false;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + len, cap - len, fmt, ap);
    va_end(ap);
    if (n < 0 || static_cast<size_t>(n) >= cap - len) return false;
    len += static_cast<size_t>(n);
    return true;
}

void enviarSync(uint32_t epoch_ms)
{
    can_proto::SyncMsg m;
    m.epoch_ms = epoch_ms;
    can_bus::enviar(can_proto::ID_SYNC, reinterpret_cast<const uint8_t*>(&m), sizeof m);
}

}  // namespace

// ---------------------------------------------------------------------
// Inicio
// ---------------------------------------------------------------------

void Master::iniciar()
{
    mutex_ = xSemaphoreCreateMutex();
    boot_ms_ = agora_ms();
    epoch_inicio_ms_.store(boot_ms_);
    g_master = this;
    esp_register_shutdown_handler(aoDesligar);

    xTaskCreate(taskRxTramp, "master_rx", 4096, this, 6, nullptr);

    // Solta nos que ficaram em fail-safe por causa da master anterior
    // (mesmo que o master_py faz ao abrir o barramento).
    uint8_t origem = 0xFF;
    can_bus::enviar(can_proto::ID_RESET, &origem, 1);
    log_ring::adicionar(Nivel::INFO, "master iniciada (RESET enviado aos nos)");

    xTaskCreate(taskSyncTramp, "master_sync", 3072, this, 4, nullptr);
    xTaskCreate(taskWatchdogTramp, "master_wd", 4096, this, 4, nullptr);
}

// ---------------------------------------------------------------------
// Comandos do operador (antes: terminal do master_py)
// ---------------------------------------------------------------------

void Master::comandoReset(const char* quem)
{
    uint8_t origem = 0xFF;  // 0xFF = origem "master/operador": forca a saida de qualquer fail-safe
    can_bus::enviar(can_proto::ID_RESET, &origem, 1);
    epoch_inicio_ms_.store(agora_ms());  // ciclo oficial reinicia do zero junto
    enviarSync(0);
    log_ring::adicionar(Nivel::SEGURANCA, "RESET pelo operador (%s); epoch reiniciado", quem);
}

void Master::comandoFailsafe(const char* quem)
{
    uint8_t origem = 0xFF;
    can_bus::enviar(can_proto::ID_FAILSAFE, &origem, 1);
    log_ring::adicionar(Nivel::SEGURANCA, "FAIL-SAFE forcado pelo operador (%s)", quem);
}

// ---------------------------------------------------------------------
// Task: recepcao CAN
// ---------------------------------------------------------------------

void Master::taskRxTramp(void* self) { static_cast<Master*>(self)->taskRx(); }

void Master::taskRx()
{
    for (;;) {
        twai_message_t msg;
        if (can_bus::receber(&msg, 100)) tratarFrame(msg);
        tratarAlertas();
    }
}

void Master::tratarFrame(const twai_message_t& msg)
{
    if (msg.extd || msg.rtr) return;  // so frames de dados com ID de 11 bits

    if (msg.identifier == can_proto::ID_FAILSAFE) {
        int origem = msg.data_length_code >= 1 ? msg.data[0] : 0xFF;
        uint32_t agora = agora_ms();
        // Os nos repetem o FAIL-SAFE a cada ~1 s: loga so quando muda a
        // origem ou depois de LOG_FAILSAFE_MIN_MS, senao o anel enche.
        if (origem != ultimo_failsafe_origem_ || diff_ms(agora, ultimo_failsafe_log_ms_) > (int32_t)LOG_FAILSAFE_MIN_MS) {
            log_ring::adicionar(Nivel::SEGURANCA, "FAIL-SAFE visto no barramento (origem node_id=%d)", origem);
            ultimo_failsafe_origem_ = origem;
            ultimo_failsafe_log_ms_ = agora;
        }
        return;
    }

    if (msg.identifier == can_proto::ID_RESET) {
        // Qualquer RESET (operador OU auto-recovery de um no) so realinha quem
        // estava em FAIL_SAFE. Pra realinhar todo mundo de verdade, a master
        // tambem reinicia o proprio epoch e manda SYNC(0) na hora.
        epoch_inicio_ms_.store(agora_ms());
        enviarSync(0);
        log_ring::adicionar(Nivel::SEGURANCA, "RESET visto no barramento (epoch reiniciado, SYNC(0) enviado)");
        return;
    }

    if (msg.identifier >= can_proto::ID_STATUS_BASE && msg.identifier < can_proto::ID_STATUS_BASE + 16 &&
        msg.data_length_code == 8) {
        can_proto::StatusMsg s;
        memcpy(&s, msg.data, sizeof s);  // struct packed, mesmo layout/endianness (little) dos nos
        registrarStatus(s);
        verificarConflito();
        return;
    }

    if (msg.identifier >= can_proto::ID_ANALOG_BASE && msg.identifier < can_proto::ID_ANALOG_BASE + 16 &&
        msg.data_length_code == 8) {
        can_proto::AnalogMsg a;
        memcpy(&a, msg.data, sizeof a);
        registrarAnalogico(a);
        return;
    }

    ESP_LOGD(TAG, "frame nao reconhecido id=0x%03lX", (unsigned long)msg.identifier);
}

void Master::registrarStatus(const can_proto::StatusMsg& s)
{
    if (s.node_id >= 16) return;
    bool mudou = false;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    EstadoNo& e = nos_[s.node_id];
    mudou = !e.visto || e.fase != s.fase || e.flags_mismatch != s.flags_mismatch;
    e.visto = true;
    e.fase = s.fase;
    e.tempo_na_fase_ms = s.tempo_na_fase_ms;
    e.flags_mismatch = s.flags_mismatch;
    e.motivo = s.reserved;
    e.ultimo_status_ms = agora_ms();
    xSemaphoreGive(mutex_);

    telemetria::status(s.node_id, s.fase, s.flags_mismatch);  // so' copia valores; a task da telemetria faz o resto

    ESP_LOGD(TAG, "[RX status] node_id=%d fase=%s t=%lums mismatch=0x%02X", s.node_id, nome_fase(s.fase),
             (unsigned long)s.tempo_na_fase_ms, s.flags_mismatch);

    // O status chega a cada 1 s; so vai pro anel quando algo muda.
    if (mudou) {
        if (s.flags_mismatch != 0) {
            log_ring::adicionar(Nivel::SEGURANCA, "node %d MISMATCH flags=0x%02X (fase %s)", s.node_id,
                                s.flags_mismatch, nome_fase(s.fase));
        } else {
            log_ring::adicionar(Nivel::INFO, "node %d -> %s", s.node_id, nome_fase(s.fase));
        }
    }
}

void Master::registrarAnalogico(const can_proto::AnalogMsg& a)
{
    if (a.node_id >= 16) return;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    EstadoNo& e = nos_[a.node_id];
    e.mv_validos = a.validos;
    e.mv[0] = a.mv_verde;
    e.mv[1] = a.mv_amarelo;
    e.mv[2] = a.mv_vermelho;
    xSemaphoreGive(mutex_);
}

void Master::verificarConflito()
{
    // So a master ve todos os nos ao mesmo tempo -- nenhum no sozinho percebe
    // o estado de outro. Quais pares de vias verdes sao perigosos esta em
    // config_cruzamento.hpp.
    uint8_t verdes[16];
    int n = 0;
    uint32_t agora = agora_ms();
    xSemaphoreTake(mutex_, portMAX_DELAY);
    for (int i = 0; i < 16; i++) {
        const EstadoNo& e = nos_[i];
        if (e.visto && e.fase == static_cast<uint8_t>(Fase::VERDE) &&
            diff_ms(agora, e.ultimo_status_ms) <= (int32_t)CONFLITO_IDADE_MAX_MS) {
            verdes[n++] = static_cast<uint8_t>(i);
        }
    }
    xSemaphoreGive(mutex_);

    int par_a = -1, par_b = -1, total = 0;
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (config_cruzamento::emConflito(verdes[i], verdes[j])) {
                if (total == 0) { par_a = verdes[i]; par_b = verdes[j]; }
                total++;
            }
        }
    }
    if (total == 0) return;

    if (conflito_ja_disparou_ && diff_ms(agora, ultimo_conflito_ms_) < (int32_t)CONFLITO_COOLDOWN_MS) return;
    conflito_ja_disparou_ = true;
    ultimo_conflito_ms_ = agora;
    log_ring::adicionar(Nivel::ERRO, "CONFLITO: %d par(es) verde(s) juntos (ex.: %d e %d) -- forcando FAIL-SAFE", total,
                        par_a, par_b);
    uint8_t origem = 0xFF;
    can_bus::enviar(can_proto::ID_FAILSAFE, &origem, 1);
}

void Master::tratarAlertas()
{
    uint32_t alerts;
    while (twai_read_alerts(&alerts, 0) == ESP_OK) {
        if (alerts & TWAI_ALERT_BUS_OFF) {
            log_ring::adicionar(Nivel::ERRO, "CAN BUS-OFF (terminacao, fiacao ou ruido?) -- recuperando");
            twai_initiate_recovery();
        }
        if (alerts & TWAI_ALERT_BUS_RECOVERED) {
            log_ring::adicionar(Nivel::INFO, "CAN bus recuperado, reiniciando driver");
            twai_start();
        }
        if (alerts & TWAI_ALERT_ERR_PASS) log_ring::adicionar(Nivel::AVISO, "CAN error-passive (muitos erros no barramento)");
        if (alerts & TWAI_ALERT_RX_QUEUE_FULL) log_ring::adicionar(Nivel::AVISO, "CAN fila RX cheia, frames perdidos");
        // Estes dois podem vir aos montes: so contam, o resumo sai na task watchdog.
        if (alerts & TWAI_ALERT_BUS_ERROR) bus_errors_janela_.fetch_add(1);
        if (alerts & TWAI_ALERT_TX_FAILED) tx_falhos_janela_.fetch_add(1);
    }
}

// ---------------------------------------------------------------------
// Task: SYNC periodico (relogio oficial do ciclo)
// ---------------------------------------------------------------------

void Master::taskSyncTramp(void* self) { static_cast<Master*>(self)->taskSync(); }

void Master::taskSync()
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(SYNC_INTERVALO_MS));
        uint32_t epoch = agora_ms() - epoch_inicio_ms_.load();
        enviarSync(epoch);
        ESP_LOGD(TAG, "[TX] SYNC epoch_ms=%lu", (unsigned long)epoch);
    }
}

// ---------------------------------------------------------------------
// Task: watchdog de nos mudos
// ---------------------------------------------------------------------

uint16_t Master::mudosAgora(uint32_t agora)
{
    // ESTADO (nao evento): todos os nos mudos AGORA -- vistos e parados ha
    // mais de WATCHDOG_TIMEOUT_MS, ou esperados e nunca vistos depois do boot grace.
    uint16_t mask = 0;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    for (int i = 0; i < 16; i++) {
        if (nos_[i].visto && diff_ms(agora, nos_[i].ultimo_status_ms) > (int32_t)WATCHDOG_TIMEOUT_MS) mask |= (1u << i);
    }
    if (diff_ms(agora, boot_ms_) > (int32_t)BOOT_GRACE_MS) {
        for (int i = 0; i < 16; i++) {
            if ((config_cruzamento::NOS_ESPERADOS & (1u << i)) && !nos_[i].visto) mask |= (1u << i);
        }
    }
    xSemaphoreGive(mutex_);
    return mask;
}

void Master::taskWatchdogTramp(void* self) { static_cast<Master*>(self)->taskWatchdog(); }

void Master::taskWatchdog()
{
    bool tinha_mudos = false;
    int tick = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(WATCHDOG_INTERVALO_MS));
        uint16_t mudos = mudosAgora(agora_ms());
        telemetria::mudos(mudos);
        if (mudos != 0) {
            if (!tinha_mudos) {
                log_ring::adicionar(Nivel::ERRO, "nos mudos (mascara=0x%04X) -- FAIL-SAFE na rede", mudos);
            }
            // Re-broadcasta enquanto durar. Byte de origem = menor node_id mudo,
            // igual ao master_py (quirk conhecido: o log dos nos mostra esse id como "origem").
            uint8_t origem = static_cast<uint8_t>(__builtin_ctz(mudos));
            can_bus::enviar(can_proto::ID_FAILSAFE, &origem, 1);
        } else if (tinha_mudos) {
            log_ring::adicionar(Nivel::SEGURANCA, "todos os nos voltaram a falar -- RESET");
            uint8_t origem = 0xFF;
            can_bus::enviar(can_proto::ID_RESET, &origem, 1);
        }
        tinha_mudos = (mudos != 0);

        // Resumo de ruido no barramento (a cada 5 s, so se houve algo).
        if (++tick >= JANELA_TICKS) {
            tick = 0;
            uint32_t be = bus_errors_janela_.exchange(0);
            uint32_t tf = tx_falhos_janela_.exchange(0);
            if (be > 0 || tf > 0) {
                log_ring::adicionar(Nivel::AVISO, "CAN em 5 s: %lu erros de barramento, %lu TX sem ACK (interferencia ou no ausente?)",
                                    (unsigned long)be, (unsigned long)tf);
            }
        }
    }
}

// ---------------------------------------------------------------------
// Estado para a pagina web
// ---------------------------------------------------------------------

bool Master::canOperacional() const
{
    twai_status_info_t info;
    if (twai_get_status_info(&info) != ESP_OK) return false;
    return info.state == TWAI_STATE_RUNNING;
}

size_t Master::estadoJson(char* buf, size_t cap)
{
    if (cap < 64) return 0;
    uint32_t agora = agora_ms();
    uint16_t mudos = mudosAgora(agora);

    EstadoNo copia[16];
    xSemaphoreTake(mutex_, portMAX_DELAY);
    memcpy(copia, nos_, sizeof copia);
    xSemaphoreGive(mutex_);

    twai_status_info_t info = {};
    twai_get_status_info(&info);
    const char* estado = "?";
    switch (info.state) {
        case TWAI_STATE_STOPPED: estado = "STOPPED"; break;
        case TWAI_STATE_RUNNING: estado = "RUNNING"; break;
        case TWAI_STATE_BUS_OFF: estado = "BUS_OFF"; break;
        case TWAI_STATE_RECOVERING: estado = "RECOVERING"; break;
    }

    size_t len = 0;
    anexar(buf, cap, len, "{\"uptime_ms\":%lu,\"epoch_ms\":%lu,\"nos\":[", (unsigned long)agora,
           (unsigned long)(agora - epoch_inicio_ms_.load()));
    bool primeiro = true;
    for (int i = 0; i < 16; i++) {
        bool esperado = (config_cruzamento::NOS_ESPERADOS & (1u << i)) != 0;
        if (!copia[i].visto && !esperado) continue;
        const EstadoNo& e = copia[i];
        bool mudo = (mudos & (1u << i)) != 0;
        if (e.visto) {
            anexar(buf, cap, len, "%s{\"id\":%d,\"fase\":\"%s\",\"t\":%lu,\"mismatch\":%u,\"idade\":%ld,\"mudo\":%s,"
                   "\"mv\":[%u,%u,%u],\"mvok\":%u,\"motivo\":%u}",
                   primeiro ? "" : ",", i, nome_fase(e.fase), (unsigned long)e.tempo_na_fase_ms, e.flags_mismatch,
                   (long)diff_ms(agora, e.ultimo_status_ms), mudo ? "true" : "false",
                   e.mv[0], e.mv[1], e.mv[2], e.mv_validos, e.motivo);
        } else {
            anexar(buf, cap, len, "%s{\"id\":%d,\"fase\":\"NAO_VISTO\",\"t\":0,\"mismatch\":0,\"idade\":-1,\"mudo\":%s,\"mv\":[0,0,0],\"mvok\":0}",
                   primeiro ? "" : ",", i, mudo ? "true" : "false");
        }
        primeiro = false;
    }
    anexar(buf, cap, len,
           "],\"can\":{\"estado\":\"%s\",\"tx_err\":%lu,\"rx_err\":%lu,\"bus_err\":%lu,\"tx_falhos\":%lu,"
           "\"rx_perdidos\":%lu,\"arb_perdida\":%lu}}",
           estado, (unsigned long)info.tx_error_counter, (unsigned long)info.rx_error_counter,
           (unsigned long)info.bus_error_count, (unsigned long)info.tx_failed_count,
           (unsigned long)info.rx_missed_count, (unsigned long)info.arb_lost_count);
    return len;
}
