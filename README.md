# Mochi ESP32 OTA v1.3.2

Firmware autonomo do Mochi (`NicolasS4/mochi-esp32-ota`) baseado na v1.3.1 com recurso de sono programavel:
- **Horarios de Dormir e Acordar Configuraveis no Portal:** padrao **23:00 -> 07:00** sincronizado via **NTP (`America/Belem` / `BRT3`)**, ajustavel em `Mochi-AP` (`192.168.4.1`) com persistencia em NVS e controle manual imediato.
- **Modo Sono:** olhos fechados (`roboEyes.close()`), OLED em modo escuro (contraste `0x01` + indicador discreto `zZz`), som suave periodico de sono no buzzer (`GPIO14`), LEDs reduzidos ao minimo e **jogos pausados** (preservando estado e pontuacao).
- **Despertar pelo Botao (`GPIO0` / BOOT):** clique curto acorda o Mochi imediatamente sem voltar a dormir no mesmo ciclo noturno.
- **Base v1.3.1 Preservada:** janela alternada em tela cheia (`128x64`) entre 5 jogos autonomos (`PONG`, `SNAKE`, `BREAK`, `FLAPPY`, `TETRIS`) e olhos `RoboEyes`, aprendizado da IA, fanfarra de deploy pos-OTA (`523, 659, 784, 1047, 784, 1047 Hz`), OTA HTTPS com SHA-256 + rollback, portal CSRF e LLM opcional com fallback offline.

## Compilacao e instalacao
1. Bibliotecas Arduino: `Adafruit GFX Library`, `Adafruit SSD1306`, `FluxGarage RoboEyes` (nao inclua `ArduinoJson.h`).
2. Placa/FQBN: `esp32:esp32:esp32:PartitionScheme=min_spiffs`.
3. Comando:
   ```bash
   arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs firmware/mochi_ota_autonomo
   arduino-cli upload -p <PORTA> --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs firmware/mochi_ota_autonomo
   ```
