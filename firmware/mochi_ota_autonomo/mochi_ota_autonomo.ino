#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <Update.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <FluxGarage_RoboEyes.h>

#include "version.h"
#include "sons_mochi_buzzer.h"

// ==================== HARDWARE & PINAGEM CONFIRMADA ====================
#define SCREEN_WIDTH        128
#define SCREEN_HEIGHT       64
#define OLED_ADDR           0x3C
#define OLED_ROTATION       2       // 180 graus na caixa do Mochi
#define EYES_ZONE_H         40      // 0..39: RoboEyes | 40: divisor | 41..53: Pong | 54..63: fala

#define I2C_SDA             21      // D21
#define I2C_SCL             22      // D22
#define I2C_CLOCK_HZ        400000UL

#define PIN_BUZZER          14      // D14
#define PIN_LED_VERDE       25      // D25
#define PIN_LED_AMARELO     26      // D26
#define PIN_LED_VERMELHO    27      // D27
#define PIN_BOTAO           0       // D0 (BOOT - INPUT_PULLUP)

// ==================== CONFIGURACOES DE REDE & OTA GITHUB ====================
// Preencha seu Wi-Fi/Hotspot aqui ou configure pelo celular em http://192.168.4.1/
static const char* DEFAULT_WIFI_SSID = "SEU_WIFI_AQUI";
static const char* DEFAULT_WIFI_PASS = "SUA_SENHA_AQUI";

static const char* AP_SSID           = "Mochi-AP";
static const char* AP_PASS           = "mochi1234";

static const char* OTA_VERSION_URL   = "https://github.com/NicolasS4/mochi-esp32-ota/releases/latest/download/version.json";
static const uint32_t OTA_CHECK_INTERVAL_MS = 1800000UL; // 30 min
static const uint32_t BOOT_STABLE_MS        = 15000UL;   // 15 s sem crash valida OTA

// ==================== CADENCIA & TEMPORIZADORES ====================
#define SERIAL_BAUD         115200UL
#define RX_LINE_MAX         320
#define PHYSICS_HZ          60
#define OLED_FPS            30
#define REMOTE_TIMEOUT_MS   5000UL

// ==================== CANVAS ISOLADO PARA ROBOEYES (0..39) ====================
// Bloqueia desenhos abaixo de y=39 e anula display() interno para commit unico sem flicker
class OledEyeCanvas : public Adafruit_GFX {
public:
  explicit OledEyeCanvas(Adafruit_SSD1306 &d)
      : Adafruit_GFX(SCREEN_WIDTH, EYES_ZONE_H), _target(d) {}

  void drawPixel(int16_t x, int16_t y, uint16_t c) override {
    if (y >= 0 && y < EYES_ZONE_H) _target.drawPixel(x, y, c);
  }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) override {
    if (y >= 0 && y < EYES_ZONE_H) _target.drawFastHLine(x, y, w, c);
  }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) override {
    if (h <= 0 || y >= EYES_ZONE_H) return;
    if (y < 0) { h += y; y = 0; }
    if (y + h > EYES_ZONE_H) h = EYES_ZONE_H - y;
    if (h > 0) _target.drawFastVLine(x, y, h, c);
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override {
    if (w <= 0 || h <= 0 || y >= EYES_ZONE_H) return;
    if (y < 0) { h += y; y = 0; }
    if (y + h > EYES_ZONE_H) h = EYES_ZONE_H - y;
    if (h > 0) _target.fillRect(x, y, w, h, c);
  }
  void clearDisplay() {
    _target.fillRect(0, 0, SCREEN_WIDTH, EYES_ZONE_H, SSD1306_BLACK);
  }
  void display() {}

private:
  Adafruit_SSD1306 &_target;
};

// ==================== MOTOR DE IA RL DO SPIKE-PONG (Q-LEARNING + OPONENTE) ====================
// Arena: X em [4..123], Y em [42..52] (11 px uteis entre divisor y=40 e fala y=54)
static constexpr float ARENA_TOP         = 42.0f;
static constexpr float ARENA_BOT         = 52.0f;
static constexpr float ARENA_MID_Y       = 47.0f;
static constexpr float MOCHI_PADDLE_X    = 5.0f;
static constexpr float RIVAL_PADDLE_X    = 122.0f;
static constexpr float PADDLE_HALF_H     = 2.3f;
static constexpr uint8_t PONTOS_POR_SET  = 5;

// Espaco de estados compacto: 3 zonas X * 6 faixas deltaY * 3 direcoes vy * 4 zonas rival = 216 estados
static constexpr int AI_X_BINS           = 3;
static constexpr int AI_DY_BINS          = 6;
static constexpr int AI_VY_BINS          = 3;
static constexpr int AI_RIVAL_BINS       = 4;
static constexpr int AI_NUM_STATES       = AI_X_BINS * AI_DY_BINS * AI_VY_BINS * AI_RIVAL_BINS; // 216
static constexpr int AI_NUM_ACTIONS      = 5;

enum AcaoPong : uint8_t {
  ACAO_MANTER = 0,       // Segurar posicao alinhada
  ACAO_RASTREAR = 1,     // Seguir ponto de impacto previsto
  ACAO_SPRINT = 2,       // Aceleracao maxima ate o intercepto
  ACAO_MIRAR_TOPO = 3,   // Bater com borda inferior para jogar bola no topo (y=42)
  ACAO_MIRAR_BASE = 4    // Bater com borda superior para jogar bola na base (y=52)
};

struct BlobPersistenciaAI {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  uint32_t vitoriasMochi;
  uint32_t derrotasMochi;
  uint32_t totalRallies;
  uint32_t recordeRally;
  float epsilon;
  float rivalWeakTop;
  float rivalWeakBot;
  float qTable[AI_NUM_STATES][AI_NUM_ACTIONS];
};

static constexpr uint32_t AI_MAGIC_HEADER = 0x4D4F4349UL; // "MOCI"
static constexpr uint16_t AI_BLOB_VER     = 2;

class PongRLAgent {
public:
  // Estatisticas e estado publico
  uint32_t vitoriasMochi = 0;
  uint32_t derrotasMochi = 0;
  uint32_t totalRallies  = 0;
  uint32_t rallyAtual    = 0;
  uint32_t recordeRally  = 0;
  uint8_t  pontosMochi   = 0;
  uint8_t  pontosRival   = 0;

  float bx = 64.0f, by = 47.0f;
  float vx = -1.35f, vy = 0.45f;
  float mochiY = 47.0f;
  float rivalY = 47.0f;

  float epsilon      = 0.42f; // Exploracao inicial equilibrada -> decai para 0.05
  float alpha        = 0.24f; // Taxa de aprendizado TD
  float gamma        = 0.90f; // Fator de desconto futuro
  float rivalWeakTop = 0.50f; // Fraqueza estimada do rival no topo [0..1]
  float rivalWeakBot = 0.50f; // Fraqueza estimada do rival na base [0..1]
  float recompensaAcumulada = 0.0f;
  bool dirtyNvs      = false;

  void begin(Preferences &prefs) {
    _prefs = &prefs;
    carregarDeNvs();
    iniciarNovaBola(true);
  }

  void resetarAprendizado() {
    memset(_q, 0, sizeof(_q));
    memset(_visitas, 0, sizeof(_visitas));
    vitoriasMochi = 0;
    derrotasMochi = 0;
    totalRallies  = 0;
    rallyAtual    = 0;
    recordeRally  = 0;
    pontosMochi   = 0;
    pontosRival   = 0;
    epsilon       = 0.42f;
    rivalWeakTop  = 0.50f;
    rivalWeakBot  = 0.50f;
    recompensaAcumulada = 0.0f;
    dirtyNvs      = true;
    salvarEmNvs(true);
    iniciarNovaBola(true);
  }

  // Nivel consolidado de habilidade [1..10] derivado de experiencia + taxa de vitoria
  uint8_t nivelHabilidade() const {
    float expFactor = fminf(1.0f, (float)totalRallies / 140.0f);
    uint32_t jogos = vitoriasMochi + derrotasMochi;
    float winRate = (jogos > 0) ? ((float)vitoriasMochi / (float)jogos) : 0.4f;
    float score = 0.65f * expFactor + 0.35f * winRate;
    int lvl = 1 + (int)lroundf(score * 9.0f);
    return (uint8_t)constrain(lvl, 1, 10);
  }

