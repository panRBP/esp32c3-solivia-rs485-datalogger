#pragma once

#include <Arduino.h>
#include "delta_protocol.h"

// -----------------------------------------------------------------------------
// Historia pomiarow PV w RAM: ring dni, po jednej probce na minute.
// Probka = srednia moc AC z minuty / PV_HIST_W_PER_LSB, clamp do 255.
// Dzien startuje przy pierwszym udanym pollu z v_dc_v > 0 danego dnia
// kalendarzowego (lokalny czas z TZ), nie o polnocy.
// Wymaga NTP (time >= 1700000000): bez czasu nie rotuje i nie zapisuje.
// -----------------------------------------------------------------------------

#define PV_HIST_DAYS 5
#define PV_HIST_MINUTES 1100
#define PV_HIST_W_PER_LSB 10

typedef struct {
  uint32_t ts_start;              // Unix time pierwszego DC > 0 danego dnia
  uint16_t samples;               // ile minut juz zapisano (0..1100)
  uint8_t data[PV_HIST_MINUTES];  // moc AC / 10 W, clamp 0..255
} PvDay;                          // sizeof = 1108 B

void pv_history_init(void);
void pv_history_add_sample(const DeltaReadings &fresh);
const PvDay *pv_history_get_day(uint8_t age); // 0 = dzis, 4 = najstarszy
uint8_t pv_history_head(void);
