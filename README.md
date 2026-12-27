# Mochi ESP32 Autonomo com OTA via GitHub Actions

Firmware autonomo do robo Mochi (ESP32) com atualizacao Over-The-Air (OTA) gratuita via GitHub Releases, verificacao SHA-256, rollback automatico e painel web local (`Mochi-AP`).

## Hardware
- **OLED SSD1306 128x64 (0x3C):** SDA = `D21`, SCL = `D22`, alimentacao `3V3` e `GND`
- **Buzzer:** `D14` e `GND`
- **LEDs:** Verde = `D25`, Amarelo = `D26`, Vermelho = `D27` (com resistores 220-330 ohms)
- **Botao BOOT:** `D0` (clique curto = carinho | segurar 3s = checar/baixar OTA)

## Como Atualizar pelo Celular POCO
1. Edite `firmware/mochi_ota_autonomo/mochi_ota_autonomo.ino` e incremente `MOCHI_FW_VERSION` em `firmware/mochi_ota_autonomo/version.h`.
2. Faca commit na branch `main`.
3. O GitHub Actions compila e atualiza a Release `latest` automaticamente.
4. O ESP32 baixa `version.json`, valida o `sha256` de `mochi_ota.bin`, grava na particao OTA inativa e reinicia.