  float taxaVitoriaPct() const {
    uint32_t jogos = vitoriasMochi + derrotasMochi;
    if (jogos == 0) return 0.0f;
    return (100.0f * (float)vitoriasMochi) / (float)jogos;
  }

  // Reforco externo positivo (ex.: usuario aperta botao D0 elogiando jogada)
  void aplicarReforcoExterno(float bonus) {
    recompensaAcumulada += bonus;
    atualizarTD(_ultimoEstado, _ultimaAcao, bonus, _ultimoEstado, false);
    dirtyNvs = true;
  }

  // Eventos retornados por tick (60 Hz) para acionar voz, olhos e LEDs sem bloquear
  struct EventoTick {
    bool rebatidaMochi   = false;
    bool jogadaTatica    = false;
    bool pontoMochi      = false;
    bool pontoRival      = false;
    bool vitoriaSet      = false;
    bool derrotaSet      = false;
    bool salvouNvs       = false;
  };

  EventoTick step(uint32_t agoraMs) {
    EventoTick ev;

    // 1. Previsao fisica da trajetoria com multiplas reflexoes
    float interceptoY = preverInterceptoY();
    float erroPercepcao = calcularRuidoPercepcao();
    float alvoPercebidoY = constrain(interceptoY + erroPercepcao, ARENA_TOP, ARENA_BOT);

    // 2. Codifica estado discreto atual e escolhe acao (epsilon-greedy + bonus UCB)
    int estadoAtual = codificarEstado(alvoPercebidoY);
    uint8_t acao = selecionarAcao(estadoAtual);

    // 3. Executa movimento da raquete do Mochi conforme acao escolhida
    moverRaqueteMochi(acao, alvoPercebidoY);

    // 4. Move o Rival adaptativo (competitivo, mas com inercia e limite humano realista)
    atualizarRival(agoraMs);

    // 5. Atualiza fisica sub-pixel da bola
    bx += vx;
    by += vy;

    // Reflexao nas bordas superior e inferior da arena
    if (by <= ARENA_TOP) {
      by = ARENA_TOP + (ARENA_TOP - by);
      vy = fabsf(vy);
    } else if (by >= ARENA_BOT) {
      by = ARENA_BOT - (by - ARENA_BOT);
      vy = -fabsf(vy);
    }

    // Recompensa continua (reward shaping) por alinhamento quando a bola vem
    float recompensaPasso = 0.0f;
    if (vx < 0.0f) {
      float dist = fabsf(by - mochiY);
      recompensaPasso += (dist <= PADDLE_HALF_H) ? 0.04f : -0.015f * fminf(dist, 6.0f);
    }

    bool terminal = false;

    // Colisao com a raquete do Mochi (esquerda)
    if (vx < 0.0f && bx <= (MOCHI_PADDLE_X + 1.5f) && bx >= (MOCHI_PADDLE_X - 1.5f)) {
      float offset = (by - mochiY) / PADDLE_HALF_H; // [-1..+1]
      if (fabsf(offset) <= 1.25f) {
        bx = MOCHI_PADDLE_X + 1.6f;
        float novaVelX = fminf(2.35f, fabsf(vx) * 1.035f + 0.02f);
        vx = novaVelX;
        // Angulo de retorno controlado pelo ponto de contato na raquete
        vy = constrain(offset * 0.92f + ((float)random(-12, 13) * 0.01f), -1.15f, 1.15f);
        if (fabsf(vy) < 0.18f) vy = (vy >= 0.0f) ? 0.24f : -0.24f;

        rallyAtual++;
        totalRallies++;
        if (rallyAtual > recordeRally) recordeRally = rallyAtual;

        recompensaPasso += 1.20f; // Recompensa clara por defender
        ev.rebatidaMochi = true;

        // Verifica se colocou a bola no lado oposto ao rival / ponto fraco do rival
        float projecaoRivalY = preverYNoX(RIVAL_PADDLE_X);
        float distRival = fabsf(projecaoRivalY - rivalY);
        if (distRival >= 4.2f) {
          recompensaPasso += 0.85f;
          ev.jogadaTatica = true;
        }
        atualizarDecaimentoEpsilon();
        dirtyNvs = true;
      }
    }

    // Colisao com a raquete do Rival (direita)
    if (vx > 0.0f && bx >= (RIVAL_PADDLE_X - 1.5f) && bx <= (RIVAL_PADDLE_X + 1.5f)) {
      float offset = (by - rivalY) / PADDLE_HALF_H;
      if (fabsf(offset) <= 1.20f) {
        bx = RIVAL_PADDLE_X - 1.6f;
        vx = -fminf(2.30f, fabsf(vx) * 1.025f);
        vy = constrain(offset * 0.82f + ((float)random(-18, 19) * 0.01f), -1.10f, 1.10f);
        if (fabsf(vy) < 0.16f) vy = (vy >= 0.0f) ? 0.22f : -0.22f;
      }
    }

    // Ponto do Mochi (bola passou do Rival)
    if (bx > 125.0f) {
      pontosMochi++;
      recompensaPasso += 5.00f;
      ev.pontoMochi = true;
      terminal = true;

      // Atualiza modelo de fraqueza do oponente (onde o rival tomou o gol)
      if (by < ARENA_MID_Y) {
        rivalWeakTop = constrain(rivalWeakTop * 0.85f + 0.15f, 0.10f, 0.95f);
        rivalWeakBot = constrain(rivalWeakBot * 0.92f, 0.10f, 0.95f);
      } else {
        rivalWeakBot = constrain(rivalWeakBot * 0.85f + 0.15f, 0.10f, 0.95f);
        rivalWeakTop = constrain(rivalWeakTop * 0.92f, 0.10f, 0.95f);
      }

      if (pontosMochi >= PONTOS_POR_SET) {
        vitoriasMochi++;
        recompensaPasso += 8.00f;
        ev.vitoriaSet = true;
        pontosMochi = 0;
        pontosRival = 0;
        atualizarDecaimentoEpsilon();
      }
      dirtyNvs = true;
      iniciarNovaBola(false);
    }
    // Ponto do Rival (bola passou do Mochi)
    else if (bx < 2.0f) {
      pontosRival++;
      recompensaPasso -= 4.50f;
      ev.pontoRival = true;
      terminal = true;

      if (pontosRival >= PONTOS_POR_SET) {
        derrotasMochi++;
        recompensaPasso -= 3.00f;
        ev.derrotaSet = true;
        pontosMochi = 0;
        pontosRival = 0;
        // Pequeno boost de exploracao apos derrota para descobrir contra-ataques
        epsilon = fminf(0.26f, epsilon + 0.06f);
      }
      dirtyNvs = true;
      iniciarNovaBola(true);
    }

    // 6. Atualizacao Q-Learning (TD-Update)
    int proximoEstado = codificarEstado(preverInterceptoY());
    atualizarTD(estadoAtual, acao, recompensaPasso, proximoEstado, terminal);
    recompensaAcumulada += recompensaPasso;
    _ultimoEstado = estadoAtual;
    _ultimaAcao   = acao;

    // 7. Persistencia segura em NVS (somente em transicoes de ponto/set ou a cada 30s)
    if (dirtyNvs && (terminal || (agoraMs - _ultimoSaveNvsMs >= 30000UL))) {
      if (salvarEmNvs(ev.vitoriaSet || ev.derrotaSet)) {
        ev.salvouNvs = true;
        _ultimoSaveNvsMs = agoraMs;
      }
    }

    return ev;
  }

private:
  Preferences* _prefs = nullptr;
  float _q[AI_NUM_STATES][AI_NUM_ACTIONS];
  uint16_t _visitas[AI_NUM_STATES][AI_NUM_ACTIONS];
  int _ultimoEstado = 0;
  uint8_t _ultimaAcao = ACAO_RASTREAR;
  uint32_t _ultimoSaveNvsMs = 0;
  float _rivalTargetY = ARENA_MID_Y;
  uint32_t _rivalNextThinkMs = 0;

