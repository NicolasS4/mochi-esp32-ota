#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <Update.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <mbedtls/sha256.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <FluxGarage_RoboEyes.h>
#include "version.h"
#include "sons_mochi_buzzer.h"

// ==================== CONFIGURACAO DE HARDWARE (PINOS D) ====================
#define SCREEN_WIDTH       128
#define SCREEN_HEIGHT      64
#define OLED_ADDR          0x3C
#define OLED_ROTATION      2
#define EYES_ZONE_H        40

#define PIN_I2C_SDA        21   // D21
#define PIN_I2C_SCL        22   // D22
#define PIN_BUZZER         14   // D14
#define PIN_LED_VERDE      25   // D25
#define PIN_LED_AMARELO    26   // D26
#define PIN_LED_VERMELHO   27   // D27
#define PIN_BOTAO          0    // D0 (BOOT onboard, ativo em LOW)

// ==================== CONFIGURACAO PADRAO DE REDE E OTA ====================
// Estes valores sao usados no primeiro boot e podem ser alterados a qualquer
// momento pelo celular POCO em http://192.168.4.1/ (salvos na flash NVS).
static const char* DEFAULT_AP_SSID      = "Mochi-AP";
static const char* DEFAULT_AP_PASS      = "mochi1234";

static const char* DEFAULT_WIFI_SSID    = "SEU_WIFI_OU_HOTSPOT_POCO";
static const char* DEFAULT_WIFI_PASS    = "SUA_SENHA_WIFI";

// Para repositorio PUBLICO no GitHub (recomendado):
//   https://github.com/NicolasS4/mochi-esp32-ota/releases/latest/download/version.json
// Para repositorio PRIVADO no GitHub (preencha tambem DEFAULT_OTA_TOKEN):
//   https://api.github.com/repos/NicolasS4/mochi-esp32-ota/releases/latest
static const char* DEFAULT_OTA_URL      = "https://github.com/NicolasS4/mochi-esp32-ota/releases/latest/download/version.json";
static const char* DEFAULT_OTA_TOKEN    = ""; // Deixe vazio "" se o repositorio for publico

static const bool     DEFAULT_AUTO_OTA  = true;
static const uint32_t DEFAULT_OTA_MIN   = 30;     // Checagem automatica a cada 30 min
static const uint32_t FPS_TARGET        = 40;
static const uint32_t REMOTE_TIMEOUT_MS = 6000UL;
static const uint32_t BTN_OTA_HOLD_MS   = 3000UL; // Segurar D0 por 3s dispara OTA

// ==================== CANVAS ISOLADO PARA OLHOS (0..39 PX) ====================
class OledEyeCanvas : public Adafruit_GFX {
public:
  explicit OledEyeCanvas(Adafruit_SSD1306 &d)
      : Adafruit_GFX(SCREEN_WIDTH, EYES_ZONE_H), target(d) {}

  void drawPixel(int16_t x, int16_t y, uint16_t c) override {
    if (y >= 0 && y < EYES_ZONE_H) target.drawPixel(x, y, c);
  }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) override {
    if (y >= 0 && y < EYES_ZONE_H) target.drawFastHLine(x, y, w, c);
  }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) override {
    if (h <= 0 || y >= EYES_ZONE_H) return;
    if (y < 0) { h += y; y = 0; }
    if (y + h > EYES_ZONE_H) h = EYES_ZONE_H - y;
    if (h > 0) target.drawFastVLine(x, y, h, c);
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override {
    if (w <= 0 || h <= 0 || y >= EYES_ZONE_H) return;
    if (y < 0) { h += y; y = 0; }
    if (y + h > EYES_ZONE_H) h = EYES_ZONE_H - y;
    if (h > 0) target.fillRect(x, y, w, h, c);
  }
  void clearDisplay() {
    target.fillRect(0, 0, SCREEN_WIDTH, EYES_ZONE_H, SSD1306_BLACK);
  }
  void display() {} // Commit atomico feito apenas uma vez no loop principal

private:
  Adafruit_SSD1306 &target;
};

// ==================== OBJETOS GLOBAIS ====================
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1, 100000UL, 100000UL);
OledEyeCanvas eyeCanvas(display);
RoboEyes<OledEyeCanvas> roboEyes(eyeCanvas);
WebServer server(80);
Preferences prefs;

enum Sentimento {
  SENT_NEUTRO = 0,
  SENT_FELIZ,
  SENT_TRISTE,
  SENT_BRAVO,
  SENT_SURPRESO,
  SENT_SONOLENTO,
  SENT_APAIXONADO
};

Sentimento sentimentoAtual = SENT_FELIZ;
bool oledOk = false;
bool modoRemoto = false;
uint32_t ultimoRemotoMs = 0;
uint32_t buzzerOffMs = 0;
uint32_t ultimoFrameMs = 0;
uint32_t ultimoStatusMs = 0;
uint32_t ultimoWifiTentativaMs = 0;
uint32_t ultimoOtaCheckMs = 0;

// Configuracoes persistidas na NVS
String cfgWifiSsid;
String cfgWifiPass;
String cfgOtaUrl;
String cfgOtaToken;
bool cfgAutoOta = DEFAULT_AUTO_OTA;
uint32_t cfgOtaIntervalMin = DEFAULT_OTA_MIN;

// Estado do OTA e diagnostico
bool otaEmAndamento = false;
int otaProgressoPct = 0;
String otaStatusTexto = "Pronto (v" MOCHI_FW_VERSION ")";
String otaUltimaVersaoRemota = MOCHI_FW_VERSION;
String particaoAtivaLabel = "desconhecida";
bool rollbackConfirmado = false;

// Fala e buffer Serial
char falaAtual[48] = "Mochi OTA pronto!";
char rxBuf[256];
size_t rxLen = 0;

// Estado do Spike-Pong (autonomo ou remoto)
int bx = 64, by = 48, vx = 2, vy = 1, py = 48;
int score = 0, bestScore = 0, ep = 1;

// Botao BOOT (D0)
bool ultimoBtn = HIGH;
bool btnCurtoDisparado = false;
bool btnLongoDisparado = false;
uint32_t btnPressionadoDesdeMs = 0;
uint32_t debounceMs = 0;

// ==================== BUZZER NAO BLOQUEANTE (CORE 2.X E 3.X) ====================
void buzzerInit() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcAttach(PIN_BUZZER, 2000, 10);
  ledcWriteTone(PIN_BUZZER, 0);
#else
  pinMode(PIN_BUZZER, OUTPUT);
  noTone(PIN_BUZZER);
#endif
}

