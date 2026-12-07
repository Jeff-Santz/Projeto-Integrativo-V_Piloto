#pragma once
// Evitar que este header seja incluido mais de uma vez no mesmo arquivo de compilacao (unit test, etc).
#include <cstdint>

// Protocolo CAN do projeto. Ids de 11 bits. Em CAN, ID menor = prioridade
// maior na arbitragem, por isso o fail-safe fica no menor ID possível.
namespace can_proto {

constexpr uint32_t ID_FAILSAFE    = 0x000; // broadcast, qualquer nó pode mandar
constexpr uint32_t ID_RESET       = 0x001; // broadcast, reservado pra controladora
constexpr uint32_t ID_SYNC        = 0x002; // broadcast periódico da master: relógio oficial do ciclo
constexpr uint32_t ID_ANALOG_BASE = 0x020; // + node_id -> 0x020..0x02F: tensoes (mV) lidas nos 3 pinos de feedback
constexpr uint32_t ID_STATUS_BASE = 0x010; // + node_id -> 0x010..0x01F (nodes 0-15)
// Basicamente sempre que uma mensagem vai ser enviada, os nós usam o ID_STATUS_BASE somado ao seu próprio node_id (0..15) pra mandar o status. A controladora lê todos os status e decide se precisa corrigir algum nó.

enum class Fase : uint8_t {
    VERMELHO  = 0,
    AMARELO   = 1,
    VERDE     = 2,
    FAIL_SAFE = 3,
};

#pragma pack(push, 1)
// pragma garante que o compilador não vai adicionar bytes de padding entre os campos da struct, e que a struct vai ter o tamanho mínimo possível. Isso é importante porque a mensagem precisa caber em 8 bytes do frame CAN clássico.
struct StatusMsg {
    uint8_t  node_id;
    uint8_t  fase;             // valores de Fase
    uint32_t tempo_na_fase_ms; 
    // Tempo desde que o no entrou na fase ATUAL (zera a cada troca de fase).
    // Em operacao normal nunca passa da duracao da maior fase; em FAIL_SAFE
    // continua contando, e so daria a volta em ~49 dias (uint32 em ms).
    uint8_t  flags_mismatch;   // bit0=verde bit1=amarelo bit2=vermelho (saida != leitura)
    uint8_t  reserved;         // reserved: 1 byte de padding pra completar 8 bytes. Se não tivesse, a struct teria 7 bytes e não caberia no frame CAN clássico.  
};
#pragma pack(pop)
// pop restaura o alinhamento padrão do compilador, que pode ser diferente do alinhamento de 1 byte que usamos aqui. Isso é importante pra não afetar outras structs que possam ser definidas depois.
static_assert(sizeof(StatusMsg) == 8, "StatusMsg precisa caber num frame CAN classico (8 bytes)");

// Relogio oficial do ciclo, segundo a master. epoch_ms = ms desde o
// ultimo RESET (reinicia em 0 a cada "reset" do operador). Cada no usa
// isso + sua propria fase_inicial pra calcular em que fase/tempo ELE
// deveria estar agora, e se corrige se desviar demais.
#pragma pack(push, 1)
struct SyncMsg {
    uint32_t epoch_ms;
};
#pragma pack(pop)
static_assert(sizeof(SyncMsg) == 4, "SyncMsg precisa ter 4 bytes");

// Tensao (mV) que o ADC do no mede em cada pino de leitura da bolacha/feedback.
// So' informativo (a master mostra na pagina); quem decide fail-safe e' o no.
#pragma pack(push, 1)
struct AnalogMsg {
    uint8_t  node_id;
    uint8_t  validos;      // bit0=verde bit1=amarelo bit2=vermelho: 1 = esse pino tem leitura analogica
    uint16_t mv_verde;
    uint16_t mv_amarelo;
    uint16_t mv_vermelho;
};
#pragma pack(pop)
static_assert(sizeof(AnalogMsg) == 8, "AnalogMsg precisa caber num frame CAN classico (8 bytes)");

inline uint32_t analog_id(uint8_t node_id) { return ID_ANALOG_BASE + node_id; }

inline uint32_t status_id(uint8_t node_id) { return ID_STATUS_BASE + node_id; }

} // namespace can_proto
