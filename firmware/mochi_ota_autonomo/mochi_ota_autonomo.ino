#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Update.h>
#include <Preferences.h>
#include <time.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <mbedtls/sha256.h>
#include <math.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <FluxGarage_RoboEyes.h>

#include "version.h"
#include "sons_mochi_buzzer.h"

// ==================== HARDWARE ====================
#define SCREEN_WIDTH       128
#define SCREEN_HEIGHT      64
#define EYES_ZONE_H        40
#define OLED_ADDR          0x3C
#define OLED_ROTATION      2      // 180 graus
#define I2C_SDA            21
#define I2C_SCL            22
#define I2C_CLOCK_HZ       400000UL

#define PIN_BUZZER         14
#define PIN_LED_VERDE      25
#define PIN_LED_AMARELO    26
#define PIN_LED_VERMELHO   27
#define PIN_BOTAO          0

// ==================== REDE, PORTAL, NTP & OTA ====================
static const char* DEFAULT_AP_SSID     = "Mochi-AP";
static const char* DEFAULT_AP_PASS     = "mochi1234";
static const char* DEFAULT_WIFI_SSID   = "";
static const char* DEFAULT_WIFI_PASS   = "";
static const char* DEFAULT_OTA_URL     = "https://github.com/NicolasS4/mochi-esp32-ota/releases/latest/download/version.json";
static const char* DEFAULT_OTA_TOKEN   = "";
static const uint32_t DEFAULT_OTA_MIN  = 30;

// Padrao NTP America/Belem (UTC-3 fixo -> POSIX "BRT3"), dormir 23:00, acordar 07:00
static const char* DEFAULT_TZ_POSIX    = "BRT3";
static constexpr uint8_t DEFAULT_DORMIR_HORA  = 23;
static constexpr uint8_t DEFAULT_DORMIR_MIN   = 0;
static constexpr uint8_t DEFAULT_ACORDAR_HORA = 7;
static constexpr uint8_t DEFAULT_ACORDAR_MIN  = 0;

// ==================== TIMINGS ====================
static constexpr uint32_t FRAME_OLED_MS         = 33;
static constexpr uint32_t TICK_JOGO_MS          = 55;
static constexpr uint32_t WATCHDOG_LINK_MS      = 4500;
static constexpr uint32_t DEBOUNCE_BTN_MS       = 45;
static constexpr uint32_t HOLD_OTA_BTN_MS       = 3000;
static constexpr uint32_t HOLD_RESET_BTN_MS     = 8000;
static constexpr uint32_t WIFI_RETRY_MS         = 15000;
static constexpr uint32_t CICLO_JOGO_MS         = 35000;
static constexpr uint32_t CICLO_OLHOS_MS        = 14000;
static constexpr uint32_t INTERVALO_SOM_SONO_MS = 30000;
static constexpr size_t   RX_SERIAL_MAX         = 256;

// ==================== WRAPPER OLED ZERO-FLICKER ====================
class OledEyeCanvas : public Adafruit_GFX {
public:
  explicit OledEyeCanvas(Adafruit_SSD1306& disp)
      : Adafruit_GFX(SCREEN_WIDTH, EYES_ZONE_H), realDisplay(disp) {}

  void drawPixel(int16_t x, int16_t y, uint16_t color) override {
    if (x >= 0 && x < SCREEN_WIDTH && y >= 0 && y < EYES_ZONE_H) {
      realDisplay.drawPixel(x, y, color);
    }
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override {
    if (y >= EYES_ZONE_H || y + h <= 0) return;
    if (y < 0) { h += y; y = 0; }
    if (y + h > EYES_ZONE_H) { h = EYES_ZONE_H - y; }
    realDisplay.fillRect(x, y, w, h, color);
  }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override {
    if (y >= 0 && y < EYES_ZONE_H) realDisplay.drawFastHLine(x, y, w, color);
  }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override {
    if (y >= EYES_ZONE_H || y + h <= 0) return;
    if (y < 0) { h += y; y = 0; }
    if (y + h > EYES_ZONE_H) { h = EYES_ZONE_H - y; }
    realDisplay.drawFastVLine(x, y, h, color);
  }
  void clearDisplay() {
    realDisplay.fillRect(0, 0, SCREEN_WIDTH, EYES_ZONE_H, SSD1306_BLACK);
  }
  void display() {}

private:
  Adafruit_SSD1306& realDisplay;
};

// ==================== GLOBAIS ====================
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1, I2C_CLOCK_HZ, I2C_CLOCK_HZ);
OledEyeCanvas eyeCanvas(display);
RoboEyes<OledEyeCanvas> roboEyes(eyeCanvas);
MochiBuzzerSequencer buzzer(PIN_BUZZER);
WebServer server(80);
Preferences prefs;

bool oledOk = false;
bool linkExternoAtivo = false;
uint32_t ultimoPacoteExternoMs = 0;

Sentimento sentimentoAtual = SENT_FELIZ;
uint8_t ledBaseV = 210, ledBaseA = 20, ledBaseR = 0;
uint8_t ledModoAtual = LED_MODO_PULSO_SUAVE;

char textoFalaAtual[64] = "Mochi v1.3.2 pronto!";
uint32_t falaExpiraMs = 0;
uint32_t proxVozEspontaneaMs = 0;
uint32_t ultimaRolagemTextoMs = 0;
uint8_t offsetRolagemTexto = 0;
uint8_t ultimoIndiceFrase = 255;

// Janela alternada: JOGO_FULL (tela cheia 0..63) <-> OLHOS_FULL (RoboEyes + faixa inferior)
enum ModoTela : uint8_t {
  TELA_JOGO_FULL = 0,
  TELA_OLHOS_FULL
};
ModoTela modoTelaAtual = TELA_JOGO_FULL;
uint32_t ultimoTrocaTelaMs = 0;

// ==================== ESTADO DO RECURSO DE SONO (v1.3.2) ====================
bool estaDormindo = false;
bool sonoForcadoManual = false;
bool acordadoManualmenteNoCiclo = false;
uint32_t ultimoSomDormindoMs = 0;
uint32_t ultimoCheckSonoMs = 0;

enum TipoJogo : uint8_t {
  JOGO_PONG = 0,
  JOGO_SNAKE,
  JOGO_BREAKOUT,
  JOGO_FLAPPY,
  JOGO_TETRIS,
  JOGO_COUNT
};

struct EstadoJogos {
  TipoJogo jogoAtual = JOGO_PONG;
  float iaSkill = 0.45f;
  float qTable[27] = {0};
  uint16_t score = 0;
  uint16_t bestScore = 0;
  uint16_t wins = 0;
  uint16_t episodio = 1;
  bool usandoArenaExterna = false;

  // Pong
  float bx = 64.0f, by = 32.0f, vx = 2.6f, vy = 1.6f, pyMochi = 32.0f, pyRival = 32.0f;

  // Snake (grid 32x12 em 128x64 -> 4px por celula, reservando 8px topo para HUD)
  uint8_t snakeLen = 4;
  int8_t snakeX[24] = {10, 9, 8, 7};
  int8_t snakeY[24] = {7, 7, 7, 7};
  int8_t dirX = 1, dirY = 0;
  int8_t foodX = 22, foodY = 7;

  // Breakout
  float brkX = 64.0f, brkY = 42.0f, brkVx = 2.4f, brkVy = -2.2f, brkPadX = 64.0f;
  uint8_t bricks[3] = {0xFF, 0xFF, 0xFF};

  // Flappy
  float flpY = 30.0f, flpVy = 0.0f;
  int16_t pipeX = 120;
  uint8_t pipeGapY = 28;

  // Tetris simples (grade 10x12)
  uint16_t tetGrid[12] = {0};
  int8_t tetX = 4, tetY = 0;
  uint8_t tetRot = 0;
} jogos;

struct ConfigMochi {
  char wifiSsid[33];
  char wifiPass[65];
  char otaUrl[192];
  char otaToken[96];
  char llmEndpoint[160];
  char llmKey[96];
  char tzPosix[48];
  uint32_t otaIntervaloMin;
  uint8_t dormirHora;
  uint8_t dormirMin;
  uint8_t acordarHora;
  uint8_t acordarMin;
  bool sonoAtivo;
} cfg;

char csrfToken[24] = "";
bool otaEmAndamento = false;
uint8_t otaProgressoPct = 0;
char otaStatusMsg[48] = "Pronto";
bool fanfarraDeployPendente = false;
uint32_t ultimoCheckOtaMs = 0;
uint32_t ultimaTentativaWifiMs = 0;

