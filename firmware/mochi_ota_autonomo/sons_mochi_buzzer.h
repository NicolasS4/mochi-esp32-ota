#ifndef SONS_MOCHI_BUZZER_H
#define SONS_MOCHI_BUZZER_H

#include <Arduino.h>
#include <pgmspace.h>

// ==================== 24 SENTIMENTOS DO MOCHI ====================
enum SentimentoMochi : uint8_t {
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
  SENT_TOTAL_COUNT
};

struct NotaMochi {
  uint16_t freq;
  uint16_t durMs;
};

struct PerfilSentimento {
  const char* nome;
  uint16_t pitchBase;
  uint8_t ledVerde;
  uint8_t ledAmarelo;
  uint8_t ledVermelho;
  uint8_t numNotas;
  NotaMochi notas[6];
};

// Tabela completa dos 24 sentimentos armazenada em Flash (PROGMEM) para poupar SRAM
static const PerfilSentimento PERFIS_SENTIMENTOS[SENT_TOTAL_COUNT] PROGMEM = {
  // 0: NEUTRO
  { "NEUTRO",       740,  70,  15,   0, 2, { {740, 55}, {880, 65}, {0, 0}, {0, 0}, {0, 0}, {0, 0} } },
  // 1: FELIZ
  { "FELIZ",        988, 220,  40,   0, 4, { {784, 65}, {988, 65}, {1175, 75}, {1568, 100}, {0, 0}, {0, 0} } },
  // 2: EUFORICO
  { "EUFORICO",    1319, 255, 180,  40, 6, { {1047, 55}, {1319, 55}, {1568, 55}, {2093, 85}, {1760, 55}, {2349, 120} } },
  // 3: APAIXONADO
  { "APAIXONADO",  1047,  90,  60, 220, 5, { {880, 80}, {1109, 80}, {1319, 95}, {1175, 70}, {1568, 130}, {0, 0} } },
  // 4: CURIOSO
  { "CURIOSO",      932, 110, 170,   0, 3, { {659, 65}, {831, 65}, {1245, 110}, {0, 0}, {0, 0}, {0, 0} } },
  // 5: SURPRESO
  { "SURPRESO",    1397, 140, 200, 140, 3, { {587, 45}, {1397, 90}, {1760, 80}, {0, 0}, {0, 0}, {0, 0} } },
  // 6: ANIMADO
  { "ANIMADO",     1109, 230, 120,   0, 4, { {880, 55}, {1109, 55}, {1319, 65}, {1760, 90}, {0, 0}, {0, 0} } },
  // 7: BRINCALHAO
  { "BRINCALHAO",  1175, 190, 160,  30, 5, { {988, 50}, {784, 45}, {1175, 55}, {1480, 55}, {1976, 85}, {0, 0} } },
  // 8: CONFIANTE
  { "CONFIANTE",    880, 200,  80,   0, 4, { {659, 70}, {880, 70}, {1109, 80}, {1319, 110}, {0, 0}, {0, 0} } },
  // 9: VITORIOSO
  { "VITORIOSO",   1568, 255, 220,  20, 6, { {1047, 65}, {1319, 65}, {1568, 70}, {2093, 110}, {1568, 60}, {2093, 150} } },
  // 10: FOCADO
  { "FOCADO",       831,  60, 190,   0, 2, { {831, 50}, {988, 65}, {0, 0}, {0, 0}, {0, 0}, {0, 0} } },
  // 11: ESTRATEGICO
  { "ESTRATEGICO",  932,  90, 210,  20, 4, { {740, 55}, {932, 55}, {831, 55}, {1245, 95}, {0, 0}, {0, 0} } },
  // 12: SURPRESA_BOA
  { "SURPRESA_BOA",1245, 240, 150,  30, 4, { {784, 50}, {1175, 60}, {1568, 70}, {1976, 105}, {0, 0}, {0, 0} } },
  // 13: GRATO
  { "GRATO",        880, 180, 110,  70, 4, { {784, 75}, {988, 75}, {1175, 85}, {1047, 115}, {0, 0}, {0, 0} } },
  // 14: ORGULHOSO
  { "ORGULHOSO",   1175, 240, 190,  20, 5, { {880, 65}, {1175, 65}, {1480, 75}, {1760, 90}, {2217, 120}, {0, 0} } },
  // 15: TRISTE
  { "TRISTE",       330,   0,  55,  40, 3, { {494, 110}, {415, 115}, {330, 160}, {0, 0}, {0, 0}, {0, 0} } },
  // 16: DECEPCIONADO
  { "DECEPCIONADO", 370,   0,  75,  65, 3, { {554, 90}, {440, 95}, {349, 145}, {0, 0}, {0, 0}, {0, 0} } },
  // 17: BRAVO
  { "BRAVO",        220,   0,  20, 245, 4, { {311, 75}, {233, 75}, {196, 85}, {165, 125}, {0, 0}, {0, 0} } },
  // 18: IRRITADO
  { "IRRITADO",     277,   0,  60, 210, 3, { {392, 60}, {294, 60}, {247, 95}, {0, 0}, {0, 0}, {0, 0} } },
  // 19: ASSUSTADO
  { "ASSUSTADO",   1480,  40, 140, 220, 4, { {1480, 40}, {932, 40}, {1661, 45}, {740, 80}, {0, 0}, {0, 0} } },
  // 20: CONFUSO
  { "CONFUSO",      622,  50, 160,  50, 4, { {622, 65}, {740, 65}, {554, 70}, {698, 90}, {0, 0}, {0, 0} } },
  // 21: SONOLENTO
  { "SONOLENTO",    294,  10,  30,   0, 3, { {440, 130}, {349, 140}, {262, 190}, {0, 0}, {0, 0}, {0, 0} } },
  // 22: ENTEDIADO
  { "ENTEDIADO",    392,  20,  45,  10, 3, { {494, 110}, {466, 110}, {392, 145}, {0, 0}, {0, 0}, {0, 0} } },
  // 23: PENSATIVO
  { "PENSATIVO",    698,  65, 140,  15, 3, { {587, 80}, {698, 80}, {831, 110}, {0, 0}, {0, 0}, {0, 0} } }
};

