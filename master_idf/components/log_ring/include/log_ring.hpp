#pragma once
#include <cstddef>
#include <cstdint>

// Anel de eventos em RAM (os ultimos 128). E' o que a pagina web mostra.
// Cada evento tem um numero de sequencia crescente: o navegador pede "tudo
// depois do seq N" e so recebe o que e' novo.
//
// Escreva as mensagens SEM acentos (o JSON troca bytes nao-ASCII por '?').
namespace log_ring {

enum class Nivel : uint8_t {
    INFO = 0,
    AVISO = 1,
    ERRO = 2,
    SEGURANCA = 3,  // fail-safe, reset, conflito, login falho, OTA rejeitado...
};

void iniciar();

// printf-like. Tambem espelha no log serial (ESP_LOG).
void adicionar(Nivel nivel, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

// Escreve {"eventos":[...],"ultimo":N} com os eventos de seq > desde_seq que
// couberem em buf. Devolve quantos bytes escreveu. "ultimo" e' o seq do
// ultimo evento realmente incluido (o cliente usa como proximo "desde").
size_t serializar_json(char* buf, size_t cap, uint32_t desde_seq);

}  // namespace log_ring
