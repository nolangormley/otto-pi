# OTTO on the Pi 2B: simplify/optimize plan

Survey of nolangormley/otto-pi (upstream a43e039 + fix/desktop-build), 2026-12-06.
Target: Pi 2B (4x Cortex-A7 @ 900 MHz, 921 MB RAM, armhf), JustBoom DAC, PiTFT over SPI.
Estimates are focused work time. Each item is its own branch, and no PRs open without your OK.

## Status (2026-12-06)
| Item | Branch / PR | State |
|---|---|---|
| 0. Benchmark harness | `perf/bench`, #1 | done |
| 1. Skia GPU option | `perf/skia-release`, #4 | done |
| 2. Pi flags / lean deps | pi2 toolchain; `build/lean-deps`, #5 | done |
| 3. Output-only audio | `fix/audio-output-only`, #3 | done |
| 3b. Real-time audio priority | `fix/audio-rt-priority`, #7 | done, untested on the Pi |
| 4. Skip silent voices | `perf/skip-silent-voices`, #2 | done |
| 5. Nuke control-rate | `perf/nuke-control-rate`, #6 | done |
| 6. UI frame pacing | handled in the pi2 fbdev backend | n/a here |
| 7-8. Dead code, ARCHITECTURE.md | - | not started |
| Tape recorder | issue #8 | parked |

Run the benchmark yourself: configure with `-DOTTO_BUILD_BENCH=ON`, build `otto_bench`, then run `otto_bench --seconds 10`
(add `--wav out` to save renders for A/B listening).

## Tier 1: big wins, low risk (~1 day total)

0. **Benchmark harness (2 h).** A small `otto_bench` target that renders 10 s of 6-voice chords
   through each synth (OTTO.FM, Nuke) offline and prints CPU time per audio buffer. Cross-compile it,
   run it on the 2B over SSH, and use it to prove every change below with numbers instead of guesses.

1. **Skia build options (done, branch `perf/skia-release`).** Correction after measuring: upstream's `is_debug=true`
   turned out to be mostly cosmetic, because CMake's Release flags (`-O3 -DNDEBUG`) override it for the compiled
   sources. The real win is the new `OTTO_SKIA_GPU` option: the Pi's framebuffer UI draws on the CPU, so turning GPU off
   drops Skia from 727 to 483 object files and halves libskia.a, which means faster cross-builds and a smaller binary.

2. **Pi compiler flags + lean build (mostly done by the Pi bring-up toolchain).** Pi build gets `-O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard`
   (Raspbian's default target is ARMv6, which wastes the A7), `-ffast-math` on DSP code only, `OTTO_BUILD_TESTS=OFF`,
   and Catch2 is only downloaded when tests are on.

3. **Audio driver reliability (2 h).** The RtAudio driver always opens a duplex stream. The JustBoom DAC has no
   input, so the input side ends up with 0 channels, which RtAudio rejects; expect a startup failure on the real hardware.
   Fix: open output-only when there's no input device. Also stop logging from inside the audio callback on xruns
   (spdlog can allocate and block, which turns one xrun into many); count them and log from another thread.

4. **Skip silent voices (1 h).** `VoiceManager` runs all 6 voices every sample even when no note is playing.
   Skipping voices whose envelope has finished cuts idle DSP to near zero and scales cost with notes actually held.

## Tier 2: medium effort, needs a listening check (~1.5 days)

5. **Control-rate modulation in Nuke (4-6 h).** Per voice, per sample, Nuke calls `powf` 3x, `expf` once, and recomputes
   the Moog filter coefficients (a `sin` plus double-precision math). The A7's NEON unit can't do doubles.
   Updating modulation every 16 samples and moving the filter to float should make Nuke 2-4x cheaper. Sound may change
   very slightly, so A/B by ear on the Pi.

6. **UI frame pacing (2-3 h).** The desktop UI loop targets 120 fps and redraws the full screen every frame. The SPI
   screen tops out near 30 fps anyway. Cap at 30 fps and skip frames when nothing changed; also fix the graphics thread's
   busy-spin at startup (`services/graphics.cpp`). Depends on the framebuffer backend from the Pi bring-up thread.

## Tier 3: simplify for the recipient (~1 day, no runtime change)

7. **Delete dead code.** `boards/beta-v0.1` (old dispmanx EGL hardware), `boards/dummy`, `parts/ui/egl`,
   `parts/controller/{mcu,otto-mcu-i2c,otto-mcu-sysex,otto-mcu-communicator}` (replaced by the Pico), `parts/rpi` (connman
   wifi, unused), unused externals (`lyra.hpp`, `AudioFile`), nanobench linked into the main lib. All stays in git history.
8. **ARCHITECTURE.md.** One page: the four threads (audio, graphics, logic, controller), the itc state/producer/consumer
   model, and "how to add a synth engine" with OTTO.FM as the worked example.

## Not recommended before Christmas
- Replacing Skia with something lighter (e.g. a direct framebuffer painter): weeks of UI rewrite.
- Dropping C++20 / the itc framework: it's the core of the app.

## Results on the Pi 2B (2026-12-06, 256 frames @ 48 kHz, budget 5333 us, no throttling)

Share of one CPU core used by the synth (mean):

| Scenario | Before | After skip-silent-voices |
|---|---|---|
| OTTO.FM, idle | 17.0% | 0.9% |
| OTTO.FM, 1 note | 16.9% | 3.4% |
| OTTO.FM, 6 voices | 16.8% | 17.2% |
| Nuke, idle | 45.6% | 0.5% |
| Nuke, 1 note | 46.2% | 8.2% |
| Nuke, 6 voices | 46.6% | 46.9% |

The worst case (all 6 voices) is unchanged, as expected; item 5 (Nuke control-rate) is what lowers it.
From a live OTTO run on the JustBoom: one thread burns 25-33% of a core even when idle (likely a busy loop),
and the audio thread is not getting real-time scheduling, which explains occasional ~5 ms spikes.

### Round 2 on the Pi 2B (skip-silent-voices + Nuke control-rate, perf/nuke-control-rate)

| Scenario | Original | Skip silent | + Nuke control-rate |
|---|---|---|---|
| Nuke, 1 note | 46.2% | 8.2% | 4.6% |
| Nuke, 6 voices | 46.6% | 46.8% | 25.2% |

A/B listening: no audible difference (Nolan, 2026-12-06). Real-time audio priority is on fix/audio-rt-priority
(install scripts/pi/otto-audio-limits.conf on the Pi).
