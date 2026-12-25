#pragma once

#include <Arduino.h>
#include "config.h"

// Parametry NTC (zapis w config.txt /config.txt, wylacznie liczby calkowite).
struct NtcParams {
  uint32_t r_fixed;      // rezystor stalego dzielnika [ohm]
  uint8_t high_side;     // 1: VCC->NTC->ADC->R_FIXED->GND, 0: VCC->R_FIXED->ADC->NTC->GND
  uint16_t beta;         // wspolczynnik Beta
  uint32_t r0;           // R0 [ohm]
  uint16_t t0_x100;      // T0 x 100 [K] (29815 = 298.15 K)
  uint16_t vcc_mv;       // napiecie zasilania dzielnika [mV]
  int8_t offset_x2;      // offset kalibracyjny [0.5 C], -20..+20

  // Kalibracja 3-punktowa Steinhart-Hart (0..3 punkty; R=0 oznacza pusty slot).
  uint8_t cal_count;                          // liczba zapisanych punktow
  int16_t cal_t_x100[NTC_CAL_POINTS];         // temperatura x 100 [0.01 C]
  uint32_t cal_r_ntc[NTC_CAL_POINTS];         // rezystancja NTC [ohm]
};

struct NtcReading {
  int16_t temp_x2;       // temperatura x 2 [0.5 C] z offsetem; wazne gdy valid
  uint16_t mv;           // usredniony odczyt ADC [mV]
  bool valid;            // false: mV poza zakresem LUT
};

// Buduje LUT 141 punktow (mV) z modelu SH (3 punkty kalibracji) albo Beta.
// Jedyne miejsce w firmware, gdzie uzywane sa float/expf/logf.
void ntc_build_lut();

// true gdy LUT zostala zbudowana z dopasowania Steinhart-Hart (3 punkty).
bool ntc_sh_active();

// Lookup LUT (zero FPU): najblizszy punkt wg mV.
// Zwraca temp_x2 (-60..80) albo TEMP_OUT_OF_RANGE (-32768).
int16_t ntc_lookup(uint16_t mv);

// Srednia z NTC_SAMPLE_COUNT probek analogReadMilliVolts() [mV].
uint16_t ntc_sample_mv();

// Srednia z n probek analogReadMilliVolts() [mV], WDT karmiony co 8 probek.
uint16_t ntc_sample_mv_n(uint8_t n);

// Przelicza napiecie ADC [mV] na rezystancje NTC [ohm] (dzielnik z g_cfg.ntc).
// Zwraca true w ok; moze uzyc arytmetyki uint64 (bez float).
uint32_t ntc_mv_to_r(uint16_t mv, bool *ok);

// Sprawdza monotonicznosc 3 punktow: po posortowaniu wg T rezystancja musi
// malec (tolerancja 5%).
bool ntc_cal_monotonic(const int16_t t_x100[NTC_CAL_POINTS],
                       const uint32_t r_ntc[NTC_CAL_POINTS]);

// Probkuje NTC, liczy temperature z LUT i dodaje offset_x2.
NtcReading ntc_read();