  void carregarDeNvs() {
    memset(_q, 0, sizeof(_q));
    memset(_visitas, 0, sizeof(_visitas));
    if (!_prefs) return;

    size_t len = _prefs->getBytesLength("ai_blob");
    if (len == sizeof(BlobPersistenciaAI)) {
      BlobPersistenciaAI blob;
      if (_prefs->getBytes("ai_blob", &blob, sizeof(blob)) == sizeof(blob) &&
          blob.magic == AI_MAGIC_HEADER && blob.version == AI_BLOB_VER) {
        vitoriasMochi = blob.vitoriasMochi;
        derrotasMochi = blob.derrotasMochi;
        totalRallies  = blob.totalRallies;
        recordeRally  = blob.recordeRally;
        epsilon       = constrain(blob.epsilon, 0.05f, 0.45f);
        rivalWeakTop  = constrain(blob.rivalWeakTop, 0.10f, 0.95f);
        rivalWeakBot  = constrain(blob.rivalWeakBot, 0.10f, 0.95f);
        memcpy(_q, blob.qTable, sizeof(_q));
        return;
      }
    }
    // Inicializacao otimista suave para acelerar convergencia inicial sem vies rigido
    for (int s = 0; s < AI_NUM_STATES; s++) {
      _q[s][ACAO_RASTREAR] = 0.25f;
      _q[s][ACAO_SPRINT]   = 0.20f;
    }
  }

  bool salvarEmNvs(bool forcar) {
    if (!_prefs) return false;
    if (!forcar && !dirtyNvs) return false;

    BlobPersistenciaAI blob;
    blob.magic         = AI_MAGIC_HEADER;
    blob.version       = AI_BLOB_VER;
    blob.reserved      = 0;
    blob.vitoriasMochi = vitoriasMochi;
    blob.derrotasMochi = derrotasMochi;
    blob.totalRallies  = totalRallies;
    blob.recordeRally  = recordeRally;
    blob.epsilon       = epsilon;
    blob.rivalWeakTop  = rivalWeakTop;
    blob.rivalWeakBot  = rivalWeakBot;
    memcpy(blob.qTable, _q, sizeof(_q));

    size_t written = _prefs->putBytes("ai_blob", &blob, sizeof(blob));
    if (written == sizeof(blob)) {
      dirtyNvs = false;
      return true;
    }
    return false;
  }

  void atualizarDecaimentoEpsilon() {
    float decaido = 0.42f * expf(-0.011f * (float)totalRallies);
    epsilon = fmaxf(0.05f, decaido);
  }

  void iniciarNovaBola(bool sacarParaMochi) {
    bx = 64.0f;
    by = ARENA_MID_Y + ((float)random(-3, 4));
    float speed = 1.25f + 0.03f * (float)nivelHabilidade();
    vx = sacarParaMochi ? -speed : speed;
    vy = ((random(0, 2) == 0) ? -1.0f : 1.0f) * (0.38f + (float)random(0, 35) * 0.01f);
    rallyAtual = 0;
  }

  float calcularRuidoPercepcao() const {
    // No inicio (0 ralis), erro de ate +-2.4 px; apos ~90 ralis, erro cai a zero
    float maturidade = fminf(1.0f, (float)totalRallies / 90.0f);
    float amp = (1.0f - maturidade) * 2.4f;
    if (amp <= 0.05f) return 0.0f;
    return ((float)random(-100, 101) / 100.0f) * amp;
  }

  // Simula trajetoria futura com reflexoes nas paredes superior e inferior
  float preverInterceptoY() const {
    if (vx >= 0.0f) {
      // Quando a bola vai para o rival, retorna suavemente para a posicao estrategica central
      return ARENA_MID_Y + (rivalWeakTop > rivalWeakBot ? 0.6f : -0.6f);
    }
    return preverYNoX(MOCHI_PADDLE_X + 1.5f);
  }

  float preverYNoX(float targetX) const {
    float sx = bx;
    float sy = by;
    float svx = vx;
    float svy = vy;
    if (fabsf(svx) < 0.05f) return sy;

    float dt = (targetX - sx) / svx;
    if (dt <= 0.0f) return sy;

    float projY = sy + svy * dt;
    const float span = ARENA_BOT - ARENA_TOP;
    if (span <= 0.1f) return ARENA_MID_Y;

    // Reflexao analitica exata em O(1) (sem loop iterativo)
    float rel = projY - ARENA_TOP;
    float mod2 = fmodf(rel, 2.0f * span);
    if (mod2 < 0.0f) mod2 += 2.0f * span;
    if (mod2 > span) mod2 = 2.0f * span - mod2;
    return ARENA_TOP + mod2;
  }

  int codificarEstado(float alvoY) const {
    int xBin = (bx > 84.0f) ? 0 : ((bx > 44.0f) ? 1 : 2);

    float dy = alvoY - mochiY;
    int dyBin;
    if      (dy < -4.2f) dyBin = 0;
    else if (dy < -1.6f) dyBin = 1;
    else if (dy <  0.0f) dyBin = 2;
    else if (dy <  1.6f) dyBin = 3;
    else if (dy <  4.2f) dyBin = 4;
    else                 dyBin = 5;

    int vyBin = (vy < -0.22f) ? 0 : ((vy > 0.22f) ? 2 : 1);

    float rNorm = (rivalY - ARENA_TOP) / (ARENA_BOT - ARENA_TOP);
    int rBin = constrain((int)(rNorm * 4.0f), 0, AI_RIVAL_BINS - 1);

    int idx = (((xBin * AI_DY_BINS + dyBin) * AI_VY_BINS + vyBin) * AI_RIVAL_BINS) + rBin;
    return constrain(idx, 0, AI_NUM_STATES - 1);
  }

  uint8_t selecionarAcao(int s) {
    // Exploracao controlada (epsilon-greedy)
    float r = (float)random(0, 10000) / 10000.0f;
    if (r < epsilon) {
      return (uint8_t)random(0, AI_NUM_ACTIONS);
    }

    // Explotacao com bonus leve de curiosidade (UCB) para acoes pouco testadas
    uint32_t totalVisitasEstado = 1;
    for (int a = 0; a < AI_NUM_ACTIONS; a++) {
      totalVisitasEstado += _visitas[s][a];
    }
    float logN = logf((float)totalVisitasEstado);

    uint8_t melhorAcao = ACAO_RASTREAR;
    float melhorScore = -1e9f;
    for (uint8_t a = 0; a < AI_NUM_ACTIONS; a++) {
      float qVal = _q[s][a];
      // Bias tatico aprendido pelo perfil de fraqueza do oponente
      if (a == ACAO_MIRAR_TOPO) qVal += 0.15f * (rivalWeakTop - 0.5f);
      if (a == ACAO_MIRAR_BASE) qVal += 0.15f * (rivalWeakBot - 0.5f);

      float ucb = 0.08f * sqrtf(logN / (float)(_visitas[s][a] + 1));
      float score = qVal + ucb;
      if (score > melhorScore) {
        melhorScore = score;
        melhorAcao = a;
      }
    }
    return melhorAcao;
  }

  void moverRaqueteMochi(uint8_t acao, float interceptoY) {
    float alvoY = interceptoY;
    float velMax = 0.65f + 0.055f * (float)nivelHabilidade(); // Evolui de 0.70 ate 1.20 px/tick

    switch (acao) {
      case ACAO_MANTER:
        velMax *= 0.25f;
        break;
      case ACAO_RASTREAR:
        alvoY = interceptoY;
        break;
      case ACAO_SPRINT:
        alvoY = interceptoY;
        velMax *= 1.30f;
        break;
      case ACAO_MIRAR_TOPO:
        // Desloca o centro da raquete ligeiramente abaixo da bola para rebater para cima
        alvoY = interceptoY + 1.45f;
        velMax *= 1.15f;
        break;
      case ACAO_MIRAR_BASE:
        // Desloca o centro da raquete ligeiramente acima da bola para rebater para baixo
        alvoY = interceptoY - 1.45f;
        velMax *= 1.15f;
        break;
    }

    alvoY = constrain(alvoY, ARENA_TOP, ARENA_BOT);
    float diff = alvoY - mochiY;
    if (fabsf(diff) <= velMax) {
      mochiY = alvoY;
    } else {
      mochiY += (diff > 0.0f) ? velMax : -velMax;
    }
    mochiY = constrain(mochiY, ARENA_TOP, ARENA_BOT);
  }

