#include "ntc.h"

#include <math.h>
#include <string.h>
#include "config_store.h"

// LUT: napiecie [mV] dla kazdego punktu temperatury.
// Indeks i = temp_x2 - NTC_LUT_MIN_X2, gdzie temp_x2 = temperatura x 2.
// 141 x 2 B = 282 B w RAM.
static uint16_t lut_mv[NTC_LUT_SIZE];

// true: LUT zbudowana z dopasowania Steinhart-Hart (3 punkty kalibracji).
static bool s_sh_mode = false;

// Granice wspolczynnikow SH po dopasowaniu 3-punktowym.
static const float SH_A_MIN = 0.5e-3f;
static const float SH_A_MAX = 2.5e-3f;
static const float SH_B_MIN = 0.5e-4f;
static const float SH_B_MAX = 6.0e-4f;
static const float SH_C_MIN = -2.0e-6f;
static const float SH_C_MAX = 6.0e-6f;

// -----------------------------------------------------------------------------
// Napiecie dzielnika z rezystancji NTC (wspolne dla SH i Beta, tylko float).
// -----------------------------------------------------------------------------
static uint16_t ntc_voltage_mv(float r_ntc, float r_fixed, float vcc_mv,
                               uint8_t high_side) {
  float mv;
  if (high_side) {
    // VCC -- NTC -- ADC -- R_FIXED -- GND (LUT rosnaca)
    mv = vcc_mv * r_fixed / (r_ntc + r_fixed);
  } else {
    // VCC -- R_FIXED -- ADC -- NTC -- GND (LUT malejaca)
    mv = vcc_mv * r_ntc / (r_ntc + r_fixed);
  }
  if (!(mv > 0.0f)) return 0;
  if (mv > 65535.0f) return 65535;
  return (uint16_t)(mv + 0.5f);
}

// -----------------------------------------------------------------------------
// Dopasowanie Steinhart-Hart: 1/T = A + B*ln(R) + C*(ln R)^3 do 3 punktow.
// Eliminacja Gaussa 3x3 z wyborem elementu glownego. Tylko float, jednorazowo.
// Zwraca false przy ukladzie osobliwym lub gdy wspolczynniki nie przechodza
// walidacji (zakresy + odtworzenie punktow z bledem < 0.2 C).
// -----------------------------------------------------------------------------
static bool ntc_fit_sh(float *out_a, float *out_b, float *out_c) {
  float m[3][4];
  float xs[NTC_CAL_POINTS];
  float ts_c[NTC_CAL_POINTS];

  for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
    const float r = (float)g_cfg.ntc.cal_r_ntc[i];
    if (!(r > 0.0f)) return false;
    const float t_c = (float)g_cfg.ntc.cal_t_x100[i] * 0.01f;
    const float t_k = t_c + 273.15f;
    if (!(t_k > 0.0f)) return false;

    const float x = logf(r);
    xs[i] = x;
    ts_c[i] = t_c;
    m[i][0] = 1.0f;
    m[i][1] = x;
    m[i][2] = x * x * x;
    m[i][3] = 1.0f / t_k;
  }

  float det = 1.0f;
  for (uint8_t col = 0; col < 3; ++col) {
    uint8_t pivot = col;
    float best = fabsf(m[col][col]);
    for (uint8_t row = (uint8_t)(col + 1); row < 3; ++row) {
      const float v = fabsf(m[row][col]);
      if (v > best) {
        best = v;
        pivot = row;
      }
    }
    if (best < 1.0e-12f) return false;

    if (pivot != col) {
      for (uint8_t k = col; k < 4; ++k) {
        const float tmp = m[col][k];
        m[col][k] = m[pivot][k];
        m[pivot][k] = tmp;
      }
      det = -det;
    }
    det *= m[col][col];

    for (uint8_t row = (uint8_t)(col + 1); row < 3; ++row) {
      const float factor = m[row][col] / m[col][col];
      for (uint8_t k = col; k < 4; ++k) {
        m[row][k] -= factor * m[col][k];
      }
    }
  }
  if (fabsf(det) < 1.0e-12f) return false;

  float sol[3];
  for (int8_t row = 2; row >= 0; --row) {
    float sum = m[row][3];
    for (uint8_t k = (uint8_t)(row + 1); k < 3; ++k) {
      sum -= m[row][k] * sol[k];
    }
    sol[row] = sum / m[row][row];
  }

  const float a = sol[0];
  const float b = sol[1];
  const float c = sol[2];

  if (!(a >= SH_A_MIN && a <= SH_A_MAX)) return false;
  if (!(b >= SH_B_MIN && b <= SH_B_MAX)) return false;
  if (!(c >= SH_C_MIN && c <= SH_C_MAX)) return false;

  // Sanity: SH musi odtworzyc 3 punkty wejsciowe z bledem < 0.2 C.
  for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
    const float x = xs[i];
    const float inv_t = a + b * x + c * x * x * x;
    if (!(inv_t > 0.0f)) return false;
    const float t_c = 1.0f / inv_t - 273.15f;
    float err = t_c - ts_c[i];
    if (err < 0.0f) err = -err;
    if (err >= 0.2f) return false;
  }

  *out_a = a;
  *out_b = b;
  *out_c = c;
  return true;
}

