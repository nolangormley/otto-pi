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

## 2. Raspberry Pi 2B: TODO (milestone 2)
