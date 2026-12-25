#pragma once

#include <Arduino.h>

// Lekka strona WWW w PROGMEM (HTML + CSS + JS inline, bez CDN).
// Tokeny @@NAZWA@@ sa zamieniane na wartosci konfiguracji w handleRoot().
// Uwaga: formularz nie zawiera UI zapisu limitu mocy (patrz sekcja 12 README).
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Delta Solivia 3.3</title>
<style>
*{box-sizing:border-box}
body{font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;margin:0;background:#f2f5f8;color:#1d2733;font-size:15px;line-height:1.4}
main{max-width:780px;margin:0 auto;padding:14px}
h1{font-size:1.3rem;margin:.2rem 0 .6rem}
.top{display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}
#status{display:inline-block;padding:2px 10px;border-radius:999px;font-size:.8rem;font-weight:600;background:#e3e8ee}
#status.ok{background:#dff3e4;color:#17643a}
#status.warn{background:#fff0cc;color:#7a5200}
#status.bad{background:#fde0e0;color:#8d1d1d}
.msg{background:#fde0e0;border:1px solid #f2b6b6;color:#7a1a1a;border-radius:8px;padding:8px 10px;margin:8px 0;font-weight:600}
.msg.ok{background:#dff3e4;border-color:#a8dcb8;color:#17643a}
.plform{display:flex;gap:8px;align-items:flex-end;flex-wrap:wrap;margin-top:6px}
.plform label{flex:0 0 170px}
.hidden{display:none}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:8px;margin:10px 0}
.card{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:10px}
.card span{display:block;font-size:.78rem;color:#5b6877}
.card b{font-size:1.45rem;font-variant-numeric:tabular-nums}
.card i{font-style:normal;font-size:.8rem;color:#5b6877;margin-left:3px}
.muted{font-size:.8rem;color:#5b6877}
details{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:8px 12px;margin-top:10px}
summary{cursor:pointer;font-weight:600}
.row{display:grid;grid-template-columns:repeat(auto-fit,minmax(140px,1fr));gap:8px;margin:8px 0}
label{display:flex;flex-direction:column;gap:2px;font-size:.8rem;color:#3d4a59}
input{font:inherit;padding:7px 8px;border:1px solid #bfc9d4;border-radius:6px;background:#fff;color:#1d2733;width:100%;min-width:0}
.actions{display:flex;gap:8px;flex-wrap:wrap;margin:10px 0 4px}
button{font:inherit;padding:8px 14px;border:0;border-radius:6px;background:#1f6feb;color:#fff;font-weight:600;cursor:pointer}
button.secondary{background:#e3e8ee;color:#1d2733}
.hint{font-size:.8rem;color:#5b6877;margin:6px 0}
.sec{font-size:1rem;margin:14px 0 0}
.stbox{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:8px 10px;margin-top:10px}
.stlist{display:grid;grid-template-columns:repeat(auto-fit,minmax(210px,1fr));gap:6px 10px;margin-top:4px;font-size:.8rem;font-variant-numeric:tabular-nums}
.stlist .stn{font-weight:600}
.stlist .stn.nz{color:#8d1d1d}
.stlist .std{display:block;color:#8d1d1d;font-weight:400;font-size:.76rem;line-height:1.3}
a{color:#1f6feb}
footer{margin:14px 0 4px}
</style>
</head>
<body>
<main>
<div class="top">
  <h1>Delta Solivia 3.3</h1>
  <span id="status">Łączenie...</span>
</div>
<div id="warn-delta" class="msg hidden" role="alert">Brak danych z falownika (noc?)</div>
<div id="warn-temp" class="msg hidden" role="alert">Temperatura poza zakresem</div>

<section class="grid" aria-live="polite">
  <div class="card"><span>Moc AC</span><b id="p_ac">–</b><i>W</i></div>
  <div class="card"><span>Prąd AC</span><b id="i_ac">–</b><i>A</i></div>
  <div class="card"><span>Napięcie AC</span><b id="v_ac">–</b><i>V</i></div>
  <div class="card"><span>Prąd DC</span><b id="i_dc">–</b><i>A</i></div>
  <div class="card"><span>Napięcie DC</span><b id="v_dc">–</b><i>V</i></div>
  <div class="card"><span>Limit mocy</span><b id="limit">–</b><i>%</i></div>
  <div class="card"><span>Temperatura</span><b id="temp">–</b><i>°C</i></div>
</section>
<h2 class="sec">Statystyki dzienne</h2>
<section class="grid" aria-live="polite">
  <div class="card"><span>Energia dzienna</span><b id="day_energy">–</b><i>Wh</i></div>
  <div class="card"><span>Maks. prąd AC dziś</span><b id="max_i">–</b><i>A</i></div>
  <div class="card"><span>Maks. napięcie AC dziś</span><b id="max_v">–</b><i>V</i></div>
  <div class="card"><span>Maks. moc AC dziś</span><b id="max_p">–</b><i>W</i></div>
  <div class="card"><span>Energia całkowita</span><b id="total_energy">–</b><i>kWh</i></div>
</section>
<div class="stbox">
  <span class="muted">Statusy falownika (aktualizacja co 10 odczytów)</span>
  <div id="statuses" class="stlist">–</div>
</div>

<div class="stbox">
  <span class="muted">Sterowanie limitem mocy (zapis ulotny – kasuje się po zaniku napięcia DC)</span>
  <form method="post" action="/power_limit" class="plform">
    <label>Limit mocy [%] (0–100)
      <input type="number" id="pct" name="pct" min="0" max="100" step="1" placeholder="np. 100" required>
    </label>
    <button type="submit">Zapisz limit</button>
  </form>
  <div id="plmsg" class="msg hidden" role="status"></div>
</div>

<p class="muted">Znacznik czasu (UTC): <span id="ts">–</span></p>
<p class="muted">NTP: <span id="ntp_status">–</span> · ostatnia synchronizacja: <span id="ntp_last">–</span></p>

<details>
<summary>Konfiguracja i NTC</summary>
<form method="post" action="/config">
  <div class="row">
    <label>Interwał odświeżania [ms]
      <input type="number" name="refresh_ms" min="1000" max="60000" step="100" value="@@REFRESH@@" required>
    </label>
    <label>Serwer NTP
      <input type="text" name="ntp_server" maxlength="63" value="@@NTPSERVER@@" required>
    </label>
    <label>Interwał NTP [s]
      <input type="number" name="ntp_interval_s" min="60" max="86400" step="60" value="@@NTPINT@@" required>
    </label>
    <label>Offset energii całkowitej [kWh]
      <input type="text" inputmode="decimal" name="total_energy_offset_kwh" value="@@TOTOFFKWH@@" required>
    </label>
    <label>R_FIXED [Ω]
      <input type="number" name="ntc_r_fixed" min="100" max="1000000" step="1" value="@@RFIXED@@" required>
    </label>
    <label>NTC_HIGH_SIDE (0/1)
      <input type="number" name="ntc_high_side" min="0" max="1" step="1" value="@@HIGHSIDE@@" required>
    </label>
  </div>
  <div class="row">
    <label>B (Beta)
      <input type="number" name="ntc_b" min="100" max="20000" step="1" value="@@BETA@@" required>
    </label>
    <label>R0 [Ω]
      <input type="number" name="ntc_r0" min="100" max="1000000" step="1" value="@@R0@@" required>
    </label>
    <label>T0 x100 [K] (np. 29815)
      <input type="number" name="ntc_t0_x100" min="17315" max="57315" step="1" value="@@T0X100@@" required>
    </label>
    <label>VCC [mV]
      <input type="number" name="ntc_vcc_mv" min="1000" max="5000" step="10" value="@@VCCMV@@" required>
    </label>
    <label>Offset [x0,5 °C] (−20…+20)
      <input type="number" name="ntc_offset_x2" min="-20" max="20" step="1" value="@@OFFSET@@" required>
    </label>
  </div>
  <p class="hint">Offset: 1 = 0,5 °C (np. 3 = +1,5 °C). Po zapisie LUT 141 punktów jest budowany ponownie.</p>
  <div class="actions">
    <button type="submit" name="action" value="save">Zapisz</button>
    <button type="submit" name="action" value="reset" class="secondary" onclick="return confirm('Przywrócić ustawienia domyślne?')">Przywróć domyślne</button>
  </div>
</form>
</details>

<footer class="muted">
  <a href="/history">Historia</a> · <a href="/update">Aktualizacja OTA (firmware .bin)</a> · <a href="/ntc">NTC</a> · <a href="/info">Info</a> · dane z <code>/api</code>
</footer>
</main>
<script src="/common.js"></script>
<script>
(function () {
  'use strict';
  var $ = function (id) { return document.getElementById(id); };
  var timer = null;
  var refreshMs = 2000; // aktualizowane z /api (refresh_ms)
  var limitFilled = false;

  (function () {
    var q = new URLSearchParams(window.location.search);
    var pm = $('plmsg');
    var text = '', ok = false;
    if (q.get('plok')) { text = 'Limit mocy zapisany.'; ok = true; }
    else if (q.get('plerr') === '1') { text = 'Nie udało się zapisać limitu mocy (brak odpowiedzi falownika?).'; }
    else if (q.get('plerr') === '2') { text = 'Błędna wartość limitu (0–100).'; }
    if (text) {
      pm.textContent = text;
      pm.className = ok ? 'msg ok' : 'msg';
    }
  })();

  function status_desc(idx, value) {
    var bits = ST_BITS[idx];
    if (!bits) return 'brak opisu bitów w PDF';
    var parts = [];
    for (var b = 0; b < 8; ++b) {
      if (value & (1 << b)) parts.push(bits[b]);
    }
    return parts.join('; ');
  }
  function hex2(n) {
    var s = (Number(n) || 0).toString(16).toUpperCase();
    return s.length < 2 ? '0' + s : s;
  }

  function show(el, on) {
    if (on) el.classList.remove('hidden'); else el.classList.add('hidden');
  }

  function render(d) {
    if (!limitFilled) {
      limitFilled = true;
      $('pct').value = d.power_limit_pct;
    }
    $('p_ac').textContent = d.ac_power_w;
    $('v_ac').textContent = d.ac_voltage_v;
    $('i_ac').textContent = (d.ac_current_x10 / 10).toFixed(1);
    $('v_dc').textContent = d.dc_voltage_v;
    $('i_dc').textContent = (d.dc_current_x10 / 10).toFixed(1);
    $('limit').textContent = d.power_limit_pct;
    $('ts').textContent = d.timestamp ? d.timestamp : 'brak synchronizacji NTP';
    $('ntp_status').textContent = d.ntp_status ? d.ntp_status : '–';
    $('ntp_last').textContent = d.ntp_last_sync ? d.ntp_last_sync : 'brak';

    if (d.status_valid) {
      $('day_energy').textContent = d.day_ac_energy_wh;
      $('max_i').textContent = (d.max_ac_current_x10 / 10).toFixed(1);
      $('max_v').textContent = d.max_ac_voltage_v;
      $('max_p').textContent = d.max_ac_power_w;
    } else {
      $('day_energy').textContent = '–';
      $('max_i').textContent = '–';
      $('max_v').textContent = '–';
      $('max_p').textContent = '–';
    }
    $('total_energy').textContent = (d.total_energy_wh !== undefined && d.total_energy_wh !== null)
      ? (d.total_energy_wh / 1000).toFixed(1) : '–';

    var sbox = $('statuses');
    if (Array.isArray(d.statuses) && d.statuses.length) {
      sbox.textContent = '';
      for (var i = 0; i < d.statuses.length; ++i) {
        var sv = d.statuses[i];
        var item = document.createElement('div');
        var head = document.createElement('span');
        head.className = 'stn' + (sv ? ' nz' : '');
        head.textContent = (ST_NAMES[i] || ('Bajt ' + i)) + ': 0x' + hex2(sv);
        item.appendChild(head);
        if (sv) {
          var desc = document.createElement('span');
          desc.className = 'std';
          desc.textContent = status_desc(i, sv);
          item.appendChild(desc);
        }
        sbox.appendChild(item);
      }
    }

    if (d.temperature_valid) {
      $('temp').textContent = (d.temperature_x2 / 2).toFixed(1);
      show($('warn-temp'), false);
    } else {
      $('temp').textContent = '–';
      show($('warn-temp'), true);
    }

    var st = $('status');
    if (!d.valid || d.stale) {
      show($('warn-delta'), true);
      st.textContent = 'Dane nieaktualne';
      st.className = 'bad';
    } else {
      show($('warn-delta'), false);
      st.textContent = 'Dane aktualne';
      st.className = 'ok';
    }

    if (d.refresh_ms) refreshMs = Number(d.refresh_ms) || refreshMs;
  }

  function tick() {
    clearTimeout(timer);
    fetch('/api', { cache: 'no-store' })
      .then(function (r) {
        if (!r.ok) throw new Error('HTTP ' + r.status);
        return r.json();
      })
      .then(render)
      .catch(function () {
        var st = $('status');
        st.textContent = 'Brak połączenia z ESP';
        st.className = 'bad';
      })
      .then(function () {
        timer = setTimeout(tick, Math.max(500, refreshMs));
      });
  }

  tick();
})();
</script>
</body>
</html>
)HTML";

// Prosty formularz OTA (GET /update). Bez zewnetrznych zasobow.
static const char UPLOAD_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>OTA - Delta Solivia 3.3</title>
<style>
body{font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;margin:0;background:#f2f5f8;color:#1d2733}
main{max-width:480px;margin:24px auto;padding:0 14px}
form{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:14px}
input[type=submit]{margin-top:10px;padding:8px 14px;border:0;border-radius:6px;background:#1f6feb;color:#fff;font-weight:600;cursor:pointer}
a{color:#1f6feb}
</style>
</head>
<body>
<main>
<h1> Aktualizacja OTA </h1>
<form method="POST" action="/update" enctype="multipart/form-data">
  <input type="file" name="firmware" accept=".bin" required><br>
  <input type="submit" value="Upload">
</form>
<p><a href="/">Powrót</a> · <a href="/info">Info</a></p>
</main>
</body>
</html>
)HTML";

// Strona konfiguracji i kalibracji NTC (GET /ntc).
// Tokeny @@...@@ zamieniane w handleNtc().
static const char NTC_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>NTC - Delta Solivia 3.3</title>
<style>
*{box-sizing:border-box}
body{font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;margin:0;background:#f2f5f8;color:#1d2733;font-size:15px;line-height:1.4}
main{max-width:780px;margin:0 auto;padding:14px}
h1{font-size:1.25rem;margin:.2rem 0 .6rem}
h2{font-size:1rem;margin:.2rem 0 .4rem}
.card{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:10px;margin:10px 0}
.row{display:grid;grid-template-columns:repeat(auto-fit,minmax(140px,1fr));gap:8px;margin:8px 0}
label{display:flex;flex-direction:column;gap:2px;font-size:.8rem;color:#3d4a59}
input{font:inherit;padding:7px 8px;border:1px solid #bfc9d4;border-radius:6px;background:#fff;color:#1d2733;width:100%;min-width:0}
button{font:inherit;padding:8px 14px;border:0;border-radius:6px;background:#1f6feb;color:#fff;font-weight:600;cursor:pointer}
button.secondary{background:#e3e8ee;color:#1d2733}
.msg{background:#fde0e0;border:1px solid #f2b6b6;color:#7a1a1a;border-radius:8px;padding:8px 10px;margin:8px 0;font-weight:600}
.muted{font-size:.8rem;color:#5b6877}
.hidden{display:none}
.actions{display:flex;gap:8px;flex-wrap:wrap;margin:10px 0 4px}
table{width:100%;border-collapse:collapse;font-size:.9rem}
td,th{padding:6px 4px;border-bottom:1px solid #e3e8ee;text-align:left;vertical-align:middle}
th{font-size:.78rem;color:#5b6877;font-weight:600}
.calform{display:flex;gap:6px;align-items:center;flex-wrap:wrap}
.calform input[type=number]{width:96px;min-width:76px}
a{color:#1f6feb}
</style>
</head>
<body>
<main>
<h1>NTC – konfiguracja i kalibracja</h1>
<div class="msg@@ERRCLASS@@">@@ERRMSG@@</div>
<p class="muted">Tryb: <b id="mode">@@MODE@@</b> · punkty kalibracji: <b id="calcount">@@CALCOUNT@@</b> · ADC: <b id="mv">-</b> mV</p>

<div class="card">
<form method="post" action="/ntc">
  <div class="row">
    <label>R_FIXED [Ω]<input type="number" name="ntc_r_fixed" min="100" max="1000000" step="1" value="@@RFIXED@@" required></label>
    <label>NTC_HIGH_SIDE (0/1)<input type="number" name="ntc_high_side" min="0" max="1" step="1" value="@@HIGHSIDE@@" required></label>
    <label>B (Beta)<input type="number" name="ntc_b" min="100" max="20000" step="1" value="@@BETA@@" required></label>
    <label>R0 [Ω]<input type="number" name="ntc_r0" min="100" max="1000000" step="1" value="@@R0@@" required></label>
    <label>T0 x100 [K]<input type="number" name="ntc_t0_x100" min="17315" max="57315" step="1" value="@@T0X100@@" required></label>
    <label>VCC [mV]<input type="number" name="ntc_vcc_mv" min="1000" max="5000" step="10" value="@@VCCMV@@" required></label>
    <label>Offset [x0,5 °C]<input type="number" name="ntc_offset_x2" min="-20" max="20" step="1" value="@@OFFSET@@" required></label>
  </div>
  <div class="actions">
    <button type="submit" name="action" value="save">Zapisz parametry</button>
    <button type="submit" name="action" value="reset" class="secondary" formnovalidate onclick="return confirm('Przywrócić ustawienia domyślne?')">Przywróć domyślne</button>
    <button type="submit" name="action" value="clear" class="secondary" formnovalidate onclick="return confirm('Usunąć punkty kalibracji?')">Wyczyść kalibrację</button>
  </div>
</form>
</div>

<div class="card">
<h2>Kalibracja 3-punktowa (Steinhart-Hart)</h2>
<p class="muted">Wpisz temperaturę odniesienia [°C] i kliknij „Zapisz punkt”. Punkty 0, 1, 2 działają w dowolnej kolejności.</p>
<table>
<thead><tr><th>Punkt</th><th>ADC [mV]</th><th>Temperatura [°C]</th><th>Zapisane R [Ω]</th></tr></thead>
<tbody>
<tr><td>0</td><td><b id="mv0">-</b></td>
<td><form class="calform" method="post" action="/ntc/point"><input type="hidden" name="index" value="0"><input type="number" name="temp_c_x10" min="-40" max="50" step="0.1" value="@@P0T@@" placeholder="np. 0.0" required><button type="submit">Zapisz punkt</button></form></td>
<td>@@P0R@@</td></tr>
<tr><td>1</td><td><b id="mv1">-</b></td>
<td><form class="calform" method="post" action="/ntc/point"><input type="hidden" name="index" value="1"><input type="number" name="temp_c_x10" min="-40" max="50" step="0.1" value="@@P1T@@" placeholder="np. 25.0" required><button type="submit">Zapisz punkt</button></form></td>
<td>@@P1R@@</td></tr>
<tr><td>2</td><td><b id="mv2">-</b></td>
<td><form class="calform" method="post" action="/ntc/point"><input type="hidden" name="index" value="2"><input type="number" name="temp_c_x10" min="-40" max="50" step="0.1" value="@@P2T@@" placeholder="np. 40.0" required><button type="submit">Zapisz punkt</button></form></td>
<td>@@P2R@@</td></tr>
</tbody>
</table>
</div>

<p class="muted"><a href="/live">Podgląd live</a> · <a href="/">Strona główna</a> · <a href="/info">Info</a></p>
</main>
<script>
(function () {
  'use strict';
  var timer = null;
  function $(id) { return document.getElementById(id); }
  function set(id, v) { var e = $(id); if (e) e.textContent = v; }
  function tick() {
    clearTimeout(timer);
    fetch('/api/ntc_live', { cache: 'no-store' })
      .then(function (r) { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); })
      .then(function (d) {
        set('mv', d.mv); set('mv0', d.mv); set('mv1', d.mv); set('mv2', d.mv);
        set('mode', d.mode); set('calcount', d.cal_count);
      })
      .catch(function () { set('mode', 'brak połączenia'); })
      .then(function () { timer = setTimeout(tick, 1000); });
  }
  tick();
})();
</script>
</body>
</html>
)HTML";

// Strona podgladu NTC na zywo (GET /live). Autoodswiezanie 1 s przez /api/ntc_live.
static const char LIVE_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>NTC live - Delta Solivia 3.3</title>
<style>
*{box-sizing:border-box}
body{font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;margin:0;background:#f2f5f8;color:#1d2733;font-size:15px;line-height:1.4}
main{max-width:780px;margin:0 auto;padding:14px}
h1{font-size:1.25rem;margin:.2rem 0 .6rem}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:8px;margin:10px 0}
.card{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:10px}
.card span{display:block;font-size:.78rem;color:#5b6877}
.card b{font-size:1.45rem;font-variant-numeric:tabular-nums}
.card i{font-style:normal;font-size:.8rem;color:#5b6877;margin-left:3px}
.muted{font-size:.8rem;color:#5b6877}
a{color:#1f6feb}
</style>
</head>
<body>
<main>
<h1>Podgląd NTC na żywo</h1>
<p class="muted" id="status">Łączenie...</p>
<section class="grid" aria-live="polite">
  <div class="card"><span>ADC</span><b id="mv">–</b><i>mV</i></div>
  <div class="card"><span>R NTC</span><b id="r">–</b><i>Ω</i></div>
  <div class="card"><span>Temperatura</span><b id="t">–</b><i>°C</i></div>
  <div class="card"><span>Tryb</span><b id="mode">–</b></div>
  <div class="card"><span>Punkty kalibracji</span><b id="cal">–</b></div>
</section>
<p class="muted"><a href="/">Powrót</a> · <a href="/ntc">Kalibracja NTC</a> · <a href="/info">Info</a></p>
</main>
<script>
(function () {
  'use strict';
  var timer = null;
  function $(id) { return document.getElementById(id); }
  function tick() {
    clearTimeout(timer);
    fetch('/api/ntc_live', { cache: 'no-store' })
      .then(function (r) { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); })
      .then(function (d) {
        $('mv').textContent = d.mv;
        $('r').textContent = d.r_ntc;
        $('t').textContent = (d.valid && d.temp_x2 !== null) ? (d.temp_x2 / 2).toFixed(1) : '–';
        $('mode').textContent = d.mode;
        $('cal').textContent = d.cal_count;
        $('status').textContent = 'Dane na żywo (odświeżanie 1 s)';
      })
      .catch(function () { $('status').textContent = 'Brak połączenia z ESP'; })
      .then(function () { timer = setTimeout(tick, 1000); });
  }
  tick();
})();
</script>
</body>
</html>
)HTML";
// Wspolny JS (GET /common.js): nazwy statusow i opisy bitow (PDF Delta v1.2,
// sekcja 10.5). Jedna kopia w flash dla strony glownej i /history.
// Pusty tekst = bit zarezerwowany, null = brak tabeli bitow w PDF.
static const char COMMON_JS[] PROGMEM = R"JS(
var ST_NAMES = ['Alarmy','Status DC','Limity DC','Status AC','Limity AC','Ostrzeżenia','Błąd HW DC','Błąd HW AC','Błąd HW SC','Błąd Bulk','Błąd komunikacji','Zakłócenia AC','Błąd stopnia DC','Kalibracja','Błąd neutralny'];
var STATUS_NAMES = ['GFDI/bezp.','DC','Wejście','AC','Status 4','Izolacja','Mostek/Boost/NTC','Bulk/EEPROM','AC_OK','Przepięcia 301','LCD/AC/DC','Ster. zewn.','Przepięcia/Aux','Kalibracja','N1/N2'];
var ST_BITS = [
['błąd testu GFDI (US)','bezpiecznik - (US)','bezpiecznik + (US)','błąd sprzętowy GFDI (US)','zarezerwowany','błąd izolacji w pracy (EU)','zarezerwowany','błąd izolacji przy starcie (EU)'],
['ograniczenia DC','praca ograniczona MPP','praca ograniczona mocą','praca ograniczona temperaturą','moc wejściowa za niska','wewnętrzny błąd Bulk','wewnętrzny błąd komunikacji','wewnętrzny błąd sprzętowy DC'],
['zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','krytyczne podnapięcie wejścia','napięcie wejściowe za niskie'],
['błędy sieci','trwa kalibracja','trwa synchronizacja z siecią','normalna praca','zarezerwowany','wewnętrzne zakłócenie sprzętowe AC','wewnętrzny błąd sprzętowy SC','wewnętrzny błąd sprzętowy AC'],
null,
['zarezerwowany','ostrzeżenie o warystorze','zarezerwowany','zwarcie PV- do ziemi (EU)','ostrzeżenie o izolacji w pracy (EU)','zwarcie PV+ do ziemi (EU)','ostrzeżenie o izolacji przy starcie (EU)','zarezerwowany'],
['błąd mostka (301)','błąd Boost (301)','zarezerwowany','zarezerwowany','zarezerwowany','błąd SC ok (301)','przegrzanie NTC (302)','usterka NTC (301)'],
['podnapięcie Bulk (301)','przepięcie Bulk (301)','uszkodzony EEPROM (301)','wyłączenie nadprądowe (301)','napięcie Aux (301)','podnapięcie HW Bulk (301)','przegrzanie NTC (302)','usterka NTC (301)'],
['zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','AC_OK_ERROR (301)'],
['zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','przepięcie (301)','podnapięcie (301)'],
['zarezerwowany','błąd LCD (301)','błąd AC (301)','błąd DC (301)','błąd LCD (301)','zarezerwowany','błąd AC (301)','błąd DC (301)'],
['aktywne zewnętrzne sterowanie mocą','błąd autotestu IT','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','błąd przekaźnika AC','błąd RTC (dane statystyk)'],
['przepięcie (301)','błąd napięcia Aux (301)','zabezpieczenie prądowe (301)','przepięcie 2 (301)','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany'],
['błąd kalibracji LEM','błąd kalibracji AC','błąd kalibracji SC','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany','zarezerwowany'],
['krytyczne przepięcie N2 (EU)','przepięcie N2 (EU)','podnapięcie N2 (EU)','krytyczne podnapięcie N2 (EU)','krytyczne przepięcie N1 (EU)','przepięcie N1 (EU)','podnapięcie N1 (EU)','krytyczne podnapięcie N1 (EU)']
];
)JS";

// Strona historii (GET /history, send_P): wykres SVG mocy PV z 5 dni
// (downsampling min/max na piksel) + tabela alarmow. Odswiezanie 30 s.
static const char HISTORY_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Historia - Delta Solivia 3.3</title>
<style>
*{box-sizing:border-box}
body{font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;margin:0;background:#f2f5f8;color:#1d2733;font-size:15px;line-height:1.4}
main{max-width:780px;margin:0 auto;padding:14px}
h1{font-size:1.25rem;margin:.2rem 0 .6rem}
h2{font-size:1rem;margin:14px 0 6px}
.card{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:10px;margin:10px 0}
.muted{font-size:.8rem;color:#5b6877}
select{font:inherit;padding:6px 8px;border:1px solid #bfc9d4;border-radius:6px;background:#fff;color:#1d2733}
#chart{width:100%;height:170px;margin-top:8px}
table{width:100%;border-collapse:collapse;font-size:.85rem}
td,th{padding:6px 4px;border-bottom:1px solid #e3e8ee;text-align:left;vertical-align:top}
th{font-size:.78rem;color:#5b6877;font-weight:600}
tr.clr{color:#5b6877}
a{color:#1f6feb}
</style>
</head>
<body>
<main>
<h1>Historia pomiarów PV i alarmów</h1>
<div class="card">
  <label class="muted" for="day">Dzień: </label>
  <select id="day"></select>
  <span id="dayinfo" class="muted"></span>
  <div id="chart"></div>
  <p class="muted">Moc AC [W] od pierwszego napięcia DC &gt; 0. Osie skalują się do danych, oś X to czas (HH:MM).</p>
</div>
<h2>Historia alarmów</h2>
<div class="card">
<table>
<thead><tr><th>Czas</th><th>Status</th><th>Kod</th><th>Opis</th></tr></thead>
<tbody id="alarms"><tr><td colspan="4" class="muted">Ładowanie...</td></tr></tbody>
</table>
</div>
<p class="muted"><a href="/">Strona główna</a> · <a href="/ntc">NTC</a> · <a href="/info">Info</a></p>
</main>
<script src="/common.js"></script>
<script>
(function () {
  'use strict';
  var $ = function (id) { return document.getElementById(id); };
  var W = 300, H = 150, PL = 34, PR = 6, PT = 8, PB = 18;
  var PW = W - PL - PR, PH = H - PT - PB;
  var currentDay = 0;

  function hhmm(ms) {
    var dt = new Date(ms);
    var h = dt.getHours(), mi = dt.getMinutes();
    return (h < 10 ? '0' : '') + h + ':' + (mi < 10 ? '0' : '') + mi;
  }

  function niceScale(v) {
    var steps = [50, 100, 200, 250, 500, 1000, 2000, 2500, 5000, 10000];
    var st = steps[steps.length - 1];
    for (var i = 0; i < steps.length; ++i) {
      if (v <= steps[i] * 4) { st = steps[i]; break; }
    }
    var mx = Math.ceil(v / st) * st;
    if (mx < st) mx = st;
    return { max: mx, step: st };
  }

  function draw(d) {
    var data = d.data || [];
    var n = data.length;
    var R = n > 0 ? n : 1;
    var maxW = 0;
    for (var k = 0; k < n; ++k) {
      if (data[k] > maxW) maxW = data[k];
    }
    var ys = niceScale(maxW * 10);
    var yMax = ys.max;
    var s = '<svg viewBox="0 0 ' + W + ' ' + H + '" preserveAspectRatio="none" style="width:100%;height:100%">';
    s += '<line x1="' + PL + '" y1="' + PT + '" x2="' + PL + '" y2="' + (PT + PH) + '" stroke="#bfc9d4"/>';
    s += '<line x1="' + PL + '" y1="' + (PT + PH) + '" x2="' + (PL + PW) + '" y2="' + (PT + PH) + '" stroke="#bfc9d4"/>';
    for (var g = 0; g <= yMax; g += ys.step) {
      var yy = PT + PH - (g / yMax) * PH;
      s += '<line x1="' + PL + '" y1="' + yy.toFixed(1) + '" x2="' + (PL + PW) + '" y2="' + yy.toFixed(1) + '" stroke="#eef2f6"/>';
      s += '<text x="' + (PL - 4) + '" y="' + (yy + 3).toFixed(1) + '" font-size="8" text-anchor="end" fill="#5b6877">' + g + '</text>';
    }
    var ticks = [];
    if (d.ts_start) {
      var t0 = d.ts_start * 1000;
      var tEnd = t0 + R * 60000;
      var hstep = 1;
      while (R / (hstep * 60) > 6) hstep += 1;
      ticks.push({ m: 0, t: hhmm(t0) });
      var mid = new Date(t0);
      mid.setHours(0, 0, 0, 0);
      var cur = mid.getTime();
      while (cur <= tEnd) {
        var dt = new Date(cur);
        if (dt.getHours() % hstep === 0) {
          var mt = Math.round((cur - t0) / 60000);
          if (mt > 0 && mt <= R) ticks.push({ m: mt, t: hhmm(cur) });
        }
        cur += 3600000;
      }
    } else {
      ticks.push({ m: 0, t: '0' }, { m: Math.round(R / 2), t: String(Math.round(R / 2)) }, { m: R, t: String(R) });
    }
    for (var i2 = 0; i2 < ticks.length; ++i2) {
      var xx = PL + (ticks[i2].m / R) * PW;
      if (xx > PL + PW) xx = PL + PW;
      var anc = 'middle';
      if (xx - PL < 16) anc = 'start';
      else if (PL + PW - xx < 16) anc = 'end';
      s += '<text x="' + xx.toFixed(1) + '" y="' + (PT + PH + 12) + '" font-size="8" text-anchor="' + anc + '" fill="#5b6877">' + ticks[i2].t + '</text>';
    }
    var path = '';
    for (var c = 0; c < PW; ++c) {
      var m0 = Math.floor(c * R / PW);
      var m1 = Math.floor((c + 1) * R / PW);
      if (m1 > n) m1 = n;
      if (m0 >= m1) continue;
      var lo = -1, hi = -1;
      for (var m = m0; m < m1; ++m) {
        var v = data[m] * 10;
        if (lo < 0 || v < lo) lo = v;
        if (v > hi) hi = v;
      }
      var x = PL + c + 0.5;
      var y1 = PT + PH - (hi / yMax) * PH;
      var y2 = PT + PH - (lo / yMax) * PH;
      if (y2 - y1 < 1) y2 = y1 + 1;
      path += 'M' + x.toFixed(1) + ' ' + y1.toFixed(1) + 'V' + y2.toFixed(1);
    }
    if (path) s += '<path d="' + path + '" stroke="#1f6feb" stroke-width="1" fill="none"/>';
    else s += '<text x="' + (PL + PW / 2) + '" y="' + (PT + PH / 2) + '" font-size="10" text-anchor="middle" fill="#5b6877">Brak danych</text>';
    $('chart').innerHTML = s + '</svg>';
  }

  function labelFor(e) {
    var t = e.day === 0 ? 'Dziś' : (e.day === 1 ? 'Wczoraj' : e.day + ' dni');
    if (e.ts_start) t += ' (' + new Date(e.ts_start * 1000).toLocaleDateString() + ')';
    return t;
  }

  function loadList() {
    return fetch('/api/history', { cache: 'no-store' })
      .then(function (r) { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); })
      .then(function (list) {
        var sel = $('day');
        sel.textContent = '';
        if (!Array.isArray(list) || !list.length) {
          var o = document.createElement('option');
          o.value = '0'; o.textContent = 'Brak danych';
          sel.appendChild(o);
          return 0;
        }
        var found = false;
        for (var i = 0; i < list.length; ++i) {
          var o2 = document.createElement('option');
          o2.value = String(list[i].day);
          o2.textContent = labelFor(list[i]);
          if (list[i].day === currentDay) found = true;
          sel.appendChild(o2);
        }
        if (!found) currentDay = list[0].day;
        sel.value = String(currentDay);
        return currentDay;
      });
  }

  function loadDay(day) {
    return fetch('/api/history?day=' + day, { cache: 'no-store' })
      .then(function (r) { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); })
      .then(function (d) {
        draw(d);
        $('dayinfo').textContent = ' · zapisane minuty: ' + d.samples;
      })
      .catch(function () {
        $('dayinfo').textContent = '';
        $('chart').innerHTML = '<p class="muted">Brak danych dla wybranego dnia.</p>';
      });
  }

  function loadAlarms() {
    fetch('/api/alarms', { cache: 'no-store' })
      .then(function (r) { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); })
      .then(function (d) {
        var tb = $('alarms');
        tb.textContent = '';
        if (!d.count) {
          var tr0 = document.createElement('tr');
          var td0 = document.createElement('td');
          td0.colSpan = 4; td0.className = 'muted';
          td0.textContent = 'Brak zarejestrowanych alarmów.';
          tr0.appendChild(td0); tb.appendChild(tr0);
          return;
        }
        for (var i = 0; i < d.alarms.length; ++i) {
          var a = d.alarms[i];
          var tr = document.createElement('tr');
          var tc = document.createElement('td');
          tc.textContent = a.ts ? new Date(a.ts * 1000).toLocaleString() : 'brak czasu';
          var ts = document.createElement('td');
          ts.textContent = (typeof STATUS_NAMES !== 'undefined' && STATUS_NAMES[a.status_id]) || ('Status ' + a.status_id);
          var tk = document.createElement('td');
          tk.textContent = a.bit;
          var to = document.createElement('td');
          var bits = (typeof ST_BITS !== 'undefined') ? ST_BITS[a.status_id] : null;
          var desc = (bits === null || bits === undefined) ? 'brak opisu bitów w PDF' : (bits[a.bit] || ('bit ' + a.bit));
          if (!a.value) { desc += ' (wyczyszczony)'; tr.className = 'clr'; }
          to.textContent = desc;
          tr.appendChild(tc); tr.appendChild(ts); tr.appendChild(tk); tr.appendChild(to);
          tb.appendChild(tr);
        }
      })
      .catch(function () {});
  }

  function refresh() {
    loadList().then(loadDay).catch(function () {});
    loadAlarms();
  }

  $('day').addEventListener('change', function () {
    currentDay = Number($('day').value) || 0;
    loadDay(currentDay);
  });

  refresh();
  setInterval(refresh, 30000);
})();
</script>
</body>
</html>
)HTML";

// Strona pomocy (GET /info, send_P): lista wszystkich endpointow HTTP.
static const char INFO_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pl">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Info - Delta Solivia 3.3</title>
<style>
*{box-sizing:border-box}
body{font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;margin:0;background:#f2f5f8;color:#1d2733;font-size:15px;line-height:1.4}
main{max-width:780px;margin:0 auto;padding:14px}
h1{font-size:1.25rem;margin:.2rem 0 .6rem}
h2{font-size:1rem;margin:14px 0 6px}
.card{background:#fff;border:1px solid #d9e0e7;border-radius:8px;padding:10px;margin:10px 0}
.muted{font-size:.8rem;color:#5b6877}
code{background:#eef2f6;padding:1px 4px;border-radius:4px;font-size:.85rem;word-break:break-all}
pre{background:#eef2f6;padding:8px;border-radius:6px;overflow:auto;font-size:.8rem;margin:6px 0}
table{width:100%;border-collapse:collapse;font-size:.85rem}
td,th{padding:6px 4px;border-bottom:1px solid #e3e8ee;text-align:left;vertical-align:top}
th{font-size:.78rem;color:#5b6877;font-weight:600}
a{color:#1f6feb}
</style>
</head>
<body>
<main>
<h1>Info - endpointy HTTP</h1>
<p class="muted">Odpowiedzi JSON mają <code>Cache-Control: no-store</code>. Błędy zwracają HTTP 400/404 z JSON lub tekstem. Zapis limitu mocy jest ulotny (RAM falownika).</p>

<h2>Strony WWW (GET)</h2>
<div class="card">
<table>
<thead><tr><th>Endpoint</th><th>Opis</th></tr></thead>
<tbody>
<tr><td><a href="/">/</a></td><td>Strona główna: dane z falownika, limit mocy, konfiguracja</td></tr>
<tr><td><a href="/history">/history</a></td><td>Historia PV (wykres SVG) i historia alarmów</td></tr>
<tr><td><a href="/ntc">/ntc</a></td><td>Konfiguracja i kalibracja NTC (3 punkty)</td></tr>
<tr><td><a href="/live">/live</a></td><td>Podgląd NTC na żywo (odświeżanie 1 s)</td></tr>
<tr><td><a href="/update">/update</a></td><td>Formularz OTA (Basic Auth: admin / deltaota)</td></tr>
<tr><td><a href="/info">/info</a></td><td>Ta strona</td></tr>
<tr><td><a href="/common.js">/common.js</a></td><td>Wspólny skrypt JS (nazwy statusów, bity)</td></tr>
</tbody>
</table>
</div>

<h2>API (GET)</h2>
<div class="card">
<table>
<thead><tr><th>Endpoint</th><th>Opis</th></tr></thead>
<tbody>
<tr><td><a href="/api">/api</a></td><td>Dane bieżące z falownika (moc, napięcia, prądy, temperatura, energie, statusy)</td></tr>
<tr><td><a href="/api/history">/api/history</a></td><td>Lista dni historii PV: <code>day</code>, <code>ts_start</code>, <code>samples</code>, <code>active</code></td></tr>
<tr><td><a href="/api/history?day=0">/api/history?day=N</a></td><td>Dane dnia N (0 = dziś, maks. 4): <code>ts_start</code> i tablica <code>data</code> (moc AC / 10 W na minutę)</td></tr>
<tr><td><a href="/api/alarms">/api/alarms</a></td><td>Historia alarmów, najnowsze pierwsze: <code>ts</code>, <code>status_id</code>, <code>bit</code>, <code>value</code></td></tr>
<tr><td><a href="/api/ntc_live">/api/ntc_live</a></td><td>8 próbek NTC do podglądu na żywo</td></tr>
</tbody>
</table>
</div>

<h2>Sterowanie i zapis (POST)</h2>
<div class="card">
<table>
<thead><tr><th>Endpoint</th><th>Parametry</th><th>Opis</th></tr></thead>
<tbody>
<tr><td><code>POST /power_limit</code></td><td><code>pct=0..100</code> (formularz)</td><td>Zapis limitu mocy, przekierowanie na <code>/?plok=1</code> lub <code>/?plerr=1|2</code></td></tr>
<tr><td><code>POST /api/power_limit</code></td><td><code>pct=0..100</code></td><td>Zapis limitu mocy (JSON). HTTP 200: <code>{"ok":true,"pct":100,"power_limit_pct":100}</code>; 400 zły zakres; 502 brak odpowiedzi falownika</td></tr>
<tr><td><code>POST /config</code></td><td><code>action=save|reset</code>, <code>refresh_ms</code>, <code>ntp_server</code>, <code>ntp_interval_s</code>, <code>total_energy_offset_kwh</code>, <code>ntc_*</code></td><td>Zapis konfiguracji, ponowna budowa LUT NTC</td></tr>
<tr><td><code>POST /ntc</code></td><td><code>action=save|reset|clear</code>, <code>ntc_r_fixed</code>, <code>ntc_high_side</code>, <code>ntc_b</code>, <code>ntc_r0</code>, <code>ntc_t0_x100</code>, <code>ntc_vcc_mv</code>, <code>ntc_offset_x2</code></td><td>Zapis parametrów NTC i kalibracji</td></tr>
<tr><td><code>POST /ntc/point</code></td><td><code>index=0..2</code>, <code>temp_c_x10</code></td><td>Zapis punktu kalibracji NTC</td></tr>
<tr><td><code>POST /update</code></td><td>plik <code>firmware</code> (.bin), multipart</td><td>OTA (Basic Auth). Po sukcesie ESP się restartuje</td></tr>
</tbody>
</table>
</div>

<h2>Przykłady (curl)</h2>
<div class="card">
<pre>curl http://&lt;IP_ESP&gt;/api
curl http://&lt;IP_ESP&gt;/api/history
curl "http://&lt;IP_ESP&gt;/api/history?day=0"
curl http://&lt;IP_ESP&gt;/api/alarms
curl -d "pct=80" http://&lt;IP_ESP&gt;/api/power_limit
curl -u admin:deltaota -F "firmware=@delta_solivia_esp32c3.ino.bin" http://&lt;IP_ESP&gt;/update</pre>
</div>

<p class="muted"><a href="/">Strona główna</a> · <a href="/history">Historia</a> · <a href="/ntc">NTC</a></p>
</main>
</body>
</html>
)HTML";
