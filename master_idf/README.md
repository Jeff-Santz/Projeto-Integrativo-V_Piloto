# master_idf: master do cruzamento na ESP32-S3

Porte do `master_py` (SYNC a cada 2 s, watchdog de nos mudos, deteccao de
conflito de verdes, RESET e FAIL-SAFE do operador) para ESP32-S3, com:

- **Wi-Fi** WPA3-SAE (exige PMF, barra deauth falsificado) ou WPA2 (opcional)
- **Pagina HTTPS** com login: estado dos nos, contadores do CAN, eventos de
  seguranca, botoes Reset e Fail-safe (no lugar do terminal do master_py)
- **OTA** da propria master, so com imagem **assinada**, com **rollback**
  automatico se a imagem nova nao ficar saudavel

O CAN (fail-safe, SYNC) **nao depende do Wi-Fi**: se o Wi-Fi cair, o
cruzamento segue funcionando.

## Estrutura

```
master_idf/
  CMakeLists.txt, sdkconfig.defaults, partitions.csv
  main/                 main.cpp, segredos.exemplo.h (-> segredos.h, fora do git)
  components/
    master_core/        o "cerebro" (porte do main.py + monitor.py) + config_cruzamento.hpp
    log_ring/           anel de eventos que a pagina mostra
    wifi_sta/           Wi-Fi cliente, WPA3, reconexao a cada 3 s
    web_server/         HTTPS, login, rotas /api/*
    ota_master/         OTA assinado + rollback
  tools/                gerar_certificado.py, enviar_ota.py
```

Usa `can_bus` e `protocolo` da pasta **`../semaforo_idf/components`** (mesmo
codigo dos nos, sem copia). Mantenha `semaforo_idf/` ao lado de `master_idf/`.

## Primeira vez (PowerShell, na pasta master_idf, ESP-IDF 6.0.2 ativo)

```powershell
# 1. certificado TLS da pagina (uma vez)
pip install cryptography
python tools/gerar_certificado.py

# 2. chave que ASSINA os firmwares (uma vez). GUARDE FORA DO GIT e faca backup.
espsecure generate-signing-key --version 2 --scheme rsa3072 secure_boot_signing_key.pem

# 3. segredos (Wi-Fi e login da pagina)
copy main\segredos.exemplo.h main\segredos.h
notepad main\segredos.h

# 4. build e gravacao POR CABO (a 1a vez muda a tabela de particoes)
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

No monitor, procure a linha `Wi-Fi conectado, IP x.x.x.x` e abra
`https://x.x.x.x/`. O navegador avisa que o certificado e auto-assinado:
compare a impressao digital SHA-256 que o `gerar_certificado.py` mostrou.

## Atualizar por Wi-Fi (OTA)

```powershell
idf.py build
python tools/enviar_ota.py x.x.x.x --usuario operador
```

A master reinicia, **os nos entram em fail-safe** (a master avisa antes de
reiniciar) e saem sozinhos quando ela volta. Faca com o cruzamento fora de
servico. Se a imagem nova nao conectar no Wi-Fi e nao colocar o CAN em
RUNNING em 90 s, o bootloader volta pra versao anterior sozinho.

## Ajustes no cruzamento

`components/master_core/include/config_cruzamento.hpp`:
`CONFLITOS` e `NOS_ESPERADOS`. **Mantenha `NOS_ESPERADOS` igual ao
`definirNosEsperados()` do firmware dos nos.** (Bancada com 1 no: use
`(1u << 0)` nos dois lados.)

## Limites conhecidos (leia antes de apresentar)

- **Jamming de RF nao tem solucao em software.** O que existe: PMF
  (deauth falso nao derruba), reconexao automatica, e o CAN independente.
- **Segredos na flash em texto puro**: senha do Wi-Fi, senha da pagina e a
  chave privada do TLS ficam legiveis por quem tiver acesso fisico a placa.
  Resolver exige flash encryption (queima eFuse, irreversivel).
- **OTA assinado sem secure boot** (modo "software"): protege contra quem
  esta na rede e nao tem a chave de assinatura. **Nao** protege contra quem
  grava a flash por cabo (doc do IDF, secao "Signed App Verification Without
  Hardware Secure Boot").
- Quem tem a chave `secure_boot_signing_key.pem` assina firmware valido. Se
  perder a chave, so da pra trocar de chave regravando por cabo.
- Nao rode a master Python e esta ao mesmo tempo no mesmo barramento.
- O OTA dos **nos** (pelo CAN) ainda nao existe: e a proxima etapa.
