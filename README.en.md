# Delta Solivia 3.3 ↔ ESP32-C3 (RS-485)

[Wersja polska: README.md](README.md)

Reference project for connecting an **ESP32-C3** to a **Delta Solivia 3.3 EU G3**
inverter over **RS-485** (19200 8N1). The core part is the Delta protocol:
frame format, CRC-16, read commands, measurement block field map, and reading
or writing of the power limit.

The rest of the firmware (WiFiManager, NTP, NTC, web UI, OTA, history) is an
extra and is not needed just to read data from the inverter.

> Note: this is unofficial, experimental protocol documentation.
> You use it at your own risk.

---

## 1. Repository layout

```text
README.md                  – Polish description (PL)
README.en.md               – this file (EN)
firmware/                  – complete firmware source (Arduino ESP32 core 3.3.12)
  delta_protocol.h/.cpp    – Delta protocol: frames, CRC, reads, power limit write
  config.h                 – pins, baud rate, inverter address, constants
  delta_solivia_esp32c3.ino – main sketch (loop, WiFi, HTTP, OTA)
  ntc.*, config_store.*, pv_history.*, alarm_history.*, web_ui.h
tools/delta_sim.py         – inverter simulator on a USB-RS485 port (Python)
```

## 2. Hardware connection

```text
Delta Solivia 3.3                  ESP32-C3 SuperMini
RJ45 (T568B)    UTP cable          (via UART-RS485 converter)
 pin 6 green ────────┐
 pin 7 white-brown ──┤  A / B
                     │
               [UART-RS485 converter, automatic direction]
                     │  TX (converter RXD) ── GPIO21 (TX on the board)
                     │  RX (converter TXD) ── GPIO20 (RX on the board)
                     │  GND ────────────────── GND
```

### 2.1. RJ45 cable (T568B)

A cat. 5e UTP cable is cut on one end and crimped with an **RJ45 plug wired to
T568B** on the other end. Only two wires are used for communication:

| RJ45 pin | Colour (T568B) | Role |
| --- | --- | --- |
| 6 | green | RS-485 (A/B) |
| 7 | white-brown | RS-485 (B/A) |

Pins 1, 2, 3, 4, 5 and 8 are not connected.

If the inverter does not answer, swap pins 6 and 7 (A/B polarity depends on the
converter). Make sure pin 7 (white-brown) is the wire from the brown pair and
pin 6 (green) is from the green pair.

### 2.2. UART-RS485 converter

- Use a converter with **automatic direction** (no DE/RE pins): TX, RX, GND,
  A, B are enough.
- TTL side: **converter TX → ESP RX (GPIO20)**, **converter RX → ESP TX
  (GPIO21)** (crossed over), **common GND**.
- Converter power supply as specified by the module (3.3 V or 5 V).
- Connect A/B wires to pins 6 and 7 of the RJ45 plug.
- Converter and inverter should share the signal ground (GND).

### 2.3. Pins and settings in `firmware/config.h`

| Constant | Value | Notes |
| --- | --- | --- |
| `RS485_UART_NUM` | `1` | UART1 via GPIO matrix |
| `RS485_TX_PIN` | `21` | TX pin on the SuperMini board |
| `RS485_RX_PIN` | `20` | RX pin on the SuperMini board |
| `RS485_BAUD` | `19200` | 8N1 |
| `DELTA_ADDR` | `1` | inverter address (1..254) |
| `RS485_TIMEOUT_MS` | `300` | response timeout |
| `ENABLE_POWER_WRITE` | `1` | `1` = power limit write allowed, `0` = read only |

## 3. Delta protocol (RS-485)

### 3.1. Frame

```text
STX  TYPE  ADDR  LEN  CMD  SUBCMD  [DATA...]  CRC_L  CRC_H  ETX
```

| Offset | Field | Size | Description |
| --- | --- | --- | --- |
| 0 | `STX` | 1 B | `0x02` |
| 1 | `TYPE` | 1 B | `ENQ`=0x05 (request), `ACK`=0x06, `NAK`=0x15 |
| 2 | `ADDR` | 1 B | inverter address 1..254 (`0xFF` = broadcast, not allowed) |
| 3 | `LEN` | 1 B | `2 + number of DATA bytes` |
| 4 | `CMD` | 1 B | command |
| 5 | `SUBCMD` | 1 B | subcommand |
| 6 | `DATA` | `LEN-2` B | payload (empty in read requests) |
| `6+data` | `CRC_L` | 1 B | CRC-16 low byte |
| `7+data` | `CRC_H` | 1 B | CRC-16 high byte |
| `8+data` | `ETX` | 1 B | `0x03` |

Frame length: `frame_len = 7 + LEN = 9 + data_len`.

### 3.2. CRC-16

- Init `0x0000`, polynomial `0xA001` (reflected `0x8005`), bytes `CRC_L CRC_H`.
- Computed from `TYPE` (offset 1) through the end of `DATA` (no `STX`, CRC, `ETX`).
- Check value: `CRC("123456789") = 0xBB3D`.

```c
uint16_t crc = 0x0000;
for (size_t i = 0; i < len; ++i) {
  crc ^= data[i];
  for (uint8_t b = 0; b < 8; ++b) {
    if (crc & 0x0001) crc = (crc >> 1) ^ 0xA001;
    else crc >>= 1;
  }
}
```

### 3.3. Read commands

| Command | CMD/SUBCMD | Request (address 1) | ACK response |
| --- | --- | --- | --- |
| Measurement block | `0x60/0x01` | `02 05 01 02 60 01 85 FC 03` | `LEN=0x96`, DATA 148 B, 157 B total |
| Power limit | `0x0D/0x08` | `02 05 01 02 0D 08 69 6A 03` | `LEN=0x03`, DATA 1 B (0..100 %) |

