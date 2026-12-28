#ifndef SONS_MOCHI_BUZZER_H
#define SONS_MOCHI_BUZZER_H

#include <Arduino.h>
#include <pgmspace.h>
#include <strings.h>

enum Sentimento : uint8_t {
  SENT_NEUTRO = 0,
  SENT_FELIZ,
  SENT_EUFORICO,
  SENT_APAIXONADO,
  SENT_CURIOSO,
  SENT_SURPRESO,
  SENT_ANIMADO,
  SENT_BRINCALHAO,
  SENT_CONFIANTE,
  SENT_VITORIOSO,
  SENT_FOCADO,
  SENT_ESTRATEGICO,
  SENT_SURPRESA_BOA,
  SENT_GRATO,
  SENT_ORGULHOSO,
  SENT_TRISTE,
  SENT_DECEPCIONADO,
  SENT_BRAVO,
  SENT_IRRITADO,
  SENT_ASSUSTADO,
  SENT_CONFUSO,
  SENT_SONOLENTO,
  SENT_ENTEDIADO,
  SENT_PENSATIVO,
  SENT_COUNT
};

enum PadraoLed : uint8_t {
  LED_MODO_SOLIDO = 0,
  LED_MODO_PULSO_SUAVE,
  LED_MODO_PISCA_RAPIDO,
  LED_MODO_ARCO_IRIS
};

struct NotaMochi {
  uint16_t freq;
  uint16_t durMs;
  uint16_t pausaMs;
};

struct PerfilSentimento {
  const char* nome;
  uint8_t ledV;
  uint8_t ledA;
  uint8_t ledR;
  uint8_t modoLed;
  uint8_t qtdNotas;
  NotaMochi notas[5];
};

static const PerfilSentimento PERFIS_SENTIMENTOS[SENT_COUNT] PROGMEM = {
  {"NEUTRO",        35,  70,   0, LED_MODO_SOLIDO,       2, {{587, 45, 25}, {659, 55, 0},  {0,0,0},    {0,0,0},    {0,0,0}}},
  {"FELIZ",        210,  20,   0, LED_MODO_PULSO_SUAVE,  3, {{784, 55, 20}, {988, 60, 20}, {1319, 95, 0}, {0,0,0}, {0,0,0}}},
  {"EUFORICO",     240, 140,   0, LED_MODO_ARCO_IRIS,    5, {{880, 45, 15}, {1175, 45, 15},{1568, 50, 15},{1760, 55, 15},{2093, 110, 0}}},
  {"APAIXONADO",    20,  45, 220, LED_MODO_PULSO_SUAVE,  4, {{659, 70, 25}, {880, 75, 25}, {1047, 80, 25},{1319, 130, 0},{0,0,0}}},
  {"CURIOSO",       40, 200,   0, LED_MODO_PULSO_SUAVE,  3, {{523, 50, 25}, {698, 55, 25}, {932, 85, 0},  {0,0,0},    {0,0,0}}},
  {"SURPRESO",      90, 220,  90, LED_MODO_PISCA_RAPIDO, 3, {{659, 35, 15}, {1319, 45, 15},{1760, 80, 0}, {0,0,0},    {0,0,0}}},
  {"ANIMADO",      220,  90,   0, LED_MODO_PISCA_RAPIDO, 4, {{659, 45, 18}, {880, 45, 18}, {1175, 50, 18},{1480, 90, 0},{0,0,0}}},
  {"BRINCALHAO",   180, 160,  30, LED_MODO_ARCO_IRIS,    4, {{1047, 40, 20},{880, 40, 20}, {1319, 45, 20},{1568, 75, 0},{0,0,0}}},
  {"CONFIANTE",    190,  60,   0, LED_MODO_SOLIDO,       3, {{523, 60, 20}, {659, 60, 20}, {1047, 110, 0},{0,0,0},    {0,0,0}}},
  {"VITORIOSO",    255, 180,   0, LED_MODO_ARCO_IRIS,    5, {{784, 55, 18}, {988, 55, 18}, {1175, 55, 18},{1568, 85, 25},{2093, 150, 0}}},
  {"FOCADO",       130, 130,   0, LED_MODO_SOLIDO,       2, {{740, 40, 20}, {988, 55, 0},  {0,0,0},    {0,0,0},    {0,0,0}}},
  {"ESTRATEGICO",   90, 180,  20, LED_MODO_PULSO_SUAVE,  3, {{622, 50, 25}, {784, 50, 25}, {1175, 80, 0}, {0,0,0},    {0,0,0}}},
  {"SURPRESA_BOA", 210, 150,  40, LED_MODO_PISCA_RAPIDO, 4, {{784, 40, 15}, {1047, 40, 15},{1319, 45, 15},{1760, 95, 0},{0,0,0}}},
  {"GRATO",        170,  90,  70, LED_MODO_PULSO_SUAVE,  3, {{587, 65, 25}, {784, 70, 25}, {988, 110, 0}, {0,0,0},    {0,0,0}}},
  {"ORGULHOSO",    220, 120,   0, LED_MODO_SOLIDO,       4, {{659, 55, 20}, {880, 55, 20}, {1175, 65, 20},{1568, 120, 0},{0,0,0}}},
  {"TRISTE",         0,  55,  45, LED_MODO_PULSO_SUAVE,  3, {{440, 90, 30}, {392, 95, 30}, {330, 150, 0}, {0,0,0},    {0,0,0}}},
  {"DECEPCIONADO",   0,  80,  70, LED_MODO_SOLIDO,       3, {{494, 75, 25}, {415, 80, 25}, {349, 130, 0}, {0,0,0},    {0,0,0}}},
  {"BRAVO",          0,   0, 240, LED_MODO_PISCA_RAPIDO, 3, {{220, 70, 20}, {185, 75, 20}, {147, 130, 0}, {0,0,0},    {0,0,0}}},
  {"IRRITADO",       0,  40, 200, LED_MODO_PISCA_RAPIDO, 3, {{277, 55, 20}, {247, 55, 20}, {208, 95, 0},  {0,0,0},    {0,0,0}}},
  {"ASSUSTADO",     30, 160, 210, LED_MODO_PISCA_RAPIDO, 4, {{1480, 35, 15},{1175, 35, 15},{1568, 35, 15},{988, 70, 0},{0,0,0}}},
  {"CONFUSO",       50, 170,  60, LED_MODO_ARCO_IRIS,    3, {{554, 60, 30}, {494, 60, 30}, {622, 85, 0},  {0,0,0},    {0,0,0}}},
  {"SONOLENTO",      0,  22,   0, LED_MODO_PULSO_SUAVE,  2, {{330, 110, 45},{262, 160, 0}, {0,0,0},    {0,0,0},    {0,0,0}}},
  {"ENTEDIADO",     15,  45,  15, LED_MODO_SOLIDO,       2, {{392, 95, 35}, {370, 120, 0}, {0,0,0},    {0,0,0},    {0,0,0}}},
  {"PENSATIVO",     60, 150,   0, LED_MODO_PULSO_SUAVE,  3, {{494, 65, 30}, {587, 65, 30}, {659, 90, 0},  {0,0,0},    {0,0,0}}}
};

