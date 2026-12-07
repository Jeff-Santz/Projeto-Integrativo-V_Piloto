#include "telemetria.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/time.h>

#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "log_ring.hpp"
#include "wifi_sta.hpp"

using log_ring::Nivel;

namespace {

constexpr const char* TAG = "telemetria";

// ----- Ajustes (o contrato do Caio sugere: evento na mudanca + a cada 5 min; heartbeat a cada 60 s) -----
constexpr int MAX_NOS = 16;
constexpr int FILA_CAP = 64;                         // eventos esperando envio (RAM)
constexpr int LOTE_MAX = 16;                         // eventos por POST
constexpr uint32_t TICK_MS = 500;                    // a task acorda a cada 500 ms
constexpr int64_t DEBOUNCE_US = 1500 * 1000LL;       // estado precisa ficar igual por 1,5 s pra virar evento
constexpr int64_t PERIODICO_US = 300 * 1000000LL;    // leitura periodica de cada foco (5 min)
constexpr int64_t HEARTBEAT_US = 60 * 1000000LL;     // sinal de vida (60 s)
constexpr int64_t MIN_ENTRE_ENVIOS_US = 2 * 1000000LL;
constexpr int BACKOFF_S[] = {5, 10, 30, 60};         // espera apos erro temporario
constexpr time_t EPOCH_MINIMO = 1700000000;          // antes disso o relogio ainda nao foi acertado

// ----- Tipos -----
enum Modo : uint8_t { NORMAL = 0, AMARELO_PISCANTE = 1, APAGADO = 2 };
enum Lampada : uint8_t { L_OK = 0, L_QUEIMADA = 1, L_DESCONHECIDA = 2 };
const char* const NOME_MODO[] = {"normal", "flashing_yellow", "off"};
const char* const NOME_LAMP[] = {"ok", "burnt", "unknown"};

// O que o dashboard entende de um foco. Se isso muda, vira evento.
struct Derivado {
    uint8_t modo;
    uint8_t lamp[3];  // 0 = vermelha, 1 = amarela, 2 = verde
    bool node_ok;
};

bool igual(const Derivado& a, const Derivado& b)
{
    return a.modo == b.modo && a.node_ok == b.node_ok && memcmp(a.lamp, b.lamp, 3) == 0;
}

struct Evento {
    uint32_t seq;
    int64_t mono_us;  // quando o estado comecou (esp_timer). Vira data/hora real so' na hora de enviar.
    uint8_t no;
    Derivado d;
};

struct Bruto {  // o que o master_core viu (protegido por mutex)
    bool visto;
    uint8_t fase;
    uint8_t flags;
};

struct Publicacao {  // o que a task ja sabe/publicou de cada no
    bool tem_cand;
    Derivado cand;
    int64_t cand_desde_us;
    bool tem_pub;
    Derivado pub;
    int64_t ultimo_evento_us;
};

// ----- Estado -----
telemetria::Config g_cfg{};
bool g_ativa = false;
SemaphoreHandle_t g_mutex = nullptr;
Bruto g_bruto[MAX_NOS];
uint16_t g_mudos = 0;

// So' a task mexe daqui pra baixo.
Publicacao g_pub[MAX_NOS];
Evento g_fila[FILA_CAP];
int g_fila_ini = 0;
int g_fila_n = 0;
uint32_t g_seq = 0;
uint32_t g_descartados = 0;
char g_boot_id[8];

bool g_sntp_iniciado = false;
bool g_parado = false;  // 401/403: pare de enviar (contrato)
int g_backoff_idx = 0;
int64_t g_prox_tentativa_us = 0;
int64_t g_prox_hb_us = 0;
int g_lote_atual = LOTE_MAX;
int g_ultimo_codigo = 0;  // pra logar so' quando muda

struct Resp {
    char buf[1536];
    size_t len;
};
Resp g_resp;

// ----- Utilidades -----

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

bool relogioAcertado()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return tv.tv_sec > EPOCH_MINIMO;
}

int64_t agoraWallUs()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return static_cast<int64_t>(tv.tv_sec) * 1000000LL + tv.tv_usec;
}

// "2026-12-07T14:29:58.120Z". Nao uso gmtime_r/timegm da libc: aqui a conta e' explicita.
void formatarIso(int64_t wall_us, char* out, size_t cap)
{
    if (wall_us < 0) wall_us = 0;
    int64_t s = wall_us / 1000000LL;
    int ms = static_cast<int>((wall_us % 1000000LL) / 1000);
    int64_t dias = s / 86400;
    int resto = static_cast<int>(s % 86400);
    // dias desde 1970-01-01 -> data (algoritmo "civil from days", H. Hinnant)
    int64_t z = dias + 719468;
    int64_t era = z / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    int m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    if (m <= 2) y++;
    snprintf(out, cap, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", static_cast<int>(y), m, d, resto / 3600, (resto % 3600) / 60,
             resto % 60, ms);
}