char rxSerialBuf[RX_SERIAL_MAX];
size_t rxSerialLen = 0;
bool rxSerialOverflow = false;

static const char* NOMES_JOGOS[JOGO_COUNT] = {
  "PONG", "SNAKE", "BREAK", "FLAPPY", "TETRIS"
};

struct FraseEspontanea {
  Sentimento sent;
  const char* texto;
};

static const FraseEspontanea FRASES_IDLE[] PROGMEM = {
  {SENT_CURIOSO,      "Alternando jogos + olhos!"},
  {SENT_FELIZ,        "Adoro jogar com voce!"},
  {SENT_BRINCALHAO,   "Bip-bop! Vamos nessa!"},
  {SENT_CONFIANTE,    "IA Q-Learning evoluindo!"},
  {SENT_ANIMADO,      "Energia 100% carregada!"},
  {SENT_ESTRATEGICO,  "Calculando reflexoes..."},
  {SENT_PENSATIVO,    "Pensando no proximo lance"},
  {SENT_GRATO,        "Valeu por me ligar!"},
  {SENT_SURPRESA_BOA, "Opa! Tive uma ideia!"},
  {SENT_FOCADO,       "Modo arcade ativado!"},
  {SENT_ORGULHOSO,    "Ninguem me segura hoje!"},
  {SENT_APAIXONADO,   "Mochi feliz por aqui <3"}
};
static constexpr uint8_t QTD_FRASES_IDLE = sizeof(FRASES_IDLE) / sizeof(FRASES_IDLE[0]);

// Prototipos
void entrarModoSono(bool manual);
void acordarMochi(bool peloBotaoOuManual);

// ==================== UTILITARIOS DE HORA NTP (AMERICA/BELEM) ====================
bool obterHoraLocal(struct tm& timeinfo) {
  if (!getLocalTime(&timeinfo, 0)) return false;
  return ((timeinfo.tm_year + 1900) >= 2024);
}

void formatarHoraMin(uint8_t h, uint8_t m, char* out, size_t outSize) {
  snprintf(out, outSize, "%02u:%02u", (unsigned)h, (unsigned)m);
}