// Fanfarra de deploy/OTA (v1.3.1+): 523, 659, 784, 1047, 784, 1047 Hz
static const NotaMochi FANFARRA_DEPLOY_OTA[6] PROGMEM = {
  {523,  95, 30},
  {659,  95, 30},
  {784,  95, 35},
  {1047, 130, 40},
  {784,  95, 35},
  {1047, 220, 0}
};

// Som suave de sono / respiracao noturna (v1.3.2)
static const NotaMochi SOM_DORMINDO[3] PROGMEM = {
  {294, 140, 65},
  {247, 170, 75},
  {196, 230, 0}
};

// Melodia suave de despertar (v1.3.2)
static const NotaMochi SOM_ACORDAR[4] PROGMEM = {
  {392,  80, 25},
  {494,  80, 25},
  {587,  95, 25},
  {784, 150, 0}
};

class MochiBuzzerSequencer {
public:
  enum EstadoBuzzer : uint8_t {
    ESTADO_IDLE = 0,
    ESTADO_NOTA,
    ESTADO_PAUSA,
    ESTADO_SFX,
    ESTADO_FANFARRA
  };

  explicit MochiBuzzerSequencer(uint8_t pin)
      : buzzerPin(pin), estado(ESTADO_IDLE), idxNota(0), qtdSeq(0),
        emPausa(false), proxEventoMs(0), freqAtual(0) {
    memset(seqAtual, 0, sizeof(seqAtual));
  }

