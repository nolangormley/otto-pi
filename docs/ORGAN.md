# ORGAN engine

A drawbar (tonewheel-style) organ: nine sine drawbars, percussion, key click, scanner vibrato / chorus,
overdrive and a rotary speaker. Pick it with SHIFT + SYNTH like the other engines. Code:
`src/app/engines/synths/organ/`.

![main](ui-screens/organ.png) ![percussion](ui-screens/organ_perc.png) ![tone](ui-screens/organ_tone.png)

## Screens

Everything works from the keys: PLUS / MINUS turn the selected encoder, and pressing the screen's key again
selects the next one (see BUILD.md, "Without encoders (keys only)").

**SYNTH: drawbars**

| Encoder | Turn | Click |
|---|---|---|
| Blue DRAWBAR | pick a drawbar (16' to 1') | |
| Green LEVEL | pull the picked drawbar out, 0-8 | push it all in / pull it all out |
| Yellow PRESET | load a registration (JAZZ 888000000, BALLAD, GOSPEL, ROCK, FULL, FLUTE, REED, CHURCH) | load it again (undo drawbar changes) |
| Red ROTARY | OFF / SLOW / FAST | flip SLOW / FAST |

**Page A** (FN + C#) also flips the rotary between SLOW and FAST, so you can switch speed while playing. The
title shows the registration name, or CUSTOM once the drawbars no longer match one.

**ENVELOPE: page A, percussion** (FN + C#)

| Encoder | Does |
|---|---|
| Blue PERC | OFF, 2ND (on the 4' drawbar) or 3RD (on the 2 2/3' drawbar) |
| Green DECAY | percussion decay, about 80 ms to 1.5 s (200 ms is the classic "fast") |
| Yellow PERC LVL | percussion level |
| Red CLICK | key click on press and (softer) release. At 0 the keys still start in 1.5 ms |

**ENVELOPE: page B, tone** (FN + D#; a blue encoder click also flips the page)

| Encoder | Does |
|---|---|
| Blue VIBRATO | OFF, V1-V3 (vibrato) or C1-C3 (chorus = vibrato mixed with the dry sound) |
| Green DRIVE | overdrive before the rotary speaker |
| Yellow ROT DEPTH | how much the rotary speaker moves the sound |
| Red VOLUME | engine volume |

**VOICES** is the usual voices screen (poly / mono / unison, portamento). There are 8 voices.

## How it works

- Each voice runs nine free-running 32-bit phase accumulators (one per drawbar: ratios 0.5, 1.5, 1, 2, 3, 4,
  5, 6, 8) into a shared 1024-point sine table. Drawbars at 0 are skipped, and any wheel above 16 kHz is dropped.
  Each drawbar step is 3 dB, like the real thing.
- More drawbars get louder, but by `sum^0.65` rather than the plain sum, so FULL doesn't blow up.
- Percussion adds a decaying copy of the 2nd or 3rd harmonic. It retriggers on every note (a real organ only
  retriggers after all keys are released).
- Key click: a couple of milliseconds of high-passed noise.
- Vibrato / chorus: a delay line swept at 6.9 Hz (pitch swing 0.3 / 0.6 / 1.1 %).
- Overdrive: a rational tanh approximation with gain in front and part of it taken back afterwards.
- Rotary speaker: a one-pole crossover at 800 Hz. The horn (top) and drum (bottom) each get doppler from a swept
  delay plus amplitude modulation, at 0.8 / 6.8 Hz (horn) and 0.67 / 5.9 Hz (drum), with inertia: the horn gets
  up to speed in about a second and the drum takes several. OFF fades the effect out over 50 ms.
- Output goes through `dsp::soft_limit`, like the other synths.

## Level and CPU

- Per voice, a held JAZZ note at the default volume has about the RMS of an OTTOFM note. With the voice
  manager's per-voice gain of 1/3 (otto-pi PR 18) it matches the other engines; on a tree without PR 18 the
  manager uses 1/8 (8 voices), so ORGAN is about 2.5 dB quieter than OTTOFM there.
- On an x86 desktop the audio thread went from 1 % to 2 % of a core with 8 notes held on FULL with percussion,
  click, C3 chorus, drive and a fast rotor. Not measured on the Pi 2B yet. The rotor animation on the screens
  uses the speed the audio thread publishes about every 20 ms.
