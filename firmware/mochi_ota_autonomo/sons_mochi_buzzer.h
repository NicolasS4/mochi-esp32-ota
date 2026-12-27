#pragma once
#include <Arduino.h>

// Sons principais Mochi para buzzer passivo no ESP32.
// Use ledcAttach(PINO_BUZZER, 5000, 10) no setup.
// Cada nota e frequencia inicial, frequencia final, duracao ms, pausa ms.

struct NotaMochi { uint16_t f0; uint16_t f1; uint16_t dur; uint16_t pausa; };

static inline void tocarMochi(uint8_t pino, const NotaMochi* notas, size_t qtd) {
  for (size_t i = 0; i < qtd; i++) {
    uint32_t inicio = millis();
    while (millis() - inicio < notas[i].dur) {
      float t = (millis() - inicio) / (float)notas[i].dur;
      float f = expf(logf(notas[i].f0) + (logf(notas[i].f1) - logf(notas[i].f0)) * t);
      ledcWriteTone(pino, (uint32_t)f);
      delay(5);
    }
    ledcWriteTone(pino, 0);
    delay(notas[i].pausa);
  }
}

static const NotaMochi MOCHI_FELIZ[] = {{1000,1600,90,40},{1400,2000,100,30},{1800,2400,140,20}};
static const NotaMochi MOCHI_BRAVO[] = {{650,520,220,40},{500,320,180,20}};
static const NotaMochi MOCHI_CANSADO[] = {{750,600,300,160},{620,480,360,180},{520,400,450,20}};
static const NotaMochi MOCHI_RIR[] = {{1500,2100,60,35},{1700,2400,60,35},{1900,2700,90,20}};
static const NotaMochi MOCHI_CONFUSO[] = {{800,1300,160,90},{1200,850,140,90},{950,1700,200,20}};
static const NotaMochi MOCHI_TRISTE[] = {{750,600,280,120},{600,470,300,120},{500,390,400,20}};
static const NotaMochi MOCHI_SURPRESO[] = {{1100,1600,90,40},{1500,2300,120,40},{2000,3000,160,20}};
static const NotaMochi MOCHI_CARINHO[] = {{1000,1600,220,70},{1400,2000,260,20}};
static const NotaMochi MOCHI_MEDO[] = {{1200,1450,300,40},{1100,800,180,20}};
static const NotaMochi MOCHI_CURIOSO[] = {{1100,1500,90,50},{1400,1900,100,50},{1700,2400,150,20}};
static const NotaMochi MOCHI_ORGULHOSO[] = {{1000,1500,100,40},{1400,2100,120,40},{1900,2800,200,20}};
static const NotaMochi MOCHI_VERGONHA[] = {{1200,1600,100,60},{1400,1100,120,20}};
static const NotaMochi MOCHI_ACORDANDO[] = {{700,1100,120,40},{1050,1600,120,40},{1500,2300,180,20}};
static const NotaMochi MOCHI_DORMINDO[] = {{1100,600,420,80},{700,400,500,20}};
static const NotaMochi MOCHI_OI[] = {{900,1400,100,40},{1300,1900,110,40},{1800,2500,160,20}};
static const NotaMochi MOCHI_TCHAU[] = {{1400,1800,110,50},{1500,1050,180,20}};
static const NotaMochi MOCHI_SIM[] = {{900,1300,90,35},{1250,1800,100,35},{1750,2600,160,20}};
static const NotaMochi MOCHI_NAO[] = {{1500,1000,90,40},{1350,900,90,40},{1200,750,150,20}};
static const NotaMochi MOCHI_PENSANDO[] = {{900,1200,180,100},{1000,1350,200,20}};
static const NotaMochi MOCHI_ERRO[] = {{1500,900,200,30},{1000,500,180,20}};
static const NotaMochi MOCHI_BATERIA_FRACA[] = {{850,1200,160,60},{1050,1400,160,60},{1100,650,300,20}};
static const NotaMochi MOCHI_CHAMANDO[] = {{1600,2500,80,35},{1700,2700,80,35},{1900,3000,140,20}};
static const NotaMochi MOCHI_FALAR[] = {{1100,1500,80,40},{1400,1200,70,40},{1300,2100,150,20}};
static const NotaMochi MOCHI_BATEU[] = {{1400,2000,100,50},{1700,1000,200,20}};

#define TOCAR_MOCHI(pino, nome) tocarMochi((pino), MOCHI_##nome, sizeof(MOCHI_##nome) / sizeof(MOCHI_##nome[0]))