  void begin() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcAttach(buzzerPin, 2000, 10);
    ledcWriteTone(buzzerPin, 0);
#else
    pinMode(buzzerPin, OUTPUT);
    noTone(buzzerPin);
#endif
    estado = ESTADO_IDLE;
    freqAtual = 0;
  }

  void parar() {
    estado = ESTADO_IDLE;
    idxNota = 0;
    qtdSeq = 0;
    emPausa = false;
    aplicarFrequencia(0);
  }

  bool estaOcupado() const {
    return estado != ESTADO_IDLE;
  }

  void carregarPerfil(Sentimento s, PerfilSentimento& out) const {
    uint8_t idx = (s < SENT_COUNT) ? (uint8_t)s : 0;
    memcpy_P(&out, &PERFIS_SENTIMENTOS[idx], sizeof(PerfilSentimento));
  }

  void tocarSentimento(Sentimento s) {
    if (estado == ESTADO_FANFARRA) return;
    PerfilSentimento p;
    carregarPerfil(s, p);
    if (p.qtdNotas == 0) {
      parar();
      return;
    }
    qtdSeq = (p.qtdNotas > 6) ? 6 : p.qtdNotas;
    memcpy(seqAtual, p.notas, qtdSeq * sizeof(NotaMochi));
    idxNota = 0;
    emPausa = false;
    estado = ESTADO_NOTA;
    iniciarNota(millis());
  }

  void tocarFanfarraDeployOta() {
    qtdSeq = 6;
    memcpy_P(seqAtual, FANFARRA_DEPLOY_OTA, sizeof(FANFARRA_DEPLOY_OTA));
    idxNota = 0;
    emPausa = false;
    estado = ESTADO_FANFARRA;
    iniciarNota(millis());
  }

  void tocarSomDormindo() {
    if (estado == ESTADO_FANFARRA) return;
    qtdSeq = 3;
    memcpy_P(seqAtual, SOM_DORMINDO, sizeof(SOM_DORMINDO));
    idxNota = 0;
    emPausa = false;
    estado = ESTADO_NOTA;
    iniciarNota(millis());
  }

  void tocarSomAcordar() {
    if (estado == ESTADO_FANFARRA) return;
    qtdSeq = 4;
    memcpy_P(seqAtual, SOM_ACORDAR, sizeof(SOM_ACORDAR));
    idxNota = 0;
    emPausa = false;
    estado = ESTADO_NOTA;
    iniciarNota(millis());
  }

  void tocarSfx(uint16_t freq, uint16_t durMs) {
    if (freq == 0 || durMs == 0) return;
    if (estado != ESTADO_IDLE && estado != ESTADO_SFX) return;
    estado = ESTADO_SFX;
    aplicarFrequencia(freq);
    proxEventoMs = millis() + durMs;
  }

  void update(uint32_t agora) {
    if (estado == ESTADO_IDLE) return;
    if ((int32_t)(agora - proxEventoMs) < 0) return;

    if (estado == ESTADO_SFX) {
      parar();
      return;
    }

    const NotaMochi& n = seqAtual[idxNota];
    if (!emPausa) {
      aplicarFrequencia(0);
      if (n.pausaMs > 0) {
        emPausa = true;
        proxEventoMs = agora + n.pausaMs;
        return;
      }
    }

    idxNota++;
    emPausa = false;
    if (idxNota >= qtdSeq) {
      parar();
      return;
    }

    iniciarNota(agora);
  }

  static Sentimento parseNome(const char* nome) {
    if (!nome || !nome[0]) return SENT_NEUTRO;
    PerfilSentimento tmp;
    for (uint8_t i = 0; i < SENT_COUNT; i++) {
      memcpy_P(&tmp, &PERFIS_SENTIMENTOS[i], sizeof(PerfilSentimento));
      if (strcasecmp(nome, tmp.nome) == 0) {
        return (Sentimento)i;
      }
    }
    if (strcasecmp(nome, "CALMO") == 0)  return SENT_NEUTRO;
    if (strcasecmp(nome, "ALEGRE") == 0) return SENT_FELIZ;
    if (strcasecmp(nome, "RAIVA") == 0)  return SENT_BRAVO;
    if (strcasecmp(nome, "SONO") == 0)   return SENT_SONOLENTO;
    return SENT_NEUTRO;
  }

private:
  uint8_t buzzerPin;
  EstadoBuzzer estado;
  uint8_t idxNota;
  uint8_t qtdSeq;
  bool emPausa;
  uint32_t proxEventoMs;
  uint32_t freqAtual;
  NotaMochi seqAtual[6];

  void aplicarFrequencia(uint32_t freq) {
    if (freq == freqAtual) return;
    freqAtual = freq;
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcWriteTone(buzzerPin, freq);
#else
    if (freq > 0) tone(buzzerPin, freq);
    else noTone(buzzerPin);
#endif
  }

  void iniciarNota(uint32_t agora) {
    const NotaMochi& n = seqAtual[idxNota];
    aplicarFrequencia(n.freq);
    proxEventoMs = agora + n.durMs;
  }
};

#endif // SONS_MOCHI_BUZZER_H
