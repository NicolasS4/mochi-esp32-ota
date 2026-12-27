# Mochi ESP32 OTA v1.3.1

Firmware autonomo do Mochi (`NicolasS4/mochi-esp32-ota`) com:
- **Janela alternada em tela cheia (128x64):** alterna entre jogos autonomos em tela cheia (`PONG`, `SNAKE`, `BREAK`, `FLAPPY`, `TETRIS`) e olhos `RoboEyes` + status/fala.
- **IA que aprende:** Q-Learning tabular no Pong, busca de rota no Snake, rastreamento no Breakout, ajuste de gap no Flappy e limpeza de linhas no Tetris.
- **Fanfarra de deploy/OTA:** sequencia nao bloqueante no buzzer (`GPIO14`) nas notas `523, 659, 784, 1047, 784, 1047 Hz` apos sucesso de OTA e boot da nova versao.
- **OTA seguro + portal:** verificacao SemVer, SHA-256 em streaming, rollback automatico, portal CSRF em `Mochi-AP` (`192.168.4.1`) e suporte opcional a LLM em nuvem gratuita com fallback offline.

## Compilacao e instalacao
1. Bibliotecas Arduino: `Adafruit GFX Library`, `Adafruit SSD1306`, `FluxGarage RoboEyes` (nao inclua `ArduinoJson.h`).
2. Placa/FQBN: `esp32:esp32:esp32:PartitionScheme=min_spiffs`.
3. Comando:
   ```bash
   arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs firmware/mochi_ota_autonomo
   arduino-cli upload -p <PORTA> --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs firmware/mochi_ota_autonomo
   ```