void buzzerSetFreq(uint32_t freq) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcWriteTone(PIN_BUZZER, freq);
#else
  if (freq > 0) tone(PIN_BUZZER, freq);
  else noTone(PIN_BUZZER);
#endif
}

void tocarSom(uint32_t freq, uint32_t durMs) {
  if (freq > 0 && durMs > 0) {
    buzzerSetFreq(freq);
    buzzerOffMs = millis() + durMs;
  }
}

void atualizarBuzzer(uint32_t agora) {
  if (buzzerOffMs > 0 && (int32_t)(agora - buzzerOffMs) >= 0) {
    buzzerSetFreq(0);
    buzzerOffMs = 0;
  }
}

// ==================== EXPRESSOES, LEDS E RENDERIZACAO SEM FLICKER ====================
void aplicarSentimento(Sentimento s, const char* fala, bool som) {
  sentimentoAtual = s;
  if (fala && fala[0] != '\0') {
    snprintf(falaAtual, sizeof(falaAtual), "%s", fala);
  }

  roboEyes.setWidth(28, 28);
  roboEyes.setHeight(24, 24);
  roboEyes.setCuriosity(false);

  switch (s) {
    case SENT_FELIZ:
      roboEyes.setMood(HAPPY);
      roboEyes.setAutoblinker(true, 3, 2);
      roboEyes.setIdleMode(true, 2, 2);
      if (som) TOCAR_MOCHI(PIN_BUZZER, FELIZ);
      break;
    case SENT_APAIXONADO:
      roboEyes.setMood(HAPPY);
      roboEyes.setAutoblinker(true, 2, 2);
      roboEyes.setIdleMode(true, 2, 2);
      roboEyes.anim_laugh();
      if (som) TOCAR_MOCHI(PIN_BUZZER, CARINHO);
      break;
    case SENT_TRISTE:
      roboEyes.setMood(TIRED);
      roboEyes.setAutoblinker(true, 4, 2);
      roboEyes.setIdleMode(false, 3, 2);
      if (som) TOCAR_MOCHI(PIN_BUZZER, TRISTE);
      break;
    case SENT_BRAVO:
      roboEyes.setMood(ANGRY);
      roboEyes.setAutoblinker(true, 2, 1);
      roboEyes.setIdleMode(true, 1, 2);
      if (som) TOCAR_MOCHI(PIN_BUZZER, BRAVO);
      break;
    case SENT_SURPRESO:
      roboEyes.setMood(DEFAULT);
      roboEyes.setHeight(32, 32);
      roboEyes.setAutoblinker(false, 4, 2);
      if (som) TOCAR_MOCHI(PIN_BUZZER, SURPRESO);
      break;
    case SENT_SONOLENTO:
      roboEyes.setMood(TIRED);
      roboEyes.setHeight(13, 13);
      roboEyes.setAutoblinker(true, 5, 3);
      roboEyes.setIdleMode(false, 3, 2);
      if (som) TOCAR_MOCHI(PIN_BUZZER, DORMINDO);
      break;
    case SENT_NEUTRO:
    default:
      roboEyes.setMood(DEFAULT);
      roboEyes.setAutoblinker(true, 3, 2);
      roboEyes.setIdleMode(true, 3, 2);
      if (som) TOCAR_MOCHI(PIN_BUZZER, PENSANDO);
      break;
  }
}

Sentimento parseSentimento(const char* s) {
  if (strcmp(s, "FELIZ") == 0) return SENT_FELIZ;
  if (strcmp(s, "APAIXONADO") == 0) return SENT_APAIXONADO;
  if (strcmp(s, "TRISTE") == 0) return SENT_TRISTE;
  if (strcmp(s, "BRAVO") == 0) return SENT_BRAVO;
  if (strcmp(s, "SURPRESO") == 0) return SENT_SURPRESO;
  if (strcmp(s, "SONOLENTO") == 0) return SENT_SONOLENTO;
  return SENT_NEUTRO;
}

void atualizarLeds(uint32_t agora) {
  uint8_t v = 0, a = 0, r = 0;

  if (otaEmAndamento) {
    // Pulso alternado verde/amarelo durante download e gravacao OTA
    bool fase = ((agora / 160) % 2) == 0;
    v = fase ? 220 : 20;
    a = fase ? 20 : 220;
    r = 0;
  } else {
    switch (sentimentoAtual) {
      case SENT_FELIZ:
        v = ((agora / 220) % 2) ? 200 : 55;
        break;
      case SENT_APAIXONADO:
        r = ((agora / 180) % 2) ? 210 : 50;
        a = 40;
        break;
      case SENT_BRAVO:
        r = ((agora / 130) % 2) ? 230 : 20;
        break;
      case SENT_SURPRESO:
        v = 90; a = 210; r = 90;
        break;
      case SENT_SONOLENTO:
        a = 20;
        break;
      case SENT_TRISTE:
        a = 65; r = 35;
        break;
      default:
        v = 35; a = 70;
        break;
    }
  }

  analogWrite(PIN_LED_VERDE, v);
  analogWrite(PIN_LED_AMARELO, a);
  analogWrite(PIN_LED_VERMELHO, r);
}

void desenharFaixaInferiorSemPiscar() {
  if (!oledOk) return;

  display.fillRect(0, EYES_ZONE_H, SCREEN_WIDTH, SCREEN_HEIGHT - EYES_ZONE_H, SSD1306_BLACK);
  display.drawFastHLine(0, EYES_ZONE_H, SCREEN_WIDTH, SSD1306_WHITE);

  if (otaEmAndamento) {
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 42);
    display.printf("OTA %d%% v%s", otaProgressoPct, otaUltimaVersaoRemota.c_str());

    // Barra de progresso (y = 51..56)
    display.drawRect(0, 51, 128, 6, SSD1306_WHITE);
    int fillW = map(constrain(otaProgressoPct, 0, 100), 0, 100, 0, 124);
    if (fillW > 0) {
      display.fillRect(2, 53, fillW, 2, SSD1306_WHITE);
    }

    display.setCursor(0, 58);
    display.printf("%.21s", falaAtual);
    return;
  }

  // Arena Spike-Pong na faixa 41..54
  display.fillRect(3, py - 4, 2, 9, SSD1306_WHITE);
  display.fillCircle(bx, by, 2, SSD1306_WHITE);

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(11, 42);
  char netTag = (WiFi.status() == WL_CONNECTED) ? 'W' : 'A';
  display.printf("P:%d B:%d [%c] v%s", score, bestScore, netTag, MOCHI_FW_VERSION);

  display.setCursor(0, 55);
  display.printf("%.21s", falaAtual);
}

void renderizarFrameOled() {
  if (!oledOk) return;
  roboEyes.update();
  desenharFaixaInferiorSemPiscar();
  display.display();
}

