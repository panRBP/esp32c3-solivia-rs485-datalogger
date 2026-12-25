# delta_solivia_esp32c3

Lekki firmware dla **ESP32-C3 SuperMini**, który odpytuje falownik
**Delta Solivia 3.3 EU G3** po RS-485 (tylko odczyt), czyta czujnik NTC,
udostępnia stronę WWW i API JSON oraz obsługuje OTA z przeglądarki.

## 1. Pliki projektu

| Plik | Opis |
| --- | --- |
| `delta_solivia_esp32c3.ino` | `setup()`/`loop()`, WiFiManager, NTP, serwer WWW, OTA, scheduler `millis()`, WDT |
| `config.h` | piny, UART, ADC, stałe NTC, `ENABLE_POWER_WRITE`, `OTA_AUTH` |
| `delta_protocol.h` / `.cpp` | CRC-16, budowa ramek odczytu, parser ACK/NAK, odczyt `0x60/0x01` i `0x0D/0x08`, szkielet przyszłego zapisu |
| `ntc.h` / `.cpp` | próbkowanie NTC, LUT 141 punktów (mV), lookup, offset |
| `config_store.h` / `.cpp` | zapis/odczyt `/config.txt` w LittleFS (`key=value`, tylko liczby całkowite) |
| `web_ui.h` | HTML/CSS/JS w `PROGMEM` (bez CDN) |

## 2. Wymagane biblioteki

- **WiFiManager** (tzapu, sprawdzono z 2.0.17) – jedyna zewnętrzna biblioteka.
- Reszta jest w rdzeniu **ESP32 by Espressif Systems v3.x**:
  `WebServer`, `Update.h`, `LittleFS`, `configTime()`, `esp_task_wdt`.

Nie używa się: ArduinoJson, ESPAsyncWebServer, NTPClient, TimeLib, ESP8266HTTPUpdateServer.

## 3. Kompilacja i wgranie (Arduino IDE)

1. Zainstaluj płytę **ESP32 by Espressif Systems** (v3.x, sprawdzono 3.3.12).
2. Zainstaluj bibliotekę **WiFiManager** (Library Manager).
3. Otwórz `delta_solivia_esp32c3/delta_solivia_esp32c3.ino`.
4. Wybierz płytkę: **ESP32C3 Dev Module** albo **Nologo ESP32C3 Supermini**.
   - Partycja domyślna wystarcza (program zajmuje ok. 91% z 1,2 MB).
   - Jeśli zabraknie miejsca, wybierz partycję `Minimal SPIFFS (1.9MB APP)`.
5. Wybierz port i kliknij **Upload**.

## 4. Piny (ESP32-C3 SuperMini)

| Funkcja | GPIO | Uwagi |
| --- | --- | --- |
| RS-485 TX | **GPIO21** | UART1 przez GPIO matrix (`RS485_TX_PIN`), pin TX na płytce |
| RS-485 RX | **GPIO20** | UART1 (`RS485_RX_PIN`), pin RX na płytce |
| NTC (ADC1_CH0) | **GPIO0** | `analogReadMilliVolts()`, attenuation `ADC_11db` |

Zmiana pinów: tylko `RS485_TX_PIN`, `RS485_RX_PIN`, `NTC_ADC_PIN` w `config.h`.
Reszta kodu jest niezależna od pinów.

GPIO18/19 to USB D-/D+. Diagnostyka idzie po USB Serial/JTAG (COM7, 115200).
Po resecie wysłanie `d` w ciągu 3 s włącza tryb testowy RS-485 bez WiFi
(`v` – surowe ramki TX/RX, `s` – statystyki, `h` – pomoc).

### Strapping piny – dlaczego nie są używane

**GPIO2, GPIO8, GPIO9** decydują o trybie bootowania (GPIO9 = BOOT) i mają
podciągnięcia na płytce. Podłączenie do nich NTC lub RS-485 może zablokować
start z flash. Dlatego firmware nie używa tych pinów, ani GPIO8 (często LED).