// ==================== SANITIZACAO UTF-8 -> ASCII ====================
void sanitizarUtf8Oled(const char* src, char* dst, size_t dstSize) {
  if (!dst || dstSize == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t i = 0, o = 0;
  while (src[i] != '\0' && o + 1 < dstSize) {
    uint8_t c = (uint8_t)src[i];
    if (c >= 32 && c <= 126) {
      dst[o++] = (char)c;
      i++;
    } else if (c == '\n' || c == '\r' || c == '\t') {
      dst[o++] = ' ';
      i++;
    } else if (c == 0xC3 && src[i + 1] != '\0') {
      uint8_t c2 = (uint8_t)src[i + 1];
      char rep = 0;
      switch (c2) {
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: rep = 'a'; break;
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: rep = 'A'; break;
        case 0xA8: case 0xA9: case 0xAA: case 0xAB:            rep = 'e'; break;
        case 0x88: case 0x89: case 0x8A: case 0x8B:            rep = 'E'; break;
        case 0xAC: case 0xAD: case 0xAE: case 0xAF:            rep = 'i'; break;
        case 0x8C: case 0x8D: case 0x8E: case 0x8F:            rep = 'I'; break;
        case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: rep = 'o'; break;
        case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: rep = 'O'; break;
        case 0xB9: case 0xBA: case 0xBB: case 0xBC:            rep = 'u'; break;
        case 0x99: case 0x9A: case 0x9B: case 0x9C:            rep = 'U'; break;
        case 0xA7:                                             rep = 'c'; break;
        case 0x87:                                             rep = 'C'; break;
        default:                                               rep = 0;   break;
      }
      if (rep != 0) dst[o++] = rep;
      i += 2;
    } else if ((c & 0xE0) == 0xC0 && src[i + 1] != '\0') i += 2;
    else if ((c & 0xF0) == 0xE0 && src[i + 1] != '\0' && src[i + 2] != '\0') i += 3;
    else if ((c & 0xF8) == 0xF0 && src[i + 1] != '\0' && src[i + 2] != '\0' && src[i + 3] != '\0') i += 4;
    else i++;
  }
  dst[o] = '\0';
}

// ==================== SENTIMENTOS & LEDS ====================
void aplicarExpressaoOlhos(Sentimento s, bool permitirAnimacao) {
  if (estaDormindo) {
    roboEyes.setMood(TIRED);
    roboEyes.setCuriosity(false);
    roboEyes.setAutoblinker(false, 5, 3);
    roboEyes.setIdleMode(false, 3, 2);
    roboEyes.close();
    return;
  }

  roboEyes.open();
  switch (s) {
    case SENT_FELIZ: case SENT_GRATO: case SENT_APAIXONADO:
      roboEyes.setMood(HAPPY); roboEyes.setCuriosity(false);
      roboEyes.setAutoblinker(true, 3, 2); roboEyes.setIdleMode(true, 2, 2);
      if (permitirAnimacao) roboEyes.anim_laugh();
      break;
    case SENT_EUFORICO: case SENT_VITORIOSO: case SENT_ANIMADO: case SENT_SURPRESA_BOA: case SENT_ORGULHOSO:
      roboEyes.setMood(HAPPY); roboEyes.setCuriosity(true);
      roboEyes.setAutoblinker(true, 2, 2); roboEyes.setIdleMode(true, 1, 2);
      if (permitirAnimacao) roboEyes.anim_laugh();
      break;
    case SENT_CURIOSO: case SENT_BRINCALHAO: case SENT_ESTRATEGICO: case SENT_PENSATIVO:
      roboEyes.setMood(DEFAULT); roboEyes.setCuriosity(true);
      roboEyes.setAutoblinker(true, 3, 2); roboEyes.setIdleMode(true, 1, 2);
      break;
    case SENT_BRAVO: case SENT_IRRITADO:
      roboEyes.setMood(ANGRY); roboEyes.setCuriosity(false);
      roboEyes.setAutoblinker(true, 3, 2); roboEyes.setIdleMode(true, 2, 2);
      break;
    case SENT_TRISTE: case SENT_DECEPCIONADO: case SENT_SONOLENTO: case SENT_ENTEDIADO:
      roboEyes.setMood(TIRED); roboEyes.setCuriosity(false);
      roboEyes.setAutoblinker(true, 5, 3); roboEyes.setIdleMode(false, 3, 2);
      break;
    case SENT_ASSUSTADO: case SENT_SURPRESO: case SENT_CONFUSO:
      roboEyes.setMood(DEFAULT); roboEyes.setCuriosity(true);
      roboEyes.setAutoblinker(false, 3, 2); roboEyes.setIdleMode(false, 1, 2);
      if (permitirAnimacao) roboEyes.anim_confused();
      break;
    default:
      roboEyes.setMood(DEFAULT); roboEyes.setCuriosity(false);
      roboEyes.setAutoblinker(true, 3, 2); roboEyes.setIdleMode(true, 2, 2);
      break;
  }
}

void expressarSentimento(Sentimento s, const char* fala, bool tocarSom = true, uint32_t duracaoFalaMs = 3600) {
  if (estaDormindo) return;
  if (s >= SENT_COUNT) s = SENT_NEUTRO;
  bool mudou = (s != sentimentoAtual);
  sentimentoAtual = s;

  PerfilSentimento p;
  buzzer.carregarPerfil(s, p);
  ledBaseV = p.ledV; ledBaseA = p.ledA; ledBaseR = p.ledR; ledModoAtual = p.modoLed;

  aplicarExpressaoOlhos(s, mudou);

  if (fala && fala[0] != '\0') {
    sanitizarUtf8Oled(fala, textoFalaAtual, sizeof(textoFalaAtual));
    offsetRolagemTexto = 0;
    ultimaRolagemTextoMs = millis();
    falaExpiraMs = millis() + duracaoFalaMs;
  }
  if (tocarSom && !otaEmAndamento) buzzer.tocarSentimento(s);
}

void atualizarLeds(uint32_t agora) {
  uint8_t v = ledBaseV, a = ledBaseA, r = ledBaseR;
  if (otaEmAndamento) {
    bool blink = ((agora / 120) % 2) == 0;
    v = blink ? 0 : 120; a = blink ? 220 : 20; r = 0;
  } else if (estaDormindo) {
    // Modo sono: LEDs praticamente apagados (respiracao ultra-suave maxima 4/255)
    uint8_t fase = (agora / 24) % 256;
    uint8_t tri = (fase < 128) ? (fase * 2) : ((255 - fase) * 2);
    v = 0;
    a = 1 + (tri / 85);
    r = 0;
  } else if (ledModoAtual == LED_MODO_PULSO_SUAVE) {
    uint8_t fase = (agora / 10) % 256;
    uint8_t tri = (fase < 128) ? (fase * 2) : ((255 - fase) * 2);
    uint16_t fator = 95 + ((uint16_t)tri * 160) / 255;
    v = (uint8_t)(((uint16_t)v * fator) / 255);
    a = (uint8_t)(((uint16_t)a * fator) / 255);
    r = (uint8_t)(((uint16_t)r * fator) / 255);
  } else if (ledModoAtual == LED_MODO_PISCA_RAPIDO) {
    bool on = ((agora / 115) % 2) == 0;
    if (!on) { v /= 5; a /= 5; r /= 5; }
  } else if (ledModoAtual == LED_MODO_ARCO_IRIS) {
    uint8_t seg = (agora / 160) % 3;
    v = (seg == 0) ? max<uint8_t>(ledBaseV, 180) : (ledBaseV / 4);
    a = (seg == 1) ? max<uint8_t>(ledBaseA, 180) : (ledBaseA / 4);
    r = (seg == 2) ? max<uint8_t>(ledBaseR, 180) : (ledBaseR / 4);
  }
  analogWrite(PIN_LED_VERDE, v);
  analogWrite(PIN_LED_AMARELO, a);
  analogWrite(PIN_LED_VERMELHO, r);
}

// ==================== CONTROLE DE SONO (v1.3.2) ====================
void entrarModoSono(bool manual) {
  if (estaDormindo) return;
  estaDormindo = true;
  sonoForcadoManual = manual;
  acordadoManualmenteNoCiclo = false;
  modoTelaAtual = TELA_OLHOS_FULL;
  sentimentoAtual = SENT_SONOLENTO;

  roboEyes.setMood(TIRED);
  roboEyes.setCuriosity(false);
  roboEyes.setAutoblinker(false, 5, 3);
  roboEyes.setIdleMode(false, 3, 2);
  roboEyes.close();

  if (oledOk) {
    display.ssd1306_command(SSD1306_SETCONTRAST);
    display.ssd1306_command(0x01); // OLED escuro
  }

  buzzer.tocarSomDormindo();
  ultimoSomDormindoMs = millis();
  Serial.println("STATUS|SLEEP|ON");
}

void acordarMochi(bool peloBotaoOuManual) {
  if (!estaDormindo) return;
  estaDormindo = false;
  sonoForcadoManual = false;
  if (peloBotaoOuManual) {
    acordadoManualmenteNoCiclo = true;
  }

  if (oledOk) {
    display.ssd1306_command(SSD1306_SETCONTRAST);
    display.ssd1306_command(0xCF); // Restaura brilho normal do OLED
  }

  roboEyes.open();
  sentimentoAtual = SENT_FELIZ;
  PerfilSentimento p;
  buzzer.carregarPerfil(SENT_FELIZ, p);
  ledBaseV = p.ledV; ledBaseA = p.ledA; ledBaseR = p.ledR; ledModoAtual = p.modoLed;
  aplicarExpressaoOlhos(SENT_FELIZ, true);

  const char* msgAcordar = peloBotaoOuManual ? "Opa! Acordei!" : "Bom dia! Acordei!";
  sanitizarUtf8Oled(msgAcordar, textoFalaAtual, sizeof(textoFalaAtual));
  offsetRolagemTexto = 0;
  ultimaRolagemTextoMs = millis();
  falaExpiraMs = millis() + 4200;
  modoTelaAtual = TELA_OLHOS_FULL;
  ultimoTrocaTelaMs = millis();
  proxVozEspontaneaMs = millis() + 7500;

  if (!otaEmAndamento) buzzer.tocarSomAcordar();
  Serial.println("STATUS|SLEEP|OFF");
}

void atualizarEstadoSono(uint32_t agora) {
  if (otaEmAndamento) return;

  // Som suave periodico enquanto dorme
  if (estaDormindo && (agora - ultimoSomDormindoMs >= INTERVALO_SOM_SONO_MS)) {
    ultimoSomDormindoMs = agora;
    if (!buzzer.estaOcupado()) {
      buzzer.tocarSomDormindo();
    }
  }

  if (agora - ultimoCheckSonoMs < 500) return;
  ultimoCheckSonoMs = agora;

  if (!cfg.sonoAtivo) {
    acordadoManualmenteNoCiclo = false;
    if (estaDormindo && !sonoForcadoManual) {
      acordarMochi(false);
    }
    return;
  }

  struct tm ti;
  if (!obterHoraLocal(ti)) {
    // Aguardando sincronizacao NTP; nao altera estado automatico
    return;
  }

  int nowMin   = ti.tm_hour * 60 + ti.tm_min;
  int sleepMin = (int)cfg.dormirHora * 60 + (int)cfg.dormirMin;
  int wakeMin  = (int)cfg.acordarHora * 60 + (int)cfg.acordarMin;

  if (sleepMin == wakeMin) return;

  bool emJanelaSono = false;
  if (sleepMin > wakeMin) {
    // Cruza meia-noite (ex: 23:00 ate 07:00)
    emJanelaSono = (nowMin >= sleepMin) || (nowMin < wakeMin);
  } else {
    // Mesmo dia (ex: 13:00 ate 14:30)
    emJanelaSono = (nowMin >= sleepMin) && (nowMin < wakeMin);
  }

  if (!emJanelaSono) {
    acordadoManualmenteNoCiclo = false;
    if (estaDormindo && !sonoForcadoManual) {
      acordarMochi(false);
    }
  } else {
    if (!estaDormindo && !acordadoManualmenteNoCiclo) {
      entrarModoSono(false);
    }
  }
}

// ==================== JOGOS AUTONOMOS COM IA QUE APRENDE ====================
void registrarPontuacaoJogo(uint16_t ganho) {
  jogos.score += ganho;
  if (jogos.score > jogos.bestScore) jogos.bestScore = jogos.score;
  jogos.iaSkill = min(1.0f, jogos.iaSkill + 0.03f);
  if (jogos.score > 0 && (jogos.score % 10) == 0) {
    jogos.wins++;
    expressarSentimento(SENT_VITORIOSO, "Nivel concluido!", true, 2400);
  }
}

void resetJogoAtual() {
  jogos.score = 0;
  jogos.episodio++;
  switch (jogos.jogoAtual) {
    case JOGO_PONG:
      jogos.bx = 64.0f; jogos.by = 34.0f; jogos.vx = 2.6f; jogos.vy = 1.6f;
      jogos.pyMochi = 34.0f; jogos.pyRival = 34.0f;
      break;
    case JOGO_SNAKE:
      jogos.snakeLen = 4;
      for (uint8_t i = 0; i < 4; i++) { jogos.snakeX[i] = 10 - i; jogos.snakeY[i] = 7; }
      jogos.dirX = 1; jogos.dirY = 0;
      jogos.foodX = (int8_t)random(4, 29); jogos.foodY = (int8_t)random(3, 13);
      break;
    case JOGO_BREAKOUT:
      jogos.brkX = 64.0f; jogos.brkY = 44.0f; jogos.brkVx = 2.5f; jogos.brkVy = -2.2f; jogos.brkPadX = 64.0f;
      for (uint8_t r = 0; r < 3; r++) jogos.bricks[r] = 0xFF;
      break;
    case JOGO_FLAPPY:
      jogos.flpY = 30.0f; jogos.flpVy = -1.5f; jogos.pipeX = 122; jogos.pipeGapY = (uint8_t)random(20, 44);
      break;
    case JOGO_TETRIS:
      memset(jogos.tetGrid, 0, sizeof(jogos.tetGrid));
      jogos.tetX = 4; jogos.tetY = 0; jogos.tetRot = 0;
      break;
    default: break;
  }
}

void passoPongIA() {
  int ey = (jogos.by < 24) ? 0 : ((jogos.by > 44) ? 2 : 1);
  int evx = (jogos.vx < -0.2f) ? 0 : ((jogos.vx > 0.2f) ? 2 : 1);
  int dy = (jogos.by < jogos.pyMochi - 5) ? 0 : ((jogos.by > jogos.pyMochi + 5) ? 2 : 1);
  int st = ey * 9 + evx * 3 + dy;

  float alvoY = jogos.by;
  if (jogos.vx < 0.0f) {
    float t = (jogos.bx - 8.0f) / max(0.8f, fabsf(jogos.vx));
    float pred = jogos.by + jogos.vy * t;
    while (pred < 11.0f || pred > 58.0f) {
      if (pred < 11.0f) pred = 22.0f - pred;
      if (pred > 58.0f) pred = 116.0f - pred;
    }
    alvoY = pred;
  }

  int acao = (alvoY < jogos.pyMochi - 2.0f) ? 0 : ((alvoY > jogos.pyMochi + 2.0f) ? 2 : 1);
  float velPad = 2.4f + 2.6f * jogos.iaSkill;
  if (acao == 0) jogos.pyMochi -= velPad;
  else if (acao == 2) jogos.pyMochi += velPad;
  jogos.pyMochi = constrain(jogos.pyMochi, 15.0f, 55.0f);

  jogos.pyRival += constrain(jogos.by - jogos.pyRival, -2.5f, 2.5f);
  jogos.pyRival = constrain(jogos.pyRival, 15.0f, 55.0f);

  jogos.bx += jogos.vx;
  jogos.by += jogos.vy;
  if (jogos.by <= 10.0f) { jogos.by = 10.0f; jogos.vy = fabsf(jogos.vy); }
  if (jogos.by >= 61.0f) { jogos.by = 61.0f; jogos.vy = -fabsf(jogos.vy); }

  if (jogos.bx <= 9.0f) {
    if (fabsf(jogos.by - jogos.pyMochi) <= 10.0f) {
      jogos.vx = fabsf(jogos.vx);
      jogos.qTable[st * 3 + acao] += 0.25f * (1.0f - jogos.qTable[st * 3 + acao]);
      registrarPontuacaoJogo(1);
      buzzer.tocarSfx(880, 22);
    } else {
      jogos.qTable[st * 3 + acao] -= 0.2f;
      jogos.bx = 64.0f; jogos.by = 34.0f; jogos.vx = 2.6f;
    }
  }
  if (jogos.bx >= 119.0f) {
    if (fabsf(jogos.by - jogos.pyRival) <= 9.0f) jogos.vx = -fabsf(jogos.vx);
    else { registrarPontuacaoJogo(2); jogos.bx = 64.0f; jogos.by = 34.0f; jogos.vx = -2.6f; }
  }
}

void passoSnakeIA() {
  int8_t hx = jogos.snakeX[0], hy = jogos.snakeY[0];
  int8_t bestDx = jogos.dirX, bestDy = jogos.dirY;
  int bestDist = 9999;
  const int8_t dirs[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
  for (int i = 0; i < 4; i++) {
    int8_t nx = hx + dirs[i][0], ny = hy + dirs[i][1];
    if (nx < 0 || nx >= 32 || ny < 2 || ny >= 16) continue;
    bool hit = false;
    for (uint8_t k = 0; k < jogos.snakeLen; k++) {
      if (jogos.snakeX[k] == nx && jogos.snakeY[k] == ny) { hit = true; break; }
    }
    if (hit) continue;
    int d = abs(nx - jogos.foodX) + abs(ny - jogos.foodY);
    if (d < bestDist) { bestDist = d; bestDx = dirs[i][0]; bestDy = dirs[i][1]; }
  }
  jogos.dirX = bestDx; jogos.dirY = bestDy;
  int8_t nx = hx + jogos.dirX, ny = hy + jogos.dirY;
  if (nx < 0 || nx >= 32 || ny < 2 || ny >= 16) { resetJogoAtual(); return; }

  for (int i = (int)jogos.snakeLen - 1; i > 0; i--) {
    jogos.snakeX[i] = jogos.snakeX[i - 1];
    jogos.snakeY[i] = jogos.snakeY[i - 1];
  }
  jogos.snakeX[0] = nx; jogos.snakeY[0] = ny;

  if (nx == jogos.foodX && ny == jogos.foodY) {
    if (jogos.snakeLen < 24) jogos.snakeLen++;
    registrarPontuacaoJogo(1);
    buzzer.tocarSfx(1175, 30);
    jogos.foodX = (int8_t)random(2, 30);
    jogos.foodY = (int8_t)random(3, 15);
  }
}

void passoBreakoutIA() {
  jogos.brkPadX += constrain(jogos.brkX - jogos.brkPadX, -4.8f, 4.8f);
  jogos.brkPadX = constrain(jogos.brkPadX, 14.0f, 114.0f);

  jogos.brkX += jogos.brkVx; jogos.brkY += jogos.brkVy;
  if (jogos.brkX <= 3.0f || jogos.brkX >= 125.0f) jogos.brkVx = -jogos.brkVx;
  if (jogos.brkY <= 10.0f) jogos.brkVy = fabsf(jogos.brkVy);

  if (jogos.brkY >= 12.0f && jogos.brkY <= 29.0f) {
    uint8_t row = (uint8_t)((jogos.brkY - 12.0f) / 6.0f);
    uint8_t col = (uint8_t)constrain((int)(jogos.brkX / 16.0f), 0, 7);
    if (row < 3 && (jogos.bricks[row] & (1U << col))) {
      jogos.bricks[row] &= ~(1U << col);
      jogos.brkVy = -jogos.brkVy;
      registrarPontuacaoJogo(1);
      buzzer.tocarSfx(988, 22);
    }
  }
  if (jogos.brkY >= 57.0f) {
    if (fabsf(jogos.brkX - jogos.brkPadX) <= 13.0f) jogos.brkVy = -fabsf(jogos.brkVy);
    else { jogos.brkX = 64.0f; jogos.brkY = 42.0f; jogos.brkVy = -2.2f; }
  }
  if (jogos.bricks[0] == 0 && jogos.bricks[1] == 0 && jogos.bricks[2] == 0) {
    for (uint8_t r = 0; r < 3; r++) jogos.bricks[r] = 0xFF;
    registrarPontuacaoJogo(5);
  }
}

void passoFlappyIA() {
  jogos.pipeX -= 3;
  if (jogos.pipeX < -10) {
    jogos.pipeX = 126;
    jogos.pipeGapY = (uint8_t)random(20, 46);
    registrarPontuacaoJogo(1);
    buzzer.tocarSfx(1047, 20);
  }
  float centroGap = (float)jogos.pipeGapY;
  if (jogos.flpY > centroGap + 3.0f) jogos.flpVy = -3.4f;
  else jogos.flpVy += 0.65f;
  jogos.flpY = constrain(jogos.flpY + jogos.flpVy, 12.0f, 59.0f);
}

void passoTetrisIA() {
  static const uint16_t PECA = 0x0660; // bloco 2x2
  if (jogos.tetY < 10 && !(jogos.tetGrid[jogos.tetY + 1] & (PECA >> jogos.tetX))) {
    jogos.tetY++;
  } else {
    jogos.tetGrid[jogos.tetY] |= (PECA >> jogos.tetX);
    if (jogos.tetGrid[jogos.tetY] == 0x03FF) {
      for (int r = jogos.tetY; r > 0; r--) jogos.tetGrid[r] = jogos.tetGrid[r - 1];
      jogos.tetGrid[0] = 0;
      registrarPontuacaoJogo(3);
      buzzer.tocarSfx(1319, 45);
    }
    jogos.tetY = 0;
    jogos.tetX = (int8_t)random(1, 7);
  }
}

void passoJogos(uint32_t agora) {
  if (jogos.usandoArenaExterna || estaDormindo) return;

  if (agora - ultimoTrocaTelaMs >= CICLO_JOGO_MS && modoTelaAtual == TELA_JOGO_FULL) {
    modoTelaAtual = TELA_OLHOS_FULL;
    ultimoTrocaTelaMs = agora;
    expressarSentimento(SENT_FELIZ, "Olhos + status!", false, 2200);
  } else if (agora - ultimoTrocaTelaMs >= CICLO_OLHOS_MS && modoTelaAtual == TELA_OLHOS_FULL) {
    modoTelaAtual = TELA_JOGO_FULL;
    ultimoTrocaTelaMs = agora;
    jogos.jogoAtual = (TipoJogo)((jogos.jogoAtual + 1) % JOGO_COUNT);
    resetJogoAtual();
  }

  switch (jogos.jogoAtual) {
    case JOGO_PONG:     passoPongIA(); break;
    case JOGO_SNAKE:    passoSnakeIA(); break;
    case JOGO_BREAKOUT: passoBreakoutIA(); break;
    case JOGO_FLAPPY:   passoFlappyIA(); break;
    case JOGO_TETRIS:   passoTetrisIA(); break;
    default: break;
  }
}

// ==================== RENDER TELA CHEIA (0..63) ====================
void desenharHudJogoTopo(const char* extra) {
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.printf("%s S:%u W:%u %s", NOMES_JOGOS[jogos.jogoAtual], jogos.score, jogos.wins, extra);
  display.drawFastHLine(0, 8, SCREEN_WIDTH, SSD1306_WHITE);
}

void desenharJogoTelaCheia() {
  display.clearDisplay();
  char netTag = (WiFi.status() == WL_CONNECTED) ? 'W' : 'A';
  char extra[12];
  snprintf(extra, sizeof(extra), "[%c]v%s", netTag, MOCHI_FW_VERSION);
  desenharHudJogoTopo(extra);

  switch (jogos.jogoAtual) {
    case JOGO_PONG:
      for (int y = 10; y < 63; y += 4) display.drawPixel(64, y, SSD1306_WHITE);
      display.fillRect(4, (int)jogos.pyMochi - 7, 3, 14, SSD1306_WHITE);
      display.fillRect(121, (int)jogos.pyRival - 7, 3, 14, SSD1306_WHITE);
      display.fillRect((int)jogos.bx - 1, (int)jogos.by - 1, 3, 3, SSD1306_WHITE);
      break;
    case JOGO_SNAKE:
      for (uint8_t i = 0; i < jogos.snakeLen; i++) {
        display.fillRect(jogos.snakeX[i] * 4, jogos.snakeY[i] * 4, 3, 3, SSD1306_WHITE);
      }
      display.drawRect(jogos.foodX * 4, jogos.foodY * 4, 4, 4, SSD1306_WHITE);
      break;
    case JOGO_BREAKOUT:
      for (uint8_t r = 0; r < 3; r++) {
        for (uint8_t c = 0; c < 8; c++) {
          if (jogos.bricks[r] & (1U << c)) display.fillRect(c * 16 + 1, 12 + r * 6, 14, 4, SSD1306_WHITE);
        }
      }
      display.fillRect((int)jogos.brkPadX - 12, 58, 24, 3, SSD1306_WHITE);
      display.fillRect((int)jogos.brkX - 1, (int)jogos.brkY - 1, 3, 3, SSD1306_WHITE);
      break;
    case JOGO_FLAPPY:
      display.fillRect(24, (int)jogos.flpY - 2, 5, 5, SSD1306_WHITE);
      display.fillRect(jogos.pipeX, 9, 10, max(0, (int)jogos.pipeGapY - 18), SSD1306_WHITE);
      display.fillRect(jogos.pipeX, min(63, (int)jogos.pipeGapY + 10), 10, 54, SSD1306_WHITE);
      break;
    case JOGO_TETRIS:
      display.drawRect(22, 10, 84, 53, SSD1306_WHITE);
      for (int r = 0; r < 12; r++) {
        for (int c = 0; c < 10; c++) {
          if (jogos.tetGrid[r] & (1U << c)) display.fillRect(24 + c * 8, 12 + r * 4, 7, 3, SSD1306_WHITE);
        }
      }
      display.fillRect(24 + jogos.tetX * 8, 12 + jogos.tetY * 4, 15, 7, SSD1306_WHITE);
      break;
    default: break;
  }
}

void desenharFaixaInferiorOlhos(uint32_t agora) {
  display.fillRect(0, EYES_ZONE_H, SCREEN_WIDTH, SCREEN_HEIGHT - EYES_ZONE_H, SSD1306_BLACK);

  if (estaDormindo) {
    // Modo sono: OLED escuro, olhos fechados em 0..39 e apenas "zZz HH:MM" discreto
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    struct tm ti;
    if (obterHoraLocal(ti)) {
      display.setCursor(52, 54);
      display.printf("zZz %02d:%02d", ti.tm_hour, ti.tm_min);
    } else {
      display.setCursor(86, 54);
      display.print("zZz...");
    }
    return;
  }

  display.drawFastHLine(0, EYES_ZONE_H, SCREEN_WIDTH, SSD1306_WHITE);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 43);

  struct tm ti;
  if (obterHoraLocal(ti)) {
    display.printf("%02d:%02d %s S:%u W:%u", ti.tm_hour, ti.tm_min, NOMES_JOGOS[jogos.jogoAtual], jogos.score, jogos.wins);
  } else {
    display.printf("%s S:%u W:%u v%s", NOMES_JOGOS[jogos.jogoAtual], jogos.score, jogos.wins, MOCHI_FW_VERSION);
  }

  display.setCursor(0, 55);
  bool mostrandoFala = (textoFalaAtual[0] != '\0') && ((int32_t)(agora - falaExpiraMs) < 0);
  if (mostrandoFala) {
    size_t len = strlen(textoFalaAtual);
    if (len <= 21) display.print(textoFalaAtual);
    else {
      if (agora - ultimaRolagemTextoMs >= 260) {
        ultimaRolagemTextoMs = agora;
        offsetRolagemTexto++;
        if (offsetRolagemTexto > len - 18) offsetRolagemTexto = 0;
      }
      char janela[22];
      strncpy(janela, textoFalaAtual + offsetRolagemTexto, 21);
      janela[21] = '\0';
      display.print(janela);
    }
  } else {
    display.printf("IA:%d%% v%s %s", (int)(jogos.iaSkill * 100), MOCHI_FW_VERSION, otaStatusMsg);
  }
}

void renderizarTelaOtaAgora(const char* msg, uint8_t pct) {
  strncpy(otaStatusMsg, msg, sizeof(otaStatusMsg) - 1);
  otaStatusMsg[sizeof(otaStatusMsg) - 1] = '\0';
  otaProgressoPct = pct;
  atualizarLeds(millis());
  if (!oledOk) return;
  display.ssd1306_command(SSD1306_SETCONTRAST);
  display.ssd1306_command(0xCF);
  display.clearDisplay();
  roboEyes.update();
  display.fillRect(0, EYES_ZONE_H, SCREEN_WIDTH, SCREEN_HEIGHT - EYES_ZONE_H, SSD1306_BLACK);
  display.drawFastHLine(0, EYES_ZONE_H, SCREEN_WIDTH, SSD1306_WHITE);
  display.setTextSize(1); display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 43); display.printf("OTA %u%% %s", otaProgressoPct, otaStatusMsg);
  int barraW = (int)(((uint32_t)otaProgressoPct * 124) / 100);
  display.drawRect(1, 55, 126, 8, SSD1306_WHITE);
  if (barraW > 0) display.fillRect(2, 56, barraW, 6, SSD1306_WHITE);
  display.display();
}

