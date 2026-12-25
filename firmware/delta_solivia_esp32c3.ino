#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Update.h>
#include <WiFiManager.h>
#include <esp_task_wdt.h>
#include <esp_sntp.h>
#include <time.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "config_store.h"
#include "ntc.h"
#include "delta_protocol.h"
#include "pv_history.h"
#include "alarm_history.h"
#include "web_ui.h"

// -----------------------------------------------------------------------------
// Globalne obiekty i ostatnie znane dane
// -----------------------------------------------------------------------------
WebServer server(80);

static DeltaReadings g_readings = {};
static uint8_t g_power_limit_pct = 0;
static bool g_delta_valid = false;

// Statystyki dzienne i statusy: aktualizowane co 10-ty poprawny odczyt.
#define STATS_EVERY_N_POLLS 10
static uint8_t g_stats_poll_div = 0;
static bool g_stats_valid = false;
static uint16_t g_day_ac_energy_raw = 0;
static uint16_t g_max_ac_current_x10 = 0;
static uint16_t g_max_ac_voltage_v = 0;
static uint16_t g_max_ac_power_w = 0;
static uint32_t g_total_ac_energy_raw = 0; // 0.1 kWh (x100 Wh)
static uint8_t g_status[DELTA_STATUS_COUNT] = {0};
static uint32_t g_last_delta_ok_ms = 0;
static uint32_t g_last_poll_ms = 0;
static uint32_t g_last_ntc_ms = 0;
static NtcReading g_ntc = {0, 0, false};

// Stan OTA (POST /update)
static bool g_ota_ok = false;
static bool g_ota_denied = false;

// Stan NTP
static volatile bool g_ntp_sync_event = false;
static bool g_ntp_synced = false;
static bool g_ntp_waiting = false;
static uint32_t g_ntp_last_attempt_ms = 0;
static uint32_t g_ntp_last_sync_ms = 0;
static uint32_t g_ntp_last_sync_epoch = 0;
static char g_ntp_applied_server[NTP_SERVER_LEN];
static uint32_t g_ntp_applied_interval_s = 0;

// Diagnostyka USB (Serial CDC, COM7): logi startu, WiFi i kazdego odczytu RS-485.

// Bufor strony HTML wspoldzielony przez handleRoot() i handleNtcGet().
// Rozmiar = wieksza z zapisanych stron (stala kompilacji, z NUL).
#define PAGE_BUF_SIZE (sizeof(INDEX_HTML) > sizeof(NTC_HTML) ? sizeof(INDEX_HTML) : sizeof(NTC_HTML))
static char g_page[PAGE_BUF_SIZE];

// Prototypy
static void poll_delta();
static void ntp_apply_config();
static void handleRoot();
static void handleApi();
static void handleConfigPost();
static void handlePowerLimitPost();
static void handleNtcGet();
static void handleNtcPost();
static void handleNtcPointPost();
static void handleLiveGet();
static void handleNtcLiveApi();
static void handleHistoryPage();
static void handleHistoryApi();
static void handleHistoryList();
static void handleHistoryDay();
static void handleAlarms();
static void handleCommonJs();
static void handleInfoGet();
static void handleUpdateGet();
static void handleUpdatePost();
static void handleUpdateUpload();
static void handleNotFound();

// -----------------------------------------------------------------------------
// Pomocnicze funkcje HTTP (tylko liczby calkowite)
// -----------------------------------------------------------------------------
static bool get_int_arg(const char *name, long min_v, long max_v, long *out) {
  if (!server.hasArg(name) || !out) return false;

  const String value = server.arg(name);
  const char *s = value.c_str();
  char *end = nullptr;
  errno = 0;
  const long v = strtol(s, &end, 10);
  if (end == s || errno == ERANGE) return false;
  while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
  if (*end != '\0') return false;
  if (v < min_v || v > max_v) return false;

  *out = v;
  return true;
}

// Parsuje "-20.5" / "25" / "0.0" / "+12,5" -> temp_x100 (-2050 / 2500 / 0 / 1250).
// Recznie, bez float (C3 nie ma FPU). Akceptuje kropke i przecinek.
static bool parse_temp_c_to_x100(const char *s, long *out_x100) {
  if (!s || !out_x100) return false;
  while (*s == ' ' || *s == '\t') ++s;

  bool neg = false;
  if (*s == '-') {
    neg = true;
    ++s;
  } else if (*s == '+') {
    ++s;
  }

  long int_part = 0;
  uint8_t int_digits = 0;
  while (*s >= '0' && *s <= '9') {
    int_part = int_part * 10 + (long)(*s - '0');
    if (int_part > 10000) return false;   // sanity: max 100 C
    ++s;
    ++int_digits;
  }
  if (int_digits == 0) return false;

  long frac_part = 0;
  uint8_t frac_digits = 0;
  if (*s == '.' || *s == ',') {
    ++s;
    while (*s >= '0' && *s <= '9' && frac_digits < 2) {
      frac_part = frac_part * 10 + (long)(*s - '0');
      ++s;
      ++frac_digits;
    }
    while (*s >= '0' && *s <= '9') ++s;   // ignoruj reszte po 2 cyfrach
  }
  while (frac_digits < 2) {
    frac_part *= 10;
    ++frac_digits;
  }
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
  if (*s != '\0') return false;

  long val = int_part * 100 + frac_part;
  if (neg) val = -val;
  if (val < NTC_CAL_T_X100_MIN || val > NTC_CAL_T_X100_MAX) return false;
  *out_x100 = val;
  return true;
}

// Parsuje "39825" / "39825.0" / "39825,05" kWh -> Wh (tylko liczba calkowita).
static bool parse_kwh_to_wh(const char *s, uint32_t *out) {
  if (!s || !out) return false;
  while (*s == ' ' || *s == '\t') ++s;

  uint64_t whole = 0;
  uint8_t digits = 0;
  while (*s >= '0' && *s <= '9') {
    whole = whole * 10ULL + (uint64_t)(*s - '0');
    if (whole > (uint64_t)(TOTAL_ENERGY_OFFSET_MAX_WH / 1000UL)) return false;
    ++s;
    ++digits;
  }
  if (digits == 0) return false;

  uint64_t frac = 0;
  uint8_t frac_digits = 0;
  if (*s == '.' || *s == ',') {
    ++s;
    while (*s >= '0' && *s <= '9' && frac_digits < 3) {
      frac = frac * 10ULL + (uint64_t)(*s - '0');
      ++s;
      ++frac_digits;
    }
    while (*s >= '0' && *s <= '9') ++s;
  }
  while (frac_digits < 3) {
    frac *= 10ULL;
    ++frac_digits;
  }
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
  if (*s != '\0') return false;

  const uint64_t wh = whole * 1000ULL + frac;
  if (wh > (uint64_t)TOTAL_ENERGY_OFFSET_MAX_WH) return false;
  *out = (uint32_t)wh;
  return true;
}

