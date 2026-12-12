# Building OTTO (fork)

Status as of 2026-12-06: the **desktop** build compiles and runs on Ubuntu 24.04 (GCC 13.3, CMake 3.28),
with the on-screen emulator driven by keyboard. Pi 2B build: not attempted yet (see bottom).

## 1. Desktop build (Linux, tested on Ubuntu 24.04 x86_64)

### System packages
```sh
sudo apt-get install -y build-essential cmake ninja-build git python-is-python3 \
  generate-ninja \
  libasound2-dev libjack-jackd2-dev jackd2 \
  libgl-dev libegl-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
  libfontconfig-dev libfreetype-dev libpng-dev zlib1g-dev libboost-dev
```
`generate-ninja` provides `gn`, which Skia needs. Upstream fetched gn and ~40 Skia deps from
`*.googlesource.com`; this fork skips that (see "What was broken").

### Configure and build
```sh
export CPM_SOURCE_CACHE=~/.cache/CPM      # optional, caches downloaded deps across builds
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DOTTO_BUILD_TESTS=OFF
ninja -C build otto_exec
```
First build takes roughly 4 min on 4 cores (most of it is Skia). Debug builds work too
(`-DCMAKE_BUILD_TYPE=Debug`) but the binary is ~250 MB.

### Run
OTTO needs an audio device at startup. Easiest is JACK:
```sh
jackd -d alsa -r 48000 -p 256 &      # real sound card
# or, with no sound card:  jackd -d dummy -r 48000 -p 256 &
build/bin/otto -e                    # -e shows the hardware emulator window
```
Run from the repo root (it looks for `./resources` and `./data`).

### Emulator controls
Mouse: click buttons; scroll wheel over an encoder turns it.

| Key | Action |
|---|---|
| q / a | blue encoder + / - (ctrl+q: click) |
| w / s | green encoder + / - (ctrl+w: click) |
| e / d | yellow encoder + / - (ctrl+e: click) |
| r / f | red encoder + / - (ctrl+r: click) |
| 1 2 3 4 | arp, synth, envelope, voices |
| 5 6 7 8 | fx1, fx2, sends, slots |
| m / p | master / play |
| o / l | record / looper (tape screen, see docs/TAPE.md) |

Drum kits: pick DRUMS with SHIFT + SYNTH, see docs/DRUMS.md.
| z x c v | page A B C D |
| up / down | plus / minus |
| shift | shift |
| alt + q..p, z..comma | sequencer/piano keys |
| alt + 3 4 6 7 8 0, s d g h j | channel keys |

## What was broken in the 2023 code, and the fixes
| Problem | Fix |
|---|---|
| `skia.googlesource.com` / `chromium.googlesource.com` fetches (blocked in some networks, slow everywhere) | Fetch Skia from the GitHub mirror; skip `tools/git-sync-deps` (no externals are needed with system freetype + libpng); use system `gn` |
| gn ≥ 2023 writes `build.ninja.stamp:` in `build.ninja.d`, breaking Skia's `gn_to_cmake.py` | Patch the generated `CMakeLists.ext` offset in `external/CMakeLists.txt` |
| GCC 13 no longer includes `<cstdint>` transitively | Add `#include <cstdint>` (4 headers) |
| `FuncInterface` didn't match `noexcept` member functions (`IDrawable::draw`) | Deduce `noexcept(bool)` in the partial specialisations |
| nlohmann/json 3.11 + C++20: ambiguous `std::string == json` | Explicit `.get<std::string>()` |
| lunasvg 2.3.0 missing `<cstdint>` | Bump to 2.3.9 |
| RtAudio default sample rate was `41000` (typo) | 48000 |
| Crash if no ALSA sequencer (`/dev/snd/seq`) | MIDI is now optional |
| Release build aborts with `*** buffer overflow detected ***` in Skia's `SkString` on distros that enable `_FORTIFY_SOURCE` by default (Ubuntu) | Build Skia with `-D_FORTIFY_SOURCE=0` |

## Known gaps
- macOS desktop build not attempted: CMake forces libc++ on Apple and then refuses it (`OTTO_USE_LIBCXX`). Use Linux (VM or a spare box).
- Skia is always built with `is_debug=true` regardless of CMake build type (upstream setting).
- No tests were built (`OTTO_BUILD_TESTS=OFF`).

## 2. Raspberry Pi 2B (32-bit Raspberry Pi OS Bookworm)

Status (2026-12-06): **runs on the Pi 2B and plays through the JustBoom with 0 underruns** at a
256-frame buffer (48 kHz), headless, with MIDI chords as input. The audio thread used about 25% of one
core. Known gaps: the audio thread doesn't get realtime priority yet, and idle silent voices cost about 22%
of a core (both are being fixed on the optimization branches).

Our board is a **Pi 2 Model B v1.1** (revision a21041, Cortex-A7, 32-bit only), running
Raspberry Pi OS 12 (Bookworm) armhf. Building Skia on the Pi itself (921 MB RAM) isn't practical,
and Apple Silicon Macs can't run 32-bit ARM, so we cross-compile on any x86_64 Linux box.

