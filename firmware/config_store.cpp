#include "config_store.h"

#include <LittleFS.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

AppConfig g_cfg;

void config_set_defaults(AppConfig *cfg) {
  if (!cfg) return;
  cfg->refresh_ms = POLL_INTERVAL_MS_DEFAULT;
  strncpy(cfg->ntp_server, NTP_SERVER_DEFAULT, sizeof(cfg->ntp_server) - 1);
  cfg->ntp_server[sizeof(cfg->ntp_server) - 1] = '\0';
  cfg->ntp_interval_s = NTP_INTERVAL_DEFAULT_S;
  cfg->total_energy_offset_wh = 0;
  cfg->ntc.r_fixed = NTC_R_FIXED;
  cfg->ntc.high_side = NTC_HIGH_SIDE;
  cfg->ntc.beta = NTC_B;
  cfg->ntc.r0 = NTC_R0;
  cfg->ntc.t0_x100 = NTC_T0_X100;
  cfg->ntc.vcc_mv = NTC_VCC_MV;
  cfg->ntc.offset_x2 = 0;
  cfg->ntc.cal_count = 0;
  memset(cfg->ntc.cal_t_x100, 0, sizeof(cfg->ntc.cal_t_x100));
  memset(cfg->ntc.cal_r_ntc, 0, sizeof(cfg->ntc.cal_r_ntc));
}

bool config_ntp_server_valid(const char *s) {
  if (!s) return false;
  const size_t len = strlen(s);
  if (len == 0 || len >= NTP_SERVER_LEN) return false;
  for (size_t i = 0; i < len; ++i) {
    const char c = s[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '-' || c == ':' || c == '_';
    if (!ok) return false;
  }
  return true;
}

bool config_validate(const AppConfig *cfg) {
  if (!cfg) return false;
  if (cfg->refresh_ms < REFRESH_INTERVAL_MIN_MS || cfg->refresh_ms > REFRESH_INTERVAL_MAX_MS) return false;
  if (!config_ntp_server_valid(cfg->ntp_server)) return false;
  if (cfg->ntp_interval_s < NTP_INTERVAL_MIN_S || cfg->ntp_interval_s > NTP_INTERVAL_MAX_S) return false;
  if (cfg->total_energy_offset_wh > TOTAL_ENERGY_OFFSET_MAX_WH) return false;
  if (cfg->ntc.r_fixed < NTC_R_MIN || cfg->ntc.r_fixed > NTC_R_MAX) return false;
  if (cfg->ntc.high_side > 1) return false;
  if (cfg->ntc.beta < NTC_B_MIN || cfg->ntc.beta > NTC_B_MAX) return false;
  if (cfg->ntc.r0 < NTC_R_MIN || cfg->ntc.r0 > NTC_R_MAX) return false;
  if (cfg->ntc.t0_x100 < NTC_T0_X100_MIN || cfg->ntc.t0_x100 > NTC_T0_X100_MAX) return false;
  if (cfg->ntc.vcc_mv < NTC_VCC_MV_MIN || cfg->ntc.vcc_mv > NTC_VCC_MV_MAX) return false;
  if (cfg->ntc.offset_x2 < NTC_OFFSET_X2_MIN || cfg->ntc.offset_x2 > NTC_OFFSET_X2_MAX) return false;
  if (cfg->ntc.cal_count > NTC_CAL_POINTS) return false;

  // Walidacja zapisanych punktow kalibracji (slot z R=0 jest pusty).
  uint8_t count = 0;
  for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
    const uint32_t r = cfg->ntc.cal_r_ntc[i];
    if (r == 0) continue;
    if (r < NTC_R_MIN || r > NTC_R_MAX) return false;
    const int16_t t = cfg->ntc.cal_t_x100[i];
    if (t < NTC_CAL_T_X100_MIN || t > NTC_CAL_T_X100_MAX) return false;
    ++count;
  }
  if (count != cfg->ntc.cal_count) return false;
  return true;
}