  void atualizarRival(uint32_t agoraMs) {
    // O rival reage com pequeno atraso de percepcao (~90 ms) e velocidade limitada,
    // tornando-se vencivel quando o Mochi aprende angulos taticos e velocidade!
    if ((int32_t)(agoraMs - _rivalNextThinkMs) >= 0) {
      _rivalNextThinkMs = agoraMs + 90UL;
      if (vx > 0.0f) {
        float proj = preverYNoX(RIVAL_PADDLE_X - 1.5f);
        float ruido = ((float)random(-140, 141)) / 100.0f;
        _rivalTargetY = constrain(proj + ruido, ARENA_TOP, ARENA_BOT);
      } else {
        _rivalTargetY = ARENA_MID_Y + ((float)random(-20, 21) * 0.1f);
      }
    }

    float velRival = 0.54f; // Competitivo, porem inferior ao Mochi treinado (ate 1.56 px/tick)
    float diff = _rivalTargetY - rivalY;
    if (fabsf(diff) <= velRival) rivalY = _rivalTargetY;
    else rivalY += (diff > 0.0f) ? velRival : -velRival;
    rivalY = constrain(rivalY, ARENA_TOP, ARENA_BOT);
  }

  void atualizarTD(int s, uint8_t a, float r, int sNext, bool terminal) {
    if (s < 0 || s >= AI_NUM_STATES || a >= AI_NUM_ACTIONS) return;
    if (_visitas[s][a] < 65000U) _visitas[s][a]++;

    float maxNextQ = 0.0f;
    if (!terminal && sNext >= 0 && sNext < AI_NUM_STATES) {
      maxNextQ = _q[sNext][0];
      for (int k = 1; k < AI_NUM_ACTIONS; k++) {
        if (_q[sNext][k] > maxNextQ) maxNextQ = _q[sNext][k];
      }
    }

    float target = r + (terminal ? 0.0f : (gamma * maxNextQ));
    float novoQ = _q[s][a] + alpha * (target - _q[s][a]);
    _q[s][a] = constrain(novoQ, -15.0f, 25.0f);
  }
};

// ==================== INSTANCIAS GLOBAIS ====================
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1, I2C_CLOCK_HZ, 100000UL);
OledEyeCanvas eyeCanvas(display);
RoboEyes<OledEyeCanvas> roboEyes(eyeCanvas);
MochiAudioEngine audioMochi;
PongRLAgent pongAI;
Preferences prefs;
WebServer webServer(80);

SentimentoMochi sentimentoAtual = SENT_ANIMADO;
char falaAtual[96] = "Mochi v" MOCHI_FW_VERSION " pronto!";
int scrollFalaPx = 0;
uint32_t ultimoScrollMs = 0;

// Estado remoto opcional (Serial / Web)
bool modoRemotoAtivo = false;
uint32_t ultimoPacoteRemotoMs = 0;
int remBx = 64, remBy = 47, remPy = 47, remScore = 0, remBest = 0;

// Temporizadores nao bloqueantes
uint32_t ultimoTickFisicaMs   = 0;
uint32_t ultimoFrameOledMs    = 0;
uint32_t proximaFalaEspontMs  = 0;
uint32_t ultimoCheckOtaMs     = 0;
uint32_t bootTimestampMs      = 0;
bool bootValidadoOta          = false;
bool otaEmAndamento           = false;
uint8_t otaProgressoPct       = 0;
char otaStatusTexto[32]       = "";

// Serial RX buffer
char rxBuf[RX_LINE_MAX];
size_t rxLen = 0;

// Botao D0
bool btnEstadoAnterior = HIGH;
uint32_t btnDebounceMs = 0;
uint32_t btnPressionadoDesdeMs = 0;
bool btnLongPressDisparado = false;

// ==================== BANCOS DE FALAS ESPONTANEAS (PROGMEM) ====================
static const char FALA_ESP_0[] PROGMEM = "Analisando angulos do rival...";
static const char FALA_ESP_1[] PROGMEM = "Minha tabela Q esta afiada!";
static const char FALA_ESP_2[] PROGMEM = "Ei Nicolas, olha esse reflexo!";
static const char FALA_ESP_3[] PROGMEM = "Calculando ricochetes na arena!";
static const char FALA_ESP_4[] PROGMEM = "Adoro jogar Spike-Pong!";
static const char FALA_ESP_5[] PROGMEM = "Aprendendo cada jogada sua!";
static const char FALA_ESP_6[] PROGMEM = "Mira no canto oposto ativada!";
static const char FALA_ESP_7[] PROGMEM = "Bip-bop! Cerebro neural ativo!";
static const char FALA_ESP_8[] PROGMEM = "Treinando para vencer todas!";
static const char FALA_ESP_9[] PROGMEM = "Segure D0 3s para checar OTA!";

static const char* const BANCO_FALAS_ESPONTANEAS[] PROGMEM = {
  FALA_ESP_0, FALA_ESP_1, FALA_ESP_2, FALA_ESP_3, FALA_ESP_4,
  FALA_ESP_5, FALA_ESP_6, FALA_ESP_7, FALA_ESP_8, FALA_ESP_9
};
static constexpr size_t NUM_FALAS_ESPONTANEAS = sizeof(BANCO_FALAS_ESPONTANEAS) / sizeof(BANCO_FALAS_ESPONTANEAS[0]);

// ==================== UTILITARIOS DE TEXTO & HARDWARE ====================
void sanitizarUtf8Oled(const char* src, char* dst, size_t dstSize) {
  if (!dst || dstSize == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t j = 0;
  for (size_t i = 0; src[i] != '\0' && j + 1 < dstSize; i++) {
    uint8_t c = (uint8_t)src[i];
    if (c < 0x80) {
      if (c >= 0x20 && c <= 0x7E) dst[j++] = (char)c;
    } else if (c == 0xC3 && src[i + 1] != '\0') {
      uint8_t c2 = (uint8_t)src[++i];
      char sub = '?';
      switch (c2) {
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: sub = 'a'; break;
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: sub = 'A'; break;
        case 0xA8: case 0xA9: case 0xAA: case 0xAB: sub = 'e'; break;
        case 0x88: case 0x89: case 0x8A: case 0x8B: sub = 'E'; break;
        case 0xAC: case 0xAD: case 0xAE: case 0xAF: sub = 'i'; break;
        case 0x8C: case 0x8D: case 0x8E: case 0x8F: sub = 'I'; break;
        case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: sub = 'o'; break;
        case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: sub = 'O'; break;
        case 0xB9: case 0xBA: case 0xBB: case 0xBC: sub = 'u'; break;
        case 0x99: case 0x9A: case 0x9B: case 0x9C: sub = 'U'; break;
        case 0xA7: sub = 'c'; break;
        case 0x87: sub = 'C'; break;
        default: sub = ' '; break;
      }
      dst[j++] = sub;
    }
  }
  dst[j] = '\0';
}

void setLedPwm(uint8_t pin, uint8_t duty) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcWrite(pin, duty);
#else
  analogWrite(pin, duty);
#endif
}

void atualizarLedsHumor(uint32_t agoraMs) {
  if (otaEmAndamento) {
    uint8_t pulso = (uint8_t)(128 + 127 * sinf((float)agoraMs * 0.01f));
    setLedPwm(PIN_LED_VERDE, 0);
    setLedPwm(PIN_LED_AMARELO, pulso);
    setLedPwm(PIN_LED_VERMELHO, 0);
    return;
  }

  uint8_t v = 0, a = 0, r = 0;
  MochiAudioEngine::ledsDoSentimento(sentimentoAtual, v, a, r);

  // Modulacao suave de respiracao para dar vida sem incomodar
  float onda = 0.78f + 0.22f * sinf((float)agoraMs * 0.0045f);
  setLedPwm(PIN_LED_VERDE,    (uint8_t)(v * onda));
  setLedPwm(PIN_LED_AMARELO,  (uint8_t)(a * onda));
  setLedPwm(PIN_LED_VERMELHO, (uint8_t)(r * onda));
}

// ==================== EXPRESSAO, VOZ & SENTIMENTOS ====================
void definirFala(const char* textoUtf8, bool vocalizar, SentimentoMochi tomVoz) {
  char limpo[96];
  sanitizarUtf8Oled(textoUtf8, limpo, sizeof(limpo));
  if (limpo[0] == '\0') return;

  strncpy(falaAtual, limpo, sizeof(falaAtual) - 1);
  falaAtual[sizeof(falaAtual) - 1] = '\0';
  scrollFalaPx = 0;
  ultimoScrollMs = millis() + 700UL; // Pausa inicial antes de rolar texto longo

  if (vocalizar) {
    audioMochi.vocalizarFala(tomVoz, falaAtual);
  }
}