class MochiAudioEngine {
public:
  void begin(uint8_t pinBuzzer) {
    _pin = pinBuzzer;
    _ativo = false;
    _idxNota = 0;
    _totalNotas = 0;
    _proximaTrocaMs = 0;
    _silenciado = false;
    pinMode(_pin, OUTPUT);
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcAttach(_pin, 2000, 8);
    ledcWriteTone(_pin, 0);
#else
    noTone(_pin);
#endif
  }

  void setSilenciado(bool sil) {
    _silenciado = sil;
    if (_silenciado) parar();
  }

  bool isSilenciado() const { return _silenciado; }
  bool isTocando() const { return _ativo; }

  void parar() {
    _ativo = false;
    _totalNotas = 0;
    _idxNota = 0;
    escreverTom(0);
  }

  // Toca a melodia caracteristica de um dos 24 sentimentos sem bloquear o loop
  void tocarSentimento(SentimentoMochi s) {
    if (_silenciado) return;
    if (s >= SENT_TOTAL_COUNT) s = SENT_NEUTRO;

    PerfilSentimento perfil;
    memcpy_P(&perfil, &PERFIS_SENTIMENTOS[s], sizeof(PerfilSentimento));

    uint8_t count = perfil.numNotas;
    if (count == 0) return;
    if (count > 6) count = 6;

    for (uint8_t i = 0; i < count; i++) {
      _fila[i] = perfil.notas[i];
    }
    _totalNotas = count;
    _idxNota = 0;
    _ativo = true;
    iniciarNotaAtual(millis());
  }

  // Gera vocalizacao silabica curta estilo R2-D2 sincronizada com falas no OLED
  void vocalizarFala(SentimentoMochi s, const char* texto) {
    if (_silenciado || !texto || texto[0] == '\0') return;
    // Se uma melodia longa de evento importante ja estiver tocando, nao atropela
    if (_ativo && _totalNotas >= 4) return;

    if (s >= SENT_TOTAL_COUNT) s = SENT_NEUTRO;
    uint16_t base = pgm_read_word(&PERFIS_SENTIMENTOS[s].pitchBase);
    if (base < 180) base = 600;

    uint8_t silabas = 0;
    uint32_t hash = 2166136261UL;
    for (size_t i = 0; texto[i] != '\0' && silabas < 5; i++) {
      char c = texto[i];
      hash ^= (uint8_t)c;
      hash *= 16777619UL;
      if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' ||
          c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U' ||
          c == '!' || c == '?') {
        int16_t delta = (int16_t)((hash % 360) - 140);
        int32_t freq = (int32_t)base + delta;
        if (c == '?') freq += 220;
        if (c == '!') freq += 160;
        if (freq < 180) freq = 180;
        if (freq > 2600) freq = 2600;
        _fila[silabas].freq = (uint16_t)freq;
        _fila[silabas].durMs = (uint16_t)(34 + (hash % 24));
        silabas++;
      }
    }

