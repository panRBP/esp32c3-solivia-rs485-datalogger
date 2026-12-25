# Delta Solivia 3.3 ↔ ESP32-C3 (RS-485)

[English version: README.en.md](README.en.md)

Referencyjny projekt połączenia **ESP32-C3** z falownikiem **Delta Solivia 3.3 EU G3**
przez **RS-485** (19200 8N1). Najważniejsza część to protokół Delta:
budowa ramek, CRC-16, komendy odczytu, mapa pól bloku pomiarowego
i odczyt/zapis limitu mocy.

Reszta firmware (WiFiManager, NTP, NTC, WWW, OTA, historia) jest dodatkiem
i nie jest potrzebna, żeby tylko odczytać dane z falownika.

> Uwaga: to nieoficjalna, eksperymentalna dokumentacja protokołu.
> Wszystkie operacje wykonujesz na własną odpowiedzialność.

---

## 1. Struktura repozytorium

```text
README.md                  – ten plik (PL)
README.en.md               – opis po angielsku (EN)
firmware/                  – pełny kod firmware (Arduino ESP32 core 3.3.12)
  delta_protocol.h/.cpp    – protokół Delta: ramki, CRC, odczyt, zapis limitu
  config.h                 – piny, prędkość, adres falownika, stałe
  delta_solivia_esp32c3.ino – główny szkic (pętla, WiFi, HTTP, OTA)
  ntc.*, config_store.*, pv_history.*, alarm_history.*, web_ui.h
tools/delta_sim.py         – symulator falownika na porcie USB-RS485 (Python)
```

## 2. Połączenie sprzętowe

```text
Delta Solivia 3.3                  ESP32-C3 SuperMini
RJ45 (T568B)    kabel UTP          (przez konwerter UART-RS485)
 pin 6 zielony ─────┐
 pin 7 biało-brązowy┤  A / B
                    │
               [konwerter UART-RS485, automatyczny kierunek]
                    │  TX (RXD konwertera) ── GPIO21 (TX na płytce)
                    │  RX (TXD konwertera) ── GPIO20 (RX na płytce)
                    │  GND ────────────────── GND
```

### 2.1. Kabel RJ45 (T568B)

Użyto kabla UTP kat. 5e uciętego z jednej strony, a z drugiej zaciśniętego
wtykiem RJ45 w standardzie **T568B**. Do komunikacji służą tylko dwa przewody:

| Pin RJ45 | Kolor (T568B) | Rola |
| --- | --- | --- |
| 6 | zielony | RS-485 (A/B) |
| 7 | biało-brązowy | RS-485 (B/A) |

Pozostałe piny (1, 2, 3, 4, 5, 8) są niepodłączone.

Jeśli falownik nie odpowiada, zamień przewody pin 6 i pin 7 (polaryzacja A/B
zależy od konwertera). Upewnij się, że pin 7 (biało-brązowy) to naprawdę
przewód z pary brązowej, a pin 6 (zielony) z pary zielonej.

### 2.2. Konwerter UART-RS485

- Konwerter z **automatycznym kierunkiem** (bez pinów DE/RE) – wystarczą
  TX, RX, GND, A, B.
- Strona TTL: **TX konwertera → RX ESP (GPIO20)**, **RX konwertera → TX ESP
  (GPIO21)** (skrzyżowane), **GND wspólne**.
- Zasilanie konwertera wg opisu modułu (3,3 V lub 5 V).
- Przewody A/B łączysz z pinami 6 i 7 wtyku RJ45.
- Konwerter i falownik powinny mieć wspólną masę sygnałową (GND).

### 2.3. Piny i parametry w `firmware/config.h`