static bool parse_long_value(const char *s, long *out) {
  if (!s || !out) return false;
  while (*s == ' ' || *s == '\t') ++s;
  if (*s == '\0') return false;

  char *end = nullptr;
  errno = 0;
  const long v = strtol(s, &end, 10);
  if (end == s || errno == ERANGE) return false;
  while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
  if (*end != '\0') return false;

  *out = v;
  return true;
}

static void apply_key_value(AppConfig *cfg, const char *key, long v) {
  if (strcmp(key, "refresh_ms") == 0) {
    if (v >= REFRESH_INTERVAL_MIN_MS && v <= REFRESH_INTERVAL_MAX_MS) cfg->refresh_ms = (uint16_t)v;
  } else if (strcmp(key, "ntc_r_fixed") == 0) {
    if (v >= (long)NTC_R_MIN && v <= (long)NTC_R_MAX) cfg->ntc.r_fixed = (uint32_t)v;
  } else if (strcmp(key, "ntc_high_side") == 0) {
    if (v >= 0 && v <= 1) cfg->ntc.high_side = (uint8_t)v;
  } else if (strcmp(key, "ntc_b") == 0) {
    if (v >= NTC_B_MIN && v <= NTC_B_MAX) cfg->ntc.beta = (uint16_t)v;
  } else if (strcmp(key, "ntc_r0") == 0) {
    if (v >= (long)NTC_R_MIN && v <= (long)NTC_R_MAX) cfg->ntc.r0 = (uint32_t)v;
  } else if (strcmp(key, "ntc_t0_x100") == 0) {
    if (v >= NTC_T0_X100_MIN && v <= NTC_T0_X100_MAX) cfg->ntc.t0_x100 = (uint16_t)v;
  } else if (strcmp(key, "ntc_vcc_mv") == 0) {
    if (v >= NTC_VCC_MV_MIN && v <= NTC_VCC_MV_MAX) cfg->ntc.vcc_mv = (uint16_t)v;
  } else if (strcmp(key, "ntc_offset_x2") == 0) {
    if (v >= NTC_OFFSET_X2_MIN && v <= NTC_OFFSET_X2_MAX) cfg->ntc.offset_x2 = (int8_t)v;
  } else if (strcmp(key, "total_energy_offset_wh") == 0) {
    if (v >= 0 && (unsigned long)v <= TOTAL_ENERGY_OFFSET_MAX_WH) cfg->total_energy_offset_wh = (uint32_t)v;
  } else if (strcmp(key, "ntc_cal_count") == 0) {
    if (v >= 0 && v <= NTC_CAL_POINTS) cfg->ntc.cal_count = (uint8_t)v;
  } else if (strcmp(key, "ntc_cal_t0_x100") == 0) {
    if (v >= NTC_CAL_T_X100_MIN && v <= NTC_CAL_T_X100_MAX) cfg->ntc.cal_t_x100[0] = (int16_t)v;
  } else if (strcmp(key, "ntc_cal_r0") == 0) {
    if (v >= (long)NTC_R_MIN && v <= (long)NTC_R_MAX) cfg->ntc.cal_r_ntc[0] = (uint32_t)v;
  } else if (strcmp(key, "ntc_cal_t1_x100") == 0) {
    if (v >= NTC_CAL_T_X100_MIN && v <= NTC_CAL_T_X100_MAX) cfg->ntc.cal_t_x100[1] = (int16_t)v;
  } else if (strcmp(key, "ntc_cal_r1") == 0) {
    if (v >= (long)NTC_R_MIN && v <= (long)NTC_R_MAX) cfg->ntc.cal_r_ntc[1] = (uint32_t)v;
  } else if (strcmp(key, "ntc_cal_t2_x100") == 0) {
    if (v >= NTC_CAL_T_X100_MIN && v <= NTC_CAL_T_X100_MAX) cfg->ntc.cal_t_x100[2] = (int16_t)v;
  } else if (strcmp(key, "ntc_cal_r2") == 0) {
    if (v >= (long)NTC_R_MIN && v <= (long)NTC_R_MAX) cfg->ntc.cal_r_ntc[2] = (uint32_t)v;
  }
}