### Cross-compile
```sh
# 1. Build image: Ubuntu 22.04 + GCC 12 for armhf + armhf dev libraries
#    (22.04's glibc 2.35 is older than Bookworm's 2.36, so the binary runs on the Pi)
#    scripts/xbuild/Dockerfile copies a ca-bundle.crt for a TLS-intercepting proxy;
#    delete the COPY/CaInfo/Proxy lines if you don't need that.
docker build -t otto-xbuild scripts/xbuild

# 2. Configure and build the pi2 board
docker run --rm -v "$PWD":/src -w /src otto-xbuild sh -c '
  cmake -S . -B build-armhf -G Ninja -DOTTO_BOARD=pi2 \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/armhf-linux-gnueabihf.cmake \
    -DCMAKE_BUILD_TYPE=Release -DOTTO_BUILD_TESTS=OFF &&
  ninja -C build-armhf otto_exec &&
  arm-linux-gnueabihf-strip -o build-armhf/otto-armhf build-armhf/bin/otto'
```
This produces a ~7 MB binary. libstdc++ is linked statically, and it needs only libasound2, libjack0,
libx11-6, libfontconfig1, libfreetype6 and libpng16, which are all present on a stock Bookworm image.

### Install and run on the Pi
```sh
mkdir -p ~/otto-pi2 && cp -r resources data ~/otto-pi2/   # OTTO reads ./resources and ./data
scp build-armhf/otto-armhf pi:otto-pi2/otto
# on the Pi:
cd ~/otto-pi2
OTTO_FBDEV=none ./otto            # first run: prints "Available audio devices"
./otto -o '/AudioDriver/output_device="hw:snd_rpi_justboom_dac,0"'
```
- `pi2` board: RtAudio (JACK if a server is running, else ALSA) + the `fbdev` UI part, which renders
  with Skia's CPU rasterizer and copies to `/dev/fb1` (`OTTO_FBDEV` to change it, `none` for headless;
  `OTTO_FPS`, default 30, or 5 when headless). No X11, no GL.
- No buttons yet (the Pico comes in milestone 4). Play notes over MIDI: OTTO opens an ALSA sequencer
  port, `aplaymidi -l` lists it, and `aplaymidi -p '<port>' file.mid` plays a file into it.
- **You must set the output device**: by default OTTO picks `hw:0,0` (HDMI), which aborts without a
  display ("pcm device (hw:0,0) won't open for output"). The HDMI entry also logs a harmless
  "format not supported" error while devices are listed.
- The JustBoom is detected automatically from its HAT EEPROM (ALSA card `snd_rpi_justboom_dac`);
  no `dtoverlay` line needed.

### Input: USB keyboard / Pico with QMK
The `pi2` board reads any keyboard under `/dev/input` (evdev, hot-plug). The Pico runs **QMK as a
plain USB keyboard** whose keymap sends these keycodes. They're the desktop emulator's keys, plus
F1–F11 for buttons the emulator has no key for. The user running OTTO must be in the `input` group.

| OTTO control | QMK keycode |
|---|---|
| Blue encoder +1 / -1 / click | `KC_Q` / `KC_A` / `LCTL(KC_Q)` |
| Green encoder +1 / -1 / click | `KC_W` / `KC_S` / `LCTL(KC_W)` |
| Yellow encoder +1 / -1 / click | `KC_E` / `KC_D` / `LCTL(KC_E)` |
| Red encoder +1 / -1 / click | `KC_R` / `KC_F` / `LCTL(KC_R)` |
| Arp, Synth, Envelope, Voices | `KC_1`, `KC_2`, `KC_3`, `KC_4` |
| FX1, FX2, Sends, Slots | `KC_5`, `KC_6`, `KC_7`, `KC_8` |
| Play, Master | `KC_P`, `KC_M` |
| Page A / B / C / D | `KC_Z` / `KC_X` / `KC_C` / `KC_V` |
| Plus / Minus | `KC_UP` / `KC_DOWN` |
| Shift | `KC_LSFT` |
| Sequencer, Sampler, Looper, Mixer | `KC_F1`, `KC_F2`, `KC_F3`, `KC_F4` |
| Record, Settings, External | `KC_F5`, `KC_F6`, `KC_F7` |
| Sigma, Omega, Twist 1, Twist 2 | `KC_F8`, `KC_F9`, `KC_F10`, `KC_F11` |
| Seq/piano keys 0–9 | `LALT(KC_Q)` … `LALT(KC_P)` (the q–p row) |
| Seq/piano keys 10–15 | `LALT(KC_C)`, `LALT(KC_V)`, `LALT(KC_B)`, `LALT(KC_N)`, `LALT(KC_M)`, `LALT(KC_COMM)` |
| Channel keys 0–4 | `LALT(KC_3)`, `LALT(KC_4)`, `LALT(KC_6)`, `LALT(KC_7)`, `LALT(KC_8)` |
| Channel keys 5–9 | `LALT(KC_S)`, `LALT(KC_D)`, `LALT(KC_G)`, `LALT(KC_H)`, `LALT(KC_J)` |

