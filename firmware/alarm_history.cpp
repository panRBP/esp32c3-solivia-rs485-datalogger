#include "alarm_history.h"

#include <string.h>
#include <time.h>

static AlarmEntry alarm_ring[ALARM_RING_SIZE];
static uint8_t alarm_head = 0;   // indeks najnowszego wpisu
static uint8_t alarm_count = 0;  // 0..10
static uint8_t prev_status[DELTA_STATUS_COUNT];
static bool alarm_baseline_set = false;

static_assert(sizeof(AlarmEntry) == 8, "AlarmEntry size must be 8 B");

void alarm_history_init(void) {
  memset(alarm_ring, 0, sizeof(alarm_ring));
  memset(prev_status, 0, sizeof(prev_status));
  alarm_head = 0;
  alarm_count = 0;
  alarm_baseline_set = false;
}

void alarm_record(uint8_t status_id, uint8_t bit, uint8_t value) {
  const time_t t = time(nullptr);
  const uint32_t now = (t >= (time_t)1700000000) ? (uint32_t)t : 0UL;

  // Deduplikacja: ten sam wpis na szczycie ringa w ciagu 30 s.
  if (alarm_count > 0) {
    AlarmEntry *last = &alarm_ring[alarm_head];
    if (last->status_id == status_id && last->bit == bit && last->value == value) {
      const uint32_t dt = (now >= last->ts) ? (now - last->ts) : 0UL;
      if (dt < (uint32_t)ALARM_DEDUP_WINDOW_S) {
        last->ts = now;
        return;
      }
    }
  }

  alarm_head = (uint8_t)((alarm_head + 1) % ALARM_RING_SIZE);
  AlarmEntry *e = &alarm_ring[alarm_head];
  e->ts = now;
  e->status_id = status_id;
  e->bit = bit;
  e->value = value;
  e->reserved = 0;
  if (alarm_count < ALARM_RING_SIZE) alarm_count += 1;

  UsbDiag.printf("ALARM: ts=%lu status=%u bit=%u val=%u\n",
                 (unsigned long)now, (unsigned)status_id, (unsigned)bit, (unsigned)value);
}

void alarm_detect(const DeltaReadings &fresh) {
  if (!alarm_baseline_set) {
    // Pierwszy poll po starcie = baseline, bez alarmow.
    memcpy(prev_status, fresh.status, DELTA_STATUS_COUNT);
    alarm_baseline_set = true;
    return;
  }

  for (uint8_t i = 0; i < DELTA_STATUS_COUNT; ++i) {
    const uint8_t changed = (uint8_t)(fresh.status[i] ^ prev_status[i]);
    if (!changed) continue;
    for (uint8_t b = 0; b < 8; ++b) {
      if (changed & (1U << b)) {
        const uint8_t new_val = (uint8_t)((fresh.status[i] >> b) & 1U);
        alarm_record(i, b, new_val);
      }
    }
    prev_status[i] = fresh.status[i];
  }
}

int alarm_count_get(void) { return (int)alarm_count; }

bool alarm_get(int idx_newest_first, AlarmEntry *out) {
  if (!out || idx_newest_first < 0 || idx_newest_first >= (int)alarm_count) return false;
  const int idx = ((int)alarm_head - idx_newest_first + ALARM_RING_SIZE * 2) % ALARM_RING_SIZE;
  *out = alarm_ring[idx];
  return true;
}
