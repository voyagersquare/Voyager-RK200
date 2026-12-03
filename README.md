# Voyager-RK200 — Yamaha SU200 Sampling Unit Emulator (Windows 11 Standalone)

Autentična standalone Windows 11 emulacija **Yamaha SU200** samplera, s fotorealističnim 3D sučeljem izrađenim u **Blender 4.0 (Cycles)** i punim real-time C++20 DSP motorom (WASAPI Audio I/O + WinMM MIDI In).

---

## Značajke (Hardware & DSP Emulacija)

- **3D sučelje iz Blendera 4.0** ([`blender/yamaha_su200.blend`](blender/yamaha_su200.blend)):
  - Točne dimenzije kućišta (`257 × 210 mm`), svi fizički gumbi, silikonski padovi `1–8` + `AUDIO IN`, 3 rotacijska potenciometra (`VOLUME`, `EFFECT CONTROL 1/DATA`, `EFFECT CONTROL 2/REC TRGLVL`), vertikalni **Ribbon Controller**, uvučeni Effects Bay, reljefni žljebovi, zadnji priključci i zeleni pozadinski osvijetljeni LCD zaslon (`SAMPLING UNIT SU200`).
  - Višeslojni Blender Cycles renderi (`ui_base.png`, `ui_lit.png`, `ui_pressed.png`, 64-frame `knob_strip.png`) ugrađeni su izravno u jedan samostalni `.exe` bez vanjskih DLL ovisnosti.
- **Autentična arhitektura memorije i polifonije**:
  - **6 glasova** u mono načinu rada (**3 glasa** u stereo načinu; 4 glasa kad je uključen `SCRATCH`).
  - **24 sempla** (3 banke `A`, `B`, `C` × 8 padova) + 1 namjenski pad **`AUDIO IN`**.
  - **896 KB neproširive Flash memorije** s 4-bitnim ADPCM sažimanjem i automatskim trajnim spremanjem (`su200_flash.bin`).
  - **4 kvalitete snimanja (Grades)**: `HI` (44.1 kHz / 42 s mono), `STD` (22.05 kHz / 83 s), `LONG` (11.025 kHz / 166 s) i `EXLG` (5.5125 kHz / 333 s).
- **Loop-Track Play (Automatska BPM sinkronizacija)**:
  - Automatska analiza tempa svih `LOOP` padova i real-time pitch-preserving time-stretch sinkronizacija (60–240 BPM) uz live mute/unmute po padovima i glatko prebacivanje banaka na kraju takta.
- **Svih 6 DSP efekata + Ribbon Controller (`SCRATCH` / `TIME`)**:
  - `LOOP REMIX` (`TYPE` / `VARI`) — preslagivanje i obrtanje 8./16. dijelova loopa u stvarnom vremenu
  - `SLICE` (`TYPE` / `GATE TIME`) — 12 ritmičkih groove/gate uzoraka sinkroniziranih na BPM
  - `TECH MOD` (`LFO` / `MOD SPEED`) — metalna rezonantna modulacija i ring-mod prizvuk
  - `DIST/LO-FI` (`LO-FI` / `DRIVE`) — redukcija frekvencije uzorkovanja, bit-crushing i topli overdrive
  - `DELAY` (`DELAY LEVEL` / `TIME`) — tempo-sinkronizirani dub/stereo echo
  - `FILTER` (`RESONANCE` / `CUTOFF`) — 24 dB/oct ZDF rezonantni low-pass ladder filter
  - `SCRATCH` + **Ribbon Controller** — simulacija grebanja vinila s inercijom tanjura
  - `TIME` + **Ribbon Controller** — real-time promjena brzine bez promjene visine tona
- **Snimanje, Resampling, Uređivanje i JOB funkcije**:
  - Snimanje s Windows 11 mikrofona / linijskog ulaza (`WASAPI`) u `AUTO` (`REC TRGLVL`) ili `MANUAL` modu, te `RESMPL` (snimanje kompletnog miksa s efektima i scratchom na novi pad).
  - `GATE/TRIGGER`, `ONE SHOT/LOOP`, `NORMAL/REVERSE`, `START POINT`, `END POINT`, `POINT CLEAR`, `DELETE/EXTRACT`.
  - `JOB` meni (ispod padova 1–8): `SCALE`, `TIME STRETCH`, `COPY`, `PAD VOL`, `SAVE` (WAV), `LOAD` (WAV), `DELETE`, `MIDI`.
- **SmartMedia Card & Drag-and-Drop**:
  - Povucite bilo koju `.wav` datoteku izravno na Pad `1–8` ili kliknite **`3.3V CARD`** / desni klik za uvoz/izvoz WAV-ova i `.su2f` banaka.
- **MIDI In**:
  - Native Windows `WinMM` MIDI ulaz: 24 bijele tipke počevši od `C1` (MIDI 36–76) okidaju sve padove banaka A/B/C osjetljivo na velocity + **MIDI Clock** (`0xF8`/`0xFA`/`0xFC`) sinkronizacija.

---

## Tipkovničke kratice (PC Keyboard)

| Tipka | Funkcija |
|-------|----------|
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
| Desni klik / gornji rub | Izbornik za SmartMedia WAV/Bank, MIDI uređaje i MIC/LINE ulaz |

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
├── src/                         # C++20 DSP, LCD, WASAPI, WinMM MIDI i Win32/GDI+ GUI
├── tests/test_dsp.cpp           # C++ testni paket za DSP i sampler motor
├── build/Voyager-RK200.exe      # Samostalni Windows 11 64-bit izvršni program
└── Makefile
```

### Naredbe za gradnju

```bash
make assets   # Generira teksture, blender/yamaha_su200.blend i sve 3D UI rendere
make test     # Kompajlira i pokreće C++ DSP verifikacijske testove
make win64    # Cross-kompajlira samostalni Windows 11 build/Voyager-RK200.exe
```