## 5. Pierwsze uruchomienie (WiFi)

1. Po starcie ESP rozgłasza AP **deltaESP** / hasło **deltaesp1234** przez **60 s**.
2. Jeśli klient podłączy się do AP, portal zostaje otwarty (`setAPClientCheck(true)`),
   dopóki nie zapiszesz sieci WiFi.
3. Po zapisaniu sieci ESP łączy się z WiFi, synchronizuje czas NTP
   (domyślnie `pool.ntp.org`, serwer i interwał można zmienić na stronie WWW)
   i uruchamia serwer WWW.
4. Gdy portal wygaśnie bez konfiguracji – `ESP.restart()`.

## 6. Strona WWW i API

- `GET /` – strona z danymi (odświeżana co `refresh_ms`, domyślnie 2 s),
  formularz konfiguracji (interwał + NTC + offset), komunikat
  „Brak danych z falownika (noc?)” i „Temperatura poza zakresem”.
- `GET /api` – JSON (`application/json`, `Cache-Control: no-store`).
- `POST /config` – zapis formularza, ponowna budowa LUT NTC.
  `action=reset` przywraca wartości domyślne.
- `POST /power_limit` – formularz WWW (`pct=0..100`), przekierowanie na `/?plok=1`
  lub `/?plerr=1|2`.
- `POST /api/power_limit` – JSON (`pct=0..100`), odpowiedź
  `{"ok":true,"pct":100,"power_limit_pct":100}` (HTTP 200) albo
  `{"ok":false,...}` (HTTP 400 zły zakres, HTTP 502 brak odpowiedzi falownika).
  Zapis jest **ulotny** (RAM falownika), `ENABLE_POWER_WRITE=1` w `config.h`.
- `GET /update` – formularz OTA.
- `POST /update` – upload `.bin` (Basic Auth `admin` / `deltaota`, gdy `OTA_AUTH=1`).

Przykładowe `/api`:

```json
{"timestamp":"2026-12-20T12:00:00Z","epoch":1797844800,"valid":true,"stale":false,
 "last_success_ms":123456,"refresh_ms":2000,
 "ac_power_w":210,"ac_voltage_v":239,"ac_current_x10":9,
 "dc_voltage_v":244,"dc_current_x10":9,"power_limit_pct":100,
 "temperature_valid":true,"temperature_x2":43,"temperature_mv":1650,"ntc_offset_x2":0,
 "day_ac_energy_wh":290,"max_ac_current_x10":9,"max_ac_voltage_v":243,"max_ac_power_w":210,
 "status_valid":true,"statuses":[0,0,0,8,0,0,0,0,0,0,0,0,0,14,0],
 "total_energy_wh":100000,"total_energy_raw_wh":39825000,"total_energy_offset_wh":39725000}
```

- `day_ac_energy_wh` – energia dzienna [Wh]; maxima dnia i `statuses` (15 bajtów,
  offsety 113–127) aktualizowane co 10-ty poprawny odczyt (`status_valid`).
- `total_energy_wh` – energia całkowita po odjęciu offsetu [Wh] (raw × 100 − offset),
  `total_energy_raw_wh` – odczyt z falownika [Wh], `total_energy_offset_wh` – offset [Wh].
- Strona `/` pokazuje energię dzienną, maksima dnia, energię całkowitą w kWh
  oraz 15 statusów (niezerowe podświetlone).