// -----------------------------------------------------------------------------
// Budowa LUT: SH (gdy 3 punkty i poprawne dopasowanie) albo model Beta.
// Uruchamiane raz w setup() oraz po zmianie parametrow NTC / kalibracji.
// -----------------------------------------------------------------------------
void ntc_build_lut() {
  const float r_fixed = (float)g_cfg.ntc.r_fixed;
  const float vcc_mv = (float)g_cfg.ntc.vcc_mv;
  const uint8_t high_side = g_cfg.ntc.high_side;

  s_sh_mode = false;

  bool use_sh = false;
  float a = 0.0f, b = 0.0f, c = 0.0f;
  if (g_cfg.ntc.cal_count == NTC_CAL_POINTS) {
    if (ntc_fit_sh(&a, &b, &c)) {
      use_sh = true;
    } else {
#ifdef DELTA_SELFTEST
      Serial.println("NTC: dopasowanie SH odrzucone, uzywam modelu beta");
#endif
    }
  }

  if (use_sh) {
    // Rozwiazanie Newtona: C*x^3 + B*x + A - 1/T = 0, x = ln(R).
    bool ok = true;
    for (int i = 0; i < NTC_LUT_SIZE; ++i) {
      const float t_k = (float)(NTC_LUT_MIN_X2 + i) * 0.5f + 273.15f;
      const float target = 1.0f / t_k;
      float x = 9.2103404f;  // ln(10000) = R25

      bool converged = false;
      for (uint8_t it = 0; it < 12; ++it) {
        const float x2 = x * x;
        const float f = c * x2 * x + b * x + a - target;
        const float fp = 3.0f * c * x2 + b;
        if (fabsf(fp) < 1.0e-12f) {
          ok = false;
          break;
        }
        const float dx = f / fp;
        x -= dx;
        if (fabsf(dx) < 1.0e-6f) {
          converged = true;
          break;
        }
      }
      if (!ok) break;
      if (!converged) {
        ok = false;
        break;
      }

      const float r_ntc = expf(x);
      if (!(r_ntc > 0.0f) || r_ntc > 1.0e9f) {
        ok = false;
        break;
      }
      lut_mv[i] = ntc_voltage_mv(r_ntc, r_fixed, vcc_mv, high_side);
    }

    if (ok) {
      s_sh_mode = true;
#ifdef DELTA_SELFTEST
      Serial.printf("NTC SH aktywne: A=%.6f B=%.6f C=%.9f\n", a, b, c);
#endif
      return;
    }
#ifdef DELTA_SELFTEST
    Serial.println("NTC: rozwiazanie SH nie zbiezne, uzywam modelu beta");
#endif
  }

  // Model Beta (istniejacy, bez zmian).
  const float r0 = (float)g_cfg.ntc.r0;
  const float beta = (float)g_cfg.ntc.beta;
  const float t0_k = (float)g_cfg.ntc.t0_x100 * 0.01f;   // T0 w kelwinach
  const float inv_t0 = 1.0f / t0_k;

  for (int i = 0; i < NTC_LUT_SIZE; ++i) {
    const int temp_x2 = NTC_LUT_MIN_X2 + i;       // -60..80
    const float T_c = (float)temp_x2 * 0.5f;      // -30.0..+40.0 C
    const float T_k = T_c + 273.15f;

    // R(T) = R0 * exp(B * (1/T - 1/T0))
    const float r_ntc = r0 * expf(beta * (1.0f / T_k - inv_t0));
    lut_mv[i] = ntc_voltage_mv(r_ntc, r_fixed, vcc_mv, high_side);
  }
}