// Formatuje offset [Wh] jako kWh z jednym miejscem po przecinku (np. 39825.0).
static void format_kwh(char *out, size_t cap, uint32_t wh) {
  snprintf(out, cap, "%lu.%lu", (unsigned long)(wh / 1000UL),
           (unsigned long)((wh % 1000UL) / 100UL));
}

static void send_bad_request(const char *msg) {
  server.send(400, "text/plain; charset=utf-8", msg);
}

static void redirect_root() {
  server.sendHeader("Location", "/");
  server.send(303, "text/plain", String());
}

static void handleNotFound() {
  server.send(404, "text/plain; charset=utf-8", "Not found");
}

// Zamienia pierwsze wystapienie tokenu w buforze na wartosc (bezpiecznie, w miejscu).
static void replace_token(char *buf, size_t cap, const char *tok, const char *val) {
  char *p = strstr(buf, tok);
  if (!p) return;
  const size_t tlen = strlen(tok);
  const size_t vlen = strlen(val);
  const size_t rest = strlen(p + tlen);
  if ((size_t)(p - buf) + vlen + rest + 1 > cap) return;
  memmove(p + vlen, p + tlen, rest + 1);
  memcpy(p, val, vlen);
}

static void replace_token_int(char *buf, size_t cap, const char *tok, long value) {
  char num[24];
  snprintf(num, sizeof(num), "%ld", value);
  replace_token(buf, cap, tok, num);
}

// -----------------------------------------------------------------------------
// GET / - strona z danymi i formularzem konfiguracji
// -----------------------------------------------------------------------------
static void handleRoot() {
  const size_t len = sizeof(INDEX_HTML) - 1;
  if (len + 1 > sizeof(g_page)) {
    server.send(500, "text/plain; charset=utf-8", "Page too large");
    return;
  }
  memcpy_P(g_page, INDEX_HTML, len + 1);

  replace_token_int(g_page, sizeof(g_page), "@@REFRESH@@", (long)g_cfg.refresh_ms);
  {
    char kwh[24];
    format_kwh(kwh, sizeof(kwh), g_cfg.total_energy_offset_wh);
    replace_token(g_page, sizeof(g_page), "@@TOTOFFKWH@@", kwh);
  }
  replace_token(g_page, sizeof(g_page), "@@NTPSERVER@@", g_cfg.ntp_server);
  replace_token_int(g_page, sizeof(g_page), "@@NTPINT@@", (long)g_cfg.ntp_interval_s);
  replace_token_int(g_page, sizeof(g_page), "@@RFIXED@@", (long)g_cfg.ntc.r_fixed);
  replace_token_int(g_page, sizeof(g_page), "@@HIGHSIDE@@", (long)g_cfg.ntc.high_side);
  replace_token_int(g_page, sizeof(g_page), "@@BETA@@", (long)g_cfg.ntc.beta);
  replace_token_int(g_page, sizeof(g_page), "@@R0@@", (long)g_cfg.ntc.r0);
  replace_token_int(g_page, sizeof(g_page), "@@T0X100@@", (long)g_cfg.ntc.t0_x100);
  replace_token_int(g_page, sizeof(g_page), "@@VCCMV@@", (long)g_cfg.ntc.vcc_mv);
  replace_token_int(g_page, sizeof(g_page), "@@OFFSET@@", (long)g_cfg.ntc.offset_x2);

  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", g_page);
}