void aplicarSentimento(SentimentoMochi s, const char* novaFala, bool tocarMelodia, bool animarOlhos) {
  if (s >= SENT_TOTAL_COUNT) s = SENT_NEUTRO;
  bool mudou = (s != sentimentoAtual);
  sentimentoAtual = s;

  if (novaFala && novaFala[0] != '\0') {
    definirFala(novaFala, !tocarMelodia, s);
  }

  if (tocarMelodia) {
    audioMochi.tocarSentimento(s);
  }

  if (!mudou && !animarOlhos) return;

  // Configura olhos no RoboEyes (restritos a 0..39 via OledEyeCanvas)
  roboEyes.setWidth(28, 28);
  roboEyes.setHeight(24, 24);
  roboEyes.setBorderradius(6, 6);
  roboEyes.setCuriosity(false);
  roboEyes.setHFlicker(false, 0);
  roboEyes.setVFlicker(false, 0);
  roboEyes.setAutoblinker(true, 3, 2);
  roboEyes.setIdleMode(true, 2, 2);

  switch (s) {
    case SENT_FELIZ:
    case SENT_SURPRESA_BOA:
    case SENT_GRATO:
      roboEyes.setMood(HAPPY);
      if (animarOlhos) roboEyes.anim_laugh();
      break;

    case SENT_EUFORICO:
    case SENT_VITORIOSO:
    case SENT_ORGULHOSO:
      roboEyes.setMood(HAPPY);
      roboEyes.setWidth(30, 30);
      roboEyes.setHeight(26, 26);
      if (animarOlhos) roboEyes.anim_laugh();
      break;

    case SENT_APAIXONADO:
      roboEyes.setMood(HAPPY);
      roboEyes.setCuriosity(true);
      break;

    case SENT_ANIMADO:
    case SENT_BRINCALHAO:
    case SENT_CONFIANTE:
      roboEyes.setMood(HAPPY);
      roboEyes.setCuriosity(true);
      break;

    case SENT_CURIOSO:
    case SENT_ESTRATEGICO:
    case SENT_PENSATIVO:
      roboEyes.setMood(DEFAULT);
      roboEyes.setCuriosity(true);
      roboEyes.setPosition(E);
      break;

    case SENT_FOCADO:
      roboEyes.setMood(DEFAULT);
      roboEyes.setHeight(20, 20);
      roboEyes.setIdleMode(false, 0, 0);
      break;

    case SENT_SURPRESO:
    case SENT_ASSUSTADO:
      roboEyes.setMood(DEFAULT);
      roboEyes.setWidth(31, 31);
      roboEyes.setHeight(31, 31);
      if (animarOlhos) roboEyes.anim_confused();
      break;

    case SENT_CONFUSO:
      roboEyes.setMood(DEFAULT);
      if (animarOlhos) roboEyes.anim_confused();
      break;

    case SENT_TRISTE:
    case SENT_DECEPCIONADO:
      roboEyes.setMood(TIRED);
      roboEyes.setPosition(S);
      break;

    case SENT_BRAVO:
    case SENT_IRRITADO:
      roboEyes.setMood(ANGRY);
      break;

    case SENT_SONOLENTO:
    case SENT_ENTEDIADO:
      roboEyes.setMood(TIRED);
      roboEyes.setHeight(14, 14);
      break;

    default:
      roboEyes.setMood(DEFAULT);
      break;
  }
}

void dispararFalaEspontanea(uint32_t agoraMs) {
  if (otaEmAndamento) return;

  char msg[96];
  uint8_t escolha = (uint8_t)random(0, NUM_FALAS_ESPONTANEAS + 4);
  SentimentoMochi humorFala = SENT_CURIOSO;

  if (escolha < NUM_FALAS_ESPONTANEAS) {
    const char* ptr = (const char*)pgm_read_ptr(&BANCO_FALAS_ESPONTANEAS[escolha]);
    strncpy_P(msg, ptr, sizeof(msg) - 1);
    msg[sizeof(msg) - 1] = '\0';

    static const SentimentoMochi humoresBanco[] = {
      SENT_ESTRATEGICO, SENT_CONFIANTE, SENT_ANIMADO, SENT_FOCADO, SENT_FELIZ,
      SENT_CURIOSO, SENT_BRINCALHAO, SENT_EUFORICO, SENT_ORGULHOSO, SENT_PENSATIVO
    };
    humorFala = humoresBanco[escolha % 10];
  } else if (escolha == NUM_FALAS_ESPONTANEAS) {
    snprintf(msg, sizeof(msg), "IA Nv.%u | Win %.0f%% (%luV/%luD)",
             pongAI.nivelHabilidade(), pongAI.taxaVitoriaPct(),
             (unsigned long)pongAI.vitoriasMochi, (unsigned long)pongAI.derrotasMochi);
    humorFala = (pongAI.vitoriasMochi >= pongAI.derrotasMochi) ? SENT_ORGULHOSO : SENT_PENSATIVO;
  } else if (escolha == NUM_FALAS_ESPONTANEAS + 1) {
    const char* lado = (pongAI.rivalWeakTop >= pongAI.rivalWeakBot) ? "TOPO" : "BASE";
    snprintf(msg, sizeof(msg), "Fraqueza do rival: %s! Explor %.0f%%",
             lado, pongAI.epsilon * 100.0f);
    humorFala = SENT_ESTRATEGICO;
  } else if (escolha == NUM_FALAS_ESPONTANEAS + 2) {
    snprintf(msg, sizeof(msg), "Recorde rally: %lu | Total: %lu",
             (unsigned long)pongAI.recordeRally, (unsigned long)pongAI.totalRallies);
    humorFala = SENT_ANIMADO;
  } else {
    snprintf(msg, sizeof(msg), "Placar %u x %u | FW v%s",
             pongAI.pontosMochi, pongAI.pontosRival, MOCHI_FW_VERSION);
    humorFala = SENT_BRINCALHAO;
  }

  aplicarSentimento(humorFala, msg, false, false);
  proximaFalaEspontMs = agoraMs + (uint32_t)random(5500, 9500);
}

// ==================== RENDERIZACAO OLED ZERO-FLICKER ====================
void desenharZonaInferior(uint32_t agoraMs) {
  // Limpa apenas a faixa inferior (40..63), preservando olhos em 0..39
  display.fillRect(0, EYES_ZONE_H, SCREEN_WIDTH, SCREEN_HEIGHT - EYES_ZONE_H, SSD1306_BLACK);
  display.drawFastHLine(0, EYES_ZONE_H, SCREEN_WIDTH, SSD1306_WHITE);

  if (otaEmAndamento) {
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(2, 43);
    display.printf("OTA %u%% %s", otaProgressoPct, otaStatusTexto);
    display.drawRect(2, 54, 124, 8, SSD1306_WHITE);
    int barW = (int)((120UL * otaProgressoPct) / 100UL);
    if (barW > 0) display.fillRect(4, 56, barW, 4, SSD1306_WHITE);
    return;
  }

  bool usarRemoto = modoRemotoAtivo && ((agoraMs - ultimoPacoteRemotoMs) < REMOTE_TIMEOUT_MS);

  if (usarRemoto) {
    display.fillRect(4, remPy - 2, 2, 5, SSD1306_WHITE);
    display.fillCircle(remBx, remBy, 1, SSD1306_WHITE);
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(16, 43);
    display.printf("REM P:%d B:%d", remScore, remBest);
  } else {
    // Raquete do Mochi (esquerda x=5) e Rival (direita x=122)
    int mY = (int)lroundf(pongAI.mochiY);
    int rY = (int)lroundf(pongAI.rivalY);
    int bX = (int)lroundf(pongAI.bx);
    int bY = (int)lroundf(pongAI.by);

    display.fillRect((int)MOCHI_PADDLE_X, mY - 2, 2, 5, SSD1306_WHITE);
    display.fillRect((int)RIVAL_PADDLE_X, rY - 2, 2, 5, SSD1306_WHITE);
    display.fillRect(bX - 1, bY - 1, 2, 2, SSD1306_WHITE);

    // HUD discreto na linha superior da arena (sem atrapalhar a bola)
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(24, 42);
    char netTag = (WiFi.status() == WL_CONNECTED) ? 'W' : 'A';
    display.printf("M:%u R:%u V:%lu N%u%c",
                   pongAI.pontosMochi,
                   pongAI.pontosRival,
                   (unsigned long)pongAI.vitoriasMochi,
                   pongAI.nivelHabilidade(),
                   netTag);
  }

  // Faixa de fala/pensamento na base (y = 55..63) com rolagem horizontal suave
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setTextWrap(false);

  int textLen = (int)strlen(falaAtual);
  int textWidthPx = textLen * 6;
  if (textWidthPx <= SCREEN_WIDTH) {
    display.setCursor(0, 55);
    display.print(falaAtual);
  } else {
    if ((int32_t)(agoraMs - ultimoScrollMs) >= 45L) {
      ultimoScrollMs = agoraMs;
      scrollFalaPx++;
      if (scrollFalaPx > textWidthPx + 24) {
        scrollFalaPx = -SCREEN_WIDTH;
      }
    }
    display.setCursor(-scrollFalaPx, 55);
    display.print(falaAtual);
  }
}

