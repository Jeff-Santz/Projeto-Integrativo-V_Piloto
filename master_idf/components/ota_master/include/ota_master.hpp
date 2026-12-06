#pragma once
#include "esp_err.h"
#include "esp_http_server.h"

// OTA da propria master por HTTPS.
//
// Seguranca (em camadas):
//   1. HTTPS + login (web_server.cpp) -- quem chama esta funcao ja passou por isso.
//   2. A imagem precisa estar ASSINADA. Quem confere e' o proprio IDF em
//      esp_ota_end() (secure boot v2 "sem eFuse", ver sdkconfig.defaults):
//      imagem sem assinatura valida, ou assinada por outra chave, e' recusada.
//   3. O nome do projeto dentro da imagem tem que ser "master_idf" (evita
//      gravar o firmware de um no na master por engano).
//   4. A imagem nova sobe "pendente": se nao se declarar saudavel
//      (validarImagem), o bootloader volta pra anterior (rollback).
namespace ota_master {

// Recebe o .bin no corpo do POST. Responde ao cliente. Em caso de sucesso
// reinicia a ESP ~1 s depois da resposta. `quem` e' so' texto de log (IP).
esp_err_t tratarUpload(httpd_req_t* req, const char* quem);

// true se a imagem em execucao e' nova e ainda nao foi confirmada.
bool aguardandoValidacao();

// Confirma a imagem (saudavel=true) ou volta pra anterior e reinicia (false).
// Sem efeito se nao ha validacao pendente.
void validarImagem(bool saudavel);

}  // namespace ota_master