    if (silabas == 0) {
      _fila[0] = { base, 45 };
      _fila[1] = { (uint16_t)(base + 140), 50 };
      silabas = 2;
    }

    _totalNotas = silabas;
    _idxNota = 0;
    _ativo = true;
    iniciarNotaAtual(millis());
  }

  // Bipe curto imediato para eventos rapidos de fisica (ex.: rebatida na raquete)
  void tocarBipeCurto(uint16_t freq, uint16_t durMs) {
    if (_silenciado || _ativo) return;
    _fila[0] = { freq, durMs };
    _totalNotas = 1;
    _idxNota = 0;
    _ativo = true;
    iniciarNotaAtual(millis());
  }

  void update(uint32_t agoraMs) {
    if (!_ativo) return;
    if ((int32_t)(agoraMs - _proximaTrocaMs) >= 0) {
      _idxNota++;
      if (_idxNota >= _totalNotas) {
        parar();
      } else {
        iniciarNotaAtual(agoraMs);
      }
    }
  }

  static const char* nomeSentimento(SentimentoMochi s, char* outBuf, size_t outSize) {
    if (!outBuf || outSize == 0) return "";
    if (s >= SENT_TOTAL_COUNT) s = SENT_NEUTRO;
    const char* ptr = (const char*)pgm_read_ptr(&PERFIS_SENTIMENTOS[s].nome);
    strncpy_P(outBuf, ptr, outSize - 1);
    outBuf[outSize - 1] = '\0';
    return outBuf;
  }

  static void ledsDoSentimento(SentimentoMochi s, uint8_t &v, uint8_t &a, uint8_t &r) {
    if (s >= SENT_TOTAL_COUNT) s = SENT_NEUTRO;
    v = pgm_read_byte(&PERFIS_SENTIMENTOS[s].ledVerde);
    a = pgm_read_byte(&PERFIS_SENTIMENTOS[s].ledAmarelo);
    r = pgm_read_byte(&PERFIS_SENTIMENTOS[s].ledVermelho);
  }

  static SentimentoMochi parseSentimentoNome(const char* raw) {
    if (!raw) return SENT_NEUTRO;
    char norm[20];
    size_t j = 0;
    for (size_t i = 0; raw[i] != '\0' && j + 1 < sizeof(norm); i++) {
      char c = raw[i];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
      if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
      norm[j++] = c;
    }
    norm[j] = '\0';

    char cand[20];
    for (uint8_t i = 0; i < SENT_TOTAL_COUNT; i++) {
      nomeSentimento((SentimentoMochi)i, cand, sizeof(cand));
      if (strcmp(norm, cand) == 0) return (SentimentoMochi)i;
    }
    return SENT_NEUTRO;
  }

private:
  uint8_t _pin = 14;
  bool _ativo = false;
  bool _silenciado = false;
  uint8_t _idxNota = 0;
  uint8_t _totalNotas = 0;
  uint32_t _proximaTrocaMs = 0;
  NotaMochi _fila[6];

  void escreverTom(uint16_t freq) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR >= 3)
    ledcWriteTone(_pin, freq);
#else
    if (freq == 0) noTone(_pin);
    else tone(_pin, freq);
#endif
  }

  void iniciarNotaAtual(uint32_t agoraMs) {
    uint16_t f = _fila[_idxNota].freq;
    uint16_t d = _fila[_idxNota].durMs;
    if (d < 10) d = 10;
    escreverTom(f);
    _proximaTrocaMs = agoraMs + d;
  }
};

#endif // SONS_MOCHI_BUZZER_H
