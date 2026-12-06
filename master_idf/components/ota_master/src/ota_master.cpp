#include "ota_master.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>

#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "log_ring.hpp"

using log_ring::Nivel;

namespace ota_master {
namespace {

constexpr const char* TAG = "ota";
constexpr const char* NOME_PROJETO = "master_idf";
constexpr size_t TAM_BLOCO = 2048;

std::atomic<bool> g_em_andamento{false};

esp_err_t responder(httpd_req_t* req, const char* status, const char* corpo)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, corpo);
}

}  // namespace

esp_err_t tratarUpload(httpd_req_t* req, const char* quem)
{
    if (g_em_andamento.exchange(true)) {
        return responder(req, "409 Conflict", "{\"ok\":false,\"erro\":\"OTA ja em andamento\"}");
    }

    const esp_partition_t* alvo = esp_ota_get_next_update_partition(nullptr);
    size_t total = req->content_len;
    if (alvo == nullptr || total < 1024 || total > alvo->size) {
        g_em_andamento = false;
        log_ring::adicionar(Nivel::AVISO, "OTA recusado (%s): tamanho invalido (%u bytes)", quem, (unsigned)total);
        return responder(req, "400 Bad Request", "{\"ok\":false,\"erro\":\"tamanho invalido\"}");
    }

    log_ring::adicionar(Nivel::SEGURANCA, "OTA iniciado por %s: %u bytes", quem, (unsigned)total);

    esp_ota_handle_t h = 0;
    esp_err_t e = esp_ota_begin(alvo, total, &h);
    if (e != ESP_OK) {
        g_em_andamento = false;
        log_ring::adicionar(Nivel::ERRO, "OTA: esp_ota_begin falhou (%s)", esp_err_to_name(e));
        return responder(req, "500 Internal Server Error", "{\"ok\":false,\"erro\":\"begin\"}");
    }

    uint8_t* buf = static_cast<uint8_t*>(malloc(TAM_BLOCO));
    if (buf == nullptr) {
        esp_ota_abort(h);
        g_em_andamento = false;
        return responder(req, "500 Internal Server Error", "{\"ok\":false,\"erro\":\"memoria\"}");
    }

    size_t restante = total;
    int timeouts = 0;
    const char* falha = nullptr;
    while (restante > 0 && falha == nullptr) {
        int r = httpd_req_recv(req, reinterpret_cast<char*>(buf), restante < TAM_BLOCO ? restante : TAM_BLOCO);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 5) falha = "timeout recebendo a imagem";
            continue;
        }
        if (r <= 0) {
            falha = "conexao interrompida";
            break;
        }
        timeouts = 0;
        if (esp_ota_write(h, buf, static_cast<size_t>(r)) != ESP_OK) {
            falha = "erro gravando na flash";
            break;
        }
        restante -= static_cast<size_t>(r);
    }
    free(buf);

    if (falha != nullptr) {
        esp_ota_abort(h);
        g_em_andamento = false;
        log_ring::adicionar(Nivel::ERRO, "OTA abortado: %s", falha);
        return responder(req, "400 Bad Request", "{\"ok\":false,\"erro\":\"transferencia\"}");
    }

    // Aqui o IDF confere checksum, SHA-256 e a ASSINATURA da imagem.
    e = esp_ota_end(h);
    if (e != ESP_OK) {
        g_em_andamento = false;
        log_ring::adicionar(Nivel::SEGURANCA, "OTA REJEITADO por %s: imagem invalida ou assinatura nao confere (%s)", quem,
                            esp_err_to_name(e));
        return responder(req, "400 Bad Request", "{\"ok\":false,\"erro\":\"imagem invalida ou nao assinada\"}");
    }

    esp_app_desc_t desc;
    if (esp_ota_get_partition_description(alvo, &desc) != ESP_OK || strcmp(desc.project_name, NOME_PROJETO) != 0) {
        g_em_andamento = false;
        log_ring::adicionar(Nivel::SEGURANCA, "OTA REJEITADO: imagem e' de outro projeto (%s)", desc.project_name);
        return responder(req, "400 Bad Request", "{\"ok\":false,\"erro\":\"imagem de outro projeto\"}");
    }

    e = esp_ota_set_boot_partition(alvo);
    if (e != ESP_OK) {
        g_em_andamento = false;
        log_ring::adicionar(Nivel::ERRO, "OTA: set_boot_partition falhou (%s)", esp_err_to_name(e));
        return responder(req, "500 Internal Server Error", "{\"ok\":false,\"erro\":\"boot\"}");
    }

    log_ring::adicionar(Nivel::SEGURANCA, "OTA ok (versao %s). Reiniciando em 1 s; nos entram em fail-safe ate a master voltar", desc.version);
    responder(req, "200 OK", "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();  // dispara o handler que manda FAIL-SAFE aos nos (master_core)
    return ESP_OK;
}

bool aguardandoValidacao()
{
    const esp_partition_t* run = esp_ota_get_running_partition();
    esp_ota_img_states_t st;
    return run != nullptr && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
}

void validarImagem(bool saudavel)
{
    if (!aguardandoValidacao()) return;
    if (saudavel) {
        esp_ota_mark_app_valid_cancel_rollback();
        log_ring::adicionar(Nivel::INFO, "imagem nova confirmada (rollback cancelado)");
    } else {
        log_ring::adicionar(Nivel::ERRO, "imagem nova NAO ficou saudavel -- voltando pra versao anterior");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
}

}  // namespace ota_master