```

- `ac_current_x10` / `dc_current_x10` = prąd × 10 (9 = 0,9 A).
- `temperature_x2` = temperatura × 2 (43 = 21,5 °C). Gdy temperatura jest poza
  zakresem LUT: `temperature_valid:false` i `temperature_x2:null`.
- Brak odpowiedzi Delty: `valid:false`, `stale:true`, a ostatnie znane wartości
  nadal są w JSON. ESP się nie resetuje.
- Brak synchronizacji NTP: `timestamp:null`, `epoch:null`.
- API budowane jest przez `snprintf` z formatami całkowitymi (bez float).

Przykład `curl`:

```bash
curl http://<IP_ESP>/api
curl -s http://<IP_ESP>/api | head -c 400
```

## 7. RS-485 i protokół Delta

- 19200 baud, 8N1, adres falownika 1 (`DELTA_ADDR`), timeout 300 ms.
- Ramka żądania: `STX ENQ ADDR LEN CMD SUBCMD CRC_L CRC_H ETX` (9 B, bez DATA).
- CRC-16: init `0x0000`, polinom `0xA001`, od `ENQ` do końca `DATA`.
  Test: `CRC("123456789") = 0xBB3D`.
- Odczyt bloku: `0x60/0x01` → `02 05 01 02 60 01 85 FC 03`, odpowiedź `LEN=0x96` (148 B danych).
  Pola (big-endian, offset w DATA): `V_DC` 47, `I_DC` 49, `I_AC` 57, `V_AC` 59,
  `P_AC` 61, `F_AC` 63. Co 10-ty poprawny odczyt zapisywane są też:
  energia dzienna `Day supplied AC energy` (79, raw × 10 = Wh), maksima dnia
  `Maximum AC current` (83, ×0,1 A), `Maximum AC voltage` (87, V),
  `Maximum AC power` (89, W), energia całkowita `Supplied AC energy total`
  (95, uint32 BE, 0,1 kWh — raw × 100 = Wh) oraz 15 bajtów statusów (113–127).
- Energia całkowita na stronie i w `/api` jest pomniejszona o offset z konfiguracji
  (`total_energy_offset_kwh`, zapisywany w `/config.txt` jako `total_energy_offset_wh`
  w Wh). Dla wartości poniżej offsetu wynik wynosi 0.
- Limit mocy: `0x0D/0x08` → `02 05 01 02 0D 08 69 6A 03`, odpowiedź `LEN=3`, 1 B (0..100 %).
- Brak odpowiedzi / NAK / złe CRC / zły LEN → `valid=false`, bez resetu ESP.
- **Ta wersja tylko odczytuje.** Żadna ramka z polem DATA nie może zostać wysłana.

## 8. NTC – LUT 141 punktów, zero FPU w pętli

**ESP32-C3 (RV32IMC) nie ma FPU** – `float` i `double` są emulowane programowo,
a `double` jest jeszcze wolniejszy. Dlatego główna pętla nie używa `float`
ani `double`.

- Zakres: **−30,0…+40,0 °C**, rozdzielczość **0,5 °C**, **141 punktów**
  (`temp_x2 = -60…80`). LUT w RAM: `uint16_t lut_mv[141]` = 282 B.
- LUT buduje `ntc_build_lut()` w `setup()` z równania Beta
  (B = 3950, R0 = 10 kΩ, T0 = 298,15 K, R_FIXED = 10 kΩ, VCC = 3300 mV).
  To jedyne miejsce z `float`/`expf` (141 iteracji, < 1 ms).
- Odczyt: 32 × `analogReadMilliVolts()`, średnia `uint16_t`, potem
  binary search po `lut_mv[]` – czyste porównania `uint16_t`, zero FPU.
- Poza zakresem LUT: `TEMP_OUT_OF_RANGE`, w JSON `temperature_valid:false`,
  `temperature_x2:null`.
- **Kalibracja offsetem**: `ntc_offset_x2` w zakresie −20…+20 (krok 1 = 0,5 °C,
  czyli −10…+10 °C), dodawany po lookupie. Wynik może wyjść poza −30…+40 °C.
- Po zmianie parametrów NTC (B, R0, T0, R_FIXED, HIGH_SIDE, VCC_MV) LUT jest
  budowany ponownie automatycznie w `POST /config`.

Plik `/config.txt` (LittleFS), tylko liczby całkowite:

```text
refresh_ms=2000
ntp_server=pool.ntp.org
ntp_interval_s=3600
total_energy_offset_wh=0
ntc_r_fixed=10000
ntc_high_side=1
ntc_b=3950
ntc_r0=10000
ntc_t0_x100=29815
ntc_vcc_mv=3300
ntc_offset_x2=0
```

## 9. OTA (przeglądarka)

1. W Arduino IDE: **Sketch → Export Compiled Binary** (albo `Sketch → Export
   Compiled Binary` po wybraniu płytki). Plik `.bin` znajdziesz w katalogu
   `build/` szkicu (np. `delta_solivia_esp32c3.ino.bin`).
2. Otwórz `http://<IP_ESP>/update`.
3. Zaloguj się: użytkownik **admin**, hasło **deltaota** (Basic Auth).
4. Wybierz plik `.bin` i kliknij **Upload**. Po sukcesie ESP sam się restartuje.