void atualizarTelaOtaImediata(int pct, const char* msg) {
  otaProgressoPct = constrain(pct, 0, 100);
  if (msg && msg[0] != '\0') {
    snprintf(falaAtual, sizeof(falaAtual), "%s", msg);
  }
  atualizarLeds(millis());
  renderizarFrameOled();
}

// ==================== SPIKE-PONG AUTONOMO ====================
void passoJogoAutonomo() {
  bx += vx;
  by += vy;
  if (bx >= SCREEN_WIDTH - 4) vx = -abs(vx);
  if (bx <= 8) {
    vx = abs(vx);
    if (abs(by - py) <= 8) {
      score++;
      if (score > bestScore) bestScore = score;
      tocarSom(1046, 35);
      aplicarSentimento(SENT_FELIZ, "Ponto no Pong!", false);
    } else {
      ep++;
      score = 0;
      tocarSom(240, 85);
      aplicarSentimento(SENT_TRISTE, "Errei... novo ep", false);
    }
  }
  if (by <= EYES_ZONE_H + 3) { by = EYES_ZONE_H + 3; vy = abs(vy); }
  if (by >= SCREEN_HEIGHT - 12) { by = SCREEN_HEIGHT - 12; vy = -abs(vy); }

  if (py < by) py++;
  else if (py > by) py--;
}

// ==================== PARSER JSON MINIMO (SEM ARDUINOJSON) ====================
// Evita conflito de macro 'N' do ArduinoJson com FluxGarage_RoboEyes.h
bool extrairCampoJsonString(const String& json, const char* chave, String& out) {
  String padrao = String("\"") + chave + "\"";
  int keyPos = json.indexOf(padrao);
  if (keyPos < 0) return false;

  int colonPos = json.indexOf(':', keyPos + padrao.length());
  if (colonPos < 0) return false;

  int p = colonPos + 1;
  while (p < (int)json.length() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) {
    p++;
  }
  if (p >= (int)json.length() || json[p] != '"') return false;
  p++;

  String result = "";
  while (p < (int)json.length()) {
    char c = json[p++];
    if (c == '\\' && p < (int)json.length()) {
      char esc = json[p++];
      if (esc == '"' || esc == '\\' || esc == '/') result += esc;
    } else if (c == '"') {
      out = result;
      return true;
    } else {
      result += c;
    }
  }
  return false;
}

bool extrairCampoJsonLong(const String& json, const char* chave, long& out) {
  String padrao = String("\"") + chave + "\"";
  int keyPos = json.indexOf(padrao);
  if (keyPos < 0) return false;

  int colonPos = json.indexOf(':', keyPos + padrao.length());
  if (colonPos < 0) return false;

  int p = colonPos + 1;
  while (p < (int)json.length() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) {
    p++;
  }
  int start = p;
  if (p < (int)json.length() && (json[p] == '-' || json[p] == '+')) p++;
  while (p < (int)json.length() && isDigit(json[p])) p++;
  if (p == start) return false;

  out = json.substring(start, p).toInt();
  return true;
}

// Extrai a URL da API de um asset especifico na resposta de /releases/latest (repo privado)
bool extrairAssetApiUrlGithub(const String& releaseJson, const char* assetName, String& assetApiUrl) {
  String namePattern = String("\"name\":\"") + assetName + "\"";
  int namePos = releaseJson.indexOf(namePattern);
  if (namePos < 0) {
    namePattern = String("\"name\": \"") + assetName + "\"";
    namePos = releaseJson.indexOf(namePattern);
  }
  if (namePos < 0) return false;

  // Procura "url": "https://api.github.com/repos/.../releases/assets/..." antes de "name"
  int searchStart = max(0, namePos - 450);
  String janela = releaseJson.substring(searchStart, namePos);
  int urlKey = janela.lastIndexOf("\"url\"");
  if (urlKey < 0) return false;

  String sub = janela.substring(urlKey);
  return extrairCampoJsonString(sub, "url", assetApiUrl);
}

// Compara versoes SemVer "MAJOR.MINOR.PATCH":
// Retorna > 0 se vRemota > vLocal, 0 se iguais, < 0 se vRemota < vLocal
int compararSemver(const String& vRemota, const String& vLocal) {
  String r = vRemota;
  String l = vLocal;
  r.trim(); l.trim();
  if (r.startsWith("v") || r.startsWith("V")) r.remove(0, 1);
  if (l.startsWith("v") || l.startsWith("V")) l.remove(0, 1);

  int rMaj = 0, rMin = 0, rPat = 0;
  int lMaj = 0, lMin = 0, lPat = 0;
  sscanf(r.c_str(), "%d.%d.%d", &rMaj, &rMin, &rPat);
  sscanf(l.c_str(), "%d.%d.%d", &lMaj, &lMin, &lPat);

  if (rMaj != lMaj) return (rMaj > lMaj) ? 1 : -1;
  if (rMin != lMin) return (rMin > lMin) ? 1 : -1;
  if (rPat != lPat) return (rPat > lPat) ? 1 : -1;
  return 0;
}

String bytesParaHexMinusculo(const uint8_t* data, size_t len) {
  static const char hexChars[] = "0123456789abcdef";
  String s;
  s.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    s += hexChars[(data[i] >> 4) & 0x0F];
    s += hexChars[data[i] & 0x0F];
  }
  return s;
}

// ==================== PERSISTENCIA NVS E ROLLBACK SEGURO ====================
void carregarConfiguracoesNvs() {
  prefs.begin("mochi_ota", true);
  cfgWifiSsid       = prefs.getString("wifi_ssid", DEFAULT_WIFI_SSID);
  cfgWifiPass       = prefs.getString("wifi_pass", DEFAULT_WIFI_PASS);
  cfgOtaUrl         = prefs.getString("ota_url", DEFAULT_OTA_URL);
  cfgOtaToken       = prefs.getString("ota_token", DEFAULT_OTA_TOKEN);
  cfgAutoOta        = prefs.getBool("auto_ota", DEFAULT_AUTO_OTA);
  cfgOtaIntervalMin = prefs.getUInt("ota_min", DEFAULT_OTA_MIN);
  prefs.end();

  if (cfgOtaIntervalMin < 1) cfgOtaIntervalMin = 1;
}

void salvarConfiguracoesNvs() {
  prefs.begin("mochi_ota", false);
  prefs.putString("wifi_ssid", cfgWifiSsid);
  prefs.putString("wifi_pass", cfgWifiPass);
  prefs.putString("ota_url", cfgOtaUrl);
  prefs.putString("ota_token", cfgOtaToken);
  prefs.putBool("auto_ota", cfgAutoOta);
  prefs.putUInt("ota_min", cfgOtaIntervalMin);
  prefs.end();
}

