#include "pv_history.h"

#include <string.h>
#include <time.h>

// Ring dni: rotacja tylko indeksem, zero memmove.
static PvDay pv_hist[PV_HIST_DAYS];
static uint8_t pv_head = 0;
static uint32_t g_pv_last_day_key = 0;
static uint32_t g_pv_accum_sum = 0;
static uint32_t g_pv_accum_cnt = 0;
static uint32_t g_pv_notime_log_ms = 0;

static_assert(sizeof(PvDay) == 1108, "PvDay size must be 1108 B");

void pv_history_init(void) {
  memset(pv_hist, 0, sizeof(pv_hist));
  pv_head = 0;
  g_pv_last_day_key = 0;
  g_pv_accum_sum = 0;
  g_pv_accum_cnt = 0;
  g_pv_notime_log_ms = 0;
}

void pv_history_add_sample(const DeltaReadings &fresh) {
  const time_t tnow = time(nullptr);
  if (tnow < (time_t)1700000000) {
    // Brak synchronizacji NTP: nie rotuj, nie zapisuj, loguj raz na minute.
    const uint32_t ms = millis();
    if ((uint32_t)(ms - g_pv_notime_log_ms) >= 60000U) {
      g_pv_notime_log_ms = ms;
      UsbDiag.println(F("PV HIST: brak synchronizacji NTP - probka pominieta"));
    }
    return;
  }
  const uint32_t now = (uint32_t)tnow;

  // 1. Zmiana daty kalendarzowej (lokalnej, TZ ustawione w setup()).
  struct tm tmv;
  localtime_r(&tnow, &tmv);
  const uint32_t today_key = (uint32_t)(tmv.tm_year + 1900) * 10000UL +
                             (uint32_t)(tmv.tm_mon + 1) * 100UL +
                             (uint32_t)tmv.tm_mday;
  if (today_key != g_pv_last_day_key) {
    g_pv_last_day_key = today_key;
    pv_head = (uint8_t)((pv_head + 1) % PV_HIST_DAYS);
    memset(&pv_hist[pv_head], 0, sizeof(PvDay));
    g_pv_accum_sum = 0;
    g_pv_accum_cnt = 0;
  }

  PvDay *day = &pv_hist[pv_head];

  // 2. Start dnia: pierwsze DC > 0.
  if (day->ts_start == 0) {
    if (fresh.v_dc_v > 0) {
      day->ts_start = now;
      g_pv_accum_sum = 0;
      g_pv_accum_cnt = 0;
    } else {
      return; // dzien jeszcze nie wystartowal
    }
  }

  if (now < day->ts_start) return; // czas cofnal sie po korekcie NTP

  // 3. Finalizacja minuty (przed dodaniem biezacej probki).
  const uint32_t elapsed = now - day->ts_start;
  const uint32_t next_write_at = (uint32_t)(day->samples + 1U) * 60U;
  if (elapsed >= next_write_at && day->samples < PV_HIST_MINUTES) {
    const uint32_t avg_w = (g_pv_accum_cnt > 0) ? (g_pv_accum_sum / g_pv_accum_cnt) : 0;
    day->data[day->samples] = (avg_w >= 2550UL) ? 255U : (uint8_t)(avg_w / PV_HIST_W_PER_LSB);
    day->samples += 1;
    g_pv_accum_sum = 0;
    g_pv_accum_cnt = 0;
  }

  // 4. Dodaj biezaca probke (tylko gdy dzien wystartowal).
  g_pv_accum_sum += fresh.p_ac_w;
  g_pv_accum_cnt += 1;
}

const PvDay *pv_history_get_day(uint8_t age) {
  if (age >= PV_HIST_DAYS) return nullptr;
  return &pv_hist[(pv_head + PV_HIST_DAYS - age) % PV_HIST_DAYS];
}

uint8_t pv_history_head(void) { return pv_head; }