// -----------------------------------------------------------------------------
// GET /api - JSON budowany przez snprintf, wylacznie formaty calkowite.
// -----------------------------------------------------------------------------
static void handleApi() {
  char iso[24];
  char ts_json[32];
  char epoch_json[24];

  const time_t now = time(nullptr);
  bool time_ok = false;
  if (now >= (time_t)1700000000) {
    struct tm *t = gmtime(&now);
    if (t && strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", t) > 0) {
      snprintf(ts_json, sizeof(ts_json), "\"%s\"", iso);
      snprintf(epoch_json, sizeof(epoch_json), "%lu", (unsigned long)now);
      time_ok = true;
    }
  }
  if (!time_ok) {
    strcpy(ts_json, "null");
    strcpy(epoch_json, "null");
  }

  const uint32_t age_ms = (uint32_t)(millis() - g_last_delta_ok_ms);
  const bool stale = !g_delta_valid || (age_ms > (uint32_t)g_cfg.refresh_ms * 3U);

  char temp_x2_json[12];
  if (g_ntc.valid) snprintf(temp_x2_json, sizeof(temp_x2_json), "%d", (int)g_ntc.temp_x2);
  else strcpy(temp_x2_json, "null");

  char status_json[DELTA_STATUS_COUNT * 4 + 4];
  {
    int pos = 0;
    status_json[pos++] = '[';
    for (uint8_t i = 0; i < DELTA_STATUS_COUNT; ++i) {
      pos += snprintf(status_json + pos, sizeof(status_json) - (size_t)pos, "%s%u",
                      i ? "," : "", (unsigned)g_status[i]);
    }
    status_json[pos++] = ']';
    status_json[pos] = '\0';
  }

  char ntp_ts_json[32] = "null";
  if (g_ntp_last_sync_epoch >= 1700000000UL) {
    const time_t lt = (time_t)g_ntp_last_sync_epoch;
    struct tm *ltm = gmtime(&lt);
    char ntp_iso[24];
    if (ltm && strftime(ntp_iso, sizeof(ntp_iso), "%Y-%m-%dT%H:%M:%SZ", ltm) > 0) {
      snprintf(ntp_ts_json, sizeof(ntp_ts_json), "\"%s\"", ntp_iso);
    }
  }

  const char *ntp_status = "brak synchronizacji";
  if (g_ntp_synced) {
    const uint32_t interval_ms = (uint32_t)g_cfg.ntp_interval_s * 1000U;
    if ((uint32_t)(millis() - g_ntp_last_sync_ms) <= interval_ms * 2U + 30000U) ntp_status = "ok";
  } else if (g_ntp_waiting && (uint32_t)(millis() - g_ntp_last_attempt_ms) < 15000U) {
    ntp_status = "oczekiwanie";
  }

  const uint64_t total_raw_wh = (uint64_t)g_total_ac_energy_raw * 100ULL;
  const uint64_t total_off_wh = (uint64_t)g_cfg.total_energy_offset_wh;
  const uint64_t total_wh = (total_raw_wh >= total_off_wh) ? (total_raw_wh - total_off_wh) : 0ULL;

  static char json[2048];
  const int n = snprintf(
      json, sizeof(json),
      "{\"timestamp\":%s,\"epoch\":%s,\"valid\":%s,\"stale\":%s,"
      "\"last_success_ms\":%lu,\"refresh_ms\":%u,"
      "\"ntp_server\":\"%s\",\"ntp_interval_s\":%lu,\"ntp_status\":\"%s\",\"ntp_last_sync\":%s,"
      "\"ac_power_w\":%u,\"ac_voltage_v\":%u,\"ac_current_x10\":%u,\"ac_freq_x100\":%u,"
      "\"dc_voltage_v\":%u,\"dc_current_x10\":%u,\"power_limit_pct\":%u,"
      "\"temperature_valid\":%s,\"temperature_x2\":%s,"
      "\"temperature_mv\":%u,\"ntc_offset_x2\":%d,"
      "\"day_ac_energy_wh\":%lu,\"max_ac_current_x10\":%u,"
      "\"max_ac_voltage_v\":%u,\"max_ac_power_w\":%u,"
      "\"status_valid\":%s,\"statuses\":%s,"
      "\"total_energy_wh\":%llu,\"total_energy_raw_wh\":%llu,"
      "\"total_energy_offset_wh\":%lu}",
      ts_json,
      epoch_json,
      g_delta_valid ? "true" : "false",
      stale ? "true" : "false",
      (unsigned long)g_last_delta_ok_ms,
      (unsigned)g_cfg.refresh_ms,
      g_cfg.ntp_server,
      (unsigned long)g_cfg.ntp_interval_s,
      ntp_status,
      ntp_ts_json,
      (unsigned)g_readings.p_ac_w,
      (unsigned)g_readings.v_ac_v,
      (unsigned)g_readings.i_ac_x10,
      (unsigned)g_readings.f_ac_x100,
      (unsigned)g_readings.v_dc_v,
      (unsigned)g_readings.i_dc_x10,
      (unsigned)g_power_limit_pct,
      g_ntc.valid ? "true" : "false",
      temp_x2_json,
      (unsigned)g_ntc.mv,
      (int)g_cfg.ntc.offset_x2,
      (unsigned long)g_day_ac_energy_raw * 10UL,
      (unsigned)g_max_ac_current_x10,
      (unsigned)g_max_ac_voltage_v,
      (unsigned)g_max_ac_power_w,
      g_stats_valid ? "true" : "false",
      status_json,
      (unsigned long long)total_wh,
      (unsigned long long)total_raw_wh,
      (unsigned long)g_cfg.total_energy_offset_wh);

  if (n < 0 || n >= (int)sizeof(json)) {
    server.send(500, "text/plain; charset=utf-8", "JSON buffer overflow");
    return;
  }

  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

// -----------------------------------------------------------------------------
// POST /config - zapis ustawien (refresh + NTC) lub przywrocenie domyslnych.
// Po zapisie LUT NTC jest budowany ponownie (141 iteracji float, <1 ms).
// -----------------------------------------------------------------------------
static void handleConfigPost() {
  if (server.hasArg("action") && server.arg("action") == "reset") {
    AppConfig defaults;
    config_set_defaults(&defaults);
    if (!config_save(defaults)) {
      server.send(500, "text/plain; charset=utf-8", "Blad zapisu konfiguracji.");
      return;
    }
    ntc_build_lut();
    redirect_root();
    return;
  }

  AppConfig next = g_cfg;
  long v = 0;

  if (!get_int_arg("refresh_ms", REFRESH_INTERVAL_MIN_MS, REFRESH_INTERVAL_MAX_MS, &v)) {
    send_bad_request("Bledny refresh_ms (1000..60000).");
    return;
  }
  next.refresh_ms = (uint16_t)v;

  if (!server.hasArg("ntp_server")) {
    send_bad_request("Brak ntp_server.");
    return;
  }
  const String ntp_server = server.arg("ntp_server");
  if (!config_ntp_server_valid(ntp_server.c_str())) {
    send_bad_request("Bledny ntp_server.");
    return;
  }
  strncpy(next.ntp_server, ntp_server.c_str(), sizeof(next.ntp_server) - 1);
  next.ntp_server[sizeof(next.ntp_server) - 1] = '\0';

  if (!get_int_arg("ntp_interval_s", NTP_INTERVAL_MIN_S, NTP_INTERVAL_MAX_S, &v)) {
    send_bad_request("Bledny ntp_interval_s (60..86400).");
    return;
  }
  next.ntp_interval_s = (uint32_t)v;

  if (!server.hasArg("total_energy_offset_kwh")) {
    send_bad_request("Brak total_energy_offset_kwh.");
    return;
  }
  {
    const String off = server.arg("total_energy_offset_kwh");
    uint32_t off_wh = 0;
    if (!parse_kwh_to_wh(off.c_str(), &off_wh)) {
      send_bad_request("Bledny total_energy_offset_kwh (0..2000000 kWh).");
      return;
    }
    next.total_energy_offset_wh = off_wh;
  }

  if (!get_int_arg("ntc_r_fixed", (long)NTC_R_MIN, (long)NTC_R_MAX, &v)) {
    send_bad_request("Bledny ntc_r_fixed.");
    return;
  }
  next.ntc.r_fixed = (uint32_t)v;

  if (!get_int_arg("ntc_high_side", 0, 1, &v)) {
    send_bad_request("Bledny ntc_high_side (0/1).");
    return;
  }
  next.ntc.high_side = (uint8_t)v;

  if (!get_int_arg("ntc_b", NTC_B_MIN, NTC_B_MAX, &v)) {
    send_bad_request("Bledny ntc_b.");
    return;
  }
  next.ntc.beta = (uint16_t)v;

  if (!get_int_arg("ntc_r0", (long)NTC_R_MIN, (long)NTC_R_MAX, &v)) {
    send_bad_request("Bledny ntc_r0.");
    return;
  }
  next.ntc.r0 = (uint32_t)v;

  if (!get_int_arg("ntc_t0_x100", NTC_T0_X100_MIN, NTC_T0_X100_MAX, &v)) {
    send_bad_request("Bledny ntc_t0_x100 (K x 100, np. 29815).");
    return;
  }
  next.ntc.t0_x100 = (uint16_t)v;

  if (!get_int_arg("ntc_vcc_mv", NTC_VCC_MV_MIN, NTC_VCC_MV_MAX, &v)) {
    send_bad_request("Bledny ntc_vcc_mv.");
    return;
  }
  next.ntc.vcc_mv = (uint16_t)v;

  if (!get_int_arg("ntc_offset_x2", NTC_OFFSET_X2_MIN, NTC_OFFSET_X2_MAX, &v)) {
    send_bad_request("Bledny ntc_offset_x2 (-20..+20).");
    return;
  }
  next.ntc.offset_x2 = (int8_t)v;

  if (!config_validate(&next)) {
    send_bad_request("Bledne dane konfiguracji.");
    return;
  }
  if (!config_save(next)) {
    server.send(500, "text/plain; charset=utf-8", "Blad zapisu konfiguracji.");
    return;
  }

  ntc_build_lut();
  redirect_root();
}

// -----------------------------------------------------------------------------
// POST /power_limit (formularz) i POST /api/power_limit (JSON).
// Zapis limitu mocy 0..100 %: odczyt -> 0x0D/0x88 -> odczyt kontrolny.
// Zapis jest ulotny (RAM falownika).
// -----------------------------------------------------------------------------
static void handlePowerLimitPost() {
  const bool api = (server.uri() == "/api/power_limit");

  long pct = 0;
  if (!get_int_arg("pct", 0, 100, &pct)) {
    if (api) {
      server.send(400, "application/json", "{\"ok\":false,\"error\":\"pct 0..100\"}");
    } else {
      server.sendHeader("Location", "/?plerr=2");
      server.send(303, "text/plain", String());
    }
    return;
  }

  wdt_feed();
  const bool ok = delta_power_set_pct((uint8_t)pct);
  wdt_feed();
  if (ok) g_power_limit_pct = (uint8_t)pct;

  UsbDiag.printf("POWER LIMIT: pct=%ld ok=%u\n", pct, (unsigned)ok);

  if (api) {
    char json[96];
    snprintf(json, sizeof(json),
             "{\"ok\":%s,\"pct\":%ld,\"power_limit_pct\":%u}",
             ok ? "true" : "false", pct, (unsigned)g_power_limit_pct);
    server.sendHeader("Cache-Control", "no-store");
    server.send(ok ? 200 : 502, "application/json", json);
  } else {
    server.sendHeader("Location", ok ? "/?plok=1" : "/?plerr=1");
    server.send(303, "text/plain", String());
  }
}

// -----------------------------------------------------------------------------
// Format temperatury x100 z jednym miejscem po przecinku (np. -20.0).
// -----------------------------------------------------------------------------
static void format_temp_c_x100(char *out, size_t cap, int16_t t_x100) {
  int v = (int)t_x100;
  if (v < 0) {
    v = -v;
    snprintf(out, cap, "-%d.%d", v / 100, (v % 100) / 10);
  } else {
    snprintf(out, cap, "%d.%d", v / 100, (v % 100) / 10);
  }
}

// Przekierowanie 303 na /ntc z opcjonalnym kodem bledu (err=1..7).
static void redirect_ntc(int err_code) {
  char loc[24];
  if (err_code > 0) snprintf(loc, sizeof(loc), "/ntc?err=%d", err_code);
  else strcpy(loc, "/ntc");
  server.sendHeader("Location", loc);
  server.send(303, "text/plain", String());
}

static const char *ntc_err_msg(long code) {
  switch (code) {
    case 1: return "Blad zapisu konfiguracji.";
    case 2: return "Bledny indeks punktu kalibracji.";
    case 3: return "Bledna temperatura (zakres -40...+50 C).";
    case 4: return "Nie mozna obliczyc R NTC (napiecie ADC poza zakresem).";
    case 5: return "Rezystancja NTC poza dozwolonym zakresem.";
    case 6: return "Punkty nie sa monotoniczne (R musi malec ze wzrostem T).";
    case 7: return "Zapis punktu nie powiodl sie.";
    default: return "";
  }
}

// -----------------------------------------------------------------------------
// GET /ntc - konfiguracja NTC + kalibracja 3-punktowa.
// -----------------------------------------------------------------------------
static void handleNtcGet() {
  const size_t len = sizeof(NTC_HTML) - 1;
  if (len + 1 > sizeof(g_page)) {
    server.send(500, "text/plain; charset=utf-8", "Page too large");
    return;
  }
  memcpy_P(g_page, NTC_HTML, len + 1);

  replace_token_int(g_page, sizeof(g_page), "@@RFIXED@@", (long)g_cfg.ntc.r_fixed);
  replace_token_int(g_page, sizeof(g_page), "@@HIGHSIDE@@", (long)g_cfg.ntc.high_side);
  replace_token_int(g_page, sizeof(g_page), "@@BETA@@", (long)g_cfg.ntc.beta);
  replace_token_int(g_page, sizeof(g_page), "@@R0@@", (long)g_cfg.ntc.r0);
  replace_token_int(g_page, sizeof(g_page), "@@T0X100@@", (long)g_cfg.ntc.t0_x100);
  replace_token_int(g_page, sizeof(g_page), "@@VCCMV@@", (long)g_cfg.ntc.vcc_mv);
  replace_token_int(g_page, sizeof(g_page), "@@OFFSET@@", (long)g_cfg.ntc.offset_x2);
  replace_token_int(g_page, sizeof(g_page), "@@CALCOUNT@@", (long)g_cfg.ntc.cal_count);
  replace_token(g_page, sizeof(g_page), "@@MODE@@", ntc_sh_active() ? "sh" : "beta");

  long err = 0;
  (void)get_int_arg("err", 0, 99, &err);
  replace_token(g_page, sizeof(g_page), "@@ERRCLASS@@", err ? "" : " hidden");
  replace_token(g_page, sizeof(g_page), "@@ERRMSG@@", ntc_err_msg(err));

  // Wartosci zapisanych punktow kalibracyjnych (T w C, R w omach).
  const char *t_tokens[NTC_CAL_POINTS] = {"@@P0T@@", "@@P1T@@", "@@P2T@@"};
  const char *r_tokens[NTC_CAL_POINTS] = {"@@P0R@@", "@@P1R@@", "@@P2R@@"};
  char tbuf[16];
  char rbuf[16];
  for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
    if (g_cfg.ntc.cal_r_ntc[i] != 0) {
      format_temp_c_x100(tbuf, sizeof(tbuf), g_cfg.ntc.cal_t_x100[i]);
      snprintf(rbuf, sizeof(rbuf), "%lu", (unsigned long)g_cfg.ntc.cal_r_ntc[i]);
      replace_token(g_page, sizeof(g_page), t_tokens[i], tbuf);
      replace_token(g_page, sizeof(g_page), r_tokens[i], rbuf);
    } else {
      replace_token(g_page, sizeof(g_page), t_tokens[i], "");
      replace_token(g_page, sizeof(g_page), r_tokens[i], "-");
    }
  }

  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", g_page);
}