## 10. Watchdog i „noc”

- Task WDT: `WDT_TIMEOUT_MS = 8000`, `trigger_panic = true`.
- `esp_task_wdt_reset()` jest wołane w `loop()` i podczas odczytu RS-485/NTC.
- Brak odpowiedzi Delty nie resetuje ESP – dane są oznaczone jako nieaktualne
  (`valid:false`, `stale:true`), a ostatnie wartości są nadal serwowane.
- `stale=true` także wtedy, gdy od ostatniego udanego odczytu minęło więcej niż
  `3 × refresh_ms`.
- Zawieszenie pętli → watchdog resetuje ESP.

## 11. Dokumentacja protokołu i przyszły zapis limitu mocy

Szczegółowy opis protokołu (ramki, CRC, offsety, przykłady) jest w `../delta.md`.

### Przyszły zapis limitu mocy (`ENABLE_POWER_WRITE`)

W tej wersji `ENABLE_POWER_WRITE = 0`:

- `delta_build_write_frame()` zawsze zwraca `false` i nie buduje ramki,
- `delta_power_set_pct()` i `delta_power_restore_pct()` zwracają `false`,
- walidacja adresu (`1..254`, blokada `0x00` i `0xFF`) oraz listy
  `ALLOWED_WRITE_CMDS = {{0x0D, 0x88}}` jest w kodzie zawsze aktywna,
- `0x60/0x82` i broadcast `0xFF` są zablokowane,
- w UI nie ma przycisku ani endpointu zapisu.

Po ustawieniu `ENABLE_POWER_WRITE = 1` (np. w `config.h` lub `-DENABLE_POWER_WRITE=1`):

1. Odblokowany zostanie zapis `0x0D/0x88` (unicast, `LEN=3`, `DATA=pct` 0..100 %).
2. Sekwencja: odczyt `0x0D/0x08` → `initial_pct`; jeśli `pct == initial_pct` nic
   nie wysyłaj; budowa i wysyłka `0x0D/0x88`; sprawdź ACK + echo `DATA == pct`;
   odczyt kontrolny `0x0D/0x08`; porównaj; opcjonalnie przywróć `initial_pct`.
3. Dołożyć endpoint `POST /power_limit` (TODO w `.ino`) i przycisk w UI.
4. Zapis jest **ulotny** (nie trafia do EEPROM falownika).
   `0x60/0x82` i broadcast `0xFF` pozostają zablokowane.

### Selftest

Po włączeniu `DELTA_SELFTEST` (odkomentuj w `config.h` lub `-DDELTA_SELFTEST`)
`setup()` uruchamia `delta_selftest()`: CRC `"123456789" = 0xBB3D`, budowa ramek
odczytu, parsowanie ACK/NAK, odrzucanie komend spoza `ALLOWED_WRITE_CMDS` i
adresu `0xFF`. Selftest nie wysyła nic po RS-485.