// Inverso: "2026-12-07T14:30:05.412Z" -> microssegundos desde 1970. false se nao entendeu.
bool lerIso(const char* p, int64_t& wall_us)
{
    int Y, M, D, h, mi, s;
    if (sscanf(p, "%4d-%2d-%2dT%2d:%2d:%2d", &Y, &M, &D, &h, &mi, &s) != 6) return false;
    if (Y < 2024 || M < 1 || M > 12 || D < 1 || D > 31) return false;
    int64_t y = Y - (M <= 2);
    int64_t era = y / 400;
    int64_t yoe = y - era * 400;
    int64_t mp = M > 2 ? M - 3 : M + 9;
    int64_t doy = (153 * mp + 2) / 5 + D - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t dias = era * 146097 + doe - 719468;
    wall_us = (dias * 86400 + h * 3600 + mi * 60 + s) * 1000000LL;
    return true;
}

// ----- Do que o master_core viu para o que o dashboard entende -----
//
// Regra do contrato: so' marcar uma cor como "burnt" quando ela DEVERIA estar
// acesa. Aqui o unico sinal que existe e' o flags_mismatch do no (saida != leitura
// da bolacha), entao:
//   - cor comandada com mismatch  -> "burnt"   (devia estar acesa e nao leu acesa)
//   - outra cor com mismatch      -> "unknown" (leu acesa sem dever; nao e' lampada queimada)
//   - em fail-safe (amarelo piscante) nao da' pra julgar nenhuma cor -> "unknown"
// Nao ha medicao de corrente: current_ma nunca e' enviado.
Derivado derivar(const Bruto& b, bool mudo)
{
    Derivado d{};
    if (mudo) {
        // A master forca fail-safe na rede quando um no some; o semaforo esta em amarelo piscante,
        // mas o que o dashboard precisa saber e' que o monitoramento perdeu o no.
        d.modo = AMARELO_PISCANTE;
        d.lamp[0] = d.lamp[1] = d.lamp[2] = L_DESCONHECIDA;
        d.node_ok = false;
        return d;
    }
    d.node_ok = true;
    if (b.fase >= 3) {  // FAIL_SAFE
        d.modo = AMARELO_PISCANTE;
        d.lamp[0] = d.lamp[1] = d.lamp[2] = L_DESCONHECIDA;
        return d;
    }
    d.modo = NORMAL;
    for (int i = 0; i < 3; i++) {
        bool mismatch = (b.flags & (1u << (2 - i))) != 0;  // bit0 verde, bit1 amarelo, bit2 vermelho
        bool comandada = (b.fase == i);                   // fase 0 vermelho, 1 amarelo, 2 verde
        d.lamp[i] = !mismatch ? L_OK : (comandada ? L_QUEIMADA : L_DESCONHECIDA);
    }
    return d;
}

// ----- Fila de eventos -----

void empilhar(uint8_t no, const Derivado& d, int64_t mono_us)
{
    if (g_fila_n == FILA_CAP) {  // cheia: descarta o mais antigo
        g_fila_ini = (g_fila_ini + 1) % FILA_CAP;
        g_fila_n--;
        if (g_descartados++ == 0) {
            log_ring::adicionar(Nivel::AVISO, "telemetria: fila cheia, descartando eventos antigos");
        }
    }
    Evento& e = g_fila[(g_fila_ini + g_fila_n) % FILA_CAP];
    e.seq = ++g_seq;
    e.mono_us = mono_us;
    e.no = no;
    e.d = d;
    g_fila_n++;
}

const Evento& espiar(int i) { return g_fila[(g_fila_ini + i) % FILA_CAP]; }

void descartarPrimeiros(int n)
{
    g_fila_ini = (g_fila_ini + n) % FILA_CAP;
    g_fila_n -= n;
}

