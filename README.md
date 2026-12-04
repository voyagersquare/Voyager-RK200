# Voyager RK-200 — Standalone Sampling Unit (Windows 11 x64)

Standalone Windows 11 sampler s fotorealističnim 3D sučeljem izrađenim u **Blender 4.0 (Cycles)**, punim real-time C++20 DSP motorom, nativnom podrškom za **Steinberg ASIO 2.x** i **WASAPI** drivere, nativnim Windows izbornikom (`File` / `Audio` / `MIDI` / `Bank` / `View` / `Help`) i **WinMM MIDI In** podrškom.

---

## Značajke (Hardware, ASIO & DSP)

- **3D sučelje iz Blendera 4.0** ([`blender/yamaha_su200.blend`](blender/yamaha_su200.blend)):
  - Točne dimenzije kućišta (`257 × 210 mm`), svi fizički gumbi, silikonski padovi `1–8` + `AUDIO IN`, 3 rotacijska potenciometra (`VOLUME`, `EFFECT CONTROL 1/DATA`, `EFFECT CONTROL 2/REC TRGLVL`), vertikalni **Ribbon Controller**, uvučeni Effects Bay, reljefni žljebovi, zadnji priključci i zeleni pozadinski osvijetljeni LCD zaslon (`SAMPLING UNIT RK-200`) s **1-2-3-4 Beat Display** indikatorom u `LOOP TR PLAY` načinu.
  - Pred-skalirani Win32 DIB (`BitBlt` + `AlphaBlend`) prikaz bez trzanja (< 0.5 ms po frameu) ugrađen izravno u jedan samostalni `.exe` bez vanjskih DLL ovisnosti.
- **Čisto prazno pokretanje**:
  - Program se pokreće potpuno prazan (0 semplova, `ONE SHOT / LOOP` isključen), bez automatskog stvaranja pomoćnih datoteka u mapi programa.
- **Nativna podrška za ASIO 2.x i WASAPI audio drivere (`src/win_asio.h` + `src/win_audio.h`)**:
  - Automatsko otkrivanje svih instaliranih 64-bitnih ASIO drivera iz Windows registra (`HKLM\SOFTWARE\ASIO`: ASIO4ALL, Focusrite, Steinberg, MOTU, RME, Behringer, Roland, FL Studio ASIO itd.).
  - Full-duplex niska latencija (44.1 / 48 / 88.2 / 96 / 192 kHz, svi Steinberg PCM/Float 16/24/32/64-bit LSB/MSB formati).
  - Izravno otvaranje **ASIO Control Panel** prozora drivera iz izbornika `Audio`, automatsko rukovanje promjenom sample ratea / buffer sizea (`kAsioResetRequest`) i siguran povratak na `WASAPI` ako je ASIO uređaj zauzet.
- **Kompletan Windows 11 izbornik (`File`, `Audio`, `MIDI`, `Bank`, `View`, `Help`)**:
  - **`File`**: New Project (`Ctrl+N`), Open Project/Bank (`.rk2f`, `Ctrl+O`), Save (`Ctrl+S`), Save As (`Ctrl+Shift+S`), Import WAV to Selected Pad (`Ctrl+I`), Export Selected Pad as WAV (`Ctrl+E`), Export Current Bank Pads to Folder, Load Built-in Demo Bank, Open Data Folder, Flash Memory Status (896 KB), Exit.
  - **`Audio`**: Odabir `WASAPI` ili bilo kojeg 64-bitnog `ASIO` drivera, Open ASIO Control Panel, Refresh ASIO Drivers, MIC/LINE ulaz, Audio Engine Status & Latency prikaz.
  - **`MIDI`**: Odabir MIDI In uređaja, Refresh, Clock Sync (Internal / External MIDI Clock `0xF8`), MIDI kanal (`OMNI` ili `1–16`).
  - **`Bank`**: Bank A / B / C, Clear Current Bank, Default Recording Grade (`HI` / `STD` / `LONG` / `EXLG`).
  - **`View`**: Skaliranje prozora (`75%`, `100%`, `125%`, `150%`), Always on Top.
  - **`Help`**: Tipkovničke kratice, Voyager RK-200 DSP vodič, About.
- **Arhitektura memorije i polifonije**:
  - **6 glasova** u mono načinu rada (**3 glasa** u stereo načinu; 4 glasa kad je uključen `SCRATCH`).
  - **24 sempla** (3 banke `A`, `B`, `C` × 8 padova) + 1 namjenski pad **`AUDIO IN`**.
  - **896 KB Flash memorije** s 4-bitnim ADPCM sažimanjem.
  - **4 kvalitete snimanja (Grades)**: `HI` (44.1 kHz / 42 s mono), `STD` (22.05 kHz / 83 s), `LONG` (11.025 kHz / 166 s) i `EXLG` (5.5125 kHz / 333 s).
- **Loop-Track Play (Automatska BPM sinkronizacija)**:
  - Automatska analiza tempa svih `LOOP` padova i real-time pitch-preserving time-stretch sinkronizacija (60–240 BPM) uz live mute/unmute po padovima, prikaz takta `1 2 3 4` na LCD-u i glatko prebacivanje banaka na kraju takta.
