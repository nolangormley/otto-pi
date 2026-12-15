# WAVE: the wavetable engine

A polyphonic wavetable synth for pads and leads. Each voice plays a single-cycle wave and morphs smoothly between
the eight frames of a bank. An envelope and an LFO can move the wave position, so a note can open from a sine
into a buzzy pulse, or slowly sweep through vowels.

Pick it in the engine selector (SHIFT + SYNTH, then turn blue to **WAVETABLE**). Everything works from the keys
alone: PLUS / MINUS turn the selected encoder, and pressing the screen key again moves to the next encoder (see
docs/UI.md).

![main screen](ui-screens/wavetable.png) ![sync bank](ui-screens/wavetable_sync.png)

## SYNTH screen

The page keys **A-D pick the bank**. The picture shows the bank's frames as a stack, the selected wave lit in blue,
and, while a note plays, the modulated wave in green.

| Page | Bank | Frames, from 1 to 8 |
|---|---|---|
| A | BASIC | sine, triangle, warm saw, saw, square, pulse 30%, 15%, 6% |
| B | VOCAL | vowels OO, OH, AW, AH, UH, ER, EH, EE |
| C | SYNC | hard-sync saw at a rising ratio (1x to 6.3x) |
| D | FOLD | a sine folded harder and harder, gaining even harmonics |

| Encoder | Does |
|---|---|
| Blue: WAVE | position in the bank, 1.0 to 8.0 |
| Green: DETUNE | a second oscillator detuned up to 40 cents (0 turns it off) |
| Yellow: CUTOFF | lowpass filter, 30 Hz to 19 kHz |
| Red: RESO | filter resonance |

## ENVELOPE screen

![wave envelope](ui-screens/wavetable_wave_env.png) ![more](ui-screens/wavetable_more.png)

| Page | Blue | Green | Yellow | Red |
|---|---|---|---|---|
| A VOLUME ENV | attack | decay | sustain | release |
| B WAVE ENV | attack | decay | sustain | AMOUNT: how far it moves the wave (+/-) |
| C LFO | speed (0.05-12 Hz) | shape: sine, tri, ramp, square, random | fade in | TO WAVE |
| D MORE | ENV>FILTER (+/-) | LFO>FILTER | VIBRATO (up to 2 semitones) | SUB: sine one octave down |

The wave envelope releases with the volume envelope's release. The LFO is shared by all voices, and each note
fades it in on its own. The VOICES screen (poly, mono, unison, duo, portamento) works as with the other engines.

Quick sounds:
- **Pad:** VOCAL, WAVE 3, DETUNE 30, attack 60, release 60, LFO slow sine TO WAVE 30.
- **Pluck lead:** SYNC, WAVE 1, WAVE ENV AMOUNT +60 with a short decay, CUTOFF 70.
- **Bass:** BASIC, WAVE 4 (saw), SUB 50, CUTOFF 40, ENV>FILTER +40.

## How it works, and what it costs

- `tables.cpp` builds the 32 frames once, when the engine is first loaded, with an FFT (about 1.3 MB of floats).
  Every frame is stored at ten **mip levels** that keep 512, 256, ... 1 harmonics, and each voice reads the level
  whose top harmonic stays under Nyquist, so high notes don't alias. All frames are normalised to the same RMS, so
  morphing doesn't change the loudness.
- Per sample, a voice does two linearly interpolated table reads per oscillator (the two neighbouring frames),
  a TPT state-variable lowpass, and the volume envelope. The wave position, mip level, filter coefficients and LFO
  are recomputed every 16 samples (0.33 ms), and the morph amount glides across those 16 samples.
- Silent voices are skipped. The output goes through the same soft limiter curve as the other synths.
- Offline benchmark (`otto_bench`, x86 desktop, 6 voices held): WAVE 11.7 us per 256-frame buffer, OTTOFM 45.6 us,
  Nuke 56.3 us. On the Pi 2B it should cost roughly a quarter of what OTTOFM does; not measured on the Pi yet.
- Level: a held note has the same RMS as an OTTOFM note (0.082 vs 0.086 in the benchmark), so it stays matched
  when the per-voice level change in the Nuke-level fix lands.