// Olha o que o master_core viu, aplica o debounce e empilha eventos quando algo muda.
void avaliar(int64_t agora)
{
    Bruto bruto[MAX_NOS];
    uint16_t mudos;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    memcpy(bruto, g_bruto, sizeof bruto);
    mudos = g_mudos;
    xSemaphoreGive(g_mutex);

    for (int i = 0; i < MAX_NOS && i < g_cfg.n_focos; i++) {
        if (g_cfg.focos[i] == nullptr) continue;
        bool mudo = (mudos & (1u << i)) != 0;
        if (!bruto[i].visto && !mudo) continue;  // ainda nao sabemos nada desse no

        Publicacao& p = g_pub[i];
        Derivado d = derivar(bruto[i], mudo);
        if (!p.tem_cand || !igual(d, p.cand)) {
            p.cand = d;
            p.tem_cand = true;
            p.cand_desde_us = agora;
        }
        if (agora - p.cand_desde_us < DEBOUNCE_US) continue;  // ainda pode ser transitorio

        bool mudou = !p.tem_pub || !igual(p.cand, p.pub);
        bool periodico = p.tem_pub && (agora - p.ultimo_evento_us >= PERIODICO_US);
        if (mudou || periodico) {
            empilhar(static_cast<uint8_t>(i), p.cand, mudou ? p.cand_desde_us : agora);
            p.pub = p.cand;
            p.tem_pub = true;
            p.ultimo_evento_us = agora;
        }
    }
}

// ----- Montagem do JSON (contrato v1) -----

void jsonString(char* dst, size_t cap, const char* src)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        char c = src[i];
        dst[j++] = (c == '"' || c == '\\' || static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) ? '_' : c;
    }
    dst[j] = 0;
}

int nosOnline()
{
    int n = 0;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    for (int i = 0; i < MAX_NOS; i++) {
        if (g_bruto[i].visto && !(g_mudos & (1u << i))) n++;
    }
    xSemaphoreGive(g_mutex);
    return n;
}

// Monta o corpo do POST com os n primeiros eventos da fila (+ heartbeat se pedido).
// Devolve o tamanho, ou 0 se nao coube.
size_t montarCorpo(char* buf, size_t cap, int n, bool com_hb)
{
    size_t len = 0;
    bool synced = relogioAcertado();
    int64_t wall = agoraWallUs();
    int64_t mono = esp_timer_get_time();
    char iso[40];

    formatarIso(wall, iso, sizeof iso);
    if (!anexar(buf, cap, len, "{\"v\":1,\"controller\":\"%s\",\"sent_at\":\"%s\",\"events\":[", g_cfg.controladora, iso)) return 0;

    for (int k = 0; k < n; k++) {
        const Evento& e = espiar(k);
        // hora do evento = agora - (quanto tempo faz que ele aconteceu). Assim vale mesmo se o relogio
        // so' foi acertado depois de o evento acontecer.
        formatarIso(wall - (mono - e.mono_us), iso, sizeof iso);
        if (!anexar(buf, cap, len,
                    "%s{\"event_id\":\"%s-%lu\",\"head\":\"%s\",\"ts\":\"%s\",\"clock_synced\":%s,\"mode\":\"%s\","
                    "\"lamps\":{\"red\":{\"state\":\"%s\"},\"yellow\":{\"state\":\"%s\"},\"green\":{\"state\":\"%s\"}},\"node_ok\":%s",
                    k ? "," : "", g_boot_id, static_cast<unsigned long>(e.seq), g_cfg.focos[e.no], iso, synced ? "true" : "false",
                    NOME_MODO[e.d.modo], NOME_LAMP[e.d.lamp[0]], NOME_LAMP[e.d.lamp[1]], NOME_LAMP[e.d.lamp[2]],
                    e.d.node_ok ? "true" : "false"))
            return 0;
        if (!e.d.node_ok && !anexar(buf, cap, len, ",\"node_error\":\"sem resposta no CAN\"")) return 0;
        if (!anexar(buf, cap, len, "}")) return 0;
    }
    if (!anexar(buf, cap, len, "]")) return 0;

    if (com_hb) {
        formatarIso(wall, iso, sizeof iso);
        char fw[44];
        const esp_app_desc_t* app = esp_app_get_description();
        jsonString(fw, sizeof fw, app ? app->version : "?");
        fw[39] = 0;  // contrato: ate 40 caracteres
        if (!anexar(buf, cap, len, ",\"heartbeat\":{\"ts\":\"%s\",\"uptime_s\":%lu,\"fw\":\"%s\",\"free_heap\":%lu,\"buffered\":%d,\"nodes_online\":%d",
                    iso, static_cast<unsigned long>(mono / 1000000LL), fw, static_cast<unsigned long>(esp_get_free_heap_size()),
                    g_fila_n, nosOnline()))
            return 0;
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK && ap.rssi <= 0 && ap.rssi >= -127) {
            if (!anexar(buf, cap, len, ",\"rssi_dbm\":%d", ap.rssi)) return 0;
        }
        if (!anexar(buf, cap, len, "}")) return 0;
    }
    return anexar(buf, cap, len, "}") ? len : 0;
}

