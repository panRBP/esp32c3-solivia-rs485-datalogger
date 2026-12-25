#pragma once

#include <Arduino.h>
#include <esp_task_wdt.h>

// -----------------------------------------------------------------------------
// Karmienie watchdoga zadania (ESP32 Task WDT).
// -----------------------------------------------------------------------------
static inline void wdt_feed() { (void)esp_task_wdt_reset(); }

// -----------------------------------------------------------------------------
// UART dla RS-485 (ESP32-C3 ma GPIO matrix - UART1 na dowolnych pinach).
// UART0 (GPIO20/21), USB (GPIO18/19) i strapping piny (GPIO2/8/9) nie sa uzywane.
// Domyslnie GPIO1 = TX, GPIO3 = RX (wyprowadzone na SuperMini).
// Konwerter RS-485 powinien miec automatyczny kierunek (bez pinow DE/RE).
// -----------------------------------------------------------------------------
#define RS485_UART_NUM 1          // UART1 (UART0 zostaw na konsole/USB)
#define RS485_TX_PIN 21           // GPIO21 (na plytce TX)
#define RS485_RX_PIN 20           // GPIO20 (na plytce RX)
#define RS485_BAUD 19200
#define DELTA_ADDR 1
#define RS485_TIMEOUT_MS 300
#define RS485_GAP_MS 200      // przerwa miedzy odczytem bloku (0x60/0x01) a limitu mocy (0x0D/0x08)

// -----------------------------------------------------------------------------
// ADC dla NTC (ESP32-C3: 12 bit, ADC1 na GPIO0..GPIO4)
// -----------------------------------------------------------------------------
#define NTC_ADC_PIN 0             // GPIO0 = ADC1_CH0
#define NTC_ADC_ATTEN ADC_11db    // zakres ok. 0..3,1 V
#define NTC_HIGH_SIDE 0           // 1: VCC->NTC->ADC->R_FIXED->GND
#define NTC_R_FIXED 10000
#define NTC_B 3435 
//#define NTC_B 3950  
#define NTC_R0 10000
#define NTC_T0_X100 29815         // T0 x 100 = 298.15 K
#define NTC_VCC_MV 3300
#define NTC_LUT_MIN_X2 (-60)      // -30.0 C x 2
#define NTC_LUT_MAX_X2 (80)       // +40.0 C x 2
#define NTC_LUT_SIZE ((NTC_LUT_MAX_X2 - NTC_LUT_MIN_X2) + 1)  // 141
#define NTC_SAMPLE_COUNT 32       // liczba probek do sredniej
#define NTC_INTERVAL_MS 2000      // interwal probkowania NTC
#define NTC_OFFSET_X2_MIN (-20)   // -10.0 C
#define NTC_OFFSET_X2_MAX 20      // +10.0 C
#define TEMP_OUT_OF_RANGE ((int16_t)-32768)

// Kalibracja 3-punktowa NTC (Steinhart-Hart)
#define NTC_CAL_POINTS 3
#define NTC_CAL_T_X100_MIN (-4000)   // -40.00 C
#define NTC_CAL_T_X100_MAX 5000      // +50.00 C
#define NTC_CAL_SAMPLES 64           // probki przy zapisie punktu
#define NTC_LIVE_SAMPLES 8           // probki dla /api/ntc_live

// Zakresy parametrow NTC (walidacja na WWW / w config.txt)
#define NTC_R_MIN 100UL
#define NTC_R_MAX 1000000UL
#define NTC_B_MIN 100
#define NTC_B_MAX 20000
#define NTC_T0_X100_MIN 17315     // 173.15 K (-100 C)
#define NTC_T0_X100_MAX 57315     // 573.15 K (+300 C)
#define NTC_VCC_MV_MIN 1000
#define NTC_VCC_MV_MAX 5000

// -----------------------------------------------------------------------------
// Pozostale
// -----------------------------------------------------------------------------
#define POLL_INTERVAL_MS_DEFAULT 2000
#define WDT_TIMEOUT_MS 8000
#define WIFI_AP_SSID "deltaESP"
#define WIFI_AP_PASS "deltaesp1234"
#define WIFI_PORTAL_TIMEOUT_S 60
#define OTA_AUTH 1
#define OTA_USER "admin"
#define OTA_PASS "deltaota"
#define OTA_PATH "/update"
#ifndef ENABLE_POWER_WRITE
#define ENABLE_POWER_WRITE 1
#endif

// -----------------------------------------------------------------------------
// NTP
// -----------------------------------------------------------------------------
#define NTP_SERVER_DEFAULT "pool.ntp.org"
#define NTP_SERVER_LEN 64
#define NTP_INTERVAL_MIN_S 60
#define NTP_INTERVAL_MAX_S 86400
#define NTP_INTERVAL_DEFAULT_S 3600

// -----------------------------------------------------------------------------
// Energia calkowita: offset poczatkowy (Wh), odejmowany od odczytu falownika
// -----------------------------------------------------------------------------
#define TOTAL_ENERGY_OFFSET_MAX_WH 2000000000UL

// -----------------------------------------------------------------------------
// Konfiguracja / strona WWW
// -----------------------------------------------------------------------------
#define CONFIG_FILE "/config.txt"
#define REFRESH_INTERVAL_MIN_MS 1000
#define REFRESH_INTERVAL_MAX_MS 60000

// -----------------------------------------------------------------------------
// Protokol Delta
// -----------------------------------------------------------------------------
#define DELTA_MAX_RESPONSE_LEN 150                    // max LEN w odpowiedzi (0x60/0x01 => 0x96)
#define DELTA_MAX_FRAME_LEN (7 + DELTA_MAX_RESPONSE_LEN)
#define DELTA_BLOCK_LEN 0x96                          // wymagane LEN dla 0x60/0x01
#define DELTA_BLOCK_DATA_LEN (DELTA_BLOCK_LEN - 2)    // 148 bajtow DATA
#define DELTA_MAX_WRITE_DATA 16

// Selftest czystych funkcji protokolu (bez transmisji RS-485).
// Wlacz przez odkomentowanie lub -DDELTA_SELFTEST w flagach kompilatora.
// #define DELTA_SELFTEST
