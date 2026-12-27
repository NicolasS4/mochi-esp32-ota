# Mochi ESP32 OTA v1.3.0

Firmware autonomo do Mochi com:
- Correcao de OTA TLS (`stop`/sessao limpa para redirects), CSRF no portal (`Mochi-AP` em `192.168.4.1`) e OTA fora de handler direto.
- Jogos com Q-Learning tabular no Pong, alternancia de modos e OLED zero-flicker (`0..39` RoboEyes, `40..63` arena/fala).
- 24 sentimentos e sequenciador nao bloqueante no buzzer (`GPIO14`) + LEDs PWM (`25/26/27`).
- Pensamentos via LLM em nuvem gratuita (opcional, sem cartao) com fallback offline imediato.