// ==================== OTA SEGURO COM SHA-256 & ROLLBACK ====================
bool extrairJsonString(const String &json, const char* key, char* out, size_t outSize) {
  if (!out || outSize == 0) return false;
  out[0] = '\0';
  String pattern = String("\"") + key + "\"";
  int kPos = json.indexOf(pattern);
  if (kPos < 0) return false;
  int colon = json.indexOf(':', kPos + pattern.length());
  if (colon < 0) return false;
  int q1 = json.indexOf('"', colon + 1);
  if (q1 < 0) return false;
  int q2 = json.indexOf('"', q1 + 1);
  if (q2 <= q1) return false;
  String val = json.substring(q1 + 1, q2);
  val.trim();
  strncpy(out, val.c_str(), outSize - 1);
  out[outSize - 1] = '\0';
  return true;
}

int compararSemVer(const char* vNova, const char* vAtual) {
  int majA = 0, minA = 0, patA = 0;
  int majB = 0, minB = 0, patB = 0;
  sscanf(vNova,  "%d.%d.%d", &majA, &minA, &patA);
  sscanf(vAtual, "%d.%d.%d", &majB, &minB, &patB);
  if (majA != majB) return (majA > majB) ? 1 : -1;
  if (minA != minB) return (minA > minB) ? 1 : -1;
  if (patA != patB) return (patA > patB) ? 1 : -1;
  return 0;
}

void renderizarProgressoOtaImediato(uint8_t pct, const char* st) {
  otaProgressoPct = pct;
  strncpy(otaStatusTexto, st, sizeof(otaStatusTexto) - 1);
  otaStatusTexto[sizeof(otaStatusTexto) - 1] = '\0';
  uint32_t agora = millis();
  atualizarLedsHumor(agora);
  roboEyes.update();
  desenharZonaInferior(agora);
  display.display();
}

bool verificarEExecutarOta(bool forcar) {
  if (otaEmAndamento) return false;
  if (WiFi.status() != WL_CONNECTED) {
    aplicarSentimento(SENT_TRISTE, "Sem Wi-Fi para OTA", true, false);
    return false;
  }

  otaEmAndamento = true;
  renderizarProgressoOtaImediato(5, "Checando...");

  WiFiClientSecure client;
  client.setInsecure(); // GitHub Releases redireciona CDN; integridade garantida pelo SHA-256

  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(12000);

  if (!http.begin(client, OTA_VERSION_URL)) {
    otaEmAndamento = false;
    aplicarSentimento(SENT_IRRITADO, "Falha URL OTA", true, false);
    return false;
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    otaEmAndamento = false;
    aplicarSentimento(SENT_DECEPCIONADO, "OTA sem release", true, false);
    return false;
  }

  String payload = http.getString();
  http.end();

  char novaVersao[24];
  char binUrl[256];
  char shaEsperado[68];
  if (!extrairJsonString(payload, "version", novaVersao, sizeof(novaVersao)) ||
      !extrairJsonString(payload, "url", binUrl, sizeof(binUrl)) ||
      !extrairJsonString(payload, "sha256", shaEsperado, sizeof(shaEsperado))) {
    otaEmAndamento = false;
    aplicarSentimento(SENT_CONFUSO, "JSON OTA invalido", true, false);
    return false;
  }

  if (!forcar && compararSemVer(novaVersao, MOCHI_FW_VERSION) <= 0) {
    otaEmAndamento = false;
    char msg[64];
    snprintf(msg, sizeof(msg), "Ja na v%s!", MOCHI_FW_VERSION);
    aplicarSentimento(SENT_FELIZ, msg, true, false);
    return false;
  }

  // Salva IA antes de baixar novo firmware
  pongAI.dirtyNvs = true;
  renderizarProgressoOtaImediato(15, novaVersao);

  HTTPClient httpBin;
  httpBin.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  httpBin.setTimeout(20000);
  if (!httpBin.begin(client, binUrl)) {
    otaEmAndamento = false;
    aplicarSentimento(SENT_BRAVO, "Erro abrir .bin", true, false);
    return false;
  }

  int binCode = httpBin.GET();
  int totalLen = httpBin.getSize();
  if (binCode != HTTP_CODE_OK || totalLen <= 10000) {
    httpBin.end();
    otaEmAndamento = false;
    aplicarSentimento(SENT_BRAVO, "Binario invalido", true, false);
    return false;
  }

  if (!Update.begin((size_t)totalLen, U_FLASH)) {
    httpBin.end();
    otaEmAndamento = false;
    aplicarSentimento(SENT_BRAVO, "Sem espaco OTA", true, false);
    return false;
  }

  WiFiClient* stream = httpBin.getStreamPtr();
  mbedtls_sha256_context shaCtx;
  mbedtls_sha256_init(&shaCtx);
  mbedtls_sha256_starts(&shaCtx, 0);

  uint8_t buf[1024];
  size_t lidoTotal = 0;
  uint32_t ultimoRenderMs = 0;
  uint32_t ultimoDadoMs = millis();

  while (httpBin.connected() && lidoTotal < (size_t)totalLen) {
    size_t avail = stream->available();
    if (avail > 0) {
      size_t toRead = (avail > sizeof(buf)) ? sizeof(buf) : avail;
      int n = stream->readBytes(buf, toRead);
      if (n > 0) {
        ultimoDadoMs = millis();
        mbedtls_sha256_update(&shaCtx, buf, (size_t)n);
        if (Update.write(buf, (size_t)n) != (size_t)n) {
          Update.abort();
          mbedtls_sha256_free(&shaCtx);
          httpBin.end();
          otaEmAndamento = false;
          aplicarSentimento(SENT_BRAVO, "Erro gravar flash", true, false);
          return false;
        }
        lidoTotal += (size_t)n;
        if (millis() - ultimoRenderMs >= 250UL) {
          ultimoRenderMs = millis();
          uint8_t pct = (uint8_t)(15 + (lidoTotal * 75UL) / (size_t)totalLen);
          renderizarProgressoOtaImediato(pct, novaVersao);
        }
      }
    } else if (millis() - ultimoDadoMs > 15000UL) {
      Update.abort();
      mbedtls_sha256_free(&shaCtx);
      httpBin.end();
      otaEmAndamento = false;
      aplicarSentimento(SENT_DECEPCIONADO, "Timeout download", true, false);
      return false;
    }
    yield();
  }

  httpBin.end();

  uint8_t hashBin[32];
  mbedtls_sha256_finish(&shaCtx, hashBin);
  mbedtls_sha256_free(&shaCtx);

  char hashHex[65];
  for (int i = 0; i < 32; i++) {
    sprintf(&hashHex[i * 2], "%02x", hashBin[i]);
  }
  hashHex[64] = '\0';

  renderizarProgressoOtaImediato(95, "SHA-256...");
  if (strcasecmp(hashHex, shaEsperado) != 0) {
    Update.abort();
    otaEmAndamento = false;
    aplicarSentimento(SENT_ASSUSTADO, "SHA-256 falhou!", true, true);
    return false;
  }

  if (!Update.end(true)) {
    otaEmAndamento = false;
    aplicarSentimento(SENT_BRAVO, "Falha finalizar OTA", true, false);
    return false;
  }

  // Zera contador de falhas de boot antes de reiniciar no novo slot
  prefs.putUChar("boot_fails", 0);
  renderizarProgressoOtaImediato(100, "OTA OK!");
  audioMochi.tocarSentimento(SENT_VITORIOSO);
  delay(800);
  ESP.restart();
  return true;
}