Encoders: in QMK's `encoder_map`, send the +1 keycode clockwise and the -1 keycode counter-clockwise.
Each detent is one tap. Holding a key autorepeats encoder steps, but not buttons.
Test without hardware: `scripts/pi/fake-keyboard.c` creates a virtual uinput keyboard. Run OTTO with
`-l debug` to log every key it maps.

### Without encoders (keys only)
Until the encoders are fitted, the keys stand in for them (`KeyEncoderLayer`):

| Keys | Does |
|---|---|
| PLUS / MINUS | turn the selected encoder one step; hold to repeat (faster after 1.5 s and 3 s) |
| the key of the screen you are on (e.g. SYNTH on the synth screen) | select the next encoder: blue, green, yellow, red |
| SHIFT + the key of the screen you are on | click the selected encoder |
| SHIFT + PLUS / MINUS | keyboard octave up / down |

Real encoders keep working at the same time. Once they are in, `-o '/KeyEncoders/enabled=false'` (or the
same key in `ottoconf.json`) gives PLUS / MINUS back to the octave. OTTO now opens on the synth screen when
no screen was saved.

### Screenshots
`OTTO_SNAPSHOT=/tmp/otto.ppm` makes the `fbdev` driver write the current frame to that file about once a second
(binary PPM; `convert /tmp/otto.ppm otto.png`). It works headless too, so on a desktop you can build the
`pi2` board natively and drive it with `--dev-console` (`key synth`, `enc blue 3`, ...).

### Power
A Pi 2B + USB Wi-Fi dongle + DAC HAT needs a solid **5.1 V / 2.5 A micro-USB supply with an
attached cable**. On a laptop dock's USB-C port (no PD negotiation on a Pi 2) we saw
`vcgencmd get_throttled` = `0x50005` (under-voltage + throttling) while idle, and the Pi crashed
under load. Check for `0x0` before testing audio. Ethernet instead of the Wi-Fi dongle also saves a lot of power.

## 3. Screen: Adafruit 2.2" PiTFT HAT (product 2315, rev B), hand-wired

The PiTFT is **not stacked** on the header (the JustBoom DAC HAT is). It is wired with 7 jumpers.
Source of truth: Adafruit's EAGLE files, https://github.com/adafruit/Adafruit-PiTFT-2.2-Inch-HAT-PCB
(`Adafruit 2.2in TFT HAT rev B.brd`). Pin numbers below are the 40-pin header pins, which the PiTFT
mirrors 1:1 on its own 2x20 footprint.

| PiTFT signal | Pi header pin | Notes |
|---|---|---|
| 5V | 2 or 4 | **Required**: feeds the LCD backlight LEDs |
| 3V3 | 1 or 17 | LCD logic, reset supervisor, backlight pull-up |
| GND | 6 (any GND) | |
| SPI MOSI | 19 (GPIO 10) | |
| SPI SCLK | 23 (GPIO 11) | |
| SPI CE0 | 24 (GPIO 8) | |
| TFT DC | 22 (GPIO 25) | data/command select |

Not wired:
- **MISO (pin 21 / GPIO 9)**: the Pi only writes to the panel.
- **Reset**: generated on the PiTFT by its own supervisor chip (IC1). No Pi pin.
- **Buttons** (GPIO 17/22/23/27): unused; input comes from the Pico.
- **ID EEPROM** (pins 27/28, GPIO 0/1): left off, so it can't clash with the JustBoom's EEPROM.
- **GPIO 18** (pin 12): leave unconnected; the JustBoom uses it as I2S BCLK.

**Backlight:** no jumper cut and no extra wire. GPIO18 reaches the backlight transistor only through
the `BACKLITE` jumper (SJ2), and the transistor base also has a 1 kΩ pull-up to 3V3 (R10). Since pin 12
is not wired, the backlight is simply always on. GPIO18 stays with the JustBoom (I2S BCLK).

Solder the PiTFT wires to the top of the JustBoom's unpopulated GPIO breakout, which has the same
pinout as the Pi header. The case design (case-v2/CASE.md) uses the same 7-wire table.

### Mechanical (from the rev B .brd, mm, origin = bottom-left with the header at the top and the
### 4 buttons along the bottom, viewed from the screen side)
- Board: 65.0 x 56.5, 3 mm corner radius.
- Mounting holes: 4x Ø2.8 (M2.5) at (3.5, 3.5), (61.5, 3.5), (3.5, 52.5), (61.5, 52.5); the standard HAT 58 x 49 pattern.
- LCD active area: 45.12 x 33.84 (landscape), from x 10.71 to 55.83 and y 10.26 to 44.10; centre (33.27, 27.18).
- LCD module outline incl. FPC tail: x 7.75 to 62.95, y 7.13 to 47.23 (the tail is under the glass, so treat the glass as roughly this box).
- Tact switches (unused) sit at y = 3.4 along the bottom edge, x = 13.97 / 26.67 / 39.37 / 52.20. Their bodies are 6 x 6 mm (Panasonic EVQ-Q2; measure the height). Either leave clearance or desolder them for a flush panel.
- **Not in the CAD:** glass height above the PCB and the thickness of the white foam frame. Measure with calipers.
