# Takes: the record screen

Every pass you record on the tape is also kept as a **take**: a clean copy of what you played (without what was
already on the track), together with where each note started. The **TAKES** screen lists them. You can play a take
on its own, change its tempo without changing its pitch, quantize its notes to a grid, and send the result to any
of the 4 tape tracks. The original recording is never changed, so you can try as many versions as you like.

![TAKES screen](ui-screens/takes.png)

Open it with **SAMPLER** (FN + F3 on BEEPBOOP, `F2` on a USB keyboard).

## Controls

With no encoders fitted, PLUS / MINUS turn the selected encoder, SAMPLER again selects the next encoder, and
SHIFT + SAMPLER clicks it (see `KeyEncoderLayer`). The legend along the bottom shows the selected encoder.

| Encoder | Turn | Click |
|---|---|---|
| blue | select a take. The top row, TAPE, holds the tape's tempo and click | play / stop the take on its own (looped) |
| green | tempo of the take, in BPM | back to the tempo it was played at |
| yellow | quantize: OFF, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 | quantize strength: 100, 75, 50 % |
| red | where it goes: TRACK 1-4, or DELETE | do it. DELETE asks for a second click within 3 s |

On the **TAPE** row: green = tape tempo (BPM), yellow = click OFF / REC (only while recording) / ON.
Clicking blue or yellow there switches the click between OFF and REC.

Changing a take's tempo or quantize starts playing it, so you hear the change straight away. The audition plays
over whatever else is going on (the tape, the keys), and is never recorded.

### Sending a take to a track
The edited take is written onto the chosen track at the **loop start** when the loop is on, otherwise at the
**play head**. It follows the tape's OVERDUB / REPLACE setting (SHIFT + red click on the tape screen): overdub adds
it to what is on the track, replace overwrites that part of the track. There is no undo, but the take itself is
still there to send again.

When quantize is on, the result starts on the bar line before the first note and is a whole number of bars long,
so a loop of it lines up when sent to the loop start.

### Recording in time
Set the tape tempo on the TAPE row and turn the click to REC. The click counts bars from the start of the tape, or
from the loop start when the loop is on (the downbeat is higher). Takes remember the tempo they were recorded at,
and quantize uses that grid. A take recorded without the click still works for tempo changes; to quantize it, set
the tape tempo to what you played before recording.

## How it works

- **Capture** (audio thread): while the tape records, the synth output is also copied into one of two take buffers
  (`Takes/max_seconds`, default 3 minutes, about 17 MB each, allocated lazily). Note-ons on their way from the ARP
  to the synth pass a counter (`NoteTap`), so each note-on is marked at the buffer it arrived in. Punching out hands
  the buffer to the `tape-takes` thread.
- **Saving** (`tape-takes` thread): a pass shorter than `Takes/min_seconds` or silent (below about -50 dBFS) is
  dropped. The note marks are refined to the real attack (the fastest level rise within 40 ms), notes closer than
  25 ms (chords) are merged, and the take is written to `data/tape/takes/takeNNN.wav` (16-bit mono) with
  `takeNNN.json` (tempo, grid position, note starts, edit settings, a small waveform). Tape tempo and click are in
  `data/tape/takes/takes.json`. A take recorded without note data (a WAV dropped in by hand) has its notes found in
  the audio instead.
- **Editing** (`warp.cpp`): each note start becomes an anchor. Quantize moves each anchor towards the nearest grid
  line (by the strength), tempo scales everything by `source BPM / target BPM`, and notes that would land on top of
  each other are merged. The audio between two anchors is time-stretched to fit with WSOLA (21 ms Hann windows,
  50 % overlap, each window shifted up to ±5 ms to line up with the previous one), which keeps the pitch. Every note
  starts with an exact copy of its attack, so transients stay sharp. On an x86 desktop a 60 s take renders in about
  0.15 s; expect roughly ten times that on the Pi 2B, on the worker thread.
- **Audition**: the rendered take is handed to the audio thread through a lock-free pointer swap; audio never frees
  memory (the worker frees the previous clip).

## Settings (`ottoconf.json`)
```json
"Takes": { "max_seconds": 180, "min_seconds": 0.3, "click_level": 0.35 }
```

## Limitations
- A pass longer than `max_seconds` is kept up to that length (the tape itself keeps recording).
- If both take buffers are still being saved when you punch in again (within a fraction of a second, twice), that
  pass is recorded on the tape but not kept as a take.
- Looping while recording keeps the passes in one take. The grid stays right only if the loop is a whole number
  of beats long.
- Quantizing stretches the audio between notes. Small moves sound clean; big moves at 100 % on long, sustained
  notes can sound smeared. Try 75 % or 50 %.
- The ARP's tempo and the tape tempo are separate settings.