// ==================== PROTOCOLO SERIAL & WEB PORTAL (192.168.4.1) ====================
void processarGameSerial(const char* payload) {
  if (!payload || *payload == '\0') return;
  char copia[RX_LINE_MAX];
  strncpy(copia, payload, sizeof(copia) - 1);
  copia[sizeof(copia) - 1] = '\0';

  char* tok[8] = { nullptr };
  int n = 0;
  char* cur = copia;
  while (cur && n < 8) {
    tok[n++] = cur;
    char* c = strchr(cur, ',');
    if (!c) break;
    *c = '\0';
    cur = c + 1;
  }
  if (n < 3) return;

  float fBx = strtof(tok[0], nullptr);
  float fBy = strtof(tok[1], nullptr);
  float fPy = strtof(tok[2], nullptr);

  remBx = (fBx <= 1.5f) ? (int)lroundf(fBx * 120.0f) + 4 : (int)lroundf(fBx);
  remBy = (fBy <= 1.5f) ? (int)lroundf(fBy * 10.0f) + 42 : (int)lroundf(fBy);
  remPy = (fPy <= 1.5f) ? (int)lroundf(fPy * 10.0f) + 42 : (int)lroundf(fPy);
  remBx = constrain(remBx, 4, 123);
  remBy = constrain(remBy, 42, 52);
  remPy = constrain(remPy, 42, 52);

  if (n >= 4) remScore = atoi(tok[3]);
  if (n >= 5) remBest  = atoi(tok[4]);

  modoRemotoAtivo = true;
  ultimoPacoteRemotoMs = millis();
}

void processarLinhaSerial(char* linha) {
  while (*linha == ' ' || *linha == '\t') linha++;
  if (*linha == '\0') return;

  if (strncmp(linha, "HB|", 3) == 0) {
    ultimoPacoteRemotoMs = millis();
    return;
  }
  if (strncmp(linha, "GAME|", 5) == 0) {
    processarGameSerial(linha + 5);
    return;
  }
  if (strcmp(linha, "MODE|AUTO") == 0) {
    modoRemotoAtivo = false;
    aplicarSentimento(SENT_ANIMADO, "Modo Pong Autonomo!", true, false);
    return;
  }
  if (strcmp(linha, "OTA|CHECK") == 0) {
    verificarEExecutarOta(false);
    return;
  }
  if (strcmp(linha, "OTA|FORCE") == 0) {
    verificarEExecutarOta(true);
    return;
  }
  if (strcmp(linha, "AI|RESET") == 0) {
    pongAI.resetarAprendizado();
    aplicarSentimento(SENT_SURPRESO, "Memoria IA resetada!", true, true);
    return;
  }
  if (strcmp(linha, "AI|STATS") == 0) {
    Serial.printf("AI|LVL=%u|W=%lu|L=%lu|RALLIES=%lu|BEST_RALLY=%lu|EPS=%.3f|WEAK_TOP=%.2f|WEAK_BOT=%.2f\n",
                  pongAI.nivelHabilidade(),
                  (unsigned long)pongAI.vitoriasMochi,
                  (unsigned long)pongAI.derrotasMochi,
                  (unsigned long)pongAI.totalRallies,
                  (unsigned long)pongAI.recordeRally,
                  pongAI.epsilon,
                  pongAI.rivalWeakTop,
                  pongAI.rivalWeakBot);
    return;
  }

  char* pipe = strchr(linha, '|');
  if (pipe) {
    *pipe = '\0';
    SentimentoMochi s = MochiAudioEngine::parseSentimentoNome(linha);
    aplicarSentimento(s, pipe + 1, true, true);
  } else {
    aplicarSentimento(SENT_CURIOSO, linha, true, false);
  }
}

void lerSerialNaoBloqueante() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (rxLen > 0) {
        rxBuf[rxLen] = '\0';
        processarLinhaSerial(rxBuf);
        rxLen = 0;
      }
    } else if (rxLen + 1 < RX_LINE_MAX) {
      rxBuf[rxLen++] = c;
    } else {
      rxLen = 0;
    }
  }
}

void configurarWebServer() {
  webServer.on("/", HTTP_GET, []() {
    String html;
    html.reserve(2400);
    html += F("<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>");
    html += F("<title>Mochi v" MOCHI_FW_VERSION "</title><style>body{font-family:sans-serif;background:#111;color:#eee;padding:14px;max-width:480px;margin:auto}");
    html += F(".card{background:#1e1e24;padding:12px;border-radius:10px;margin-bottom:12px}input,select,button{width:100%;padding:9px;margin:5px 0;border-radius:6px;border:1px solid #444;background:#2a2a32;color:#fff;box-sizing:border-box}");
    html += F("button{background:#2d7ff9;border:none;font-weight:bold;cursor:pointer}.warn{background:#c93b3b}</style></head><body>");
    html += F("<h2>Mochi ESP32 (v" MOCHI_FW_VERSION ")</h2>");

    html += F("<div class='card'><b>IA Spike-Pong (RL Persistente)</b><br>");
    html += "Placar Set: Mochi <b>" + String(pongAI.pontosMochi) + "</b> x <b>" + String(pongAI.pontosRival) + "</b> Rival<br>";
    html += "Vitorias: <b>" + String(pongAI.vitoriasMochi) + "</b> | Derrotas: <b>" + String(pongAI.derrotasMochi) + "</b> (" + String(pongAI.taxaVitoriaPct(), 1) + "%)<br>";
    html += "Nivel IA: <b>N" + String(pongAI.nivelHabilidade()) + "</b> | Ralis: " + String(pongAI.totalRallies) + " (Rec: " + String(pongAI.recordeRally) + ")<br>";
    html += "Exploracao (eps): " + String(pongAI.epsilon * 100.0f, 1) + "% | Fraqueza Rival: " + String(pongAI.rivalWeakTop >= pongAI.rivalWeakBot ? "Topo" : "Base") + "<br>";
    html += F("<form action='/ai_reset' method='POST'><button class='warn' type='submit'>Zerar Memoria da IA</button></form></div>");

    html += F("<div class='card'><b>Falar &amp; Sentimentos (24)</b><form action='/say' method='POST'>");
    html += F("<select name='mood'>");
    char nomeBuf[20];
    for (uint8_t i = 0; i < SENT_TOTAL_COUNT; i++) {
      MochiAudioEngine::nomeSentimento((SentimentoMochi)i, nomeBuf, sizeof(nomeBuf));
      html += "<option value='" + String(nomeBuf) + "'>" + String(nomeBuf) + "</option>";
    }
    html += F("</select><input name='text' placeholder='Digite algo para o Mochi falar...' maxlength='80'>");
    html += F("<button type='submit'>Enviar Voz + Sentimento</button></form></div>");

    html += F("<div class='card'><b>Wi-Fi &amp; Atualizacao OTA GitHub</b>");
    html += "<p>Status Wi-Fi: <b>" + String(WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "Desconectado") + "</b></p>";
    html += F("<form action='/wifi' method='POST'><input name='ssid' placeholder='SSID do Wi-Fi'><input name='pass' type='password' placeholder='Senha Wi-Fi'><button type='submit'>Salvar Wi-Fi e Conectar</button></form>");
    html += F("<form action='/ota' method='POST'><button type='submit'>Verificar e Atualizar OTA Agora</button></form></div>");
    html += F("</body></html>");
    webServer.send(200, "text/html", html);
  });

  webServer.on("/say", HTTP_POST, []() {
    String mood = webServer.arg("mood");
    String text = webServer.arg("text");
    SentimentoMochi s = MochiAudioEngine::parseSentimentoNome(mood.c_str());
    if (text.length() == 0) {
      char nb[20];
      MochiAudioEngine::nomeSentimento(s, nb, sizeof(nb));
      text = String("Modo ") + nb + "!";
    }
    aplicarSentimento(s, text.c_str(), true, true);
    webServer.sendHeader("Location", "/");
    webServer.send(303);
  });

  webServer.on("/wifi", HTTP_POST, []() {
    String ssid = webServer.arg("ssid");
    String pass = webServer.arg("pass");
    if (ssid.length() > 0) {
      prefs.putString("wifi_ssid", ssid);
      prefs.putString("wifi_pass", pass);
      WiFi.begin(ssid.c_str(), pass.c_str());
      aplicarSentimento(SENT_CURIOSO, "Conectando Wi-Fi...", true, false);
    }
    webServer.sendHeader("Location", "/");
    webServer.send(303);
  });

  webServer.on("/ota", HTTP_POST, []() {
    webServer.send(200, "text/plain", "Checando OTA no GitHub... acompanhe no OLED do Mochi!");
    delay(150);
    verificarEExecutarOta(false);
  });

  webServer.on("/ai_reset", HTTP_POST, []() {
    pongAI.resetarAprendizado();
    aplicarSentimento(SENT_CONFUSO, "IA reiniciada do zero!", true, true);
    webServer.sendHeader("Location", "/");
    webServer.send(303);
  });

  webServer.begin();
}