// ==================== NVS & CSRF ====================
void gerarCsrfToken() {
  snprintf(csrfToken, sizeof(csrfToken), "%08lx%08lx",
           (unsigned long)esp_random(), (unsigned long)esp_random());
}
bool validarCsrf() {
  return server.hasArg("csrf") && server.arg("csrf") == String(csrfToken);
}

void carregarConfigNvs() {
  prefs.begin("mochi_cfg", true);
  String sSsid = prefs.getString("ssid", DEFAULT_WIFI_SSID);
  String sPass = prefs.getString("pass", DEFAULT_WIFI_PASS);
  String sUrl  = prefs.getString("ota_url", DEFAULT_OTA_URL);
  String sTok  = prefs.getString("ota_tok", DEFAULT_OTA_TOKEN);
  String sLlmU = prefs.getString("llm_url", "");
  String sLlmK = prefs.getString("llm_key", "");
  String sTz   = prefs.getString("tz_posix", DEFAULT_TZ_POSIX);
  cfg.otaIntervaloMin = prefs.getUInt("ota_min", DEFAULT_OTA_MIN);
  cfg.dormirHora      = prefs.getUChar("dormir_h", DEFAULT_DORMIR_HORA);
  cfg.dormirMin       = prefs.getUChar("dormir_m", DEFAULT_DORMIR_MIN);
  cfg.acordarHora     = prefs.getUChar("acordar_h", DEFAULT_ACORDAR_HORA);
  cfg.acordarMin      = prefs.getUChar("acordar_m", DEFAULT_ACORDAR_MIN);
  cfg.sonoAtivo       = prefs.getBool("sono_on", true);
  prefs.end();

  if (cfg.dormirHora > 23) cfg.dormirHora = DEFAULT_DORMIR_HORA;
  if (cfg.dormirMin > 59)  cfg.dormirMin = DEFAULT_DORMIR_MIN;
  if (cfg.acordarHora > 23) cfg.acordarHora = DEFAULT_ACORDAR_HORA;
  if (cfg.acordarMin > 59)  cfg.acordarMin = DEFAULT_ACORDAR_MIN;

  strncpy(cfg.wifiSsid, sSsid.c_str(), sizeof(cfg.wifiSsid) - 1);
  strncpy(cfg.wifiPass, sPass.c_str(), sizeof(cfg.wifiPass) - 1);
  strncpy(cfg.otaUrl, sUrl.c_str(), sizeof(cfg.otaUrl) - 1);
  strncpy(cfg.otaToken, sTok.c_str(), sizeof(cfg.otaToken) - 1);
  strncpy(cfg.llmEndpoint, sLlmU.c_str(), sizeof(cfg.llmEndpoint) - 1);
  strncpy(cfg.llmKey, sLlmK.c_str(), sizeof(cfg.llmKey) - 1);
  strncpy(cfg.tzPosix, sTz.c_str(), sizeof(cfg.tzPosix) - 1);
}

