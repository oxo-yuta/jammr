# Jammr - Pocket Jam Station

> **Unofficial Miyoo Mini Plus (OnionOS) port.** This fork's `miyoo-mini` branch runs Jammr on the
> Miyoo Mini Plus under OnionOS. It is not affiliated with or supported by the original project
> ([benwager/jammr](https://github.com/benwager/jammr)); see [Miyoo Mini Plus (OnionOS)](#miyoo-mini-plus-onionos--unofficial-port) below.

**Jammr** is a pocket instrument / looper built in C99 + SDL2 for **640×480 Linux handhelds** (Anbernic RG35XX+, RG35XX H, RG35XX-2024, and other PortMaster `aarch64` devices).

Press any direction on the D-pad or any face button, and you are immediately playing in key over a track (cartridge).

The main goal of the project is to have a fun and super easy way of jamming for non musicians, while giving more control to those who want to dive in deeper.

This is not meant to be a full fledged music production system, it's a fun music toy with some advanced features.

| Live Play & Bar-Locked Drops | 10-Lane Overdub Looper |
| :---: | :---: |
| ![Live Play Mode](docs/screenshots/play.png) | ![Multi-Track Looper](docs/screenshots/looper.png) |
| **Cartridge Deck (`16` ROM + `24` User Slots)** | **Cartridge Studio** |
| ![Cartridge Deck](docs/screenshots/cart_deck.png) | ![Cartridge Studio Beat Grid](docs/screenshots/studio_beat.png) |

---

## Install on a Handheld (PortMaster)

Jammr runs on `aarch64` Linux handhelds with [PortMaster](https://portmaster.games/) installed (**muOS**, **Knulli**, **ROCKNIX**, **ArkOS**).

### 1. Get or build `jammr.zip`

Download `jammr.zip` from Releases, or build it from source (requires Docker):

```bash
make port
# produces dist/jammr.zip, dist/Jammr.sh, and dist/jammr/
```

### 2. Copy to your SD card

#### Option A — PortMaster Auto-Install (recommended)
1. Copy `jammr.zip` into PortMaster's `autoinstall` folder on your SD card:
   - **muOS:** `<SD>/MUOS/PortMaster/autoinstall/jammr.zip` *(open the **PortMaster** app on the device to install — not muOS Archive Manager)*
   - **Knulli / ROCKNIX / ArkOS:** `<SD>/roms/ports/PortMaster/autoinstall/jammr.zip`
2. Launch the **PortMaster** app on the handheld. It unpacks Jammr and removes the zip automatically.
3. Launch **Jammr** from your **Ports** menu.

#### Option B — Manual Copy
Copy `Jammr.sh` and the `jammr/` folder from `dist/` onto your SD card:

- **muOS:** `Jammr.sh` → `<SD>/ROMS/Ports/Jammr.sh` and `jammr/` → `<SD>/ports/jammr/`
- **Knulli / ROCKNIX / ArkOS:** put both `Jammr.sh` and `jammr/` inside `<SD>/roms/ports/`

### Saved beats & exported audio on the SD card
- Your custom cartridges save automatically to `ports/jammr/conf/jammr/jammr/carts.dat`.
- Exported `.wav` loops and `.cart` share files are written to `ports/jammr/exports/` (drop `.cart` files into that same folder to import them on the device).

---

## Miyoo Mini Plus (OnionOS) — unofficial port

Tested on a Miyoo Mini Plus with OnionOS 4.3.1. PortMaster does not run on OnionOS and the Miyoo is
32-bit ARM, so this branch builds a native Onion app instead of a PortMaster package. All Miyoo code
sits behind `JAMMR_MIYOO`; desktop and PortMaster builds are unchanged.

**How it works**
- **Video:** SDL's software renderer draws into a 640×480 surface, which is copied to `/dev/fb0`
  rotated 180° (the panel is mounted upside down), double-buffered with `FBIOPAN_DISPLAY`.
- **Buttons:** read straight from `/dev/input/event0` (keycodes from OnionOS `keymap_hw.h`).
- **Audio:** a `SCHED_FIFO` thread writes 16-bit PCM to the firmware's `libmi_ao.so` (opened with
  `dlopen`). The audio-out buffer is 64 KB (~370 ms), so the thread keeps only ~30 ms queued
  (`MI_AO_QueryChnStat`) to keep button-to-sound latency low.
- **SDL2:** links against the Miyoo SDL2 build that OnionOS ships with its PICO-8 standalone
  (`RApp/PICO-8/lib`, XK9274/sdl2_miyoo).

**Build** (Docker, Debian buster = glibc 2.28 like the firmware):

```bash
MIYOO_SDL_LIBS=/Volumes/<SD>/RApp/PICO-8/lib ./miyoo/build.sh
# copy dist-miyoo/App/Jammr to <SD>/App/Jammr, then launch Apps → Jammr
```

`MIYOO_SDL_LIBS` must hold `libSDL2-2.0.so.0`, `libSDL2_ttf-2.0.so.0`, `libSDL2_image-2.0.so.0`,
`libEGL.so`, `libjson-c.so.5`, `libneon.so` and `libz.so.1`; the script bundles them into the app.

**On the device**
- Quit with **MENU + SELECT** or **MENU → QUIT**.
- Custom cartridges are saved under `App/Jammr/conf`, exports go to `App/Jammr/exports`.
- `App/Jammr/log.txt` prints frame rate, audio load and audio-queue depth every 5 seconds.
- Tuning (set in `launch.sh`): `JAMMR_FPS` (frame cap, default 60), `JAMMR_AO_TARGET_MS` (audio kept
  queued, default 30), `JAMMR_AO_FRAME` (samples per audio block, default 256),
  `JAMMR_DEBUG_INPUT=1` (log every button event), `JAMMR_SDL_AUDIO=1` (fall back to SDL audio).

**Keeping up with upstream**

```bash
git fetch upstream
git rebase upstream/master   # on the miyoo-mini branch
```

**Licenses:** Jammr is MIT. The bundled SDL2 libraries come from XK9274/sdl2_miyoo (GPL-3.0); if
you redistribute a built package, point to that source (preserved mirror:
[S3ggie/sdl2_miyoo](https://github.com/S3ggie/sdl2_miyoo)).

---

## Build & Run on Desktop

**macOS:**
```bash
brew install sdl2 sdl2_ttf
make run
```
*(If Homebrew SDL2 is not installed, `make` falls back to the macOS frameworks in `third_party/`.)*

**Linux (Debian / Ubuntu):**
```bash
sudo apt-get install build-essential pkg-config libsdl2-dev libsdl2-ttf-dev
make run
```

**Optional build flags & desktop shortcuts:**
- `F11` toggles fullscreen on desktop; `Esc` asks once to quit (disabled when a gamepad is connected); mouse click/drag and scroll wheel work across the Play deck, LCD header, menus, and Studio.
- `make KIOSK=1` (or `KIOSK=1 ./portmaster/build.sh`): unattended kiosk mode — after 60 seconds with no input it counts down `SLEEP IN 10` and resets to the attract screen (paused while in menus or Studio).
- `make verify` (or `make SAN=1 verify` with ASan + UBSan): runs the headless audio + UI self-test suite.

---

## How to Use Jammr

### 1. Playing Live

The Play screen mirrors the physical handheld controls: **D-Pad** on the left, **Shoulders** in the middle, and **A / B / X / Y** on the right.

| Control | Action | Desktop Key |
| :--- | :--- | :--- |
| **D-Pad (8-way)** | Play scale notes, basslines, or chords (diagonals included) | `Arrows` or `W A S D` |
| **L1** *(tap)* | **Next sound** for the current D-pad mode (Synth, Bass Engine, or Chord Tone) | `Q` / `[` |
| **L1** *(hold)* | Octave up *(or Kill Lows in DJ / Pitch Bend in Express)* | `Q` / `[` |
| **R1** *(hold)* | Momentary arpeggiator *(follows chords hands-free, or your held D-pad note)* | `E` / `]` |
| **R1** *(tap / long-hold)* | Latch arp & cycle 6 patterns (`UP`, `UP/DN`, `TRANCE`, `ALBERTI`, `TRIPLETS`, `GROOVE`) / hold `~0.4s` to turn off | `E` / `]` |
| **L2** *(hold)* | **Build-up** (beat stutter + filter riser) — release to **Drop** on the next bar | `U` / `1` / `L-Shift` |
| **R2** *(hold)* | Open filter sweep + stereo delay | `O` / `3` / `R-Shift` |
| **L2 + R2** | Tape stop | Hold both |
| **A** *(tap / hold)* | Chord stab / hold for a swelling pad | `L` / `V` |
| **B** *(tap / hold)* | Tuned 808 sub boom / hold to let it ring | `K` / `Z` / `Space` |
| **X** *(tap / hold)* | Snare hit / accelerating snare roll → release to Drop | `I` / `C` |
| **Y** *(tap / hold)* | Clap hit / breakdown (mutes drums & bass) → release to slam back in | `J` / `X` |
| **START** *(tap / hold)* | Start or lock loop recording / **hold** to open Clear & Undo menu | `Enter` |
| **SELECT** *(tap)* | Open or close the multi-track Looper view | `Tab` |
| **MENU** | Open Settings & Cartridge Studio (`MENU + SELECT` quits immediately) | `M` / `Backspace` |

> **Bar-locked drops:** Releasing a Build (`L2`), Snare Roll (`X`), or Breakdown (`Y`) mid-bar keeps the tension building with a `DROP IN 3… 2… 1` countdown and lands cleanly on beat 1 of the next bar. Press the same button again during the countdown to cancel the drop and keep building.

### 2. Switching Control Modes Without Stopping

Hold **SELECT** and press any control group to change what that side of the handheld does on the fly (or change them inside **MENU**):

- **SELECT + D-Pad** — switch D-Pad between:
  - **Lead** (`13` synth engines: `JUNO POLY`, `TB-303 ACID`, `DX7 FM BELL`, `TALKBOX`, `DUB CHORD`, `HOOVER RAVE`, `HALO PAD`, `PLUCK`, `BRASS STAB`, `CHIP NES`, `SUPERSAW`, `AIR FLUTE`, `SYNC LEAD`)
  - **Bassline** (`9` bass engines: `CLASSIC`, `SUB`, `WOBBLE`, `REESE`, `ACID SQ`, `FM DONK`, `SLAP`, `GROWLER`, `PICKED`)
  - **Chords** (`6` chord colours: `STAB`, `WARM`, `GLASS`, `DEEP`, `BRASS`, `ORGAN` — one diatonic chord per direction)
  - *Tip:* When you play **Bassline** or **Chords**, the backing band automatically steps its bass or chords aside for the rest of the bar (and hands the part back on the next barline when you stop). Tap **L1** in any D-pad mode to cycle that mode's sound.
- **SELECT + A / B / X / Y** — switch Face Pads between:
  - **Perform** (`A` Chord Stab, `B` 808 Boom, `X` Snare Roll, `Y` Breakdown)
  - **Drum Kit** (`A` Clap, `B` Kick, `X` Hi-Hat, `Y` Snare — hold a pad to auto-repeat on 16ths for hat/snare or 8ths for kick/clap)
  - **FX** (`A` Air Horn, `B` Laser, `X` Dub Siren, `Y` Rewind)
- **SELECT + L1 / R1 / L2 / R2** — switch Shoulders between:
  - **FX** (`L1` Octave, `R1` Arp, `L2` Build → Drop, `R2` Filter + Echo)
  - **DJ** (`L1` Kill Lows, `R1` Echo Throw, `L2` Build → Drop, `R2` Low-Pass Sweep)
  - **Express** (`L1` Pitch Bend, `L2` Harmony / Octave+ Bass / Add 9th Chords, `R1` Vibrato, `R2` 16th Gate)
- **SELECT + START** — **Tap Tempo** (`2–4` taps set live session BPM; press `X` on `MENU → TEMPO` to reset to cartridge BPM).
- **Settings Menu (`MENU`)** — keeps the music playing while you adjust `CARTRIDGE`, `CART EDIT`, `SYNTH / BASS TONE / CHORD TONE`, `KEY` (all 12 chromatic keys `C`–`B`), `TEMPO`, `BACKING` (`BAND` / `BEAT` / `SOLO`), `VOLUME` (`0%–100%`, `X` = `100%`), `D-PAD`, `PADS`, `SHOULDERS`, `CLEAR`, `LOOP LEN` (`2`, `4`, or `8` bars), `REC MODE` (`INSTANT` / `COUNT-IN`), `CLICK` (`OFF` / `SOLO` / `REC` / `ON`), and `QUIT`.

### 3. Recording & Layering Loops

Jammr has an overdub looper (`2`, `4`, or `8` bars, configurable in `MENU → LOOP LEN`) with independent lanes for **Lead**, **Arp**, **Bass**, **Chords**, **Kick**, **Snare**, **Hat**, **Clap**, **Chord Stab**, and **808**:

1. Tap **START** to begin overdubbing (or switch `MENU → REC MODE` to `COUNT-IN` so `START` arms `REC IN 4… 3… 2… 1` for the next barline).
2. Play **Lead** melodies, record a sparkling **Arp** onto its own dedicated `ARP` lane (so you can layer Lead + Arp together with different synths!), switch D-pad to **Bassline** to lay down a bassline, or switch Pads to **Drum Kit** to add percussion — each looped lead and arp note remembers the synth engine and `R2` echo it was recorded with.
3. Tap **START** again to lock the loop in (`PLAY`).
4. **Undo or Clear:** Hold **START** (`0.5s`) to open the Clear Loop list — press **X** to undo the last take (up to 8 takes), or select a specific lane (e.g. `ARP`, `LEAD`, `BASS`, `KICK`, or `ALL`) and press **A** to wipe just that part.
5. Playing SOLO without drums? Turn on `MENU → CLICK` (`SOLO` or `REC`) for a quarter-note woodblock metronome.

---

## Built-In Cartridges & Full-Screen Studio (`MENU → CART EDIT`)

Jammr includes **16 built-in ROM cartridges** plus **24 user slots** saved automatically to `carts.dat`:

| Group | Built-In ROM Cartridges |
| :--- | :--- |
| **Groove** | `01 SUNSET HOUSE` (122 BPM) · `02 WAREHOUSE 303` (134 BPM) · `03 TOKYO TAPE` (86 BPM) · `04 TALKBOX BOOGIE` (114 BPM) · `05 BERLIN DUB` (125 BPM) · `06 AMEN JUNGLE` (168 BPM, 4-bar Amen break) |
| **Ambient** | `07 DRIFT` (84 BPM, breathing pad only) · `08 TIDES` (76 BPM, swells + soft kick) · `09 AURORA` (96 BPM, pulsing pad + brushed hats) |
| **Drum & Bass** | `10 LIQUID ROLLER` (174 BPM, Rhodes + sub) · `11 JUMP UP` (174 BPM, 16-bar wobble) · `12 ANTHEM DNB` (174 BPM, detuned Reese) |
| **Hip Hop & Party** | `13 BOOM BAP` (92 BPM) · `14 TRIP HOP` (76 BPM) · `15 NEON DISCO` (118 BPM) · `16 CLOUD GARAGE` (132 BPM) |

Open **MENU → CART EDIT** to enter the **Cartridge Deck** and **5-Tab Studio**:

### Cartridge Deck
- Browse and audition all ROM and User cartridges live.
- **A** edits a User cart (or forks a ROM preset into a new editable User slot; choose **+ NEW CART** to start from a clean 120 BPM slate).
- **X** clones a cart · **Y** renames it (`4×10` gamepad keyboard) · **L1 / R1** reorders User slots · **START** (twice) deletes a User cart.
- **L2** bounces a seamless **4-bar stereo 16-bit `.wav` loop** + shareable `.cart` file to `exports/` · **R2** imports new `.cart` files from `exports/` · **B** returns to Play Mode.

### 5-Tab Studio (`L1` / `R1` switches tabs)
- **Global Studio controls:** **START** pauses/resumes transport · **SELECT** *(tap)* returns to Cart Deck · **SELECT + B** undoes up to 8 edits · **SELECT + Y** renames · **SELECT + X** exports `.wav` + `.cart` · **SELECT + L1/R1** loads a ROM preset template · **MENU** saves and returns to Play Mode.
1. **1 Beat** — `6-lane × 16-step` multi-bar sequencer (`1` to `16` bars per lane; **L2 / R2** switches or adds bars; **SELECT + Left/Right** shifts bar steps):
   - **A** toggles a step on/off · **B** erases.
   - *Kick / Snare / Hat / Clap:* **X** cycles hit velocity / open hat (`Hit`, `Accent`, `Ghost`, `Soft`, `Open Hat`) · **Y** toggles accent / open hat.
   - *Bass:* **X** cycles scale intervals (`1, 2, 3, 4, 5, 7, +8, -8, -7, -5`) · **Y** cycles accent and per-step wobble speed (`NORM`, `ACC`, `W1`–`W6`, `HOLD`).
   - *Chords:* **X** chooses bar progression (`PROG`), high voicing (`+8`), or intra-bar chord degrees (`I`–`VII`) · **Y** sets per-step articulation (`AUTO`, `TIGHT CHOP`, `STRUM UP`, `STRUM DOWN`, `HARP ROLL`, `WARM SWELL`).
   - *Bottom Toolbar:* `BARS`, `COPY -> NEXT`, `SEED GROOVE`, `CLEAR BAR`, and `SHIFT >>` (**X** applies to all lanes / shifts left; **Y** or **B** undoes).
2. **2 Harmony** — Choose from 9 scales (`MAJOR`, `MINOR`, `DORIAN`, `LYDIAN`, `MIXOLYDIAN`, `PHRYGIAN`, `HARM MINOR`, `PHRYG DOM`, `MELODIC MIN`), chord pace (`1/2`, `1`, `2`, `4`, or `8` bars), session key (`C`–`B`), and song form (`AA->BB`, `A->B`, `A->B PUSH`, `LOOP A`, `LOOP B`; **X** copies Section A → B), edit all 8 Section A / B chords (**A** / **B** steps degree, **X** flips low/high voicing), and program the cart's 8-step `GROOVE` arpeggio (**Y** auditions live).
3. **3 Synth** — Tune Tempo (`60–200 BPM`), Swing (`50%–70%`), Lead Synth (`13`), Bass Engine (`CLASSIC SAW`, `PURE SUB`, `JUMP-UP WOBBLE`, `DETUNED REESE`, `ACID SQUARE`, `FM DONK`, `SLAP FUNK`, `FM GROWLER`, `WARM PICK`), Bass Sustain / Filter / Resonance / Wobble-or-Slide, and Chord/Pad Voice (`SAW STABS`, `RHODES E-PIANO`, `WARM ORGAN`, `SUPER CHORUS`, `AMBIENT SWELL 4B`, `AMBIENT PULSE 2B`, `DEEP SWELL 8B`, `WURLI REED`, `CLAV PLUCK`) + 7 Strum Feels (`STRAIGHT`, `TIGHT CHOPS`, `STRUM UP`, `ALT STRUM U/D`, `SOFT SWELL`, `STRUM DOWN`, `HARP ROLL`) alongside a live oscilloscope (**B** returns to Deck).
4. **4 Drums** — Pick from `8` Kit Characters (`CLUB 909 KIT`, `AMEN BREAK KIT`, `BRUSHED SOFT KIT`, `TR-808 SUB KIT`, `12-BIT CRUNCH`, `80S LINN KIT`, `INDUSTRIAL RAVE`, `STUDIO DRY KIT`), `8` Turnaround Fills (`AUTO`, `OFF`, `SUBTLE PICKUP`, `CLUB SNARE ROLL`, `BREAK CHOP FILL`, `DROP-OUT MUTE`, `TOM PITCH ROLL`, `RANDOM FILL`), Fill Interval (`4B+8B`, `8B`, `4B`, `16B`), and `8` Drop Impacts (`AUTO`, `CLUB SMASH`, `808 + BLOOM`, `SUB DIVE`, `DUB SIREN`, `LASER RAVE`, `DRY CUT`, `RANDOM DROP`), plus Kick/Snare/Ghost/Hi-Hat sculpting (**X** tests the turnaround or drop impact immediately; **Y** solos the drum kit; **B** returns to Deck).
5. **5 Mix** — Balance `0%–200%` stem levels (`Chords / Pad`, `Bass`, `Drums`, `Lead Synth`) with `100%` unity ticks and live post-fader VU meters, plus `Chord Ducking`, `Reverb Space`, `Dub Echo Send`, `Master Drive`, and `Vinyl & Tape` (**Y** solos any stem; **X** resets a fader; **B** returns to Deck).

---

## Project Docs & License

- Architecture & module map: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- Contributing & verification: [CONTRIBUTING.md](CONTRIBUTING.md)
- PortMaster packaging details: [portmaster/README.md](portmaster/README.md)
- License: MIT ([LICENSE](LICENSE)) · Font & SDL notices: [assets/NOTICE](assets/NOTICE)
