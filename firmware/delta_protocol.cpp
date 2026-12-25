#include "delta_protocol.h"

#include <string.h>
#include <WebServer.h>

extern WebServer server;
HardwareSerial RS485(RS485_UART_NUM);
HWCDC UsbDiag;

// -----------------------------------------------------------------------------
// CRC-16 / Delta: init 0x0000, odbicie jak Modbus (polinom 0xA001).
// Test: CRC("123456789") = 0xBB3D.
// -----------------------------------------------------------------------------
uint16_t delta_crc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0x0000;
  if (!data) return crc;

  for (size_t i = 0; i < len; ++i) {
    crc ^= (uint16_t)data[i];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      if (crc & 0x0001) crc = (uint16_t)((crc >> 1) ^ 0xA001);
      else crc >>= 1;
    }
  }
  return crc;
}

// Lista jedynych dozwolonych komend zapisu. 0x60/0x82 i broadcast 0xFF
// celowo NIE wystepuja na tej liscie i nigdy nie beda dozwolone.
static const struct {
  uint8_t cmd;
  uint8_t subcmd;
} ALLOWED_WRITE_CMDS[] = {
  { 0x0D, 0x88 }
};

static bool delta_write_cmd_allowed(uint8_t cmd, uint8_t subcmd) {
  for (size_t i = 0; i < (sizeof(ALLOWED_WRITE_CMDS) / sizeof(ALLOWED_WRITE_CMDS[0])); ++i) {
    if (ALLOWED_WRITE_CMDS[i].cmd == cmd && ALLOWED_WRITE_CMDS[i].subcmd == subcmd) return true;
  }
  return false;
}

static bool delta_read_cmd_allowed(uint8_t cmd, uint8_t subcmd) {
  return (cmd == DELTA_CMD_BLOCK && subcmd == DELTA_SUB_BLOCK) ||
         (cmd == DELTA_CMD_POWER && subcmd == DELTA_SUB_POWER_READ);
}

// Wspolny budownik ramki. Wywolujacy gwarantuje walidacje i pojemnosc out.
// Zwraca dlugosc ramki = 9 + data_len.
static uint8_t delta_build_frame_raw(uint8_t frame_type, uint8_t addr,
                                     uint8_t cmd, uint8_t subcmd,
                                     const uint8_t *data, uint8_t data_len,
                                     uint8_t *out) {
  const uint8_t frame_len = (uint8_t)(9 + data_len);

  out[0] = DELTA_STX;
  out[1] = frame_type;
  out[2] = addr;
  out[3] = (uint8_t)(2 + data_len); // LEN = 2 + DATA
  out[4] = cmd;
  out[5] = subcmd;
  if (data_len > 0 && data) memcpy(out + 6, data, data_len);

  // CRC liczony od ENQ (out[1]) przez ADDR, LEN, CMD, SUBCMD i DATA.
  const uint16_t crc = delta_crc16(out + 1, (size_t)5 + data_len);
  out[6 + data_len] = (uint8_t)(crc & 0x00FF);
  out[7 + data_len] = (uint8_t)(crc >> 8);
  out[8 + data_len] = DELTA_ETX;
  return frame_len;
}

bool delta_build_read_frame(uint8_t addr, uint8_t cmd, uint8_t subcmd,
                            uint8_t *out, uint8_t *out_len) {
  if (!out || !out_len) return false;
  *out_len = 0;
  if (addr < 1 || addr >= 0xFF) return false; // unicast 1..254, nigdy 0xFF/0
  if (!delta_read_cmd_allowed(cmd, subcmd)) return false;

  // Ramka odczytu nie ma pola DATA.
  *out_len = delta_build_frame_raw(DELTA_ENQ, addr, cmd, subcmd, nullptr, 0, out);
  return true;
}