bool ntc_sh_active() {
  return s_sh_mode;
}

// -----------------------------------------------------------------------------
// Lookup LUT - hot path, zero FPU (tylko porownania uint16_t).
// Dla NTC_HIGH_SIDE=1 LUT jest rosnaca, dla 0 - malejaca.
// -----------------------------------------------------------------------------
int16_t ntc_lookup(uint16_t mv) {
  const uint8_t last = NTC_LUT_SIZE - 1;
  const bool ascending = (lut_mv[0] <= lut_mv[last]);

  const uint16_t lo_mv = ascending ? lut_mv[0] : lut_mv[last];
  const uint16_t hi_mv = ascending ? lut_mv[last] : lut_mv[0];
  if (mv < lo_mv || mv > hi_mv) return TEMP_OUT_OF_RANGE;

  // Binary search: szukamy dwoch sasiadow lo/hi obejmujacych mv.
  uint8_t lo = 0;
  uint8_t hi = last;
  while ((uint8_t)(hi - lo) > 1) {
    const uint8_t mid = (uint8_t)((lo + hi) >> 1);
    const bool go_up = ascending ? (lut_mv[mid] <= mv) : (lut_mv[mid] >= mv);
    if (go_up) lo = mid;
    else hi = mid;
  }

  const uint16_t d_lo = (mv >= lut_mv[lo]) ? (uint16_t)(mv - lut_mv[lo])
                                           : (uint16_t)(lut_mv[lo] - mv);
  const uint16_t d_hi = (mv >= lut_mv[hi]) ? (uint16_t)(mv - lut_mv[hi])
                                           : (uint16_t)(lut_mv[hi] - mv);
  const uint8_t idx = (d_hi < d_lo) ? hi : lo;

  return (int16_t)(NTC_LUT_MIN_X2 + idx);
}

// -----------------------------------------------------------------------------
// Probkowanie: 32 x analogReadMilliVolts(), suma uint32_t, srednia uint16_t.
// -----------------------------------------------------------------------------
uint16_t ntc_sample_mv() {
  return ntc_sample_mv_n(NTC_SAMPLE_COUNT);
}

// -----------------------------------------------------------------------------
// Probkowanie n probek (64 przy zapisie punktu, 8 dla /api/ntc_live).
// WDT karmiony co 8 probek; bez delay().
// -----------------------------------------------------------------------------
uint16_t ntc_sample_mv_n(uint8_t n) {
  if (n == 0) n = 1;
  uint32_t sum = 0;
  for (uint8_t i = 0; i < n; ++i) {
    sum += analogReadMilliVolts(NTC_ADC_PIN);
    if (((i & 7U) == 7U) || (uint8_t)(i + 1) == n) wdt_feed();
    if ((uint8_t)(i + 1) < n) delayMicroseconds(200);
  }
  return (uint16_t)((sum + (uint32_t)(n / 2U)) / n);
}