// ----- HTTP -----

esp_err_t aoEventoHttp(esp_http_client_event_t* ev)
{
    if (ev->event_id == HTTP_EVENT_ON_DATA && ev->data && ev->data_len > 0) {
        size_t livre = sizeof g_resp.buf - 1 - g_resp.len;
        size_t n = static_cast<size_t>(ev->data_len) < livre ? static_cast<size_t>(ev->data_len) : livre;
        memcpy(g_resp.buf + g_resp.len, ev->data, n);
        g_resp.len += n;
        g_resp.buf[g_resp.len] = 0;
    }
    return ESP_OK;
}

// Envia o corpo. Devolve o codigo HTTP, ou -1 se nem chegou resposta (rede/TLS/timeout).
int postar(const char* corpo, size_t tam)
{
    g_resp.len = 0;
    g_resp.buf[0] = 0;

    esp_http_client_config_t c = {};
    c.url = g_cfg.url;
    c.method = HTTP_METHOD_POST;
    c.timeout_ms = 10000;
    c.crt_bundle_attach = esp_crt_bundle_attach;  // valida o certificado do site com as CAs raiz do ESP-IDF
    c.event_handler = aoEventoHttp;
    // Nunca seguir redirecionamento: a chave iria junto pro destino. Se o site redirecionar, vira erro
    // (use a URL final, exatamente como o dashboard responde).
    c.disable_auto_redirect = true;

    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    esp_http_client_set_header(h, "Content-Type", "application/json");
    esp_http_client_set_header(h, "x-api-key", g_cfg.chave);
    esp_http_client_set_post_field(h, corpo, static_cast<int>(tam));
    esp_err_t err = esp_http_client_perform(h);
    int code = (err == ESP_OK) ? esp_http_client_get_status_code(h) : -1;
    if (err != ESP_OK) ESP_LOGW(TAG, "POST falhou: %s", esp_err_to_name(err));
    esp_http_client_cleanup(h);
    return code;
}

// Se o NTP nao funcionar (rede que bloqueia UDP 123), o proprio site devolve a hora do servidor.
void acertarRelogioPeloServidor()
{
    if (relogioAcertado()) return;
    const char* p = strstr(g_resp.buf, "\"server_time\":\"");
    int64_t us;
    if (p && lerIso(p + 15, us)) {
        struct timeval tv;
        tv.tv_sec = static_cast<time_t>(us / 1000000LL);
        tv.tv_usec = 0;
        settimeofday(&tv, nullptr);
        log_ring::adicionar(Nivel::INFO, "telemetria: relogio acertado pela hora do servidor");
    }
}

void registrarCodigo(int code, const char* msg)
{
    if (code == g_ultimo_codigo) return;
    g_ultimo_codigo = code;
    log_ring::adicionar(code == 200 ? Nivel::INFO : Nivel::AVISO, "telemetria: %s", msg);
}

void tratarFalhaTemporaria(int64_t agora)
{
    int idx = g_backoff_idx < static_cast<int>(sizeof BACKOFF_S / sizeof BACKOFF_S[0]) ? g_backoff_idx : 3;
    g_prox_tentativa_us = agora + BACKOFF_S[idx] * 1000000LL;
    if (g_backoff_idx < 3) g_backoff_idx++;
}