void salvarConfigNvs() {
  prefs.begin("mochi_cfg", false);
  prefs.putString("ssid", cfg.wifiSsid);
  prefs.putString("pass", cfg.wifiPass);
  prefs.putString("ota_url", cfg.otaUrl);
  prefs.putString("ota_tok", cfg.otaToken);
  prefs.putString("llm_url", cfg.llmEndpoint);
  prefs.putString("llm_key", cfg.llmKey);
  prefs.putString("tz_posix", cfg.tzPosix);
  prefs.putUInt("ota_min", cfg.otaIntervaloMin);
  prefs.putUChar("dormir_h", cfg.dormirHora);
  prefs.putUChar("dormir_m", cfg.dormirMin);
  prefs.putUChar("acordar_h", cfg.acordarHora);
  prefs.putUChar("acordar_m", cfg.acordarMin);
  prefs.putBool("sono_on", cfg.sonoAtivo);
  prefs.end();
}

// ==================== OTA SEGURO (SEMVER + SHA-256 + ROLLBACK) ====================
int compararSemVer(const char* a, const char* b) {
  int aMaj = 0, aMin = 0, aPat = 0, bMaj = 0, bMin = 0, bPat = 0;
  sscanf(a, "%d.%d.%d", &aMaj, &aMin, &aPat);
  sscanf(b, "%d.%d.%d", &bMaj, &bMin, &bPat);
  if (aMaj != bMaj) return (aMaj > bMaj) ? 1 : -1;
  if (aMin != bMin) return (aMin > bMin) ? 1 : -1;
  if (aPat != bPat) return (aPat > bPat) ? 1 : -1;
  return 0;
}

