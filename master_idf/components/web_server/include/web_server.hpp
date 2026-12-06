#pragma once
#include "esp_err.h"
#include "master_core.hpp"

// Servidor HTTPS (porta 443) com login Basic. Rotas:
//   GET  /             pagina (estado dos nos + eventos + botoes)
//   GET  /api/estado   JSON: nos e contadores do CAN
//   GET  /api/logs     JSON: eventos novos (?desde=SEQ)
//   POST /api/reset    equivale ao comando "reset" do master_py
//   POST /api/failsafe equivale ao comando "failsafe"
//   POST /api/ota      envia o .bin ASSINADO (ver ota_master.hpp)
//
// Protecoes: TLS, senha com comparacao em tempo constante, bloqueio de 60 s
// apos 5 senhas erradas seguidas, e os POST exigem o cabecalho X-Master
// (barra CSRF: outro site nao consegue mandar esse cabecalho sem CORS).
namespace web_server {

esp_err_t iniciar(Master* master, const char* usuario, const char* senha);

}  // namespace web_server