- **Svih 6 DSP efekata (44.1–192 kHz) + Ribbon Controller (`SCRATCH` / `TIME`)**:
  - `LOOP REMIX` (`TYPE` / `VARI`) — izravno preslagivanje i obrtanje 8./16. dijelova loopa bez kašnjenja
  - `SLICE` (`TYPE` / `GATE TIME`) — 16 ritmičkih groove/gate uzoraka sinkroniziranih na BPM
  - `TECH MOD` (`LFO` / `MOD SPEED`) — rezonantni LFO filter + metalna comb modulacija i ring-mod prizvuk
  - `DIST/LO-FI` (`LO-FI` / `DRIVE`) — redukcija uzorkovanja, bit-crushing, overdrive i post-distorzijski low-pass
  - `DELAY` (`DELAY LEVEL` / `TIME`) — tempo-sinkronizirani dub/stereo echo (do 192 kHz)
  - `FILTER` (`RESONANCE` / `CUTOFF`) — 24 dB/oct ZDF rezonantni low-pass ladder filter
  - `SCRATCH` + **Ribbon Controller** — simulacija grebanja vinila s inercijom tanjura
  - `TIME` + **Ribbon Controller** — real-time promjena brzine bez promjene visine tona
- **Snimanje, Resampling, Uređivanje i JOB funkcije**:
  - Snimanje s Windows 11 mikrofona / linijskog ulaza (`ASIO` ili `WASAPI`) u `AUTO` (`REC TRGLVL`) ili `MANUAL` modu, te `RESMPL`.
  - `GATE/TRIGGER`, `ONE SHOT/LOOP`, `NORMAL/REVERSE`, `START POINT`, `END POINT`, `POINT CLEAR`, `DELETE/EXTRACT`.
  - `JOB` meni (ispod padova 1–8): `SCALE`, `TIME STRETCH`, `COPY`, `PAD VOL`, `SAVE` (WAV), `LOAD` (WAV), `DELETE`, `MIDI`.
- **Drag-and-Drop**:
  - Povucite bilo koju `.wav` datoteku izravno na Pad `1–8` ili koristite `File` izbornik za uvoz/izvoz WAV-ova i `.rk2f` projekata.
- **MIDI In**:
  - Native Windows `WinMM` MIDI ulaz: 24 bijele tipke počevši od `C1` (MIDI 36–76) + **MIDI Clock** (`0xF8`/`0xFA`/`0xFC`) sinkronizacija.

---

## Tipkovničke kratice (PC Keyboard)

| Tipka | Funkcija |
|-------|----------|
| `Ctrl+N` / `Ctrl+O` / `Ctrl+S` | Novi projekt / Otvori `.rk2f` / Spremi `.rk2f` |
| `Ctrl+I` / `Ctrl+E` | Uvezi WAV na pad / Izvezi odabrani pad u WAV |
| `1` – `8` | Padovi `1` – `8` (podržava `GATE` držanje) |
| `9` ili `I` | `AUDIO IN` uključivanje/isključivanje |
| `A`, `B`, `C` | Odabir banke `A`, `B`, `C` |
| `L` | `LOOP TR PLAY` (automatska sinkronizacija loopova) |
| `Space` | `START / STOP` |
| `R` / `M` | `REC` / `RESMPL` |
| `T` | `TAP` tempo |
| `H` / `Shift` | `HOLD` |
| `Q` `W` `E` / `Z` `X` `V` | Efekti: `LOOP REMIX`, `SLICE`, `TECH MOD`, `DIST/LO-FI`, `DELAY`, `FILTER` |
| `S` | `SCRATCH` (koristite vertikalnu Ribbon traku mišem) |
| `J` / `Esc` | `JOB` / `EXIT` |
| `-` / `+` | `-1/NO` / `+1/YES` (`BPM`) |

---

## Struktura projekta i gradnja (Build)

```
Voyager-RK200/
├── blender/
│   ├── su200_layout.py          # Jedini izvor istine za dimenzije (mm) i UI koordinate
│   ├── generate_panel_tex.py    # Generator 3200x2616 tekstura panela, LCD okvira i tipki
│   ├── build_su200_blender.py   # Blender 4.0 Cycles 3D modeliranje i renderiranje
│   └── yamaha_su200.blend       # Spremna 3D Blender datoteka
├── assets/                      # Blender 3D renderi ugrađeni u Windows .exe
├── renders/                     # 3D studijski prikaz (su200_3d_beauty.png)
├── src/                         # C++20 DSP, LCD, ASIO 2.x, WASAPI, WinMM MIDI i Win32/GDI+ GUI
├── tests/test_dsp.cpp           # C++ testni paket za DSP, ASIO multi-rate i sampler motor
├── build/Voyager-RK200.exe      # Samostalni Windows 11 64-bit izvršni program
└── Makefile
```

### Naredbe za gradnju

```bash
make assets   # Generira teksture, blender/yamaha_su200.blend i sve 3D UI rendere
make test     # Kompajlira i pokreće C++ DSP verifikacijske testove
make win64    # Cross-kompajlira samostalni Windows 11 build/Voyager-RK200.exe
```