bool extrairCampoJsonSimples(const String& json, const char* chave, char* out, size_t outSize) {
  String padrao = String("\"") + chave + "\"";
  int pos = json.indexOf(padrao);
  if (pos < 0) return false;
  pos = json.indexOf(':', pos + padrao.length());
  if (pos < 0) return false;
  pos++;
  while (pos < (int)json.length() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\n' || json[pos] == '\r')) pos++;
  if (pos >= (int)json.length() || json[pos] != '"') return false;
  pos++;
  int fim = json.indexOf('"', pos);
  if (fim < 0) return false;
  String val = json.substring(pos, fim);
  strncpy(out, val.c_str(), outSize - 1);
  out[outSize - 1] = '\0';
  return true;
}

bool executarAtualizacaoOta(bool forcar) {
  if (WiFi.status() != WL_CONNECTED) {
    if (!estaDormindo) expressarSentimento(SENT_CONFUSO, "Sem Wi-Fi p/ OTA", true, 2500);
    return false;
  }
  if (cfg.otaUrl[0] == '\0') return false;

  otaEmAndamento = true;
  buzzer.parar();
  renderizarTelaOtaAgora("Checando...", 5);

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(12000);
  if (!http.begin(client, cfg.otaUrl)) { otaEmAndamento = false; return false; }
  if (cfg.otaToken[0] != '\0') http.addHeader("Authorization", String("Bearer ") + cfg.otaToken);

  int code = http.GET();
  if (code != HTTP_CODE_OK) { http.end(); otaEmAndamento = false; return false; }
  String manifesto = http.getString();
  http.end();

  char novaVersao[24] = {0}, binUrl[224] = {0}, shaEsperado[72] = {0};
  if (!extrairCampoJsonSimples(manifesto, "version", novaVersao, sizeof(novaVersao)) ||
      !extrairCampoJsonSimples(manifesto, "url", binUrl, sizeof(binUrl))) {
    otaEmAndamento = false; return false;
  }
  extrairCampoJsonSimples(manifesto, "sha256", shaEsperado, sizeof(shaEsperado));

  if (!forcar && compararSemVer(novaVersao, MOCHI_FW_VERSION) <= 0) {
    otaEmAndamento = false; return false;
  }

  renderizarTelaOtaAgora(novaVersao, 15);
  client.stop();

  WiFiClientSecure binClient;
  binClient.setInsecure();
  HTTPClient httpBin;
  httpBin.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  httpBin.setTimeout(20000);
  if (!httpBin.begin(binClient, binUrl)) { otaEmAndamento = false; return false; }
  if (cfg.otaToken[0] != '\0') httpBin.addHeader("Authorization", String("Bearer ") + cfg.otaToken);

  int binCode = httpBin.GET();
  int totalBytes = httpBin.getSize();
  if (binCode != HTTP_CODE_OK || totalBytes <= 0 || !Update.begin((size_t)totalBytes, U_FLASH)) {
    httpBin.end(); otaEmAndamento = false; return false;
  }

  WiFiClient* stream = httpBin.getStreamPtr();
  mbedtls_sha256_context shaCtx;
  mbedtls_sha256_init(&shaCtx);
  mbedtls_sha256_starts(&shaCtx, 0);

  uint8_t buf[1024];
  size_t baixados = 0;
  uint32_t ultimoRender = 0;

  while (httpBin.connected() && baixados < (size_t)totalBytes) {
    size_t disp = stream->available();
    if (disp > 0) {
      size_t ler = (disp > sizeof(buf)) ? sizeof(buf) : disp;
      int lidos = stream->readBytes(buf, ler);
      if (lidos > 0) {
        mbedtls_sha256_update(&shaCtx, buf, (size_t)lidos);
        if (Update.write(buf, (size_t)lidos) != (size_t)lidos) {
          Update.abort(); mbedtls_sha256_free(&shaCtx); httpBin.end(); otaEmAndamento = false; return false;
        }
        baixados += (size_t)lidos;
        if (millis() - ultimoRender > 250) {
          ultimoRender = millis();
          renderizarTelaOtaAgora(novaVersao, (uint8_t)(15 + ((baixados * 75) / (size_t)totalBytes)));
        }
      }
    }
    yield();
  }

  uint8_t hashBin[32];
  mbedtls_sha256_finish(&shaCtx, hashBin);
  mbedtls_sha256_free(&shaCtx);
  httpBin.end();

  char shaCalculado[65];
  for (int i = 0; i < 32; i++) snprintf(shaCalculado + (i * 2), 3, "%02x", hashBin[i]);
  shaCalculado[64] = '\0';

  if (strlen(shaEsperado) == 64 && strcasecmp(shaEsperado, shaCalculado) != 0) {
    Update.abort(); otaEmAndamento = false;
    expressarSentimento(SENT_ASSUSTADO, "SHA-256 invalido!", true, 3000);
    return false;
  }

  renderizarTelaOtaAgora("Finalizando...", 95);
  if (!Update.end(true) || !Update.isFinished()) { otaEmAndamento = false; return false; }

  prefs.begin("mochi_ota", false);
  prefs.putBool("deploy_fanfare", true);
  prefs.end();

  renderizarTelaOtaAgora("OTA OK! Reiniciando", 100);
  delay(500);
  ESP.restart();
  return true;
}

// ==================== LLM NUVEM GRATUITA (OPCIONAL) + FALLBACK OFFLINE ====================
void gerarPensamentoComFallback(uint32_t agora) {
  if (estaDormindo) return;
  if (WiFi.status() == WL_CONNECTED && cfg.llmEndpoint[0] != '\0') {
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.setTimeout(3500);
    if (http.begin(client, cfg.llmEndpoint)) {
      http.addHeader("Content-Type", "application/json");
      if (cfg.llmKey[0] != '\0') http.addHeader("Authorization", String("Bearer ") + cfg.llmKey);
      String payload = String("{\"prompt\":\"Fale 1 frase curta em PT-BR como robo Mochi, jogo=") +
                       NOMES_JOGOS[jogos.jogoAtual] + "\"}";
      if (http.POST(payload) == HTTP_CODE_OK) {
        String resp = http.getString();
        int p = resp.indexOf("\"reply\"");
        if (p >= 0) {
          p = resp.indexOf(':', p);
          int q1 = resp.indexOf('"', p + 1);
          int q2 = (q1 >= 0) ? resp.indexOf('"', q1 + 1) : -1;
          if (q1 >= 0 && q2 > q1) {
            expressarSentimento(SENT_CURIOSO, resp.substring(q1 + 1, q2).c_str(), true, 4000);
            http.end();
            proxVozEspontaneaMs = agora + 9000;
            return;
          }
        }
      }
      http.end();
    }
  }
  uint8_t idx = (uint8_t)random(0, QTD_FRASES_IDLE);
  if (idx == ultimoIndiceFrase) idx = (idx + 1) % QTD_FRASES_IDLE;
  ultimoIndiceFrase = idx;
  FraseEspontanea item;
  memcpy_P(&item, &FRASES_IDLE[idx], sizeof(FraseEspontanea));
  expressarSentimento(item.sent, item.texto, true, 3600);
  proxVozEspontaneaMs = agora + (uint32_t)random(6500, 10501);
}

// ==================== SERIAL & PORTAL ====================
void processarComandoLinha(const char* raw) {
  if (!raw || raw[0] == '\0' || raw[0] == '{') return;
  if (strncmp(raw, "HB|", 3) == 0) { ultimoPacoteExternoMs = millis(); linkExternoAtivo = true; return; }
  if (strncmp(raw, "OTA|CHECK", 9) == 0) { executarAtualizacaoOta(true); return; }
  if (strncmp(raw, "SLEEP|ON", 8) == 0) { entrarModoSono(true); return; }
  if (strncmp(raw, "SLEEP|OFF", 9) == 0) { acordarMochi(true); return; }
  if (strncmp(raw, "MODE|AUTO", 9) == 0) { jogos.usandoArenaExterna = false; return; }
  if (strncmp(raw, "GAME|", 5) == 0) {
    if (estaDormindo) return;
    int modeIdx = atoi(raw + 5);
    if (modeIdx >= 0 && modeIdx < JOGO_COUNT) {
      jogos.jogoAtual = (TipoJogo)modeIdx;
      modoTelaAtual = TELA_JOGO_FULL;
      ultimoTrocaTelaMs = millis();
      resetJogoAtual();
    }
    return;
  }
  const char* sep = strchr(raw, '|');
  if (sep && sep > raw) {
    char nomeSent[24];
    size_t nLen = (size_t)(sep - raw);
    if (nLen >= sizeof(nomeSent)) nLen = sizeof(nomeSent) - 1;
    memcpy(nomeSent, raw, nLen); nomeSent[nLen] = '\0';
    ultimoPacoteExternoMs = millis();
    linkExternoAtivo = true;
    expressarSentimento(MochiBuzzerSequencer::parseNome(nomeSent), sep + 1, true, 4000);
  }
}

void lerSerialNaoBloqueante() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (!rxSerialOverflow && rxSerialLen > 0) {
        rxSerialBuf[rxSerialLen] = '\0';
        processarComandoLinha(rxSerialBuf);
      }
      rxSerialLen = 0; rxSerialOverflow = false;
    } else if (!rxSerialOverflow) {
      if (rxSerialLen + 1 < RX_SERIAL_MAX) rxSerialBuf[rxSerialLen++] = c;
      else { rxSerialOverflow = true; rxSerialLen = 0; }
    }
  }
}