// -----------------------------------------------------------------------------
// Rezystancja NTC z napiecia ADC [mV] (dzielnik z g_cfg.ntc).
// Arytmetyka uint64 - zero FPU. V_adc >= VCC lub V_adc == 0 -> blad.
// -----------------------------------------------------------------------------
uint32_t ntc_mv_to_r(uint16_t mv, bool *ok) {
  if (ok) *ok = false;

  const uint32_t vcc = g_cfg.ntc.vcc_mv;
  if (mv == 0 || (uint32_t)mv >= vcc) return 0;

  const uint64_t r_fixed = (uint64_t)g_cfg.ntc.r_fixed;
  uint64_t num;
  uint64_t den;
  if (g_cfg.ntc.high_side) {
    // VCC -> NTC -> ADC -> R_FIXED -> GND
    num = r_fixed * (uint64_t)(vcc - (uint32_t)mv);
    den = (uint64_t)mv;
  } else {
    // VCC -> R_FIXED -> ADC -> NTC -> GND
    num = r_fixed * (uint64_t)mv;
    den = (uint64_t)(vcc - (uint32_t)mv);
  }
  if (den == 0) return 0;

  const uint64_t r = (num + den / 2U) / den;
  if (r == 0 || r > 4294967295ULL) return 0;

  if (ok) *ok = true;
  return (uint32_t)r;
}

// -----------------------------------------------------------------------------
// Weryfikacja monotonicznosci 3 punktow kalibracyjnych.
// Po posortowaniu wg temperatury rezystancja musi malec (tolerancja 5%).
// Punkty o tej samej temperaturze sa odrzucane.
// -----------------------------------------------------------------------------
bool ntc_cal_monotonic(const int16_t t_x100[NTC_CAL_POINTS],
                       const uint32_t r_ntc[NTC_CAL_POINTS]) {
  if (!t_x100 || !r_ntc) return false;

  int16_t ts[NTC_CAL_POINTS];
  uint32_t rs[NTC_CAL_POINTS];
  for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
    ts[i] = t_x100[i];
    rs[i] = r_ntc[i];
  }

  // Sortowanie babelkowe 3 elementow (rosnaco wg T).
  for (uint8_t i = 0; i < (NTC_CAL_POINTS - 1); ++i) {
    for (uint8_t j = 0; j < (uint8_t)(NTC_CAL_POINTS - 1 - i); ++j) {
      if (ts[j] > ts[j + 1]) {
        const int16_t tt = ts[j];
        ts[j] = ts[j + 1];
        ts[j + 1] = tt;
        const uint32_t rr = rs[j];
        rs[j] = rs[j + 1];
        rs[j + 1] = rr;
      }
    }
  }

  for (uint8_t i = 1; i < NTC_CAL_POINTS; ++i) {
    if (ts[i] == ts[i - 1]) return false;
    // R musi malec; dopuszczalny wzrost do 5%.
    const uint32_t prev = rs[i - 1];
    if (rs[i] > prev + prev / 20U) return false;
  }
  return true;
}

// -----------------------------------------------------------------------------
// Odczyt NTC: probki -> mV -> LUT -> offset_x2 -> temperatura x 2.
// Zero FPU.
// -----------------------------------------------------------------------------
NtcReading ntc_read() {
  NtcReading out;
  out.mv = ntc_sample_mv();
  out.temp_x2 = 0;
  out.valid = false;

  const int16_t temp_x2 = ntc_lookup(out.mv);
  if (temp_x2 != TEMP_OUT_OF_RANGE) {
    // Offset koryguje blad czujnika; wynik moze wyjsc poza zakres LUT - to OK.
    out.temp_x2 = (int16_t)(temp_x2 + g_cfg.ntc.offset_x2);
    out.valid = true;
  }
  return out;
}
