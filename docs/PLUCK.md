# PLUCK: plucked strings

PLUCK is a Karplus-Strong string synth: guitar, harp, kalimba and sitar sounds from a delay line one period long.
Pick it in the engine selector (SHIFT + SYNTH, turn blue). Code: `src/app/engines/synths/pluck/`.

## How it works

Each note is a string. Plucking fills a delay line with a short burst: a triangle (the shape a string really
starts in, peaked at the pick position) blended with noise, comb-filtered so the harmonics with a node at the pick
go missing, and low-passed for soft plucks. The loop then feeds the line back through a two-tap low-pass
(`(1 - s) x[n] + s x[n-1]`), so the highs die first, like a real string. The loop gain is set from the wanted
ring time, after making up for what the filter takes off the fundamental, so high notes ring about as long as low
ones. The delay is read with linear interpolation, so tuning is exact and vibrato and portamento glide smoothly.

Re-plucking a ringing voice damps what is left to 30% and adds the new burst, so repeated notes don't click.

| Model (page key) | What changes |
|---|---|
| **A GUITAR** | Plain string |
| **B HARP** | Rings 1.8x longer, always a soft finger, a bit darker |
| **C KALIMBA** | Two decaying sines (the tine and its overtone at 5.9x) plus a short string for the thumb's thump. TONE becomes OVERTONE: how loud the 5.9x partial is |
| **D SITAR** | Buzzing bridge: the string gets shorter when it swings one way, which smears the highs into the sitar's buzz |

## Controls

Everything works from the keys alone (PLUS / MINUS turn the selected encoder, see docs/UI.md).

**SYNTH screen**: page keys A-D pick the model.

| Encoder | | |
|---|---|---|
| blue | DECAY | Ring time, 0.15 s to 10 s (times the model's scaling) |
| green | TONE | Dark (classic Karplus-Strong) to bright. OVERTONE on the kalimba |
| yellow | POSITION | Where it is plucked: near 0 = by the bridge (thin), 50% = the middle (hollow) |
| red | HARDNESS | Soft finger to hard pick |

**ENVELOPE screen**

| Encoder | | |
|---|---|---|
| blue | MUTE | How fast the string is damped when you let go of the key. All the way up = RING |
| green | DOUBLE | A second string per note, up to 25 cents sharp (12-string chorus). OFF costs nothing |
| yellow | VIBRATO | Up to half a semitone at 5.5 Hz |
| red | BODY | Wooden body resonance (110 Hz, 230 Hz and a 2.8 kHz presence bump) |

VOICES is the usual voices screen (poly / mono / unison, portamento).

![SYNTH screen](ui-screens/12-pluck.png) ![ENVELOPE screen](ui-screens/13-pluck-string.png)

## Level and CPU

Voices go through the voice manager's level and a soft limiter (`lib/dsp/soft_limit.hpp`, the same as OTTOFM and
Nuke after the quiet-synths fix). The per-voice gain (1.4) is set so the first quarter second of a default GUITAR note
has the same RMS as a held default OTTOFM note.

A string costs one interpolated read, one two-tap filter and one write per sample; the loop is recomputed every 16
samples. Voices that have died away (below about -80 dB) go to sleep and cost nothing. On an x86 desktop 12 strings
(6 voices with DOUBLE on) take 0.3% of a core, so on the Pi 2B expect a few percent. Memory: 2 x 16 KB delay lines
per voice.
