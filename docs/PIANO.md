# Piano

`PIANO` is a multisampled piano: a small sample player that ships with one instrument, **UPRIGHT**, a
Kawai upright recorded by the FreePats project. It is the fourth engine in the synth selector (after FM,
ANALOGUE and DRUMS), so it lives in a sound slot like any synth.

## Playing

Pick it with **SHIFT + SYNTH** (the engine selector), then PLUS / MINUS (or the blue encoder) to PIANO.
Every key plays its own note, like the synths. SHIFT + PLUS / MINUS changes the octave; the piano covers
A0 to C8 (notes beyond that use the nearest sample, transposed).

The keys always play at the same velocity, so **HARDNESS** sets how hard they strike. The piano has two
sets of samples, soft and hard: HARDNESS up to 63 % plays the soft ones (rounder, darker), above that the
hard ones (brighter, louder). The SYNTH screen says which one the keys play. A MIDI keyboard's velocity is
moved by HARDNESS the same way (50 % = as played).

**Sustain pedal**: on the ENVELOPE screen, PLUS on PEDAL puts the pedal down, MINUS lets it up. While it is
down, notes keep ringing after you let go of their keys; letting it up releases them.

Playing a note that is still ringing damps the old one first, like re-striking a piano string. The ARP
works as with the synths.

## Screens

![PIANO main screen](ui-screens/piano.png) ![SHAPE screen](ui-screens/piano_shape.png)


| Key | Screen | Blue | Green | Yellow | Red |
|---|---|---|---|---|---|
| SYNTH | 88-key keyboard (lit by loudness) + scope | INSTR | HARDNESS | RELEASE (after the key is up) | TONE (OPEN = no filter, lower = darker) |
| ENVELOPE | SHAPE: the loudness curve of one note | VOLUME | DECAY (NAT = rings out naturally, lower = dies sooner) | PEDAL (sustain ON / OFF) | TRANSPOSE (semitones, ±24) |
| VOICES | INSTRUMENTS (list, license, samples, size) | INSTR | INSTR | | |

Without encoders, press the screen's key again to step through the encoders and use PLUS / MINUS (see
BUILD.md). Up to 24 notes sound at once; when more are needed, the quietest fading note is reused first.

## The UPRIGHT piano

- Source: [FreePats Upright Piano KW](https://github.com/freepats/upright-piano-KW), 2022-02-21 version,
  recorded in 2017 by Gonzalo and Roberto (FreePats) with a Zoom H1. License **CC0-1.0** (public domain
  dedication): no attribution is required, but it's credited here and on the INSTRUMENTS screen.
- One sample every minor third from A0 to C8, two velocity layers (soft up to MIDI velocity 80, hard
  above), 66 samples. Notes below A4 have sustain loops, so held low notes keep sounding; higher notes ring
  out naturally, as on a real piano.
- Converted by `scripts/piano/make_upright.py`: stereo mixed to mono (the H1 is an XY pair, so this is
  safe), kept at 44.1 kHz so the loop points stay exact, the SFZ's fixed low-pass on a few soft samples
  baked in, looped samples cut just after the loop end, one shared gain for all samples so the soft layer
  stays softer. Result: **28 MB**, loaded into RAM the first time PIANO is selected (about 3 % of the
  Pi 2B's memory) and kept until OTTO exits.

Rebuild it with:

```sh
git clone --depth 1 https://github.com/freepats/upright-piano-KW /tmp/upright
pip install numpy scipy soundfile
python3 scripts/piano/make_upright.py /tmp/upright
```

## Adding instruments

Any folder in `data/instruments/` with an `instrument.json` shows up on the INSTRUMENTS screen
(up to 32). The format is a small subset of SFZ:

```json
{
  "name": "UPRIGHT",
  "license": "CC0-1.0",
  "source": "where it came from",
  "regions": [
    {"file": "A0vL.wav", "lokey": 21, "hikey": 22, "root": 21, "lovel": 0, "hivel": 80,
     "loop_start": 244730, "loop_end": 333808}
  ]
}
```

- `lokey` / `hikey` / `root`: MIDI notes the sample plays and the note it was recorded at.
- `lovel` / `hivel`: MIDI velocity range (0-127). Leave them out for a single layer.
- `loop_start` / `loop_end`: optional sustain loop in sample frames; without them the sample plays once.
- WAVs can be any rate, bit depth or channel count; they are mixed to mono and kept as 16-bit.

So the engine can later carry other sampled instruments (an electric piano, strings) without code
changes. Other CC0 piano-family sets that would fit: FreePats
[Old Piano FB](https://github.com/freepats/old-piano-FB) and the FreePats FM pianos. The Salamander Grand
is a nicer grand but CC-BY 3.0 (attribution required) and much larger (it would need heavy trimming for
the Pi 2B).

## Cost on the Pi 2B

Each sounding note is one linear-interpolated sample read and two multiplies per sample, so even 24 notes
cost less than one voice of the FM or ANALOGUE synths. When nothing sounds the engine does no work. The
screens send the note levels to the keyboard display about 50 times a second.
