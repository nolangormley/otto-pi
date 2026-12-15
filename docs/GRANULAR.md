# GRAIN: the granular engine

GRAIN plays a sound as a cloud of short, overlapping slices (grains). Each key you hold sprays grains from one
spot in the sound, pitched by the key, so a one-second vocal becomes a held choir pad, a bell becomes a shimmer,
and a tape take becomes a texture you can play.

Pick it like the other synths: **SHIFT + SYNTH** opens the engine list, then turn blue (PLUS / MINUS) to **GRAIN**.

![GRAIN main screen](ui-screens/grain-main.png)

## Sources

**VOICES** opens the source list. Turn blue or green to pick one.

- **Built-in sounds** (`data/granular/*.wav`): VOX (a choir moving through vowels), BELLS, STRINGS, WIND and
  MUSIC BOX. All are synthesized by `scripts/granular/make_sources.py`, so there is no third-party license, and
  all are tuned to C: C4 plays a grain at its own pitch, so chords stay in key.
- **Tape takes** (`data/tape/takes/*.wav`, marked TAPE): every pass you record on the tape is kept as a take
  (see [TAKES.md](TAKES.md)). New takes show up the next time you scroll the list; clicking an encoder on this
  screen (SHIFT + VOICES with the keys) looks for them right away.
- Any other WAV (8/16/24/32-bit or float, any channel count and sample rate) dropped into `data/granular/` works
  too. Files are listed by name, so a `NN_` prefix sets the order (and is left out of the name shown).

Each source is brought to the same loudness when it loads, so a quiet take plays about as loud as the built-in
sounds. Only the first 60 s of a file is used. Only the selected source stays in memory.

![Source list](ui-screens/grain-source.png)

## Controls

With no encoders fitted, PLUS / MINUS turn the selected encoder, the screen's key again selects the next one, and
SHIFT + the screen's key clicks it (see `KeyEncoderLayer`).

**SYNTH** (main screen). The waveform shows the play position (amber line), the spray range (shaded) and the
grains playing (dots, bigger = louder).

| Encoder | Does |
|---|---|
| blue: POSITION | where in the sound the grains come from (wraps around) |
| green: SIZE | grain length, 10 ms (buzzy, granular) to 800 ms (smooth, the sound itself) |
| yellow: DENSITY | grains per second for each key, 2 (sparse clicks and blips) to 80 (a dense cloud) |
| red: SPRAY | how far from POSITION each grain may start, at random. 0 = all from one spot |

**ENVELOPE** (shape screen)

| Encoder | Does |
|---|---|
| blue: ATTACK | fade-in of each note, 2 ms to 4 s |
| green: RELEASE | fade-out after you let go, 10 ms to 8 s |
| yellow: SCAN | moves held notes through the sound: HOLD in the middle, up to 2x forwards or backwards. At +1.00 the sound plays at its own speed but at the key's pitch (a time-stretch). Click: back to HOLD |
| red: SPREAD | random pitch of each grain, up to +-12 semitones. A little thickens the sound like a chorus |

![Shape screen](ui-screens/grain-shape.png)

### Starting points

- **Pad from a vocal or take:** SIZE 150-300 ms, DENSITY 25+, SPRAY 20-40 %, ATTACK 500 ms+, RELEASE 2 s.
- **Frozen moment:** SPRAY 0, SCAN HOLD, SIZE 80-150 ms, then sweep POSITION.
- **Stretch a take:** SCAN +1.00 (or +0.50 for half speed), SPRAY 0-10 %, SIZE 100 ms, DENSITY 40.
- **Glitch / blips:** SIZE 10-30 ms, DENSITY 2-10, SPRAY 100 %, SPREAD 50 %+.

## How it works

- Up to 6 notes, and **at most 32 grains across all of them** (`max_grains` in `state.hpp`). When all 32 are
  playing, new grains are skipped instead of stealing, so the CPU cost has a hard ceiling whatever the settings.
  Each grain is a linear-interpolated read of 16-bit audio times a Hann window from a table, about the cost of
  one sample of a drum voice. On a desktop, 6 held notes at 800 ms / 80 per second (all 32 grains busy) used the
  same CPU as 6 held OTTOFM notes. Not measured on the Pi 2B yet.
- Grains start on audio buffer boundaries (5 ms at 256 frames) with the spacing randomized by +-30 %, so dense
  settings don't buzz at the grain rate. Each grain is centred on POSITION + scan + spray.
- Levels: overlapping grains are scaled by 1 / sqrt(overlap x 0.375) (the Hann window's mean square), so DENSITY
  and SIZE don't change the loudness much. A note is scaled by 1/3 like the other synths' voices since the
  per-voice gain fix (otto-pi PR 18), and the output goes through the same soft limiter. Until PR 18 is in,
  GRAIN is about 4-5 dB louder than OTTOFM and ANALOGUE (measured on a held note).
- Threads: the logic thread lists and loads the sources and computes the waveform overview. Switching source
  fades the old source's grains out over a few ms; the audio thread reports which sources it still reads, and
  the logic frees the others only after that report has caught up with the latest source.
- Code: `src/app/engines/synths/granular/` (`audio.cpp` DSP, `granular.cpp` logic, `source.cpp` WAV loading and
  source list, `screens.cpp`).