void forcarRollbackParaParticaoAnterior(const esp_partition_t* running, esp_ota_img_states_t otaState, esp_err_t stateErr) {
  Serial.println("[OTA][ROLLBACK] Iniciando reversao para firmware anterior...");
  prefs.begin("mochi_ota", false);
  prefs.remove("pending_ver");
  prefs.putUInt("boot_tries", 0);
  prefs.end();

  if (stateErr == ESP_OK && otaState == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }

  const esp_partition_t* fallbackPart = esp_ota_get_next_update_partition(running);
  if (fallbackPart != nullptr && esp_ota_set_boot_partition(fallbackPart) == ESP_OK) {
    Serial.printf("[OTA][ROLLBACK] Particao de boot restaurada para: %s\n", fallbackPart->label);
    delay(300);
    ESP.restart();
  } else {
    Serial.println("[OTA][ROLLBACK][ERRO] Nenhuma particao valida anterior encontrada!");
  }
}

void validarPosBootERollback() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (running != nullptr) {
    particaoAtivaLabel = String(running->label);
  }

  esp_ota_img_states_t otaState = ESP_OTA_IMG_UNDEFINED;
  esp_err_t stateErr = (running != nullptr)
      ? esp_ota_get_state_partition(running, &otaState)
      : ESP_ERR_INVALID_ARG;

  prefs.begin("mochi_ota", false);
  String pendingVer = prefs.getString("pending_ver", "");
  uint32_t bootTries = prefs.getUInt("boot_tries", 0);

  bool aguardandoConfirmacao = (pendingVer.length() > 0) ||
                               (stateErr == ESP_OK && otaState == ESP_OTA_IMG_PENDING_VERIFY);

  if (aguardandoConfirmacao) {
    bootTries++;
    prefs.putUInt("boot_tries", bootTries);
    prefs.end();

    Serial.printf("[OTA][BOOT] Verificando nova build v%s (tentativa %u/2, particao=%s)...\n",
                  MOCHI_FW_VERSION, bootTries, particaoAtivaLabel.c_str());

    if (bootTries > 2) {
      Serial.println("[OTA][BOOT] Limite de falhas atingido antes da confirmacao!");
      forcarRollbackParaParticaoAnterior(running, otaState, stateErr);
      return;
    }

    // Auto-teste de integridade do hardware e memoria
    bool heapOk = (ESP.getFreeHeap() >= 45000U);
    if (!oledOk || !heapOk) {
      Serial.printf("[OTA][BOOT][FALHA] Auto-teste reprovado (oledOk=%d, freeHeap=%u)\n",
                    oledOk ? 1 : 0, ESP.getFreeHeap());
      forcarRollbackParaParticaoAnterior(running, otaState, stateErr);
      return;
    }

    if (stateErr == ESP_OK && otaState == ESP_OTA_IMG_PENDING_VERIFY) {
      esp_ota_mark_app_valid_cancel_rollback();
    }

    prefs.begin("mochi_ota", false);
    prefs.remove("pending_ver");
    prefs.putUInt("boot_tries", 0);
    prefs.end();

    rollbackConfirmado = true;
    otaStatusTexto = "Atualizado p/ v" MOCHI_FW_VERSION " (OK)";
    Serial.printf("[OTA][BOOT][OK] Firmware v%s validado e marcado como estavel!\n", MOCHI_FW_VERSION);
  } else {
    prefs.end();
    rollbackConfirmado = true;
    Serial.printf("[BOOT] Firmware v%s ativo na particao %s (heap livre: %u bytes)\n",
                  MOCHI_FW_VERSION, particaoAtivaLabel.c_str(), ESP.getFreeHeap());
  }
}

// ==================== DOWNLOAD HTTPS + VERIFICACAO SHA-256 + FLASH OTA ====================
bool baixarTextoHttps(const String& url, const String& token, const char* acceptHeader, String& outPayload) {
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(15000);

  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setRedirectLimit(6);
  http.setTimeout(15000);
  http.setUserAgent("Mochi-ESP32-OTA/" MOCHI_FW_VERSION);

  if (!http.begin(client, url)) {
    Serial.println("[OTA][HTTP] Falha ao iniciar conexao TLS.");
    return false;
  }

  if (token.length() > 0) {
    http.addHeader("Authorization", "Bearer " + token);
  }
  if (acceptHeader && acceptHeader[0] != '\0') {
    http.addHeader("Accept", acceptHeader);
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[OTA][HTTP] Erro GET %s -> HTTP %d\n", url.c_str(), code);
    http.end();
    return false;
  }

  outPayload = http.getString();
  http.end();
  return outPayload.length() > 0;
}

// Resolve redirect 302 da API do GitHub para S3 sem reenviar Authorization header
bool resolverUrlFinalAssetPrivado(const String& apiAssetUrl, const String& token, String& finalSignedUrl) {
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(15000);

  HTTPClient http;
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.setTimeout(15000);
  http.setUserAgent("Mochi-ESP32-OTA/" MOCHI_FW_VERSION);

  const char* headerKeys[] = {"Location"};
  http.collectHeaders(headerKeys, 1);

  if (!http.begin(client, apiAssetUrl)) return false;
  http.addHeader("Authorization", "Bearer " + token);
  http.addHeader("Accept", "application/octet-stream");

  int code = http.GET();
  if (code == HTTP_CODE_MOVED_PERMANENTLY || code == HTTP_CODE_FOUND ||
      code == HTTP_CODE_TEMPORARY_REDIRECT || code == 308) {
    finalSignedUrl = http.header("Location");
    http.end();
    return finalSignedUrl.startsWith("https://");
  }

  http.end();
  return false;
}