bool delta_build_write_frame(uint8_t addr, uint8_t cmd, uint8_t subcmd,
                             const uint8_t *data, uint8_t data_len,
                             uint8_t *out, uint8_t *out_len) {
  if (!out || !out_len) return false;
  *out_len = 0;

  // Walidacja jest zawsze kompilowana, niezaleznie od ENABLE_POWER_WRITE.
  if (addr == 0x00 || addr >= 0xFF) return false;          // blokada broadcastu 0xFF i adresu 0
  if (!delta_write_cmd_allowed(cmd, subcmd)) return false; // tylko ALLOWED_WRITE_CMDS
  if (!data || data_len == 0 || data_len > DELTA_MAX_WRITE_DATA) return false;

#if ENABLE_POWER_WRITE
  *out_len = delta_build_frame_raw(DELTA_ENQ, addr, cmd, subcmd, data, data_len, out);
  return true;
#else
  // NOT_IMPLEMENTED / zablokowane w tej wersji: zadna ramka z DATA nie powstaje
  // i nie moze zostac wyslana. Parametry zostaly zwalidowane powyzej.
  return false;
#endif
}

// -----------------------------------------------------------------------------
// Parsowanie odpowiedzi (czysta funkcja, bez UART).
// -----------------------------------------------------------------------------
DeltaParseStatus delta_parse_response(const uint8_t *frame, size_t len,
                                      uint8_t addr, uint8_t cmd, uint8_t subcmd,
                                      uint8_t *data, uint8_t data_cap,
                                      uint8_t *data_len) {
  if (!frame || !data_len || len < 9) return DELTA_PARSE_INVALID;

  const uint8_t frame_type = frame[1];
  const uint8_t len_field = frame[3];

  if (frame[0] != DELTA_STX || frame[len - 1] != DELTA_ETX) return DELTA_PARSE_INVALID;
  if (len_field < 2) return DELTA_PARSE_INVALID;
  if (len != (size_t)7 + (size_t)len_field) return DELTA_PARSE_INVALID;
  if (frame[2] != addr || frame[4] != cmd || frame[5] != subcmd) return DELTA_PARSE_INVALID;
  if (frame_type != DELTA_ACK && frame_type != DELTA_NAK) return DELTA_PARSE_INVALID;
  if (frame_type == DELTA_NAK && len_field != 2) return DELTA_PARSE_INVALID;

  const uint16_t crc_calc = delta_crc16(frame + 1, len - 4);
  const uint16_t crc_frame = (uint16_t)frame[len - 3] | ((uint16_t)frame[len - 2] << 8);
  if (crc_calc != crc_frame) return DELTA_PARSE_INVALID;

  if (frame_type == DELTA_NAK) return DELTA_PARSE_NAK;

  const uint8_t dlen = (uint8_t)(len_field - 2);
  if (dlen > data_cap) return DELTA_PARSE_INVALID;
  if (dlen > 0) {
    if (!data) return DELTA_PARSE_INVALID;
    memcpy(data, frame + 6, dlen);
  }
  *data_len = dlen;
  return DELTA_PARSE_OK;
}

// -----------------------------------------------------------------------------
// Diagnostyka USB (UsbDiag = USB Serial/JTAG, COM7). Nie uzywa float.
// -----------------------------------------------------------------------------
bool g_delta_diag_verbose = true;
uint32_t g_delta_diag_tx = 0;
uint32_t g_delta_diag_ok = 0;
uint32_t g_delta_diag_nak = 0;
uint32_t g_delta_diag_timeout = 0;
uint32_t g_delta_diag_invalid = 0;

static void delta_diag_hex(const char *tag, const uint8_t *buf, size_t len) {
  UsbDiag.print(tag);
  for (size_t i = 0; i < len; ++i) {
    UsbDiag.printf(" %02X", (unsigned)buf[i]);
  }
  UsbDiag.println();
}

void delta_diag_print_help() {
  UsbDiag.println(F("USB diag: 'v' raw TX/RX on/off, 's' stats, 'h' help"));
}

void delta_diag_print_stats() {
  UsbDiag.printf("DIAG stats: tx=%lu ok=%lu nak=%lu timeout=%lu invalid=%lu verbose=%u\n",
                (unsigned long)g_delta_diag_tx,
                (unsigned long)g_delta_diag_ok,
                (unsigned long)g_delta_diag_nak,
                (unsigned long)g_delta_diag_timeout,
                (unsigned long)g_delta_diag_invalid,
                (unsigned)g_delta_diag_verbose);
}

