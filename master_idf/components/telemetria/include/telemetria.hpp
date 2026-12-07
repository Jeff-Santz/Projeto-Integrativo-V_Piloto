#pragma once
#include <cstdint>

// Envia o estado dos semaforos pro dashboard (contrato de ingestao v1 do
// repo caioporeto/semaforos-sp): POST https://<dominio>/api/v1/ingest.
//
// Como se encaixa na master:
//   - master_core so' AVISA o que viu (status() e mudos()). Nao espera nada.
//   - Uma task propria (prioridade baixa) transforma isso em eventos, guarda
//     numa fila na RAM e manda em lote. Se o Wi-Fi ou o site cair, os eventos
//     esperam na fila e saem depois com a hora original.
//   - O CAN (fail-safe, SYNC) NAO depende de nada daqui.
namespace telemetria {

struct Config {
    const char* url;           // "https://SEU-SITE.vercel.app/api/v1/ingest" (vazio = telemetria desligada)
    const char* chave;         // chave da controladora ("sk_ctrl_..."), vai no header x-api-key
    const char* controladora;  // codigo cadastrado no dashboard (ex.: "CTRL-USP-01")
    const char* const* focos;  // focos[node_id] = codigo do foco no dashboard ("F1"...). nullptr = esse no nao e' reportado
    int n_focos;               // tamanho do vetor focos
};

// Chamar depois de wifi_sta::iniciar(). Se url estiver vazia, nao faz nada.
void iniciar(const Config& cfg);

// Chamados pelo master_core (qualquer task). Baratos: so copiam valores.
void status(uint8_t node_id, uint8_t fase, uint8_t flags_mismatch);  // a cada StatusMsg recebida
void mudos(uint16_t mascara_mudos);                                  // a cada tick do watchdog (1 s)

}  // namespace telemetria