Example NAK response for the power limit:

```text
02 15 01 02 0D 08 A8 A9 03
```

### 3.4. Block `0x60/0x01` – available data

All 16/32-bit fields are **big-endian**. Offsets are relative to `DATA`
(0..147). Values are integers (fixed-point).

| Field | Offset | Type | Scaling | Description |
| --- | --- | --- | --- | --- |
| `V_DC` | 47 | u16 | 1 = 1 V | DC (PV) voltage |
| `I_DC` | 49 | u16 | /10 = A | DC current |
| `I_AC` | 57 | u16 | /10 = A | AC current |
| `V_AC` | 59 | u16 | 1 = 1 V | AC voltage |
| `P_AC` | 61 | u16 | 1 = 1 W | AC power |
| `F_AC` | 63 | u16 | /100 = Hz | AC frequency (e.g. 5000 = 50.00 Hz) |
| Day energy | 79 | u16 | ×10 = Wh | `Day supplied AC energy` (29 → 290 Wh) |
| Max AC current | 83 | u16 | /10 = A | daily maximum |
| Max AC voltage | 87 | u16 | 1 = 1 V | daily maximum |
| Max AC power | 89 | u16 | 1 = 1 W | daily maximum |
| Total energy | 95 | u32 | ×100 = Wh | `Supplied AC energy total` (raw × 0.1 kWh) |
| Statuses | 113–127 | 15 × u8 | — | 15 status/alarm bytes (each bit is a state) |

Example values (from the simulator): `P_AC=210 W` (`00 D2`), `V_AC=239 V`
(`00 EF`), `I_AC=0.9 A` (`00 09`), `V_DC=244 V` (`00 F4`), `I_DC=0.9 A`
(`00 09`), `F_AC=50.00 Hz` (`13 88`).

### 3.5. Power limit write `0x0D/0x88` (optional)

```text
STX ENQ ADDR LEN=03 CMD=0D SUBCMD=88 DATA=pct CRC_L CRC_H ETX
```

- `pct` = 0..100 (%).
- For `pct=50`: `02 05 01 03 0D 88 32 4B C7 03`.
- Expected ACK with echo: `02 06 01 03 0D 88 32 4B F4 03`.
- The setting is **volatile** (inverter RAM, not written to EEPROM).
- The firmware sequence: read `0x0D/0x08` → if the limit already matches, send
  nothing → write `0x0D/0x88` → check the echoed value → read back `0x0D/0x08`.
- Broadcast `0xFF`, address `0` and command `0x60/0x82` are always blocked.

## 4. Using the code in your own project

`firmware/delta_protocol.h` and `firmware/delta_protocol.cpp` are independent of
the rest (they only use `HardwareSerial` and `server.handleClient()` from
`WebServer` to keep serving HTTP while waiting for the reply).

```cpp
#include "delta_protocol.h"

void setup() {
  UsbDiag.begin(115200);
  RS485.begin(RS485_BAUD, SERIAL_8N1, RS485_RX_PIN, RS485_TX_PIN);
  RS485.setTimeout(RS485_TIMEOUT_MS);

  DeltaReadings r;
  if (delta_read_block_0x60(1, &r)) {
    UsbDiag.printf("P=%u W V=%u V F=%u x100\n", r.p_ac_w, r.v_ac_v, r.f_ac_x100);
  }

  uint8_t pct = 0;
  if (delta_read_power_limit(1, &pct)) {
    UsbDiag.printf("Limit=%u %%\n", pct);
  }
}
```

Functions in `delta_protocol.cpp`:

- `delta_crc16()` – Delta CRC-16.
- `delta_build_read_frame()` / `delta_build_write_frame()` – frame building.
- `delta_parse_response()` – ACK/NAK parsing (pure function).
- `delta_decode_block()` – decode the 148-byte block.
- `delta_read_block_0x60()`, `delta_read_power_limit()` – RS-485 reads.
- `delta_power_set_pct()` – power limit write (when `ENABLE_POWER_WRITE=1`).

Practical hints:

- Wait for transmission to finish with `flush()`.
- Skip garbage before `STX` and reject the echo of your own request
  (`ENQ` after `STX`, while responses carry `ACK`/`NAK`).
- Verify `LEN`, `CRC`, `ADDR`, `CMD`, `SUBCMD` and `ETX`.
- On error keep the last good values and mark them as stale.
- At 19200 8N1 one byte takes about 0.52 ms; a full block reply (157 B) takes
  about 82 ms.

## 5. Simulator and diagnostics

`tools/delta_sim.py` emulates the inverter on a USB-RS485 port, so you can test
the protocol without an inverter (needs `pyserial`):

```bash
python tools/delta_sim.py --port COM8
python tools/delta_sim.py --selftest
```

Over USB (Serial CDC) the firmware prints TX/RX frames: `v` toggles frame
dump, `s` prints statistics, `h` prints help, and `d` within 3 s after reset
enters the RS-485 diagnostic mode without WiFi.

## 6. Rest of the firmware (less important)

- WiFi via WiFiManager, settings in `/config.txt` (LittleFS), NTP.
- Web pages: `/` with live data, `/history` with PV and alarm history, `/info`
  with the endpoint list, `/ntc`, `/live`, `/update` (OTA).
- NTC 10 kΩ on ADC (141-point LUT, no `float` in the loop).
- Details: `firmware/README.md` (Polish).