// -----------------------------------------------------------------------------
// POST /ntc - action=save|reset|clear (parametry NTC + kalibracja).
// -----------------------------------------------------------------------------
static void handleNtcPost() {
  const String action = server.hasArg("action") ? server.arg("action") : String();

  if (action == "reset") {
    AppConfig defaults;
    config_set_defaults(&defaults);
    if (!config_save(defaults)) {
      redirect_ntc(1);
      return;
    }
    ntc_build_lut();
    redirect_ntc(0);
    return;
  }

  if (action == "clear") {
    AppConfig next = g_cfg;
    next.ntc.cal_count = 0;
    memset(next.ntc.cal_t_x100, 0, sizeof(next.ntc.cal_t_x100));
    memset(next.ntc.cal_r_ntc, 0, sizeof(next.ntc.cal_r_ntc));
    if (!config_save(next)) {
      redirect_ntc(1);
      return;
    }
    ntc_build_lut();
    redirect_ntc(0);
    return;
  }

  // action=save (lub brak action): walidacje jak w /config.
  AppConfig next = g_cfg;
  long v = 0;

  if (!get_int_arg("ntc_r_fixed", (long)NTC_R_MIN, (long)NTC_R_MAX, &v)) {
    send_bad_request("Bledny ntc_r_fixed.");
    return;
  }
  next.ntc.r_fixed = (uint32_t)v;

  if (!get_int_arg("ntc_high_side", 0, 1, &v)) {
    send_bad_request("Bledny ntc_high_side (0/1).");
    return;
  }
  next.ntc.high_side = (uint8_t)v;

  if (!get_int_arg("ntc_b", NTC_B_MIN, NTC_B_MAX, &v)) {
    send_bad_request("Bledny ntc_b.");
    return;
  }
  next.ntc.beta = (uint16_t)v;

  if (!get_int_arg("ntc_r0", (long)NTC_R_MIN, (long)NTC_R_MAX, &v)) {
    send_bad_request("Bledny ntc_r0.");
    return;
  }
  next.ntc.r0 = (uint32_t)v;

  if (!get_int_arg("ntc_t0_x100", NTC_T0_X100_MIN, NTC_T0_X100_MAX, &v)) {
    send_bad_request("Bledny ntc_t0_x100 (K x 100, np. 29815).");
    return;
  }
  next.ntc.t0_x100 = (uint16_t)v;

  if (!get_int_arg("ntc_vcc_mv", NTC_VCC_MV_MIN, NTC_VCC_MV_MAX, &v)) {
    send_bad_request("Bledny ntc_vcc_mv.");
    return;
  }
  next.ntc.vcc_mv = (uint16_t)v;

  if (!get_int_arg("ntc_offset_x2", NTC_OFFSET_X2_MIN, NTC_OFFSET_X2_MAX, &v)) {
    send_bad_request("Bledny ntc_offset_x2 (-20..+20).");
    return;
  }
  next.ntc.offset_x2 = (int8_t)v;

  if (!config_validate(&next)) {
    send_bad_request("Bledne dane konfiguracji.");
    return;
  }
  if (!config_save(next)) {
    redirect_ntc(1);
    return;
  }

  ntc_build_lut();
  redirect_ntc(0);
}

