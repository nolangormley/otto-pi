# CHIPTUNE engine

An 8-bit style synth in the spirit of the old console and home-computer sound chips: pulse waves, a stepped
triangle, register noise, and fast built-in arpeggios. Pick it with SHIFT + SYNTH (it is listed as CHIPTUNE).
Code: `src/app/engines/synths/chiptune/`.

![TONE page](ui-screens/chiptune.png)

## Screens

Everything works from the keys: PLUS / MINUS turn the selected encoder, pressing the screen key again moves to the
next encoder (see docs/UI.md).

**SYNTH, page A: TONE**

| Encoder | What it does |
|---|---|
| WAVE | PULSE 12, PULSE 25, SQUARE, TRIANGLE (32 steps), NOISE (long register noise), METAL (short 93-step loop, sounds pitched at the key) |
| ARP | OFF, OCT, MAJ, MIN, MAJ7, MIN7, SUS4, POWER, DIM, 2 OCT. Each held key cycles through the chord by itself, so one key plays a whole chord |
| SPEED | Arp steps per second: 60, 30, 20, 15, 12, 10, 8, 5 (1 to 12 chip frames per step) |
| SWEEP | Pitch slide from the start of each note, up or down, up to 120 semitones per second. Lasers, drops, kicks from the noise |

**SYNTH, page B: WOBBLE**

| Encoder | What it does |
|---|---|
| VIBRATO | Depth, up to 2 semitones (triangle LFO) |
| RATE | 2 to 12 Hz |
| DELAY | Vibrato starts this long into the note (up to 1.5 s), the classic "hold the note, then it wobbles" |
| PWM | Sweeps the pulse width between the wave's own duty and a thin 1/16 pulse. Off at 0 |

**ENVELOPE**: attack, decay, sustain and release. The level is rounded to 16 steps like a 4-bit volume register;
sustain moves one step per click (shown as n/15).

**VOICES**: the shared voice screen (poly, mono, unison, portamento).

![WOBBLE page](ui-screens/chiptune_wobble.png) ![Envelope](ui-screens/chiptune_env.png)

## Sound and level

- Pulse waves are band-limited with a two-sample polyBLEP at each edge, and their DC is removed so the narrow pulses
  sit around zero. Narrow pulses are trimmed up so PULSE 25 and SQUARE have the same loudness (PULSE 12 is
  about 2 dB quieter, its trim is capped).
- Per-voice level is set so a held note sits at the same RMS as an OTTOFM note (measured on the desktop build:
  -21 dBFS for both at full envelope level). The output goes through `dsp::soft_limit`, the same as the other
  synths after the level fix (PR 18), so big chords saturate instead of clipping. `src/lib/dsp/soft_limit.hpp`
  is the same file as in PR 18, so the two merge cleanly in either order.

## CPU (Pi 2B)

Per sample, a voice does one phase step and either a pulse with two polyBLEP checks, a table-free triangle, or up
to four 15-bit shift-register clocks. Pitch, arp, sweep, vibrato, PWM and the envelope run once every 32 samples
(one `exp2` per voice per 0.67 ms). Voices whose envelope has finished are skipped by the voice manager. It's the
cheapest of the synth engines; there's no filter.

## Not in this version

- A "held notes" arp (one voice cycling through all keys you hold). The ARP screen's midi-fx arp covers that.
- Noise period tables per chip: the noise clock just follows the key (32x the note frequency, 93x for METAL).
