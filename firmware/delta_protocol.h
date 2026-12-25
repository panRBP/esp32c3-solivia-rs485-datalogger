#pragma once

#include <Arduino.h>
#include <HWCDC.h>
#include "config.h"

// USB Serial/JTAG (COM7) - diagnostyka. Osobny obiekt, bo domyslnie Serial = UART0.
extern HWCDC UsbDiag;

// UART1 z konfiguracji (RS485_TX_PIN / RS485_RX_PIN), zdefiniowany w delta_protocol.cpp.
extern HardwareSerial RS485;

// -----------------------------------------------------------------------------
// Protokol Delta Solivia (RS-485, 19200 8N1)
//
// Ramka: STX ENQ ADDR LEN CMD SUBCMD [DATA...] CRC_L CRC_H ETX
//   STX=0x02, ENQ=0x05, ACK=0x06, NAK=0x15, ETX=0x03
//   LEN = 2 + liczba bajtow DATA
//   CRC-16: init 0x0000, polinom 0xA001, od ENQ do konca DATA (bez STX/ETX)
//
// W tej wersji firmware buduje i wysyla WYLACZNIE ramki odczytu (bez DATA):
//   0x60/0x01 - blok pomiarow (LEN odpowiedzi 0x96 = 150)
//   0x0D/0x08 - odczyt limitu mocy (LEN odpowiedzi 3, DATA 1 bajt 0..100 %)
// -----------------------------------------------------------------------------

static const uint8_t DELTA_STX = 0x02;
static const uint8_t DELTA_ENQ = 0x05;
static const uint8_t DELTA_ACK = 0x06;
static const uint8_t DELTA_NAK = 0x15;
static const uint8_t DELTA_ETX = 0x03;

static const uint8_t DELTA_CMD_BLOCK = 0x60;
static const uint8_t DELTA_SUB_BLOCK = 0x01;
static const uint8_t DELTA_CMD_POWER = 0x0D;
static const uint8_t DELTA_SUB_POWER_READ = 0x08;
static const uint8_t DELTA_SUB_POWER_WRITE = 0x88; // tylko gdy ENABLE_POWER_WRITE=1

// Liczba bajtow statusow w bloku 0x60/0x01 (offsety 113..127).
#define DELTA_STATUS_COUNT 15

// Surowe wartosci z bloku 0x60/0x01. Skalowanie dopiero przy formatowaniu:
//   i_*_x10  = prad * 10 (np. 9 = 0.9 A)
//   f_ac_x100 = czestotliwosc * 100 (np. 5000 = 50.00 Hz)
//   day_ac_energy_wh_x10 = energia * 10 (raw 41 = 410 Wh)
struct DeltaReadings {
  uint16_t p_ac_w;      // offset 61, W
  uint16_t v_ac_v;      // offset 59, V
  uint16_t i_ac_x10;    // offset 57, 0.1 A
  uint16_t v_dc_v;      // offset 47, V
  uint16_t i_dc_x10;    // offset 49, 0.1 A
  uint16_t f_ac_x100;   // offset 63, 0.01 Hz
  uint16_t day_ac_energy_raw; // offset 79, raw * 10 = Wh
  uint16_t max_ac_current_x10; // offset 83, 0.1 A
  uint16_t max_ac_voltage_v;   // offset 87, V
  uint16_t max_ac_power_w;     // offset 89, W
  uint32_t total_ac_energy_raw; // offset 95, uint32 BE, 0.1 kWh (x100 Wh)
  uint8_t status[DELTA_STATUS_COUNT]; // offsety 113..127, bajty statusow
};

enum DeltaParseStatus : uint8_t {
  DELTA_PARSE_OK = 0,
  DELTA_PARSE_NAK,
  DELTA_PARSE_INVALID
};

uint16_t delta_crc16(const uint8_t *data, size_t len);

// Budowa ramki odczytu (bez DATA). Dozwolone sa tylko 0x60/0x01 i 0x0D/0x08,
// addr w zakresie 1..254. Wyjscie: 9 bajtow. Zwraca false przy bledzie.
bool delta_build_read_frame(uint8_t addr, uint8_t cmd, uint8_t subcmd,
                            uint8_t *out, uint8_t *out_len);

// -----------------------------------------------------------------------------
// Przyszly zapis limitu mocy.
// Funkcja jest skompilowana zawsze, ale przy ENABLE_POWER_WRITE=0 NIGDY nie
// buduje ramki i zwraca false (NOT_IMPLEMENTED). Walidacja (dozwolona komenda
// z listy ALLOWED_WRITE_CMDS, addr 1..254, blokada 0x00/0xFF) jest zawsze
// aktywna - takze zabezpieczenie przed przypadkowym uzyciem w przyszlosci.
// Przy ENABLE_POWER_WRITE=1 buduje ramke z DATA i zwraca true.
// out musi miec miejsce na 9 + data_len bajtow.
// -----------------------------------------------------------------------------
bool delta_build_write_frame(uint8_t addr, uint8_t cmd, uint8_t subcmd,
                             const uint8_t *data, uint8_t data_len,
                             uint8_t *out, uint8_t *out_len);

// Czyste parsowanie odpowiedzi ACK/NAK (bez I/O).
// Dla ACK kopiuje DATA (LEN-2 bajtow) do data i ustawia *data_len.
// Dla NAK zwraca DELTA_PARSE_NAK (bez DATA).
DeltaParseStatus delta_parse_response(const uint8_t *frame, size_t len,
                                      uint8_t addr, uint8_t cmd, uint8_t subcmd,
                                      uint8_t *data, uint8_t data_cap,
                                      uint8_t *data_len);

// Dekodowanie 148-bajtowego bloku 0x60/0x01 (offsety wg specyfikacji).
bool delta_decode_block(const uint8_t *data, uint8_t data_len, DeltaReadings *out);

// Odczyt po RS-485. Timeout RS485_TIMEOUT_MS na odpowiedz. Nie zapisuja danych
// do *out przy bledzie (ostatnie znane wartosci zostaja w pamieci).
bool delta_read_block_0x60(uint8_t addr, DeltaReadings *out);
bool delta_read_power_limit(uint8_t addr, uint8_t *pct_out);

// Przyszly zapis limitu mocy (0..100 %), unicast, z odczytem kontrolnym.
// Przy ENABLE_POWER_WRITE=0 zwracaja false i nie dotykaja UART.
bool delta_power_set_pct(uint8_t pct);
bool delta_power_restore_pct(uint8_t initial_pct);

// Diagnostyka po USB (UsbDiag, COM7): podglad ramek TX/RX i statystyki.
extern bool g_delta_diag_verbose;
void delta_diag_print_help();
void delta_diag_print_stats();
void delta_diag_handle_usb();

#ifdef DELTA_SELFTEST
// Testy funkcji czystych (CRC, budowa ramek, parsowanie). Nie uzywaja UART.
// Zwraca true, gdy wszystkie testy przejda.
bool delta_selftest();
#endif