// -----------------------------------------------------------------------------
// POST /ntc/point - zapis punktu kalibracji (index=0..2).
// 64 probki ADC -> R_ntc -> walidacja -> zapis -> SH + LUT.
// -----------------------------------------------------------------------------
static void handleNtcPointPost() {
  long idx = 0;
  if (!get_int_arg("index", 0, NTC_CAL_POINTS - 1, &idx)) {
    send_bad_request("Bledny index (0..2).");
    return;
  }

  long temp_x100 = 0;
  if (server.hasArg("temp_x100")) {
    // API: nadal integer (0.01 C). Nie zmieniaj.
    if (!get_int_arg("temp_x100", NTC_CAL_T_X100_MIN, NTC_CAL_T_X100_MAX, &temp_x100)) {
      redirect_ntc(3);
      return;
    }
  } else if (server.hasArg("temp_c_x10")) {
    // WWW: pole nazywa sie temp_c_x10 (dla kompatybilnosci), ale uzytkownik
    // wpisuje wartosc w stopniach C (np. "25.0" albo "25").
    const String v = server.arg("temp_c_x10");
    if (!parse_temp_c_to_x100(v.c_str(), &temp_x100)) {
      redirect_ntc(3);
      return;
    }
  } else {
    send_bad_request("Brak temperatury.");
    return;
  }

  wdt_feed();
  const uint16_t mv = ntc_sample_mv_n(NTC_CAL_SAMPLES);
  wdt_feed();

  bool r_ok = false;
  const uint32_t r_ntc = ntc_mv_to_r(mv, &r_ok);
  if (!r_ok) {
    redirect_ntc(4);
    return;
  }
  if (r_ntc < NTC_R_MIN || r_ntc > NTC_R_MAX) {
    redirect_ntc(5);
    return;
  }

  AppConfig next = g_cfg;
  next.ntc.cal_t_x100[idx] = (int16_t)temp_x100;
  next.ntc.cal_r_ntc[idx] = r_ntc;

  uint8_t count = 0;
  for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
    if (next.ntc.cal_r_ntc[i] != 0) ++count;
  }
  next.ntc.cal_count = count;

  if (count == NTC_CAL_POINTS &&
      !ntc_cal_monotonic(next.ntc.cal_t_x100, next.ntc.cal_r_ntc)) {
    redirect_ntc(6);
    return;
  }

  if (!config_save(next)) {
    redirect_ntc(7);
    return;
  }
  ntc_build_lut();
  redirect_ntc(0);
}

// -----------------------------------------------------------------------------
// GET /live - podglad NTC na zywo (HTML + fetch /api/ntc_live co 1 s).
// -----------------------------------------------------------------------------
static void handleLiveGet() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", LIVE_HTML);
}

