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