void delta_diag_handle_usb() {
  while (UsbDiag.available() > 0) {
    const int c = UsbDiag.read();
    if (c == 'v' || c == 'V') {
      g_delta_diag_verbose = !g_delta_diag_verbose;
      UsbDiag.printf("DIAG verbose=%u\n", (unsigned)g_delta_diag_verbose);
    } else if (c == 's' || c == 'S') {
      delta_diag_print_stats();
    } else if (c == 'h' || c == 'H' || c == '?') {
      delta_diag_print_help();
    }
  }
}

// -----------------------------------------------------------------------------
// Odbiór ramki z UART:
// - pomija smieci przed STX,
// - odrzuca echo wlasnej ramki (po STX nastepuje ENQ, a nie ACK/NAK),
// - zbiera ramke do ETX, sprawdza LEN i CRC,
// - karmi watchdog i konczy sie po RS485_TIMEOUT_MS.
// -----------------------------------------------------------------------------
static bool delta_receive_frame(uint8_t *frame, size_t frame_cap, size_t *frame_len) {
  enum RxState : uint8_t { RX_WAIT_STX, RX_TYPE, RX_BODY };

  uint8_t state = RX_WAIT_STX;
  size_t idx = 0;
  uint16_t expected = 0;
  const uint32_t start = millis();

  while ((uint32_t)(millis() - start) < RS485_TIMEOUT_MS) {
    wdt_feed();
    if (!RS485.available()) {
      server.handleClient();
      yield();
      continue;
    }

    const uint8_t b = (uint8_t)RS485.read();

    if (state == RX_WAIT_STX) {
      if (b == DELTA_STX) {
        frame[0] = b;
        idx = 1;
        state = RX_TYPE;
      }
      continue;
    }

    if (state == RX_TYPE) {
      if (b == DELTA_ACK || b == DELTA_NAK) {
        if (idx + 1 > frame_cap) {
          state = RX_WAIT_STX;
          idx = 0;
          continue;
        }
        frame[idx++] = b;
        state = RX_BODY;
      } else if (b == DELTA_STX) {
        // Kolejny STX - zaczynamy od nowa.
        frame[0] = b;
        idx = 1;
      } else {
        // Np. echo TX: STX ENQ ... - odrzucamy i szukamy dalej.
        state = RX_WAIT_STX;
        idx = 0;
      }
      continue;
    }

    // RX_BODY
    if (idx >= frame_cap) {
      state = RX_WAIT_STX;
      idx = 0;
      continue;
    }
    frame[idx++] = b;

    if (idx == 4) {
      const uint8_t len_field = frame[3];
      if (len_field < 2 || len_field > DELTA_MAX_RESPONSE_LEN ||
          (frame[1] == DELTA_NAK && len_field != 2)) {
        state = RX_WAIT_STX;
        idx = 0;
        continue;
      }
      expected = (uint16_t)(7 + len_field);
      if (expected > frame_cap) {
        state = RX_WAIT_STX;
        idx = 0;
        continue;
      }
      continue;
    }

    if (expected != 0 && idx == expected) {
      if (frame[expected - 1] == DELTA_ETX) {
        const uint16_t crc_calc = delta_crc16(frame + 1, (size_t)expected - 4);
        const uint16_t crc_frame = (uint16_t)frame[expected - 3] |
                                   ((uint16_t)frame[expected - 2] << 8);
        if (crc_calc == crc_frame) {
          *frame_len = expected;
          return true;
        }
      }
      state = RX_WAIT_STX;
      idx = 0;
      expected = 0;
    }
  }

  return false;
}

enum DeltaRxStatus : uint8_t {
  DELTA_RX_OK = 0,
  DELTA_RX_NAK,
  DELTA_RX_TIMEOUT,
  DELTA_RX_INVALID
};