// -----------------------------------------------------------------------------
// GET /api/ntc_live - JSON (8 probek, bez float w JSON, Cache-Control no-store).
// -----------------------------------------------------------------------------
static void handleNtcLiveApi() {
  const uint16_t mv = ntc_sample_mv_n(NTC_LIVE_SAMPLES);
  bool r_ok = false;
  const uint32_t r_ntc = ntc_mv_to_r(mv, &r_ok);

  const int16_t raw_temp = ntc_lookup(mv);
  const bool valid = (raw_temp != TEMP_OUT_OF_RANGE);
  int temp_x2 = 0;
  if (valid) temp_x2 = (int)raw_temp + (int)g_cfg.ntc.offset_x2;

  char temp_json[12];
  if (valid) snprintf(temp_json, sizeof(temp_json), "%d", temp_x2);
  else strcpy(temp_json, "null");

  static char json[256];
  const int n = snprintf(
      json, sizeof(json),
      "{\"mv\":%u,\"r_ntc\":%lu,\"temp_x2\":%s,\"valid\":%s,"
      "\"mode\":\"%s\",\"cal_count\":%u,\"offset_x2\":%d}",
      (unsigned)mv,
      (unsigned long)(r_ok ? r_ntc : 0UL),
      temp_json,
      valid ? "true" : "false",
      ntc_sh_active() ? "sh" : "beta",
      (unsigned)g_cfg.ntc.cal_count,
      (int)g_cfg.ntc.offset_x2);
  if (n < 0 || n >= (int)sizeof(json)) {
    server.send(500, "text/plain; charset=utf-8", "JSON buffer overflow");
    return;
  }

  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

// -----------------------------------------------------------------------------
// GET /history - strona historii (send_P, bez g_page) + wspolny JS.
// -----------------------------------------------------------------------------
static void handleHistoryPage() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", HISTORY_HTML);
}

static void handleCommonJs() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "application/javascript; charset=utf-8", COMMON_JS);
}

// -----------------------------------------------------------------------------
// GET /info - strona pomocy z lista endpointow (send_P, bez g_page).
// -----------------------------------------------------------------------------
static void handleInfoGet() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", INFO_HTML);
}

// -----------------------------------------------------------------------------
// GET /api/history - lista dni (bez parametru) lub dane dnia (?day=N).
// -----------------------------------------------------------------------------
static void handleHistoryApi() {
  if (server.hasArg("day")) handleHistoryDay();
  else handleHistoryList();
}

static void handleHistoryList() {
  static char json[768];
  int pos = snprintf(json, sizeof(json), "[");
  uint8_t n = 0;
  for (uint8_t age = 0; age < PV_HIST_DAYS; ++age) {
    const PvDay *d = pv_history_get_day(age);
    if (!d || d->ts_start == 0) continue;
    pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                    "%s{\"day\":%u,\"ts_start\":%lu,\"samples\":%u,\"active\":%s}",
                    n ? "," : "", (unsigned)age, (unsigned long)d->ts_start,
                    (unsigned)d->samples, (age == 0) ? "true" : "false");
    ++n;
  }
  pos += snprintf(json + pos, sizeof(json) - (size_t)pos, "]");
  if (pos < 0 || pos >= (int)sizeof(json)) {
    server.send(500, "text/plain; charset=utf-8", "JSON buffer overflow");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

static void handleHistoryDay() {
  long day = 0;
  if (!get_int_arg("day", 0, PV_HIST_DAYS - 1, &day)) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"day 0..4\"}");
    return;
  }
  const PvDay *d = pv_history_get_day((uint8_t)day);
  if (!d || d->ts_start == 0) {
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"brak danych\"}");
    return;
  }

  static char json_day[5500];
  int pos = snprintf(json_day, sizeof(json_day),
                     "{\"day\":%ld,\"ts_start\":%lu,\"samples\":%u,\"data\":[",
                     day, (unsigned long)d->ts_start, (unsigned)d->samples);
  const uint16_t n = d->samples;
  for (uint16_t i = 0; i < n; ++i) {
    pos += snprintf(json_day + pos, sizeof(json_day) - (size_t)pos, "%s%u",
                    i ? "," : "", (unsigned)d->data[i]);
  }
  pos += snprintf(json_day + pos, sizeof(json_day) - (size_t)pos, "]}");
  if (pos < 0 || pos >= (int)sizeof(json_day)) {
    server.send(500, "text/plain; charset=utf-8", "JSON buffer overflow");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json_day);
}