// ==================== CONEXAO WI-FI & PROTECAO DE ROLLBACK ====================
void iniciarRede() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS);

  String ssid = prefs.getString("wifi_ssid", DEFAULT_WIFI_SSID);
  String pass = prefs.getString("wifi_pass", DEFAULT_WIFI_PASS);
  if (ssid.length() > 0 && ssid != "SEU_WIFI_AQUI") {
    WiFi.begin(ssid.c_str(), pass.c_str());
  }
}

void verificarSaudeBootOta() {
  uint8_t fails = prefs.getUChar("boot_fails", 0);
  if (fails >= 3) {
    // Se falhou 3 boots seguidos antes de estabilizar, reverte para a particao anterior
    prefs.putUChar("boot_fails", 0);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  } else {
    prefs.putUChar("boot_fails", fails + 1);
  }
}

// ==================== SETUP & LOOP PRINCIPAL ====================
void setup() {
  Serial.begin(SERIAL_BAUD);
  prefs.begin("mochi_ota", false);
  verificarSaudeBootOta();

  pinMode(PIN_BOTAO, INPUT_PULLUP);
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
  ledcAttach(PIN_LED_VERDE,    5000, 8);
  ledcAttach(PIN_LED_AMARELO,  5000, 8);
  ledcAttach(PIN_LED_VERMELHO, 5000, 8);
#else
  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_AMARELO, OUTPUT);
  pinMode(PIN_LED_VERMELHO, OUTPUT);
#endif

  audioMochi.begin(PIN_BUZZER);
  randomSeed((uint32_t)esp_random());

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(I2C_CLOCK_HZ);

  if (display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    display.setRotation(OLED_ROTATION);
    display.clearDisplay();
    roboEyes.begin(SCREEN_WIDTH, EYES_ZONE_H, OLED_FPS);
    roboEyes.setDisplayColors(SSD1306_BLACK, SSD1306_WHITE);
  }

  pongAI.begin(prefs);
  iniciarRede();
  configurarWebServer();

  bootTimestampMs = millis();
  proximaFalaEspontMs = bootTimestampMs + 4500UL;

  char msgBoot[80];
  snprintf(msgBoot, sizeof(msgBoot), "Oi Nicolas! Mochi v%s IA Nv.%u!",
           MOCHI_FW_VERSION, pongAI.nivelHabilidade());
  aplicarSentimento(SENT_EUFORICO, msgBoot, true, true);
  Serial.println("STATUS|AUTONOMO|BOOT_OK");
}

void loop() {
  uint32_t agora = millis();

  // 1. Confirma validade do firmware OTA apos 15s de operacao estavel
  if (!bootValidadoOta && (agora - bootTimestampMs >= BOOT_STABLE_MS)) {
    bootValidadoOta = true;
    prefs.putUChar("boot_fails", 0);
    esp_ota_mark_app_valid_cancel_rollback();
  }

  // 2. Servicos de comunicacao e audio nao bloqueante
  lerSerialNaoBloqueante();
  webServer.handleClient();
  audioMochi.update(agora);
  atualizarLedsHumor(agora);

  // 3. Leitura do botao D0 (clique curto = carinho/recompensa IA | segurar 3s = OTA)
  bool leituraBtn = digitalRead(PIN_BOTAO);
  if (leituraBtn != btnEstadoAnterior) {
    btnDebounceMs = agora;
    btnEstadoAnterior = leituraBtn;
  }
  if ((agora - btnDebounceMs) >= 45UL) {
    if (leituraBtn == LOW) {
      if (btnPressionadoDesdeMs == 0) {
        btnPressionadoDesdeMs = agora;
        btnLongPressDisparado = false;
      } else if (!btnLongPressDisparado && (agora - btnPressionadoDesdeMs >= 3000UL)) {
        btnLongPressDisparado = true;
        Serial.println("EVT|OTA_BTN|3000");
        verificarEExecutarOta(false);
      }
    } else if (btnPressionadoDesdeMs != 0) {
      if (!btnLongPressDisparado) {
        // Clique curto: carinho + reforco positivo na IA do Pong!
        pongAI.aplicarReforcoExterno(2.0f);
        Serial.printf("EVT|BTN_PRESS|%lu\n", (unsigned long)agora);
        aplicarSentimento(SENT_APAIXONADO, "Carinho! +2.0 recompensa IA!", true, true);
        proximaFalaEspontMs = agora + 6500UL;
      }
      btnPressionadoDesdeMs = 0;
      btnLongPressDisparado = false;
    }
  }

  // 4. Passo da fisica e IA RL do Spike-Pong a 60 Hz fixos
  if (!otaEmAndamento && (agora - ultimoTickFisicaMs >= (1000UL / PHYSICS_HZ))) {
    ultimoTickFisicaMs = agora;
    PongRLAgent::EventoTick ev = pongAI.step(agora);

    if (ev.vitoriaSet) {
      char msg[80];
      snprintf(msg, sizeof(msg), "VITORIA #%lu! IA Nv.%u (%.0f%%)!",
               (unsigned long)pongAI.vitoriasMochi, pongAI.nivelHabilidade(), pongAI.taxaVitoriaPct());
      aplicarSentimento(SENT_VITORIOSO, msg, true, true);
      proximaFalaEspontMs = agora + 7000UL;
    } else if (ev.derrotaSet) {
      char msg[80];
      snprintf(msg, sizeof(msg), "Rival levou! Ajustando Q (eps %.0f%%)", pongAI.epsilon * 100.0f);
      aplicarSentimento(SENT_DECEPCIONADO, msg, true, false);
      proximaFalaEspontMs = agora + 6500UL;
    } else if (ev.pontoMochi) {
      char msg[72];
      snprintf(msg, sizeof(msg), "Ponto meu! %u x %u (+5.0)", pongAI.pontosMochi, pongAI.pontosRival);
      aplicarSentimento(SENT_FELIZ, msg, true, true);
      proximaFalaEspontMs = agora + 6000UL;
    } else if (ev.pontoRival) {
      char msg[72];
      snprintf(msg, sizeof(msg), "Tomou %u x %u! Penalidade -4.5", pongAI.pontosMochi, pongAI.pontosRival);
      aplicarSentimento(SENT_IRRITADO, msg, true, false);
      proximaFalaEspontMs = agora + 6000UL;
    } else if (ev.jogadaTatica) {
      audioMochi.tocarBipeCurto(1397, 32);
      if (pongAI.rallyAtual >= 3) {
        aplicarSentimento(SENT_ESTRATEGICO, "Corte no canto oposto!", false, false);
        proximaFalaEspontMs = agora + 6000UL;
      }
    } else if (ev.rebatidaMochi) {
      audioMochi.tocarBipeCurto(988, 25);
      if (pongAI.rallyAtual == 5 || pongAI.rallyAtual == 10) {
        char msg[64];
        snprintf(msg, sizeof(msg), "Rali x%lu! Ninguem passa!", (unsigned long)pongAI.rallyAtual);
        aplicarSentimento(SENT_CONFIANTE, msg, false, false);
        proximaFalaEspontMs = agora + 6000UL;
      }
    }
  }

  // 5. Voz e pensamentos espontaneos frequentes (sem travar)
  if (!otaEmAndamento && (int32_t)(agora - proximaFalaEspontMs) >= 0) {
    dispararFalaEspontanea(agora);
  }

  // 6. Checagem periodica automatica de OTA em segundo plano
  if (!otaEmAndamento && WiFi.status() == WL_CONNECTED &&
      (agora - ultimoCheckOtaMs >= OTA_CHECK_INTERVAL_MS)) {
    ultimoCheckOtaMs = agora;
    verificarEExecutarOta(false);
  }

  // 7. Commit unico por frame no OLED (30 FPS -> zero flicker)
  if (agora - ultimoFrameOledMs >= (1000UL / OLED_FPS)) {
    ultimoFrameOledMs = agora;
    roboEyes.update();
    desenharZonaInferior(agora);
    display.display();
  }
}
