#pragma once
#include <cstdint>

// Equivalente C++ de master_py/config_cruzamento.py. E' o UNICO lugar que
// muda quando o numero de vias muda -- master_core.cpp nao sabe nada de
// geometria de cruzamento, so pergunta "esse par conflita?".
namespace config_cruzamento {

struct Par {
    uint8_t a;
    uint8_t b;
};

// Pares de vias que NAO podem ficar verdes ao mesmo tempo (a ordem nao importa).
//   2 vias perpendiculares:      {0,1}
//   3 vias que se cruzam todas:  {0,1},{0,2},{1,2}
constexpr Par CONFLITOS[] = {
    {0, 1},
};

// node_ids que DEVEM estar na rede (bit i = node_id i). Um que nunca apareca
// (ou suma) vira fail-safe. Manter igual ao definirNosEsperados() do firmware.
constexpr uint16_t NOS_ESPERADOS = (1u << 0) | (1u << 1);

// Codigo do foco de cada node_id no CADASTRO DO DASHBOARD (o "head" do contrato).
// Tem que ser exatamente o que o Caio cadastrou pra esta controladora, senao o
// site rejeita o evento ("unknown_head"). nullptr = esse no nao e' reportado.
constexpr const char* FOCOS[] = {"F1", "F2"};  // node 0 -> F1, node 1 -> F2

inline bool emConflito(uint8_t x, uint8_t y)
{
    for (const Par& p : CONFLITOS) {
        if ((p.a == x && p.b == y) || (p.a == y && p.b == x)) return true;
    }
    return false;
}

}  // namespace config_cruzamento
