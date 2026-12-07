#include "web_server.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "esp_https_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "log_ring.hpp"
#include "ota_master.hpp"
#include "pagina.hpp"

using log_ring::Nivel;

// Certificado e chave embutidos no firmware (ver CMakeLists.txt do componente).
extern const uint8_t cert_start[] asm("_binary_servidor_crt_pem_start");
extern const uint8_t cert_end[] asm("_binary_servidor_crt_pem_end");
extern const uint8_t key_start[] asm("_binary_servidor_key_pem_start");
extern const uint8_t key_end[] asm("_binary_servidor_key_pem_end");

namespace web_server {
namespace {

constexpr const char* TAG = "web";
constexpr int MAX_FALHAS = 5;
constexpr uint32_t BLOQUEIO_MS = 60000;

Master* g_master = nullptr;
char g_cred[96];  // "usuario:senha"
size_t g_cred_len = 0;
int g_falhas = 0;
uint32_t g_bloqueado_ate_ms = 0;

uint32_t agora_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

// ---- base64 minimo (so pra ler o cabecalho Authorization: Basic) ----
int valorB64(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int decodificarB64(const char* s, uint8_t* out, size_t cap)
{
    size_t n = strlen(s);
    if (n == 0 || n % 4 != 0) return -1;
    size_t j = 0;
    for (size_t i = 0; i < n; i += 4) {
        int v[4];
        int pad = 0;
        for (int k = 0; k < 4; k++) {
            char c = s[i + k];
            if (c == '=') {
                if (i + 4 != n || k < 2) return -1;  // '=' so no fim
                v[k] = 0;
                pad++;
            } else {
                if (pad > 0) return -1;
                v[k] = valorB64(c);
                if (v[k] < 0) return -1;
            }
        }
        uint32_t t = (static_cast<uint32_t>(v[0]) << 18) | (static_cast<uint32_t>(v[1]) << 12) |
                     (static_cast<uint32_t>(v[2]) << 6) | static_cast<uint32_t>(v[3]);
        size_t quantos = 3 - static_cast<size_t>(pad);
        if (j + quantos > cap) return -1;
        out[j++] = static_cast<uint8_t>(t >> 16);
        if (quantos > 1) out[j++] = static_cast<uint8_t>(t >> 8);
        if (quantos > 2) out[j++] = static_cast<uint8_t>(t);
    }
    return static_cast<int>(j);
}

// Comparacao em tempo constante: nao vaza, pelo tempo de resposta, quantos
// caracteres da senha estavam certos.
bool iguaisConstante(const uint8_t* a, size_t la, const char* b, size_t lb)
{
    uint8_t dif = static_cast<uint8_t>(la != lb);
    size_t n = la > lb ? la : lb;
    for (size_t i = 0; i < n; i++) {
        uint8_t x = i < la ? a[i] : 0;
        uint8_t y = i < lb ? static_cast<uint8_t>(b[i]) : 0;
        dif |= static_cast<uint8_t>(x ^ y);
    }
    return dif == 0;
}

void ipDoPeer(httpd_req_t* req, char* out, size_t cap)
{
    snprintf(out, cap, "?");
    int fd = httpd_req_to_sockfd(req);
    sockaddr_storage ss;
    socklen_t len = sizeof ss;
    if (fd >= 0 && getpeername(fd, reinterpret_cast<sockaddr*>(&ss), &len) == 0 && ss.ss_family == AF_INET) {
        inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&ss)->sin_addr, out, static_cast<socklen_t>(cap));
    }
}

esp_err_t negar(httpd_req_t* req, const char* status, bool pedir_login)
{
    httpd_resp_set_status(req, status);
    if (pedir_login) httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"master semaforo\"");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "acesso negado");
}

// true = autenticado. Em false a resposta (401/429) ja foi enviada.
bool exigirAuth(httpd_req_t* req)
{
    uint32_t agora = agora_ms();
    if (static_cast<int32_t>(g_bloqueado_ate_ms - agora) > 0) {
        negar(req, "429 Too Many Requests", false);
        return false;
    }

    size_t n = httpd_req_get_hdr_value_len(req, "Authorization");
    bool ok = false;
    if (n > 0 && n < 200) {
        char h[208];
        if (httpd_req_get_hdr_value_str(req, "Authorization", h, sizeof h) == ESP_OK && strncmp(h, "Basic ", 6) == 0) {
            uint8_t dec[130];
            int l = decodificarB64(h + 6, dec, sizeof dec);
            if (l > 0 && iguaisConstante(dec, static_cast<size_t>(l), g_cred, g_cred_len)) ok = true;
        }
    }
    if (ok) {
        g_falhas = 0;
        return true;
    }

    // Sem cabecalho = o navegador ainda nao mandou a senha (1o acesso): so
    // pede login, sem contar como falha. Com cabecalho errado = tentativa falha.
    if (n > 0) {
        char ip[48];
        ipDoPeer(req, ip, sizeof ip);
        g_falhas++;
        log_ring::adicionar(Nivel::SEGURANCA, "login falhou de %s (%d/%d)", ip, g_falhas, MAX_FALHAS);
        if (g_falhas >= MAX_FALHAS) {
            g_falhas = 0;
            g_bloqueado_ate_ms = agora + BLOQUEIO_MS;
            log_ring::adicionar(Nivel::SEGURANCA, "web bloqueada por %lu s apos %d senhas erradas", (unsigned long)(BLOQUEIO_MS / 1000),
                                MAX_FALHAS);
        }
    }
    negar(req, "401 Unauthorized", true);
    return false;
}