// -----------------------------------------------------------------------------
// GET /api/alarms - lista alarmow (najnowsze pierwsze, bez opisow).
// -----------------------------------------------------------------------------
static void handleAlarms() {
  static char json[768];
  const int cnt = alarm_count_get();
  int pos = snprintf(json, sizeof(json), "{\"count\":%d,\"alarms\":[", cnt);
  for (int i = 0; i < cnt; ++i) {
    AlarmEntry e;
    if (!alarm_get(i, &e)) break;
    pos += snprintf(json + pos, sizeof(json) - (size_t)pos,
                    "%s{\"ts\":%lu,\"status_id\":%u,\"bit\":%u,\"value\":%u}",
                    i ? "," : "", (unsigned long)e.ts, (unsigned)e.status_id,
                    (unsigned)e.bit, (unsigned)e.value);
  }
  pos += snprintf(json + pos, sizeof(json) - (size_t)pos, "]}");
  if (pos < 0 || pos >= (int)sizeof(json)) {
    server.send(500, "text/plain; charset=utf-8", "JSON buffer overflow");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

// -----------------------------------------------------------------------------
// OTA: GET /update (formularz), POST /update (upload .bin), Update.h + WebServer
// -----------------------------------------------------------------------------
static bool ota_check_auth() {
#if OTA_AUTH
  return server.authenticate(OTA_USER, OTA_PASS);
#else
  return true;
#endif
}

static void ota_request_auth() {
#if OTA_AUTH
  server.requestAuthentication(BASIC_AUTH, "OTA", "Autoryzacja wymagana");
#else
  server.send(401, "text/plain; charset=utf-8", "Unauthorized");
#endif
}

static void handleUpdateGet() {
  if (!ota_check_auth()) {
    ota_request_auth();
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", UPLOAD_HTML);
}

static void handleUpdateUpload() {
  HTTPUpload &up = server.upload();

  if (up.status == UPLOAD_FILE_START) {
    g_ota_ok = false;
    g_ota_denied = false;
    if (!ota_check_auth()) {
      g_ota_denied = true;
      return;
    }
    wdt_feed();
    Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (g_ota_denied) return;
    wdt_feed();
    if (Update.isRunning()) {
      Update.write(up.buf, up.currentSize);
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (g_ota_denied) return;
    wdt_feed();
    g_ota_ok = Update.end(true);
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
  }
}

static void handleUpdatePost() {
  if (!ota_check_auth()) {
    ota_request_auth();
    return;
  }
  if (g_ota_denied) {
    server.send(401, "text/plain; charset=utf-8", "Unauthorized");
    return;
  }
  if (g_ota_ok && !Update.hasError()) {
    server.send(200, "text/plain; charset=utf-8", "OK - aktualizacja zakonczona, restart...");
    delay(500);
    ESP.restart();
  }
  server.send(500, "text/plain; charset=utf-8", "Blad aktualizacji OTA.");
}

// -----------------------------------------------------------------------------
// Odczyt Delty - brak odpowiedzi NIE resetuje ESP. Ostatnie wartosci zostaja.
// -----------------------------------------------------------------------------
static void poll_delta() {
  DeltaReadings fresh;
  uint8_t pct = 0;

  const bool block_ok = delta_read_block_0x60(DELTA_ADDR, &fresh);
  wdt_feed();

  // Przerwa 200 ms miedzy odczytem bloku a limitu mocy (zgodnie ze skryptem Python).
  // Petla oparta o millis(), karmi WDT, obsluguje HTTP i daje yield.
  const uint32_t gap_start = millis();
  while ((uint32_t)(millis() - gap_start) < (uint32_t)RS485_GAP_MS) {
    wdt_feed();
    server.handleClient();
    delay(1);
  }

  const bool limit_ok = delta_read_power_limit(DELTA_ADDR, &pct);
  wdt_feed();

  if (block_ok && limit_ok) {
    g_readings = fresh;
    g_power_limit_pct = pct;
    g_last_delta_ok_ms = millis();
    g_delta_valid = true;

    // Probka PV (minutowa) i detekcja alarmow na swiezych statusach z kazdego polla.
    pv_history_add_sample(fresh);
    alarm_detect(fresh);

    // Statystyki dzienne i statusy: co 10-ty poprawny odczyt (albo pierwszy).
    if (++g_stats_poll_div >= STATS_EVERY_N_POLLS || !g_stats_valid) {
      g_stats_poll_div = 0;
      g_day_ac_energy_raw = fresh.day_ac_energy_raw;
      g_max_ac_current_x10 = fresh.max_ac_current_x10;
      g_max_ac_voltage_v = fresh.max_ac_voltage_v;
      g_max_ac_power_w = fresh.max_ac_power_w;
      g_total_ac_energy_raw = fresh.total_ac_energy_raw;
      memcpy(g_status, fresh.status, DELTA_STATUS_COUNT);
      g_stats_valid = true;
      UsbDiag.printf("STATS: day=%luWh maxI=%u.%uA maxV=%uV maxP=%uW total=%lu.%luWh AC=%u\n",
                    (unsigned long)g_day_ac_energy_raw * 10UL,
                    (unsigned)(g_max_ac_current_x10 / 10), (unsigned)(g_max_ac_current_x10 % 10),
                    (unsigned)g_max_ac_voltage_v, (unsigned)g_max_ac_power_w,
                    (unsigned long)(((uint64_t)g_total_ac_energy_raw * 100ULL) / 1000ULL),
                    (unsigned long)((((uint64_t)g_total_ac_energy_raw * 100ULL) % 1000ULL) / 100ULL),
                    (unsigned)g_status[3]);
    }
    UsbDiag.printf("POLL OK: Vdc=%u Idc=%u.%uA Iac=%u.%uA Vac=%u Pac=%uW Fac=%u.%02uHz limit=%u%%\n",
                  (unsigned)fresh.v_dc_v,
                  (unsigned)(fresh.i_dc_x10 / 10), (unsigned)(fresh.i_dc_x10 % 10),
                  (unsigned)(fresh.i_ac_x10 / 10), (unsigned)(fresh.i_ac_x10 % 10),
                  (unsigned)fresh.v_ac_v, (unsigned)fresh.p_ac_w,
                  (unsigned)(fresh.f_ac_x100 / 100), (unsigned)(fresh.f_ac_x100 % 100),
                  (unsigned)pct);
  } else {
    // NAK / timeout / blad CRC / zly LEN: dane oznaczone jako nieaktualne.
    g_delta_valid = false;
    UsbDiag.printf("POLL FAIL: block=%u limit=%u\n", (unsigned)block_ok, (unsigned)limit_ok);
  }
}

// -----------------------------------------------------------------------------
// NTP: konfigurowalny serwer i interwal, status ostatniej synchronizacji.
// -----------------------------------------------------------------------------
static void ntp_sync_cb(struct timeval *tv) {
  (void)tv;
  g_ntp_sync_event = true;
}

static void ntp_apply_config() {
  strncpy(g_ntp_applied_server, g_cfg.ntp_server, sizeof(g_ntp_applied_server) - 1);
  g_ntp_applied_server[sizeof(g_ntp_applied_server) - 1] = '\0';
  g_ntp_applied_interval_s = g_cfg.ntp_interval_s;

  esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
  esp_sntp_setservername(0, g_cfg.ntp_server);
  esp_sntp_set_sync_interval((uint32_t)g_cfg.ntp_interval_s * 1000U);
  esp_sntp_set_time_sync_notification_cb(ntp_sync_cb);
  if (esp_sntp_enabled()) esp_sntp_stop();
  esp_sntp_init();

  g_ntp_last_attempt_ms = millis();
  g_ntp_waiting = true;
  g_ntp_synced = false;
}

static void ntp_handle() {
  if (g_ntp_sync_event) {
    g_ntp_sync_event = false;
    g_ntp_synced = true;
    g_ntp_waiting = false;
    g_ntp_last_sync_ms = millis();
    const time_t t = time(nullptr);
    if (t >= (time_t)1700000000) g_ntp_last_sync_epoch = (uint32_t)t;
  }
  if (strcmp(g_ntp_applied_server, g_cfg.ntp_server) != 0 ||
      g_ntp_applied_interval_s != g_cfg.ntp_interval_s) {
    ntp_apply_config();
  }
}

// -----------------------------------------------------------------------------
// Watchdog (ESP32 Task WDT). W core 3.x WDT moze byc juz zainicjowany -
// wtedy reconfigure zamiast init.
// -----------------------------------------------------------------------------
static void wdt_start() {
  esp_task_wdt_config_t twdt_config = {};
  twdt_config.timeout_ms = WDT_TIMEOUT_MS;
  twdt_config.idle_core_mask = (1 << portNUM_PROCESSORS) - 1;
  twdt_config.trigger_panic = true;
  if (esp_task_wdt_init(&twdt_config) != ESP_OK) {
    esp_task_wdt_reconfigure(&twdt_config);
  }
  esp_task_wdt_add(NULL);
}

// -----------------------------------------------------------------------------
// setup()
// -----------------------------------------------------------------------------
void setup() {
  // USB Serial/JTAG (COM7) - diagnostyka, niezalezna od RS-485 na UART1.
  // Nie uzywamy Serial, bo przy CDCOnBoot=Disabled Serial to UART0.
  UsbDiag.begin(115200);
  delay(300);
  UsbDiag.println();
  UsbDiag.println(F("=== Delta Solivia ESP32-C3 ==="));
  UsbDiag.printf("RS485: UART%d TX=GPIO%d RX=GPIO%d baud=%d addr=%u timeout=%dms\n",
                 RS485_UART_NUM, RS485_TX_PIN, RS485_RX_PIN, RS485_BAUD,
                 (unsigned)DELTA_ADDR, RS485_TIMEOUT_MS);
  delta_diag_print_help();

  // RS-485 na UART1 (GPIO1=TX, GPIO3=RX). USB/UART0 zostaje wolne.
  RS485.begin(RS485_BAUD, SERIAL_8N1, RS485_RX_PIN, RS485_TX_PIN);
  RS485.setTimeout(RS485_TIMEOUT_MS);

#ifdef DELTA_SELFTEST
  if (!delta_selftest()) {
    // Selftest nie uzywa UART. Blad sygnalizujemy miganiem LED.
    pinMode(LED_BUILTIN, OUTPUT);
    bool led_on = false;
    while (true) {
      led_on = !led_on;
      digitalWrite(LED_BUILTIN, led_on);
      delay(250);
    }
  }
#endif

  config_init();
  pv_history_init();
  alarm_history_init();

  // Tryb diagnostyczny USB: wyslij 'd' w ciagu 3 s po resecie.
  // Pomija WiFi/HTTP i odpytuje RS-485 co 2 s - do testow lacza z symulatorem.
  UsbDiag.println(F("DIAG: wyslij 'd' w ciagu 3 s, aby wejsc w tryb testowy RS-485 (bez WiFi)"));
  const uint32_t diag_t0 = millis();
  bool diag_mode = false;
  while ((uint32_t)(millis() - diag_t0) < 3000) {
    if (UsbDiag.available() > 0) {
      const int c = UsbDiag.read();
      if (c == 'd' || c == 'D') {
        diag_mode = true;
        break;
      }
    }
    delay(10);
  }
  if (diag_mode) {
    UsbDiag.println(F("DIAG MODE: WiFi/HTTP wylaczone, odczyt RS-485 co 2 s"));
    wdt_start();
    uint32_t next_poll = millis();
    while (true) {
      delta_diag_handle_usb();
      if ((int32_t)(millis() - next_poll) >= 0) {
        next_poll = millis() + 2000;
        poll_delta();
      }
      delay(10);
    }
  }

  // ADC + LUT NTC (jedyne uzycie float/expf - 141 iteracji).
  analogReadResolution(12);
  analogSetPinAttenuation(NTC_ADC_PIN, NTC_ADC_ATTEN);
  ntc_build_lut();

  // WiFi + portal konfiguracyjny (AP deltaESP / deltaesp1234, 60 s).
  WiFi.mode(WIFI_STA);
  static WiFiManager wm;
  wm.setConfigPortalTimeout(WIFI_PORTAL_TIMEOUT_S);
  wm.setAPClientCheck(true); // timeout nie zamyka portalu, gdy klient jest podlaczony
  wm.setDebugOutput(false);
  UsbDiag.printf("WiFi: autoConnect SSID=%s (portal %ds)...\n", WiFi.SSID().c_str(), WIFI_PORTAL_TIMEOUT_S);
  const bool wifi_ok = wm.autoConnect(WIFI_AP_SSID, WIFI_AP_PASS);
  if (!wifi_ok) {
    UsbDiag.println(F("WiFi: BRAK polaczenia - restart"));
    ESP.restart();
  }
  UsbDiag.printf("WiFi: OK ip=%s rssi=%d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());

  // NTP + strefa czasowa (timestamp w API jest w UTC).
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();
  ntp_apply_config();

  // Watchdog po polaczeniu z WiFi.
  wdt_start();

  // Routing HTTP
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api", HTTP_GET, handleApi);
  server.on("/config", HTTP_POST, handleConfigPost);
  server.on("/power_limit", HTTP_POST, handlePowerLimitPost);
  server.on("/api/power_limit", HTTP_POST, handlePowerLimitPost);
  server.on("/ntc", HTTP_GET, handleNtcGet);
  server.on("/ntc", HTTP_POST, handleNtcPost);
  server.on("/ntc/point", HTTP_POST, handleNtcPointPost);
  server.on("/live", HTTP_GET, handleLiveGet);
  server.on("/api/ntc_live", HTTP_GET, handleNtcLiveApi);
  server.on("/history", HTTP_GET, handleHistoryPage);
  server.on("/api/history", HTTP_GET, handleHistoryApi);
  server.on("/api/alarms", HTTP_GET, handleAlarms);
  server.on("/common.js", HTTP_GET, handleCommonJs);
  server.on("/info", HTTP_GET, handleInfoGet);
  server.on(OTA_PATH, HTTP_GET, handleUpdateGet);
  server.on(OTA_PATH, HTTP_POST, handleUpdatePost, handleUpdateUpload);
  // TODO: POST /power_limit (gdy ENABLE_POWER_WRITE=1)
  // Przyszly endpoint: odczyt initial_pct -> delta_power_set_pct(pct) ->
  // delta_power_restore_pct(initial_pct). W tej wersji nieaktywny.
  server.onNotFound(handleNotFound);

  server.begin();
  UsbDiag.printf("HTTP: http://%s/  NTC=%s\n", WiFi.localIP().toString().c_str(),
                 ntc_sh_active() ? "SH" : "beta");

  // Pierwszy odczyt NTC i Delty zaraz po starcie.
  g_last_poll_ms = millis() - (uint32_t)g_cfg.refresh_ms;
  g_last_ntc_ms = millis() - NTC_INTERVAL_MS;
}

// -----------------------------------------------------------------------------
// loop() - bez delay() na interwaly, wszystko oparte o millis().
// Zadne float/double w loop() ani w funkcjach przez nie wolanych.
// -----------------------------------------------------------------------------
void loop() {
  wdt_feed();
  server.handleClient();
  delta_diag_handle_usb();
  ntp_handle();

  const uint32_t now = millis();

  if ((uint32_t)(now - g_last_poll_ms) >= (uint32_t)g_cfg.refresh_ms) {
    g_last_poll_ms = now;
    poll_delta();
    wdt_feed();
  }

  if ((uint32_t)(now - g_last_ntc_ms) >= NTC_INTERVAL_MS) {
    g_last_ntc_ms = now;
    g_ntc = ntc_read();
  }

  wdt_feed();
}