| Stała | Wartość | Uwagi |
| --- | --- | --- |
| `RS485_UART_NUM` | `1` | UART1 przez GPIO matrix |
| `RS485_TX_PIN` | `21` | pin TX na płytce SuperMini |
| `RS485_RX_PIN` | `20` | pin RX na płytce SuperMini |
| `RS485_BAUD` | `19200` | 8N1 |
| `DELTA_ADDR` | `1` | adres falownika (1..254) |
| `RS485_TIMEOUT_MS` | `300` | czas oczekiwania na odpowiedź |
| `ENABLE_POWER_WRITE` | `1` | `1` = zapis limitu mocy dozwolony, `0` = tylko odczyt |

## 3. Protokół Delta (RS-485)

### 3.1. Ramka

```text
STX  TYPE  ADDR  LEN  CMD  SUBCMD  [DATA...]  CRC_L  CRC_H  ETX
```

| Offset | Pole | Rozmiar | Opis |
| --- | --- | --- | --- |
| 0 | `STX` | 1 B | `0x02` |
| 1 | `TYPE` | 1 B | `ENQ`=0x05 (żądanie), `ACK`=0x06, `NAK`=0x15 |
| 2 | `ADDR` | 1 B | adres falownika 1..254 (`0xFF` = broadcast, zabroniony) |
| 3 | `LEN` | 1 B | `2 + liczba bajtów DATA` |
| 4 | `CMD` | 1 B | komenda |
| 5 | `SUBCMD` | 1 B | podkomenda |
| 6 | `DATA` | `LEN-2` B | dane (w żądaniu odczytu puste) |
| `6+data` | `CRC_L` | 1 B | młodszy bajt CRC-16 |
| `7+data` | `CRC_H` | 1 B | starszy bajt CRC-16 |
| `8+data` | `ETX` | 1 B | `0x03` |

Długość ramki: `frame_len = 7 + LEN = 9 + data_len`.

### 3.2. CRC-16

- init `0x0000`, wielomian `0xA001` (odbicie `0x8005`), bajty `CRC_L CRC_H`.
- Liczone od `TYPE` (offset 1) do końca `DATA` (bez `STX`, CRC i `ETX`).
- Test: `CRC("123456789") = 0xBB3D`.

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

### 3.3. Komendy odczytu

| Komenda | CMD/SUBCMD | Żądanie (adres 1) | Odpowiedź ACK |
| --- | --- | --- | --- |
| Blok pomiarowy | `0x60/0x01` | `02 05 01 02 60 01 85 FC 03` | `LEN=0x96`, DATA 148 B, razem 157 B |
| Limit mocy | `0x0D/0x08` | `02 05 01 02 0D 08 69 6A 03` | `LEN=0x03`, DATA 1 B (0..100 %) |

Przykład odpowiedzi NAK na limit mocy:

```text
02 15 01 02 0D 08 A8 A9 03
```

### 3.4. Blok `0x60/0x01` – co można odczytać

Wszystkie pola 16/32-bitowe są **big-endian**. Offsety liczone w polu `DATA`
(0..147). Wartości są całkowite (fixed-point).

| Pole | Offset | Typ | Skalowanie | Opis |
| --- | --- | --- | --- | --- |
| `V_DC` | 47 | u16 | 1 = 1 V | napięcie DC (PV) |
| `I_DC` | 49 | u16 | /10 = A | prąd DC |
| `I_AC` | 57 | u16 | /10 = A | prąd AC |
| `V_AC` | 59 | u16 | 1 = 1 V | napięcie AC |
| `P_AC` | 61 | u16 | 1 = 1 W | moc AC |
| `F_AC` | 63 | u16 | /100 = Hz | częstotliwość AC (np. 5000 = 50,00 Hz) |
| Energia dzienna | 79 | u16 | ×10 = Wh | `Day supplied AC energy` (29 → 290 Wh) |
| Max prąd AC | 83 | u16 | /10 = A | maksimum dnia |
| Max napięcie AC | 87 | u16 | 1 = 1 V | maksimum dnia |
| Max moc AC | 89 | u16 | 1 = 1 W | maksimum dnia |
| Energia całkowita | 95 | u32 | ×100 = Wh | `Supplied AC energy total` (raw × 0,1 kWh) |
| Statusy | 113–127 | 15 × u8 | — | 15 bajtów statusów/alarmów (każdy bit to stan) |

