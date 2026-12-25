#pragma once

#include <Arduino.h>
#include "config.h"
#include "ntc.h"

// Konfiguracja urzadzenia. Wszystkie wartosci sa liczbami calkowitymi
// (brak float w pliku /config.txt i w strukturach).
struct AppConfig {
  uint16_t refresh_ms;   // interwal odswiezania strony/API [ms]
  char ntp_server[NTP_SERVER_LEN];  // adres serwera NTP
  uint32_t ntp_interval_s;          // co ile sekund odpytac NTP
  uint32_t total_energy_offset_wh;  // offset energii calkowitej [Wh] (wartosc poczatkowa licznika)
  NtcParams ntc;         // parametry NTC i offset kalibracyjny
};

bool config_ntp_server_valid(const char *s);

extern AppConfig g_cfg;

void config_set_defaults(AppConfig *cfg);

// Montuje LittleFS i wczytuje /config.txt. Przy braku/bladzie pliku
// pozostawia wartosci domyslne.
void config_init();

bool config_validate(const AppConfig *cfg);

// Zapisuje konfiguracje do /config.txt i aktualizuje g_cfg po sukcesie.
bool config_save(const AppConfig &cfg);
