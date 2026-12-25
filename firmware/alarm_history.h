#pragma once

#include <Arduino.h>
#include "delta_protocol.h"

// -----------------------------------------------------------------------------
// Historia alarmow: ring 10 wpisow w RAM. Alarm = zmiana bitu statusu
// (swieze statusy z kazdego polla, osobna kopia prev_status[15]).
// Deduplikacja: ten sam (status_id, bit, value) w ciagu 30 s -> tylko update ts.
// Pierwszy poll po starcie = baseline (bez alarmow).
// Opisy bitow sa w JS (web_ui.h), API zwraca surowe pola.
// -----------------------------------------------------------------------------

#define ALARM_RING_SIZE 10
#define ALARM_DEDUP_WINDOW_S 30

typedef struct {
  uint32_t ts;         // Unix time zdarzenia (0 = brak czasu)
  uint8_t status_id;   // 0..14
  uint8_t bit;         // 0..7
  uint8_t value;       // 0 = wyczyszczony, 1 = aktywny
  uint8_t reserved;
} AlarmEntry;          // sizeof = 8 B

void alarm_history_init(void);
void alarm_detect(const DeltaReadings &fresh);
void alarm_record(uint8_t status_id, uint8_t bit, uint8_t value);
int alarm_count_get(void);
bool alarm_get(int idx_newest_first, AlarmEntry *out);