// Faz um envio (se houver o que enviar). Chamada pela task, nunca em paralelo.
void enviar(int64_t agora, bool com_hb)
{
    static char corpo[7168];
    int n = g_fila_n < g_lote_atual ? g_fila_n : g_lote_atual;
    size_t tam = montarCorpo(corpo, sizeof corpo, n, com_hb);
    if (tam == 0 && n > 1) {  // nao coube: manda menos
        g_lote_atual = n / 2;
        return;
    }
    if (tam == 0) {
        log_ring::adicionar(Nivel::ERRO, "telemetria: nao consegui montar o JSON");
        descartarPrimeiros(n);
        return;
    }

    int code = postar(corpo, tam);
    char msg[160];

    if (code == 200) {
        descartarPrimeiros(n);
        g_backoff_idx = 0;
        g_prox_tentativa_us = agora + MIN_ENTRE_ENVIOS_US;
        if (com_hb) g_prox_hb_us = agora + HEARTBEAT_US;
        acertarRelogioPeloServidor();
        snprintf(msg, sizeof msg, "enviando ao dashboard (ultimo lote: %d evento(s), %d na fila)", n, g_fila_n);
        registrarCodigo(200, msg);
        // Rejeitados sao erros permanentes (ex.: foco nao cadastrado). Ja saem da fila; so' avisa.
        const char* rej = strstr(g_resp.buf, "\"rejected\":[{");
        if (rej) {
            char trecho[110];
            jsonString(trecho, sizeof trecho, rej);
            log_ring::adicionar(Nivel::ERRO, "telemetria: dashboard REJEITOU evento(s): %s", trecho);
        }
    } else if (code == 400) {
        char trecho[110];
        jsonString(trecho, sizeof trecho, g_resp.buf);
        log_ring::adicionar(Nivel::ERRO, "telemetria: 400 (JSON fora do contrato), lote descartado: %s", trecho);
        descartarPrimeiros(n);
        if (com_hb) g_prox_hb_us = agora + HEARTBEAT_US;
        g_prox_tentativa_us = agora + 5 * 1000000LL;
    } else if (code == 401 || code == 403) {
        g_parado = true;
        log_ring::adicionar(Nivel::SEGURANCA, "telemetria: %d -- chave/controladora recusada pelo dashboard. ENVIO PARADO (confira segredos.h e reinicie)", code);
    } else if (code == 413) {
        g_lote_atual = g_lote_atual > 1 ? g_lote_atual / 2 : 1;
        g_prox_tentativa_us = agora + MIN_ENTRE_ENVIOS_US;
    } else {
        // -1 (rede/TLS/timeout), 3xx, 404, 5xx...: mantem a fila e tenta depois.
        if (code == -1) {
            registrarCodigo(-1, "sem conexao com o dashboard (rede, TLS ou timeout); eventos ficam na fila");
        } else {
            snprintf(msg, sizeof msg, "dashboard respondeu HTTP %d; eventos ficam na fila", code);
            registrarCodigo(code, msg);
        }
        tratarFalhaTemporaria(agora);
    }
}

void tarefa(void*)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
        int64_t agora = esp_timer_get_time();
        bool wifi = wifi_sta::conectado();

        if (wifi && !g_sntp_iniciado) {
            esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.br");
            if (esp_netif_sntp_init(&sc) == ESP_OK) g_sntp_iniciado = true;
        }

        avaliar(agora);
        if (g_parado || !wifi) continue;

        bool quer_hb = agora >= g_prox_hb_us;
        bool quer_ev = g_fila_n > 0;
        if ((quer_hb || quer_ev) && agora >= g_prox_tentativa_us) enviar(agora, quer_hb);
    }
}

}  // namespace

namespace telemetria {

void iniciar(const Config& cfg)
{
    if (!cfg.url || cfg.url[0] == 0 || !cfg.chave || cfg.chave[0] == 0 || !cfg.controladora || !cfg.focos) {
        log_ring::adicionar(Nivel::INFO, "telemetria desligada (URL/chave nao configuradas em segredos.h)");
        return;
    }
    if (strncmp(cfg.url, "https://", 8) != 0) {
        log_ring::adicionar(Nivel::ERRO, "telemetria desligada: a URL precisa comecar com https://");
        return;
    }
    g_cfg = cfg;
    g_mutex = xSemaphoreCreateMutex();
    snprintf(g_boot_id, sizeof g_boot_id, "%06lx", static_cast<unsigned long>(esp_random() & 0xFFFFFF));
    g_prox_hb_us = esp_timer_get_time() + 10 * 1000000LL;  // 1o heartbeat 10 s depois do boot (da' tempo do Wi-Fi/NTP)
    g_ativa = true;
    xTaskCreate(tarefa, "telemetria", 10240, nullptr, 2, nullptr);
    log_ring::adicionar(Nivel::INFO, "telemetria ligada (controladora %s, id de boot %s)", cfg.controladora, g_boot_id);
}

void status(uint8_t node_id, uint8_t fase, uint8_t flags_mismatch)
{
    if (!g_ativa || node_id >= MAX_NOS) return;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    g_bruto[node_id].visto = true;
    g_bruto[node_id].fase = fase;
    g_bruto[node_id].flags = flags_mismatch;
    xSemaphoreGive(g_mutex);
}

void mudos(uint16_t mascara_mudos)
{
    if (!g_ativa) return;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    g_mudos = mascara_mudos;
    xSemaphoreGive(g_mutex);
}

}  // namespace telemetria
