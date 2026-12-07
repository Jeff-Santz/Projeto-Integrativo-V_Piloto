#pragma once
// Copie este arquivo para "segredos.h" (mesma pasta) e preencha.
// segredos.h esta no .gitignore: nao vai pro git.
//
// ATENCAO: estes valores ficam na flash da ESP em texto puro (sem flash
// encryption). Use uma senha so desta master, nunca a sua senha de verdade.

#define WIFI_SSID "nome-da-rede"
#define WIFI_SENHA "senha-da-rede"

// 1 = so conecta em rede WPA3 (e exige PMF). 0 = aceita WPA2-PSK.
// Muitos roteadores e hotspots de celular ainda sao WPA2: se nao conectar, teste 0.
#define WIFI_EXIGE_WPA3 1

// Login da pagina HTTPS (usuario:senha juntos tem que caber em 95 caracteres)
#define WEB_USUARIO "operador"
#define WEB_SENHA "troque-por-uma-senha-longa"

// ---- Dashboard (repo caioporeto/semaforos-sp) ----
// URL COMPLETA do endpoint, comecando com https:// (deixe "" pra desligar a telemetria).
// Use a URL final do site: a master NAO segue redirecionamento (a chave iria junto).
#define TELEMETRIA_URL ""
// Chave da controladora ("sk_ctrl_..."), que o Caio gera com `npm run key:controller`.
// Pegue com ele por canal privado. NUNCA mande no grupo nem commite.
#define TELEMETRIA_CHAVE ""
// Codigo da controladora cadastrado no dashboard (3 a 40 caracteres: letras, numeros, - e _)
#define TELEMETRIA_CONTROLADORA "CTRL-USP-01"