// Vysyla ramke odczytu (bez DATA) i odbiera odpowiedz. Jedyna droga wysylki
// w tej wersji firmware - delta_build_read_frame nie pozwala na DATA.
static DeltaRxStatus delta_transact_read(uint8_t addr, uint8_t cmd, uint8_t subcmd,
                                         uint8_t *resp, uint8_t resp_cap,
                                         uint8_t *resp_len) {
  if (!resp || !resp_len) return DELTA_RX_INVALID;
  *resp_len = 0;

  uint8_t req[9];
  uint8_t req_len = 0;
  if (!delta_build_read_frame(addr, cmd, subcmd, req, &req_len)) return DELTA_RX_INVALID;

  // Usun stare bajty z bufora RX, wyslij ramke i poczekaj na koniec TX.
  while (RS485.available() > 0) (void)RS485.read();
  RS485.write(req, req_len);
  RS485.flush();
  ++g_delta_diag_tx;
  if (g_delta_diag_verbose) delta_diag_hex("RS485 TX:", req, req_len);

  uint8_t frame[DELTA_MAX_FRAME_LEN];
  size_t frame_len = 0;
  if (!delta_receive_frame(frame, sizeof(frame), &frame_len)) {
    ++g_delta_diag_timeout;
    if (g_delta_diag_verbose) UsbDiag.println(F("RS485 RX: brak ramki (timeout/CRC/LEN)"));
    return DELTA_RX_TIMEOUT;
  }

  const DeltaParseStatus ps = delta_parse_response(frame, frame_len, addr, cmd, subcmd,
                                                    resp, resp_cap, resp_len);
  if (ps == DELTA_PARSE_OK) {
    ++g_delta_diag_ok;
    if (g_delta_diag_verbose) delta_diag_hex("RS485 RX OK:", frame, frame_len);
    return DELTA_RX_OK;
  }
  if (ps == DELTA_PARSE_NAK) {
    ++g_delta_diag_nak;
    if (g_delta_diag_verbose) delta_diag_hex("RS485 RX NAK:", frame, frame_len);
    return DELTA_RX_NAK;
  }
  ++g_delta_diag_invalid;
  if (g_delta_diag_verbose) delta_diag_hex("RS485 RX INVALID:", frame, frame_len);
  return DELTA_RX_INVALID;
}