bool baixarEGravarBinarioOta(const String& binUrl, const String& expectedSha256, long expectedSize) {
  const esp_partition_t* nextPart = esp_ota_get_next_update_partition(nullptr);
  if (nextPart == nullptr) {
    otaStatusTexto = "Erro: particao sem OTA";
    Serial.println("[OTA][ERRO] Tabela de particao atual nao possui slot OTA! Grave com PartitionScheme=min_spiffs.");
    return false;
  }
  Serial.printf("[OTA] Particao destino: %s (max %u bytes)\n", nextPart->label, nextPart->size);

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(20000);

  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setRedirectLimit(6);
  http.setTimeout(20000);
  http.setUserAgent("Mochi-ESP32-OTA/" MOCHI_FW_VERSION);

  if (!http.begin(client, binUrl)) {
    otaStatusTexto = "Erro TLS no download";
    Serial.println("[OTA][ERRO] Falha ao iniciar download HTTPS do binario.");
    return false;
  }

  int httpCode = http.GET();
  if (httpCode != HTTP_CODE_OK) {
    otaStatusTexto = "Erro HTTP " + String(httpCode);
    Serial.printf("[OTA][ERRO] Download .bin retornou HTTP %d\n", httpCode);
    http.end();
    return false;
  }

  int contentLength = http.getSize();
  if (contentLength <= 0 && expectedSize > 0) {
    contentLength = (int)expectedSize;
  }
  if (contentLength <= 0) {
    otaStatusTexto = "Erro: tamanho invalido";
    Serial.println("[OTA][ERRO] Content-Length invalido ou zero.");
    http.end();
    return false;
  }
  if (expectedSize > 0 && contentLength != expectedSize) {
    otaStatusTexto = "Erro: tamanho diverge";
    Serial.printf("[OTA][ERRO] Tamanho HTTP (%d) != manifesto (%ld)\n", contentLength, expectedSize);
    http.end();
    return false;
  }
  if ((size_t)contentLength > nextPart->size) {
    otaStatusTexto = "Erro: .bin maior que slot";
    Serial.printf("[OTA][ERRO] Binario (%d B) excede particao (%u B)\n", contentLength, nextPart->size);
    http.end();
    return false;
  }

  if (!Update.begin((size_t)contentLength, U_FLASH)) {
    otaStatusTexto = "Erro Update.begin";
    Serial.printf("[OTA][ERRO] Update.begin falhou: %s\n", Update.errorString());
    http.end();
    return false;
  }

  mbedtls_sha256_context shaCtx;
  mbedtls_sha256_init(&shaCtx);
  mbedtls_sha256_starts(&shaCtx, 0);

  WiFiClient* stream = http.getStreamPtr();
  uint8_t buf[1024];
  size_t totalGravado = 0;
  int ultimoPctExibido = -1;
  uint32_t ultimoDadoMs = millis();

  while (http.connected() && totalGravado < (size_t)contentLength) {
    size_t disponivel = stream->available();
    if (disponivel > 0) {
      size_t paraLer = min(disponivel, sizeof(buf));
      int lidos = stream->readBytes(buf, paraLer);
      if (lidos > 0) {
        ultimoDadoMs = millis();
        mbedtls_sha256_update(&shaCtx, buf, (size_t)lidos);

        size_t escritos = Update.write(buf, (size_t)lidos);
        if (escritos != (size_t)lidos) {
          Serial.printf("[OTA][ERRO] Falha de escrita na flash: %s\n", Update.errorString());
          Update.abort();
          mbedtls_sha256_free(&shaCtx);
          http.end();
          otaStatusTexto = "Erro escrita flash";
          return false;
        }

        totalGravado += escritos;
        int pct = (int)((totalGravado * 100ULL) / (size_t)contentLength);
        if (pct != ultimoPctExibido && (pct % 5 == 0 || pct == 100)) {
          ultimoPctExibido = pct;
          Serial.printf("[OTA] Progresso: %d%% (%u / %d bytes)\n", pct, (unsigned)totalGravado, contentLength);
          atualizarTelaOtaImediata(pct, "Baixando firmware...");
        }
      }
    } else {
      if (millis() - ultimoDadoMs > 15000UL) {
        Serial.println("[OTA][ERRO] Timeout de rede durante download do .bin!");
        Update.abort();
        mbedtls_sha256_free(&shaCtx);
        http.end();
        otaStatusTexto = "Erro: timeout download";
        return false;
      }
      delay(2);
    }
  }

  http.end();

  uint8_t shaRaw[32];
  mbedtls_sha256_finish(&shaCtx, shaRaw);
  mbedtls_sha256_free(&shaCtx);

  if (totalGravado != (size_t)contentLength) {
    Serial.printf("[OTA][ERRO] Download incompleto (%u / %d bytes)\n", (unsigned)totalGravado, contentLength);
    Update.abort();
    otaStatusTexto = "Erro: download cortado";
    return false;
  }

  atualizarTelaOtaImediata(100, "Validando SHA-256...");
  String shaCalculado = bytesParaHexMinusculo(shaRaw, 32);
  String shaEsperado = expectedSha256;
  shaEsperado.trim();
  shaEsperado.toLowerCase();

  Serial.printf("[OTA] SHA-256 esperado : %s\n", shaEsperado.c_str());
  Serial.printf("[OTA] SHA-256 calculado: %s\n", shaCalculado.c_str());

  if (shaEsperado.length() != 64 || shaCalculado != shaEsperado) {
    Serial.println("[OTA][ERRO] SHA-256 DIVERGENTE! Atualizacao abortada com seguranca.");
    Update.abort();
    otaStatusTexto = "Erro: SHA-256 invalido";
    return false;
  }

  if (!Update.end(true) || !Update.isFinished()) {
    Serial.printf("[OTA][ERRO] Update.end falhou: %s\n", Update.errorString());
    otaStatusTexto = "Erro ao finalizar OTA";
    return false;
  }

  return true;
}