void parsearHoraInput(const String& str, uint8_t& outH, uint8_t& outM) {
  int sep = str.indexOf(':');
  if (sep > 0) {
    int h = str.substring(0, sep).toInt();
    int m = str.substring(sep + 1).toInt();
    if (h >= 0 && h <= 23 && m >= 0 && m <= 59) {
      outH = (uint8_t)h;
      outM = (uint8_t)m;
    }
  }
}

void configurarRotasWeb() {
  server.on("/", HTTP_GET, []() {
    char bufDormir[8], bufAcordar[8], bufHoraAtual[32];
    formatarHoraMin(cfg.dormirHora, cfg.dormirMin, bufDormir, sizeof(bufDormir));
    formatarHoraMin(cfg.acordarHora, cfg.acordarMin, bufAcordar, sizeof(bufAcordar));

    struct tm ti;
    if (obterHoraLocal(ti)) {
      snprintf(bufHoraAtual, sizeof(bufHoraAtual), "%02d:%02d:%02d (%s)",
               ti.tm_hour, ti.tm_min, ti.tm_sec, cfg.tzPosix);
    } else {
      snprintf(bufHoraAtual, sizeof(bufHoraAtual), "Aguardando NTP (%s)", cfg.tzPosix);
    }

    String html = F("<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                    "<title>Mochi v1.3.2</title><style>body{font-family:sans-serif;background:#111;color:#eee;padding:14px;max-width:480px;margin:auto}"
                    "input,select,button{width:100%;padding:9px;margin:5px 0;border-radius:6px;border:1px solid #444;background:#222;color:#fff;box-sizing:border-box}"
                    "button{background:#1e88e5;border:none;font-weight:bold;cursor:pointer}.card{background:#1b1b1b;padding:12px;border-radius:8px;margin-bottom:12px}"
                    ".row{display:flex;gap:8px}.row>div{flex:1}.badge{display:inline-block;padding:3px 8px;border-radius:12px;font-size:12px;background:#2e7d32}</style></head><body>"
                    "<h2>Mochi v");
    html += MOCHI_FW_VERSION;
    html += F("</h2><div class='card'><div>Status: <span class='badge' style='background:");
    html += estaDormindo ? F("#4527a0'>Dormindo (Modo Sono)") : F("#2e7d32'>Acordado (Ativo)");
    html += F("</span></div><div style='margin-top:6px;font-size:13px;color:#bbb'>Hora NTP: ");
    html += bufHoraAtual;
    html += F("</div><form action='/sono_toggle' method='POST' style='margin-top:8px'><input type='hidden' name='csrf' value='");
    html += csrfToken;
    html += F("'><button style='background:");
    html += estaDormindo ? F("#f57c00'>Acordar Mochi Agora</button>") : F("#5e35b1'>Colocar para Dormir Agora</button>");
    html += F("</form></div><div class='card'><form action='/salvar' method='POST'>"
              "<input type='hidden' name='csrf' value='");
    html += csrfToken;
    html += F("'><h3>Horario de Sono (NTP)</h3><div class='row'><div><label>Dormir</label><input type='time' name='dormir' value='");
    html += bufDormir;
    html += F("'></div><div><label>Acordar</label><input type='time' name='acordar' value='");
    html += bufAcordar;
    html += F("'></div></div><label>Sono Programado</label><select name='sono_ativo'>"
              "<option value='1'");
    if (cfg.sonoAtivo) html += F(" selected");
    html += F(">Ativado (23h-7h padrao)</option><option value='0'");
    if (!cfg.sonoAtivo) html += F(" selected");
    html += F(">Desativado</option></select><label>Fuso Horario POSIX (America/Belem = BRT3)</label><input name='tz' value='");
    html += cfg.tzPosix;
    html += F("'><h3>Wi-Fi, IA &amp; OTA</h3><label>Wi-Fi SSID</label><input name='ssid' value='");
    html += cfg.wifiSsid;
    html += F("'><label>Senha Wi-Fi</label><input type='password' name='pass' value='");
    html += cfg.wifiPass;
    html += F("'><label>URL OTA</label><input name='url' value='");
    html += cfg.otaUrl;
    html += F("'><label>LLM Nuvem Gratuita (opcional)</label><input name='llm_url' value='");
    html += cfg.llmEndpoint;
    html += F("'><label>Chave LLM (opcional)</label><input type='password' name='llm_key' value='");
    html += cfg.llmKey;
    html += F("'><button type='submit'>Salvar (NVS)</button></form>"
              "<form action='/ota' method='POST'><input type='hidden' name='csrf' value='");
    html += csrfToken;
    html += F("'><button style='background:#2e7d32'>OTA Agora</button></form></div></body></html>");
    server.send(200, "text/html", html);
  });

  server.on("/sono_toggle", HTTP_POST, []() {
    if (!validarCsrf()) { server.send(403, "text/plain", "CSRF invalido"); return; }
    if (estaDormindo) acordarMochi(true);
    else entrarModoSono(true);
    server.sendHeader("Location", "/");
    server.send(303);
  });

  server.on("/salvar", HTTP_POST, []() {
    if (!validarCsrf()) { server.send(403, "text/plain", "CSRF invalido"); return; }
    if (server.hasArg("dormir"))  parsearHoraInput(server.arg("dormir"), cfg.dormirHora, cfg.dormirMin);
    if (server.hasArg("acordar")) parsearHoraInput(server.arg("acordar"), cfg.acordarHora, cfg.acordarMin);
    if (server.hasArg("sono_ativo")) cfg.sonoAtivo = (server.arg("sono_ativo") == "1");
    if (server.hasArg("tz") && server.arg("tz").length() > 0) {
      strncpy(cfg.tzPosix, server.arg("tz").c_str(), sizeof(cfg.tzPosix) - 1);
      cfg.tzPosix[sizeof(cfg.tzPosix) - 1] = '\0';
      configTzTime(cfg.tzPosix, "pool.ntp.org", "a.st1.ntp.br", "time.nist.gov");
    }
    if (server.hasArg("ssid")) strncpy(cfg.wifiSsid, server.arg("ssid").c_str(), sizeof(cfg.wifiSsid) - 1);
    if (server.hasArg("pass")) strncpy(cfg.wifiPass, server.arg("pass").c_str(), sizeof(cfg.wifiPass) - 1);
    if (server.hasArg("url") && server.arg("url").length() > 5) strncpy(cfg.otaUrl, server.arg("url").c_str(), sizeof(cfg.otaUrl) - 1);
    if (server.hasArg("llm_url")) strncpy(cfg.llmEndpoint, server.arg("llm_url").c_str(), sizeof(cfg.llmEndpoint) - 1);
    if (server.hasArg("llm_key")) strncpy(cfg.llmKey, server.arg("llm_key").c_str(), sizeof(cfg.llmKey) - 1);
    salvarConfigNvs();
    if (cfg.wifiSsid[0] != '\0') WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
    server.sendHeader("Location", "/");
    server.send(303);
  });

  server.on("/ota", HTTP_POST, []() {
    if (!validarCsrf()) { server.send(403, "text/plain", "CSRF invalido"); return; }
    server.send(200, "text/plain", "OTA disparado");
    executarAtualizacaoOta(true);
  });

  server.begin();
}

void atualizarBotao(uint32_t agora) {
  static bool estadoEstavel = HIGH, ultimaLeitura = HIGH;
  static uint32_t ultimoBounceMs = 0, inicioPressaoMs = 0;
  static bool otaDisparado = false, resetAvisado = false;

  bool leitura = digitalRead(PIN_BOTAO);
  if (leitura != ultimaLeitura) { ultimoBounceMs = agora; ultimaLeitura = leitura; }
  if (agora - ultimoBounceMs < DEBOUNCE_BTN_MS) return;

  if (leitura != estadoEstavel) {
    estadoEstavel = leitura;
    if (estadoEstavel == LOW) {
      inicioPressaoMs = agora; otaDisparado = false; resetAvisado = false;
    } else {
      if (resetAvisado) {
        prefs.begin("mochi_cfg", false); prefs.clear(); prefs.end();
        carregarConfigNvs();
        if (estaDormindo) acordarMochi(true);
        expressarSentimento(SENT_SURPRESO, "NVS resetada!", true, 3000);
      } else if (!otaDisparado) {
        if (estaDormindo) {
          // Clique curto no botao D0 acorda o Mochi imediatamente
          acordarMochi(true);
          Serial.printf("EVT|WAKE_BTN|%lu\n", (unsigned long)agora);
        } else {
          jogos.jogoAtual = (TipoJogo)((jogos.jogoAtual + 1) % JOGO_COUNT);
          modoTelaAtual = TELA_JOGO_FULL;
          ultimoTrocaTelaMs = agora;
          resetJogoAtual();
          expressarSentimento(SENT_ANIMADO, "Proximo jogo!", true, 2400);
        }
      }
    }
  }

  if (estadoEstavel == LOW) {
    uint32_t held = agora - inicioPressaoMs;
    if (!otaDisparado && held >= HOLD_OTA_BTN_MS && held < HOLD_RESET_BTN_MS) {
      otaDisparado = true;
      executarAtualizacaoOta(true);
    } else if (!resetAvisado && held >= HOLD_RESET_BTN_MS) {
      resetAvisado = true;
      if (estaDormindo) acordarMochi(true);
      expressarSentimento(SENT_ASSUSTADO, "SOLTE: ZERAR NVS", true, 3000);
    }
  }
}

void setup() {
  Serial.begin(115200);
  randomSeed((uint32_t)esp_random());
  gerarCsrfToken();

  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t otaState;
  if (running && esp_ota_get_state_partition(running, &otaState) == ESP_OK) {
    if (otaState == ESP_OTA_IMG_PENDING_VERIFY) esp_ota_mark_app_valid_cancel_rollback();
  }

  prefs.begin("mochi_ota", false);
  fanfarraDeployPendente = prefs.getBool("deploy_fanfare", false);
  if (fanfarraDeployPendente) prefs.putBool("deploy_fanfare", false);
  prefs.end();

  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_AMARELO, OUTPUT);
  pinMode(PIN_LED_VERMELHO, OUTPUT);
  pinMode(PIN_BOTAO, INPUT_PULLUP);
  buzzer.begin();

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(I2C_CLOCK_HZ);
  oledOk = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (oledOk) {
    display.setRotation(OLED_ROTATION);
    display.ssd1306_command(SSD1306_SETCONTRAST);
    display.ssd1306_command(0xCF);
    display.clearDisplay();
    roboEyes.begin(SCREEN_WIDTH, EYES_ZONE_H, 50);
    roboEyes.setDisplayColors(SSD1306_BLACK, SSD1306_WHITE);
  }

  carregarConfigNvs();
  configTzTime(cfg.tzPosix, "pool.ntp.org", "a.st1.ntp.br", "time.nist.gov");

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(DEFAULT_AP_SSID, DEFAULT_AP_PASS);
  if (cfg.wifiSsid[0] != '\0') WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
  configurarRotasWeb();

  resetJogoAtual();
  ultimoTrocaTelaMs = millis();
  proxVozEspontaneaMs = millis() + 7000;
  ultimoCheckOtaMs = millis();

  if (fanfarraDeployPendente) {
    modoTelaAtual = TELA_OLHOS_FULL;
    expressarSentimento(SENT_VITORIOSO, "Deploy OTA v1.3.2 OK!", false, 4500);
    buzzer.tocarFanfarraDeployOta();
  } else {
    expressarSentimento(SENT_FELIZ, "Mochi v1.3.2 online!", true, 3600);
  }

  Serial.printf("STATUS|AUTONOMO|%lu\n", (unsigned long)millis());
}