bool temCabecalhoCsrf(httpd_req_t* req)
{
    if (httpd_req_get_hdr_value_len(req, "X-Master") > 0) return true;
    negar(req, "403 Forbidden", false);
    return false;
}

void cabecalhosSeguros(httpd_req_t* req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'");
}

// ---- handlers ----

esp_err_t hPagina(httpd_req_t* req)
{
    if (!exigirAuth(req)) return ESP_OK;
    cabecalhosSeguros(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, PAGINA_HTML, HTTPD_RESP_USE_STRLEN);
}

esp_err_t enviarJson(httpd_req_t* req, char* buf, size_t len)
{
    cabecalhosSeguros(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_send(req, buf, static_cast<ssize_t>(len));
    free(buf);
    return e;
}

esp_err_t hEstado(httpd_req_t* req)
{
    if (!exigirAuth(req)) return ESP_OK;
    constexpr size_t CAP = 4096;
    char* buf = static_cast<char*>(malloc(CAP));
    if (buf == nullptr) return httpd_resp_send_500(req);
    size_t len = g_master->estadoJson(buf, CAP);
    return enviarJson(req, buf, len);
}

esp_err_t hLogs(httpd_req_t* req)
{
    if (!exigirAuth(req)) return ESP_OK;
    uint32_t desde = 0;
    char q[48];
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) {
        char v[16];
        if (httpd_query_key_value(q, "desde", v, sizeof v) == ESP_OK) desde = static_cast<uint32_t>(strtoul(v, nullptr, 10));
    }
    constexpr size_t CAP = 8192;
    char* buf = static_cast<char*>(malloc(CAP));
    if (buf == nullptr) return httpd_resp_send_500(req);
    size_t len = log_ring::serializar_json(buf, CAP, desde);
    return enviarJson(req, buf, len);
}

esp_err_t hReset(httpd_req_t* req)
{
    if (!exigirAuth(req) || !temCabecalhoCsrf(req)) return ESP_OK;
    char ip[48];
    ipDoPeer(req, ip, sizeof ip);
    g_master->comandoReset(ip);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

esp_err_t hFailsafe(httpd_req_t* req)
{
    if (!exigirAuth(req) || !temCabecalhoCsrf(req)) return ESP_OK;
    char ip[48];
    ipDoPeer(req, ip, sizeof ip);
    g_master->comandoFailsafe(ip);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

esp_err_t hOta(httpd_req_t* req)
{
    if (!exigirAuth(req) || !temCabecalhoCsrf(req)) return ESP_OK;
    char ip[48];
    ipDoPeer(req, ip, sizeof ip);
    return ota_master::tratarUpload(req, ip);
}

esp_err_t registrar(httpd_handle_t srv, const char* uri, httpd_method_t metodo, esp_err_t (*h)(httpd_req_t*))
{
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = metodo;
    u.handler = h;
    u.user_ctx = nullptr;
    return httpd_register_uri_handler(srv, &u);
}

}  // namespace

esp_err_t iniciar(Master* master, const char* usuario, const char* senha)
{
    g_master = master;
    g_cred_len = static_cast<size_t>(snprintf(g_cred, sizeof g_cred, "%s:%s", usuario, senha));
    if (g_cred_len >= sizeof g_cred) {
        log_ring::adicionar(Nivel::ERRO, "usuario/senha da web longos demais (max %u)", (unsigned)(sizeof g_cred - 1));
        return ESP_ERR_INVALID_ARG;
    }

    httpd_ssl_config_t cfg = HTTPD_SSL_CONFIG_DEFAULT();
    cfg.servercert = cert_start;
    cfg.servercert_len = static_cast<size_t>(cert_end - cert_start);
    cfg.prvtkey_pem = key_start;
    cfg.prvtkey_len = static_cast<size_t>(key_end - key_start);
    cfg.httpd.max_uri_handlers = 8;
    cfg.httpd.max_open_sockets = 4;
    cfg.httpd.stack_size = 12288;
    cfg.httpd.recv_wait_timeout = 20;
    cfg.httpd.lru_purge_enable = true;

    httpd_handle_t srv = nullptr;
    esp_err_t e = httpd_ssl_start(&srv, &cfg);
    if (e != ESP_OK) {
        log_ring::adicionar(Nivel::ERRO, "HTTPS nao iniciou (%s)", esp_err_to_name(e));
        return e;
    }
    registrar(srv, "/", HTTP_GET, hPagina);
    registrar(srv, "/api/estado", HTTP_GET, hEstado);
    registrar(srv, "/api/logs", HTTP_GET, hLogs);
    registrar(srv, "/api/reset", HTTP_POST, hReset);
    registrar(srv, "/api/failsafe", HTTP_POST, hFailsafe);
    registrar(srv, "/api/ota", HTTP_POST, hOta);
    ESP_LOGI(TAG, "HTTPS no ar (porta 443)");
    return ESP_OK;
}

}  // namespace web_server