void verificarEExecutarOta(bool forcado) {
  if (otaEmAndamento) return;

  if (WiFi.status() != WL_CONNECTED) {
    otaStatusTexto = "Sem Wi-Fi p/ OTA";
    Serial.println("[OTA] Ignorado: Wi-Fi STA desconectado.");
    if (forcado) {
      aplicarSentimento(SENT_TRISTE, "Sem Wi-Fi p/ OTA", true);
    }
    return;
  }

  if (!cfgOtaUrl.startsWith("https://")) {
    otaStatusTexto = "URL OTA invalida";
    Serial.println("[OTA][ERRO] Configure uma URL HTTPS valida para o manifesto OTA.");
    return;
  }

  otaEmAndamento = true;
  otaProgressoPct = 0;
  otaStatusTexto = "Checando versao...";
  aplicarSentimento(SENT_SURPRESO, "Checando OTA...", true);
  atualizarTelaOtaImediata(5, "Checando versao...");
  Serial.printf("[OTA] Consultando manifesto: %s\n", cfgOtaUrl.c_str());

  String manifestJson;
  bool modoRepoPrivadoApi = (cfgOtaToken.length() > 0 && cfgOtaUrl.indexOf("api.github.com/repos/") >= 0);

  if (modoRepoPrivadoApi) {
    String releaseJson;
    if (!baixarTextoHttps(cfgOtaUrl, cfgOtaToken, "application/vnd.github+json", releaseJson)) {
      otaEmAndamento = false;
      otaStatusTexto = "Falha API GitHub";
      aplicarSentimento(SENT_TRISTE, "Erro API GitHub", true);
      return;
    }
    String versionAssetApiUrl;
    if (!extrairAssetApiUrlGithub(releaseJson, "version.json", versionAssetApiUrl)) {
      otaEmAndamento = false;
      otaStatusTexto = "Sem version.json";
      Serial.println("[OTA][ERRO] Asset version.json nao encontrado na release privada.");
      aplicarSentimento(SENT_TRISTE, "Sem version.json", true);
      return;
    }
    String signedManifestUrl;
    if (!resolverUrlFinalAssetPrivado(versionAssetApiUrl, cfgOtaToken, signedManifestUrl) ||
        !baixarTextoHttps(signedManifestUrl, "", "*/*", manifestJson)) {
      otaEmAndamento = false;
      otaStatusTexto = "Falha baixar manifesto";
      aplicarSentimento(SENT_TRISTE, "Erro manifesto OTA", true);
      return;
    }
  } else {
    if (!baixarTextoHttps(cfgOtaUrl, "", "application/json", manifestJson)) {
      otaEmAndamento = false;
      otaStatusTexto = "Falha ao baixar JSON";
      aplicarSentimento(SENT_TRISTE, "Falha rede OTA", true);
      return;
    }
  }

  String remoteVer, binUrl, sha256Hex;
  long binSize = 0;

  if (!extrairCampoJsonString(manifestJson, "version", remoteVer) ||
      !extrairCampoJsonString(manifestJson, "bin_url", binUrl) ||
      !extrairCampoJsonString(manifestJson, "sha256", sha256Hex)) {
    otaEmAndamento = false;
    otaStatusTexto = "Manifesto JSON invalido";
    Serial.println("[OTA][ERRO] Campos obrigatorios ausentes em version.json (version/bin_url/sha256).");
    aplicarSentimento(SENT_TRISTE, "JSON OTA invalido", true);
    return;
  }
  extrairCampoJsonLong(manifestJson, "size", binSize);

  otaUltimaVersaoRemota = remoteVer;
  int cmp = compararSemver(remoteVer, MOCHI_FW_VERSION);
  Serial.printf("[OTA] Versao local: v%s | Versao remota: v%s (cmp=%d)\n",
                MOCHI_FW_VERSION, remoteVer.c_str(), cmp);

  if (cmp <= 0) {
    otaEmAndamento = false;
    otaStatusTexto = "Ja atualizado (v" MOCHI_FW_VERSION ")";
    Serial.println("[OTA] Nenhuma atualizacao mais nova disponivel.");
    if (forcado) {
      aplicarSentimento(SENT_FELIZ, "Ja na v" MOCHI_FW_VERSION "!", true);
    } else {
      aplicarSentimento(SENT_FELIZ, "Auto Pong ativo!", false);
    }
    return;
  }

  // Se for repositorio privado via API, resolve a URL assinada do asset mochi_ota.bin
  String downloadFinalUrl = binUrl;
  if (modoRepoPrivadoApi) {
    String releaseJson;
    String binAssetApiUrl;
    if (!baixarTextoHttps(cfgOtaUrl, cfgOtaToken, "application/vnd.github+json", releaseJson) ||
        !extrairAssetApiUrlGithub(releaseJson, "mochi_ota.bin", binAssetApiUrl) ||
        !resolverUrlFinalAssetPrivado(binAssetApiUrl, cfgOtaToken, downloadFinalUrl)) {
      otaEmAndamento = false;
      otaStatusTexto = "Erro URL asset privado";
      aplicarSentimento(SENT_TRISTE, "Erro asset privado", true);
      return;
    }
  }

  Serial.printf("[OTA] Nova versao encontrada! Iniciando atualizacao v%s -> v%s\n",
                MOCHI_FW_VERSION, remoteVer.c_str());
  atualizarTelaOtaImediata(10, "Iniciando OTA...");

  if (baixarEGravarBinarioOta(downloadFinalUrl, sha256Hex, binSize)) {
    prefs.begin("mochi_ota", false);
    prefs.putString("pending_ver", remoteVer);
    prefs.putUInt("boot_tries", 0);
    prefs.end();

    otaStatusTexto = "OTA OK! Reiniciando...";
    atualizarTelaOtaImediata(100, "OTA OK! Reiniciando");
    tocarSom(1319, 180);
    Serial.println("[OTA][SUCESSO] Atualizacao gravada e verificada! Reiniciando ESP32...");
    delay(1200);
    ESP.restart();
  } else {
    otaEmAndamento = false;
    aplicarSentimento(SENT_BRAVO, otaStatusTexto.c_str(), true);
  }
}

// ==================== PROTOCOLO SERIAL / WEB (TEXTO PURO) ====================
void processarComando(char* linha) {
  while (*linha == ' ' || *linha == '\r' || *linha == '\n') linha++;
  if (!*linha) return;

  if (strncmp(linha, "HB|", 3) == 0) {
    ultimoRemotoMs = millis();
    return;
  }
  if (strcmp(linha, "OTA|CHECK") == 0) {
    verificarEExecutarOta(true);
    return;
  }
  if (strcmp(linha, "MODE|AUTO") == 0) {
    modoRemoto = false;
    aplicarSentimento(SENT_FELIZ, "Modo autonomo!", true);
    return;
  }
  if (strcmp(linha, "MODE|REMOTE") == 0) {
    modoRemoto = true;
    ultimoRemotoMs = millis();
    aplicarSentimento(SENT_NEUTRO, "POCO conectado!", true);
    return;
  }
  if (strncmp(linha, "GAME|", 5) == 0) {
    float fbx, fby, fpy;
    int nsc, nbest, nep;
    if (sscanf(linha + 5, "%f,%f,%f,%d,%d,%d", &fbx, &fby, &fpy, &nsc, &nbest, &nep) >= 6) {
      modoRemoto = true;
      ultimoRemotoMs = millis();
      int nbx = (fbx <= 1.0f) ? (int)(fbx * SCREEN_WIDTH) : (int)fbx;
      int nby = (fby <= 1.0f) ? (EYES_ZONE_H + (int)(fby * (SCREEN_HEIGHT - EYES_ZONE_H))) : (int)fby;
      int npy = (fpy <= 1.0f) ? (EYES_ZONE_H + (int)(fpy * (SCREEN_HEIGHT - EYES_ZONE_H))) : (int)fpy;
      bx = constrain(nbx, 6, SCREEN_WIDTH - 4);
      by = constrain(nby, EYES_ZONE_H + 3, SCREEN_HEIGHT - 12);
      py = constrain(npy, EYES_ZONE_H + 3, SCREEN_HEIGHT - 12);
      score = nsc;
      bestScore = max(bestScore, nbest);
      ep = nep;
    }
    return;
  }

  char* pipe = strchr(linha, '|');
  if (pipe) {
    *pipe = '\0';
    modoRemoto = true;
    ultimoRemotoMs = millis();
    aplicarSentimento(parseSentimento(linha), pipe + 1, true);
  }
}

void lerSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (rxLen > 0) {
        rxBuf[rxLen] = '\0';
        processarComando(rxBuf);
        rxLen = 0;
      }
    } else if (rxLen + 1 < sizeof(rxBuf)) {
      rxBuf[rxLen++] = c;
    } else {
      rxLen = 0;
    }
  }
}

// ==================== PORTAL WEB EMBARCADO PARA O POCO (192.168.4.1) ====================
String escaparHtml(const String& s) {
  String out;
  out.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

void handleRoot() {
  String wifiStatus = (WiFi.status() == WL_CONNECTED)
      ? ("Conectado (" + WiFi.localIP().toString() + ")")
      : "Desconectado (apenas AP local)";

  String html;
  html.reserve(3400);
  html += F("<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>Mochi OTA & Controle</title>"
            "<style>"
            "body{font-family:system-ui,sans-serif;background:#0f1115;color:#eef2f7;margin:0;padding:16px}"
            ".card{background:#181c23;border:1px solid #2a313d;border-radius:12px;padding:14px;margin-bottom:14px}"
            "h2,h3{margin:0 0 10px 0;color:#6ee7b7}"
            "label{display:block;font-size:13px;color:#9ca3af;margin-top:8px}"
            "input{width:100%;box-sizing:border-box;padding:9px;margin-top:4px;border-radius:8px;"
            "border:1px solid #374151;background:#0b0d10;color:#fff;font-size:14px}"
            "button{padding:10px 14px;border:none;border-radius:8px;font-weight:600;cursor:pointer;margin:4px 4px 0 0}"
            ".btn-primary{background:#10b981;color:#06281e;width:100%;margin-top:12px}"
            ".btn-ota{background:#3b82f6;color:#fff;width:100%;margin-top:8px}"
            ".btn-mood{background:#262c36;color:#e5e7eb}"
            ".kv{font-size:13px;line-height:1.6;color:#cbd5e1}"
            "</style></head><body>");

  html += F("<div class='card'><h2>Mochi ESP32 - Painel POCO</h2><div class='kv'>");
  html += "<b>Firmware:</b> v" MOCHI_FW_VERSION " (particao: " + escaparHtml(particaoAtivaLabel) + ")<br>";
  html += "<b>Wi-Fi STA:</b> " + escaparHtml(wifiStatus) + "<br>";
  html += "<b>AP Local:</b> " + String(DEFAULT_AP_SSID) + " (" + WiFi.softAPIP().toString() + ")<br>";
  html += "<b>Status OTA:</b> " + escaparHtml(otaStatusTexto);
  html += F("</div></div>");

  html += F("<div class='card'><h3>Controle Rapido</h3>"
            "<input id='fala' placeholder='Digite uma fala...' value='Oi! Tudo certo pelo POCO!'>"
            "<div style='margin-top:8px'>"
            "<button class='btn-mood' onclick=\"sendCmd('FELIZ')\">FELIZ</button>"
            "<button class='btn-mood' onclick=\"sendCmd('SURPRESO')\">SURPRESO</button>"
            "<button class='btn-mood' onclick=\"sendCmd('APAIXONADO')\">APAIXONADO</button>"
            "<button class='btn-mood' onclick=\"sendCmd('SONOLENTO')\">SONOLENTO</button>"
            "<button class='btn-mood' onclick=\"sendCmd('BRAVO')\">BRAVO</button>"
            "<button class='btn-mood' onclick=\"fetch('/cmd?c=MODE|AUTO')\">Auto Pong</button>"
            "</div></div>");

  html += F("<div class='card'><h3>Configuracao Wi-Fi & OTA Nuvem</h3>"
            "<form method='POST' action='/save'>"
            "<label>SSID Wi-Fi / Hotspot do POCO</label>"
            "<input name='ssid' value='");
  html += escaparHtml(cfgWifiSsid);
  html += F("'><label>Senha do Wi-Fi</label>"
            "<input name='pass' type='password' value='");
  html += escaparHtml(cfgWifiPass);
  html += F("'><label>URL do Manifesto OTA (version.json)</label>"
            "<input name='url' value='");
  html += escaparHtml(cfgOtaUrl);
  html += F("'><label>GitHub Token (apenas se repo for privado)</label>"
            "<input name='token' type='password' value='");
  html += escaparHtml(cfgOtaToken);
  html += F("'><label>Intervalo Auto-OTA (minutos)</label>"
            "<input name='min' type='number' min='1' max='1440' value='");
  html += String(cfgOtaIntervalMin);
  html += F("'><label><input type='checkbox' name='auto' value='1' style='width:auto' ");
  if (cfgAutoOta) html += F("checked");
  html += F("> Verificar OTA automaticamente</label>"
            "<button class='btn-primary' type='submit'>Salvar na Flash (NVS)</button>"
            "</form>"
            "<form method='POST' action='/ota/check'>"
            "<button class='btn-ota' type='submit'>Verificar e Atualizar OTA Agora</button>"
            "</form></div>");

  html += F("<script>function sendCmd(m){const f=document.getElementById('fala').value||'OK';"
            "fetch('/cmd?c='+encodeURIComponent(m+'|'+f));}</script></body></html>");

  server.send(200, "text/html", html);
}

void handleSaveConfig() {
  if (server.hasArg("ssid")) cfgWifiSsid = server.arg("ssid");
  if (server.hasArg("pass")) cfgWifiPass = server.arg("pass");
  if (server.hasArg("url"))  cfgOtaUrl   = server.arg("url");
  if (server.hasArg("token")) cfgOtaToken = server.arg("token");
  if (server.hasArg("min")) {
    long m = server.arg("min").toInt();
    cfgOtaIntervalMin = (m >= 1 && m <= 1440) ? (uint32_t)m : DEFAULT_OTA_MIN;
  }
  cfgAutoOta = server.hasArg("auto");

  cfgWifiSsid.trim();
  cfgOtaUrl.trim();
  cfgOtaToken.trim();
  salvarConfiguracoesNvs();

  WiFi.disconnect();
  if (cfgWifiSsid.length() > 0 && cfgWifiSsid != "SEU_WIFI_OU_HOTSPOT_POCO") {
    WiFi.begin(cfgWifiSsid.c_str(), cfgWifiPass.c_str());
  }

  server.sendHeader("Location", "/");
  server.send(303, "text/plain", "Configuracao salva!");
}

void handleOtaCheckPost() {
  server.send(200, "text/html",
              "<!doctype html><meta charset='utf-8'><body style='background:#0f1115;color:#fff;font-family:sans-serif;padding:20px'>"
              "<h3>Verificando OTA no GitHub...</h3><p>Acompanhe na tela OLED do Mochi. Se houver nova versao, ele baixara, validara SHA-256 e reiniciara sozinho.</p>"
              "<a href='/' style='color:#6ee7b7'>Voltar ao painel</a></body>");
  delay(200);
  verificarEExecutarOta(true);
}

void handleCmd() {
  if (server.hasArg("c")) {
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", server.arg("c").c_str());
    processarComando(buf);
  }
  server.send(200, "text/plain", "OK");
}

void handleStatusJson() {
  String j = "{";
  j += "\"version\":\"" MOCHI_FW_VERSION "\",";
  j += "\"partition\":\"" + particaoAtivaLabel + "\",";
  j += "\"wifi_connected\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
  j += "\"sta_ip\":\"" + WiFi.localIP().toString() + "\",";
  j += "\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\",";
  j += "\"ota_status\":\"" + otaStatusTexto + "\",";
  j += "\"free_heap\":" + String(ESP.getFreeHeap());
  j += "}";
  server.send(200, "application/json", j);
}

// ==================== SETUP E LOOP ====================
void setup() {
  Serial.begin(115200);
  delay(150);
  Serial.println("\n=== INICIANDO MOCHI ESP32 AUTONOMO + OTA ===");

  buzzerInit();
  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_AMARELO, OUTPUT);
  pinMode(PIN_LED_VERMELHO, OUTPUT);
  pinMode(PIN_BOTAO, INPUT_PULLUP);

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(100000UL);

  oledOk = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (oledOk) {
    display.setRotation(OLED_ROTATION);
    display.clearDisplay();
    roboEyes.begin(SCREEN_WIDTH, EYES_ZONE_H, FPS_TARGET);
    roboEyes.setDisplayColors(SSD1306_BLACK, SSD1306_WHITE);
  } else {
    Serial.println("[ERRO] OLED SSD1306 nao encontrado em 0x3C (D21/D22)!");
  }

  carregarConfiguracoesNvs();
  validarPosBootERollback();

  // Modo duplo: AP local (POCO) + STA (Internet para OTA no GitHub)
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(DEFAULT_AP_SSID, DEFAULT_AP_PASS);
  Serial.printf("[WIFI] AP ativo: %s | IP: %s\n", DEFAULT_AP_SSID, WiFi.softAPIP().toString().c_str());

  if (cfgWifiSsid.length() > 0 && cfgWifiSsid != "SEU_WIFI_OU_HOTSPOT_POCO") {
    WiFi.begin(cfgWifiSsid.c_str(), cfgWifiPass.c_str());
    Serial.printf("[WIFI] Conectando em %s...\n", cfgWifiSsid.c_str());
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSaveConfig);
  server.on("/ota/check", HTTP_POST, handleOtaCheckPost);
  server.on("/cmd", HTTP_GET, handleCmd);
  server.on("/status", HTTP_GET, handleStatusJson);
  server.begin();

  aplicarSentimento(SENT_FELIZ, "Mochi v" MOCHI_FW_VERSION " OK!", true);
  Serial.printf("STATUS|AUTONOMO|%lu\n", millis());
}