static uint16_t read_be16(const uint8_t *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t read_be32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

bool delta_decode_block(const uint8_t *data, uint8_t data_len, DeltaReadings *out) {
  if (!data || !out || data_len != DELTA_BLOCK_DATA_LEN) return false;

  DeltaReadings r;
  r.v_dc_v = read_be16(data + 47);
  r.i_dc_x10 = read_be16(data + 49);
  r.i_ac_x10 = read_be16(data + 57);
  r.v_ac_v = read_be16(data + 59);
  r.p_ac_w = read_be16(data + 61);
  r.f_ac_x100 = read_be16(data + 63);
  r.day_ac_energy_raw = read_be16(data + 79);
  r.max_ac_current_x10 = read_be16(data + 83);
  r.max_ac_voltage_v = read_be16(data + 87);
  r.max_ac_power_w = read_be16(data + 89);
  r.total_ac_energy_raw = read_be32(data + 95);
  memcpy(r.status, data + 113, DELTA_STATUS_COUNT);

  *out = r;
  return true;
}

bool delta_read_block_0x60(uint8_t addr, DeltaReadings *out) {
  if (!out) return false;

  uint8_t data[DELTA_BLOCK_DATA_LEN];
  uint8_t data_len = 0;
  const DeltaRxStatus st = delta_transact_read(addr, DELTA_CMD_BLOCK, DELTA_SUB_BLOCK,
                                               data, (uint8_t)sizeof(data), &data_len);
  if (st != DELTA_RX_OK) return false;
  if (data_len != DELTA_BLOCK_DATA_LEN) return false; // LEN musi byc 0x96 (150)

  return delta_decode_block(data, data_len, out);
}

bool delta_read_power_limit(uint8_t addr, uint8_t *pct_out) {
  if (!pct_out) return false;

  uint8_t data[1];
  uint8_t data_len = 0;
  const DeltaRxStatus st = delta_transact_read(addr, DELTA_CMD_POWER, DELTA_SUB_POWER_READ,
                                               data, (uint8_t)sizeof(data), &data_len);
  if (st != DELTA_RX_OK) return false;
  if (data_len != 1) return false;
  if (data[0] > 100) return false;

  *pct_out = data[0];
  return true;
}

// =============================================================================
// PRZYSZLY ZAPIS LIMITU MOCY (nieaktywny przy ENABLE_POWER_WRITE=0)
//
// Docelowa sekwencja w przyszlym endpointcie POST /power_limit:
//   1. delta_read_power_limit(DELTA_ADDR, &initial_pct)   // 0x0D/0x08
//   2. pct = zadany limit 0..100
//   3. jesli pct == initial_pct -> nic nie wysylaj, zwroc true
//   4. delta_power_set_pct(pct):
//        a. odczyt kontrolny stanu (0x0D/0x08)
//        b. budowa i wysylka 0x0D/0x88, LEN=3, DATA={pct}
//        c. ACK + echo DATA == pct (inaczej blad)
//        d. odczyt kontrolny 0x0D/0x08 -> readback_pct
//        e. sukces tylko gdy readback_pct == pct
//   5. blok finally-like (nawet po bledzie / Ctrl+C / rozlaczeniu):
//        delta_power_restore_pct(initial_pct) + odczyt kontrolny
//
// Zapis 0x0D/0x88 jest ULOTNY (nie trafia do EEPROM falownika).
// Broadcast 0xFF, adres 0 oraz komenda 0x60/0x82 sa zawsze zablokowane.
// =============================================================================
#if ENABLE_POWER_WRITE

// Wysyla 0x0D/0x88 z DATA={pct} i wymaga ACK z echem DATA == pct.
static bool delta_write_power_raw(uint8_t addr, uint8_t pct) {
  if (pct > 100) return false;

  const uint8_t data[1] = { pct };
  uint8_t req[10];
  uint8_t req_len = 0;
  if (!delta_build_write_frame(addr, DELTA_CMD_POWER, DELTA_SUB_POWER_WRITE,
                               data, 1, req, &req_len)) {
    return false;
  }

  while (RS485.available() > 0) (void)RS485.read();
  RS485.write(req, req_len);
  RS485.flush();

  uint8_t frame[DELTA_MAX_FRAME_LEN];
  size_t frame_len = 0;
  if (!delta_receive_frame(frame, sizeof(frame), &frame_len)) return false;

  uint8_t resp_data[1];
  uint8_t resp_len = 0;
  const DeltaParseStatus ps = delta_parse_response(frame, frame_len, addr,
                                                    DELTA_CMD_POWER, DELTA_SUB_POWER_WRITE,
                                                    resp_data, (uint8_t)sizeof(resp_data),
                                                    &resp_len);
  return ps == DELTA_PARSE_OK && resp_len == 1 && resp_data[0] == pct;
}

bool delta_power_set_pct(uint8_t pct) {
  if (pct > 100) return false;

  // 1) Odczyt stanu. Jesli juz taki limit - nic nie wysylamy.
  uint8_t current_pct = 0;
  if (!delta_read_power_limit(DELTA_ADDR, &current_pct)) return false;
  if (current_pct == pct) return true;

  // 2) Zapis z echem DATA.
  if (!delta_write_power_raw(DELTA_ADDR, pct)) return false;

  // 3) Odczyt kontrolny 0x0D/0x08.
  uint8_t readback_pct = 0;
  if (!delta_read_power_limit(DELTA_ADDR, &readback_pct)) return false;
  return readback_pct == pct;
}

bool delta_power_restore_pct(uint8_t initial_pct) {
  if (initial_pct > 100) return false;
  return delta_power_set_pct(initial_pct);
}

#else // !ENABLE_POWER_WRITE

// NOT_IMPLEMENTED w tej wersji. Stuby nie dotykaja UART i zawsze zwracaja false.
bool delta_power_set_pct(uint8_t pct) {
  (void)pct;
  return false;
}

bool delta_power_restore_pct(uint8_t initial_pct) {
  (void)initial_pct;
  return false;
}

#endif // ENABLE_POWER_WRITE

// =============================================================================
// SELFTEST - tylko funkcje czyste, zero transmisji RS-485.
// =============================================================================
#ifdef DELTA_SELFTEST
bool delta_selftest() {
  bool ok = true;

  // 1) CRC("123456789") = 0xBB3D
  const uint8_t crc_text[] = "123456789";
  ok = ok && (delta_crc16(crc_text, 9) == 0xBB3D);

  uint8_t frame[DELTA_MAX_FRAME_LEN];
  uint8_t out_len = 0;

  // 2) Budowa ramek odczytu - zgodnosc z przykladami TX.
  static const uint8_t exp_block_req[9] = {
    0x02, 0x05, 0x01, 0x02, 0x60, 0x01, 0x85, 0xFC, 0x03
  };
  ok = ok && delta_build_read_frame(1, 0x60, 0x01, frame, &out_len) &&
       out_len == sizeof(exp_block_req) && memcmp(frame, exp_block_req, sizeof(exp_block_req)) == 0;

  static const uint8_t exp_limit_req[9] = {
    0x02, 0x05, 0x01, 0x02, 0x0D, 0x08, 0x69, 0x6A, 0x03
  };
  ok = ok && delta_build_read_frame(1, 0x0D, 0x08, frame, &out_len) &&
       out_len == sizeof(exp_limit_req) && memcmp(frame, exp_limit_req, sizeof(exp_limit_req)) == 0;

  // Budownik odczytu odrzuca komendy zapisu i broadcast.
  ok = ok && !delta_build_read_frame(1, 0x0D, 0x88, frame, &out_len);
  ok = ok && !delta_build_read_frame(0xFF, 0x0D, 0x08, frame, &out_len);

  // 3) Parsowanie przykladowej odpowiedzi ACK (0x0D/0x08, DATA=42)
  //    02 06 01 03 0D 08 2A 2A 3E 03
  uint8_t data[DELTA_MAX_RESPONSE_LEN];
  uint8_t data_len = 0;
  static const uint8_t ack_frame[10] = {
    0x02, 0x06, 0x01, 0x03, 0x0D, 0x08, 0x2A, 0x2A, 0x3E, 0x03
  };
  ok = ok && delta_parse_response(ack_frame, sizeof(ack_frame), 1, 0x0D, 0x08,
                                  data, (uint8_t)sizeof(data), &data_len) == DELTA_PARSE_OK &&
       data_len == 1 && data[0] == 42;

  // Uszkodzone CRC musi byc odrzucone.
  uint8_t bad_ack[10];
  memcpy(bad_ack, ack_frame, sizeof(ack_frame));
  bad_ack[7] ^= 0x01;
  data_len = 0;
  ok = ok && delta_parse_response(bad_ack, sizeof(bad_ack), 1, 0x0D, 0x08,
                                  data, (uint8_t)sizeof(data), &data_len) == DELTA_PARSE_INVALID;

  // 4) Parsowanie przykladowej odpowiedzi NAK (0x0D/0x08)
  //    02 15 01 02 0D 08 A8 A9 03
  static const uint8_t nak_frame[9] = {
    0x02, 0x15, 0x01, 0x02, 0x0D, 0x08, 0xA8, 0xA9, 0x03
  };
  data_len = 1;
  ok = ok && delta_parse_response(nak_frame, sizeof(nak_frame), 1, 0x0D, 0x08,
                                  data, (uint8_t)sizeof(data), &data_len) == DELTA_PARSE_NAK;

  // 5) Pelna odpowiedz 0x60/0x01 (LEN=150, DATA=148) + dekodowanie offsetow.
  const size_t block_frame_len = 7 + DELTA_MAX_RESPONSE_LEN; // 157
  memset(frame, 0, sizeof(frame));
  frame[0] = DELTA_STX;
  frame[1] = DELTA_ACK;
  frame[2] = 1;
  frame[3] = DELTA_BLOCK_LEN;
  frame[4] = DELTA_CMD_BLOCK;
  frame[5] = DELTA_SUB_BLOCK;

  uint8_t *payload = frame + 6;
  payload[47] = 0x00; payload[48] = 0xF4; // V_DC = 244
  payload[49] = 0x00; payload[50] = 0x09; // I_DC = 0.9 A -> 9
  payload[57] = 0x00; payload[58] = 0x09; // I_AC = 0.9 A -> 9
  payload[59] = 0x00; payload[60] = 0xEF; // V_AC = 239
  payload[61] = 0x00; payload[62] = 0xD2; // P_AC = 210 W
  payload[63] = 0x13; payload[64] = 0x88; // F_AC = 50.00 Hz -> 5000
  payload[79] = 0x00; payload[80] = 0x1D; // energia dzienna raw 29 -> 290 Wh
  payload[83] = 0x00; payload[84] = 0x09; // max I_AC = 0.9 A -> 9
  payload[87] = 0x00; payload[88] = 0xF3; // max V_AC = 243 V
  payload[89] = 0x00; payload[90] = 0xD2; // max P_AC = 210 W
  payload[113] = 0x00; payload[114] = 0x01; payload[116] = 0x08;
  payload[95] = 0x00; payload[96] = 0x06; payload[97] = 0x13; payload[98] = 0xA8; // total raw 398248 (0.1 kWh)

  const uint16_t block_crc = delta_crc16(frame + 1, block_frame_len - 4);
  frame[block_frame_len - 3] = (uint8_t)(block_crc & 0x00FF);
  frame[block_frame_len - 2] = (uint8_t)(block_crc >> 8);
  frame[block_frame_len - 1] = DELTA_ETX;

  data_len = 0;
  DeltaReadings reading;
  const bool block_ok =
      delta_parse_response(frame, block_frame_len, 1, 0x60, 0x01,
                           data, (uint8_t)sizeof(data), &data_len) == DELTA_PARSE_OK &&
      data_len == DELTA_BLOCK_DATA_LEN &&
      delta_decode_block(data, data_len, &reading);
  ok = ok && block_ok;
  if (block_ok) {
    ok = ok && reading.v_dc_v == 244 && reading.i_dc_x10 == 9 &&
         reading.i_ac_x10 == 9 && reading.v_ac_v == 239 &&
         reading.p_ac_w == 210 && reading.f_ac_x100 == 5000 &&
         reading.day_ac_energy_raw == 29 && reading.max_ac_current_x10 == 9 &&
         reading.max_ac_voltage_v == 243 && reading.max_ac_power_w == 210 &&
         reading.status[0] == 0x00 && reading.status[1] == 0x01 &&
         reading.status[3] == 0x08 && reading.status[14] == 0x00 &&
         reading.total_ac_energy_raw == 398248UL;
  }

  // 6) delta_build_write_frame: walidacja dziala ZAWSZE (takze przy ENABLE=0).
  const uint8_t wdata[1] = { 50 };
  uint8_t wframe[16];
  uint8_t wlen = 0;

  ok = ok && !delta_build_write_frame(1, 0x60, 0x82, wdata, 1, wframe, &wlen); // 0x60/0x82 zabronione
  ok = ok && !delta_build_write_frame(1, 0x0D, 0x82, wdata, 1, wframe, &wlen); // zla subkomenda
  ok = ok && !delta_build_write_frame(0xFF, 0x0D, 0x88, wdata, 1, wframe, &wlen); // broadcast 0xFF zabroniony
  ok = ok && !delta_build_write_frame(0x00, 0x0D, 0x88, wdata, 1, wframe, &wlen); // adres 0 zabroniony

#if ENABLE_POWER_WRITE
  static const uint8_t exp_write_frame[10] = {
    0x02, 0x05, 0x01, 0x03, 0x0D, 0x88, 0x32, 0x4B, 0xC7, 0x03
  };
  ok = ok && delta_build_write_frame(1, 0x0D, 0x88, wdata, 1, wframe, &wlen) &&
       wlen == sizeof(exp_write_frame) && memcmp(wframe, exp_write_frame, sizeof(exp_write_frame)) == 0;
#else
  // Zapis wylaczony: nawet dozwolona komenda nie buduje ramki.
  ok = ok && !delta_build_write_frame(1, 0x0D, 0x88, wdata, 1, wframe, &wlen);
#endif

  return ok;
}
#endif // DELTA_SELFTEST