// Po wczytaniu: bez klucza ntc_cal_count brak punktow = tryb Beta.
// Gdy count > 0, liczymy faktycznie zapisane sloty (R != 0).
static void reconcile_cal(NtcParams *ntc) {
  if (ntc->cal_count == 0) {
    memset(ntc->cal_t_x100, 0, sizeof(ntc->cal_t_x100));
    memset(ntc->cal_r_ntc, 0, sizeof(ntc->cal_r_ntc));
    return;
  }
  uint8_t count = 0;
  for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
    if (ntc->cal_r_ntc[i] != 0) ++count;
  }
  ntc->cal_count = count;
}

static bool config_load_file(AppConfig *cfg) {
  File f = LittleFS.open(CONFIG_FILE, "r");
  if (!f) return false;

  char line[96];
  while (f.available()) {
    const size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
    line[n] = '\0';

    char *p = line;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p == '\0' || *p == '#' || *p == '\r') continue;

    char *eq = strchr(p, '=');
    if (!eq) continue;
    *eq = '\0';

    char *key_end = eq;
    while (key_end > p && (key_end[-1] == ' ' || key_end[-1] == '\t')) --key_end;
    *key_end = '\0';

    char *val = eq + 1;
    while (*val == ' ' || *val == '\t') ++val;

    long v = 0;
    if (strcmp(p, "ntp_server") == 0) {
      size_t n = strlen(val);
      while (n > 0 && (val[n - 1] == ' ' || val[n - 1] == '\t' || val[n - 1] == '\r' || val[n - 1] == '\n')) val[--n] = '\0';
      if (config_ntp_server_valid(val)) strcpy(cfg->ntp_server, val);
    } else if (parse_long_value(val, &v)) {
      apply_key_value(cfg, p, v);
    }
  }

  f.close();
  reconcile_cal(&cfg->ntc);
  return true;
}

void config_init() {
  config_set_defaults(&g_cfg);

  // Format przy pierwszym uzyciu; przy bledzie zostaja wartosci domyslne.
  if (!LittleFS.begin(true)) return;

  AppConfig loaded;
  config_set_defaults(&loaded);
  if (config_load_file(&loaded) && config_validate(&loaded)) {
    g_cfg = loaded;
  }
}

bool config_save(const AppConfig &cfg) {
  if (!config_validate(&cfg)) return false;

  File f = LittleFS.open(CONFIG_FILE, "w");
  if (!f) return false;

  f.printf("refresh_ms=%u\n", (unsigned)cfg.refresh_ms);
  f.printf("ntp_server=%s\n", cfg.ntp_server);
  f.printf("ntp_interval_s=%lu\n", (unsigned long)cfg.ntp_interval_s);
  f.printf("total_energy_offset_wh=%lu\n", (unsigned long)cfg.total_energy_offset_wh);
  f.printf("ntc_r_fixed=%lu\n", (unsigned long)cfg.ntc.r_fixed);
  f.printf("ntc_high_side=%u\n", (unsigned)cfg.ntc.high_side);
  f.printf("ntc_b=%u\n", (unsigned)cfg.ntc.beta);
  f.printf("ntc_r0=%lu\n", (unsigned long)cfg.ntc.r0);
  f.printf("ntc_t0_x100=%u\n", (unsigned)cfg.ntc.t0_x100);
  f.printf("ntc_vcc_mv=%u\n", (unsigned)cfg.ntc.vcc_mv);
  f.printf("ntc_offset_x2=%d\n", (int)cfg.ntc.offset_x2);

  // Punkty kalibracji zapisujemy tylko gdy sa; bez nich plik bez zmian.
  if (cfg.ntc.cal_count > 0) {
    f.printf("ntc_cal_count=%u\n", (unsigned)cfg.ntc.cal_count);
    for (uint8_t i = 0; i < NTC_CAL_POINTS; ++i) {
      if (cfg.ntc.cal_r_ntc[i] == 0) continue;
      f.printf("ntc_cal_t%u_x100=%d\n", (unsigned)i, (int)cfg.ntc.cal_t_x100[i]);
      f.printf("ntc_cal_r%u=%lu\n", (unsigned)i, (unsigned long)cfg.ntc.cal_r_ntc[i]);
    }
  }
  f.close();

  g_cfg = cfg;
  return true;
}