void loop() {
  uint32_t agora = millis();

  server.handleClient();
  lerSerial();
  atualizarBuzzer(agora);

  // Reconexao Wi-Fi STA nao bloqueante a cada 15s
  if (cfgWifiSsid.length() > 0 && cfgWifiSsid != "SEU_WIFI_OU_HOTSPOT_POCO") {
    if (WiFi.status() != WL_CONNECTED && (agora - ultimoWifiTentativaMs >= 15000UL)) {
      ultimoWifiTentativaMs = agora;
      WiFi.disconnect();
      WiFi.begin(cfgWifiSsid.c_str(), cfgWifiPass.c_str());
    }
  }

  // Checagem automatica de OTA (primeira 12s apos conectar e depois no intervalo configurado)
  if (cfgAutoOta && WiFi.status() == WL_CONNECTED) {
    uint32_t intervaloMs = cfgOtaIntervalMin * 60000UL;
    if ((ultimoOtaCheckMs == 0 && agora >= 12000UL) ||
        (ultimoOtaCheckMs > 0 && (agora - ultimoOtaCheckMs >= intervaloMs))) {
      ultimoOtaCheckMs = agora;
      verificarEExecutarOta(false);
    }
  }

  // Leitura do botao D0 (clique curto = carinho | segurar 3s = forca OTA)
  bool leituraBtn = digitalRead(PIN_BOTAO);
  if (leituraBtn != ultimoBtn) {
    debounceMs = agora;
    ultimoBtn = leituraBtn;
  }
  if ((agora - debounceMs) >= 50UL) {
    if (leituraBtn == LOW) {
      if (!btnCurtoDisparado) {
        btnCurtoDisparado = true;
        btnLongoDisparado = false;
        btnPressionadoDesdeMs = agora;
        Serial.printf("EVT|BTN_PRESS|%lu\n", agora);
        aplicarSentimento(SENT_SURPRESO, "Carinho! +1 ponto", true);
        score++;
        if (score > bestScore) bestScore = score;
      } else if (!btnLongoDisparado && (agora - btnPressionadoDesdeMs >= BTN_OTA_HOLD_MS)) {
        btnLongoDisparado = true;
        Serial.println("[BOTAO] Pressao longa (3s) -> Disparando OTA manual!");
        verificarEExecutarOta(true);
      }
    } else {
      btnCurtoDisparado = false;
      btnLongoDisparado = false;
    }
  }

  // Retorno automatico ao Pong local se controle remoto ficar ocioso
  if (modoRemoto && (agora - ultimoRemotoMs > REMOTE_TIMEOUT_MS)) {
    modoRemoto = false;
    aplicarSentimento(SENT_FELIZ, "Voltei ao Auto Pong", false);
  }

  if (agora - ultimoStatusMs >= 3000UL) {
    ultimoStatusMs = agora;
    Serial.printf("STATUS|%s|%lu\n", modoRemoto ? "REMOTE" : "AUTONOMO", agora);
  }

  atualizarLeds(agora);

  if (agora - ultimoFrameMs >= (1000UL / FPS_TARGET)) {
    ultimoFrameMs = agora;
    if (!modoRemoto) {
      passoJogoAutonomo();
    }
    renderizarFrameOled();
  }
}