Przykładowe wartości (z symulatora): `P_AC=210 W` (`00 D2`), `V_AC=239 V`
(`00 EF`), `I_AC=0,9 A` (`00 09`), `V_DC=244 V` (`00 F4`), `I_DC=0,9 A`
(`00 09`), `F_AC=50,00 Hz` (`13 88`).

### 3.5. Zapis limitu mocy `0x0D/0x88` (opcjonalny)

```text
STX ENQ ADDR LEN=03 CMD=0D SUBCMD=88 DATA=pct CRC_L CRC_H ETX
```

- `pct` = 0..100 (%).
- Dla `pct=50`: `02 05 01 03 0D 88 32 4B C7 03`.
- Oczekiwane ACK z echem: `02 06 01 03 0D 88 32 4B F4 03`.
- Zapis jest **ulotny** (RAM falownika, nie trafia do EEPROM).
- Firmware robi: odczyt `0x0D/0x08` → jeśli limit już taki, nic nie wysyła
  → zapis `0x0D/0x88` → sprawdzenie echa → odczyt kontrolny `0x0D/0x08`.
- Broadcast `0xFF`, adres `0` i komenda `0x60/0x82` są zawsze zablokowane.

## 4. Jak użyć kodu w swoim projekcie

Pliki `firmware/delta_protocol.h` i `firmware/delta_protocol.cpp` są niezależne
od reszty (używają tylko `HardwareSerial` i `server.handleClient()` z
`WebServer` – do obsługi HTTP w trakcie oczekiwania na odpowiedź).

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

Funkcje w `delta_protocol.cpp`:

- `delta_crc16()` – CRC-16 Delta.
- `delta_build_read_frame()` / `delta_build_write_frame()` – budowa ramek.
- `delta_parse_response()` – parsowanie ACK/NAK (czysta funkcja).
- `delta_decode_block()` – dekodowanie 148-bajtowego bloku.
- `delta_read_block_0x60()`, `delta_read_power_limit()` – odczyt po RS-485.
- `delta_power_set_pct()` – zapis limitu (gdy `ENABLE_POWER_WRITE=1`).

Wskazówki praktyczne:

- Koniec transmisji sprawdzaj przez `flush()` (poczekaj na wysłanie).
- Pomijaj śmieci przed `STX` i odrzucaj echo własnej ramki
  (po `STX` w żądaniu następuje `ENQ`, a w odpowiedzi `ACK`/`NAK`).
- Sprawdzaj `LEN`, `CRC`, `ADDR`, `CMD`, `SUBCMD` i `ETX`.
- Po błędzie nie zeruj ostatnich dobrych danych – oznacz je jako nieaktualne.
- Przy 19200 8N1 jeden bajt to ok. 0,52 ms, cała odpowiedź bloku (157 B)
  to ok. 82 ms.

## 5. Symulator i diagnostyka

`tools/delta_sim.py` udaje falownik na porcie USB-RS485 – pozwala przetestować
protokół bez inwertera (wymaga `pyserial`):

```bash
python tools/delta_sim.py --port COM8
python tools/delta_sim.py --selftest
```

Firmware po USB (Serial CDC) wypisuje ramki TX/RX:
`v` – włącz/wyłącz podgląd ramek, `s` – statystyki, `h` – pomoc, a `d` w ciągu
3 s po resecie włącza tryb diagnostyczny RS-485 bez WiFi.

## 6. Reszta firmware (mniej istotna)

- WiFi przez WiFiManager, konfiguracja w `/config.txt` (LittleFS), NTP.
- Strona WWW `/` z danymi, `/history` z historią PV i alarmów, `/info` z listą
  endpointów, `/ntc`, `/live`, `/update` (OTA).
- NTC 10 kΩ na ADC (LUT 141 punktów, bez `float` w pętli).
- Szczegóły: `firmware/README.md`.