void loop() {
  uint32_t agora = millis();
  buzzer.update(agora);
  lerSerialNaoBloqueante();
  server.handleClient();
  atualizarBotao(agora);
  atualizarEstadoSono(agora);

  if (linkExternoAtivo && (agora - ultimoPacoteExternoMs > WATCHDOG_LINK_MS)) {
    linkExternoAtivo = false;
    jogos.usandoArenaExterna = false;
  }

  static uint32_t ultimoTickJogoMs = 0;
  if (!otaEmAndamento && !estaDormindo && (agora - ultimoTickJogoMs >= TICK_JOGO_MS)) {
    ultimoTickJogoMs = agora;
    passoJogos(agora);
  }

  if (!otaEmAndamento && !estaDormindo && (int32_t)(agora - proxVozEspontaneaMs) >= 0) {
    gerarPensamentoComFallback(agora);
  }

  atualizarLeds(agora);

  static uint32_t ultimoFrameOledMs = 0;
  if (oledOk && (agora - ultimoFrameOledMs >= FRAME_OLED_MS)) {
    ultimoFrameOledMs = agora;
    if (estaDormindo) {
      display.clearDisplay();
      roboEyes.update();
      desenharFaixaInferiorOlhos(agora);
    } else if (modoTelaAtual == TELA_JOGO_FULL) {
      desenharJogoTelaCheia();
    } else {
      display.clearDisplay();
      roboEyes.update();
      desenharFaixaInferiorOlhos(agora);
    }
    display.display();
  }

  if (cfg.wifiSsid[0] != '\0' && WiFi.status() != WL_CONNECTED && (agora - ultimaTentativaWifiMs >= WIFI_RETRY_MS)) {
    ultimaTentativaWifiMs = agora;
    WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
  }

  if (cfg.otaIntervaloMin > 0 && WiFi.status() == WL_CONNECTED &&
      (agora - ultimoCheckOtaMs >= cfg.otaIntervaloMin * 60000UL)) {
    ultimoCheckOtaMs = agora;
    executarAtualizacaoOta(false);
  }
}
