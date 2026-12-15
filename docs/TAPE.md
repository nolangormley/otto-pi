# Tape: 4-track recorder / looper

The tape records what OTTO's synth plays onto 4 mono tracks and plays them back under the live synth.
It doubles as a looper: set a loop, then keep overdubbing passes onto it.

Status: MVP (record, overdub/replace, play, stop, move the play head, loop, per-track level, tape screen,
autosave/load), plus **takes**: every recorded pass is kept on its own, and the TAKES screen (SAMPLER key) lets
you play it, change its tempo, quantize it and send it back to a track. See [TAKES.md](TAKES.md).
Varispeed, reverse, scrubbing, cut/paste and bouncing come later.

## Controls

**Anywhere** (any screen):

| Key | Action |
|---|---|
| PLAY | play / stop |
| SHIFT + PLAY | return to start (loop start if the loop is on) |
| RECORD | punch in / out on the armed track. Starts playback when stopped. |
| SHIFT + RECORD | erase the armed track (only while stopped) |
| LOOPER | open the tape screen |
| SAMPLER | open the TAKES screen (record screen, see [TAKES.md](TAKES.md)) |

PLAY lights green while the tape runs, RECORD lights red while recording.

**On the tape screen:**

| Control | Action |
|---|---|
| blue / green / yellow / red encoder | level of track 1 / 2 / 3 / 4 |
| encoder click | arm that track for recording |
| SHIFT + blue encoder | move the play head, 0.1 s per step |
| SHIFT + green encoder | move the play head, 2 s per step (rewind / fast forward) |
| SHIFT + blue click | loop start = here |
| SHIFT + green click | loop end = here, loop on, jump to loop start |
| SHIFT + yellow click | loop on / off |
| SHIFT + red click | overdub / replace |

Desktop emulator keys: `p` play, `o` record, `l` looper, `shift` shift, `q a w s e d r f` encoders,
`ctrl+q/w/e/r` encoder clicks.

### Making a loop
1. Arm a track (click its encoder), press RECORD and play.
2. At the end of the phrase press SHIFT + green click. The loop closes and the tape jumps back to the
   start while still recording, so the next pass overdubs onto the first.
3. Press RECORD to stop recording and keep listening; arm another track and press RECORD again to
   layer on a different track (so its level can be set separately).

## The screen (320x240)
- Top: transport (STOP / PLAY / REC / << / >>), time, LOOP and OVERDUB/REPLACE.
- Middle: one lane per track: number (red disc = armed), level bar with a white meter inside, and
  8 seconds of waveform around the play head. The loop region is shaded (green when the loop is on).
- Bottom: the whole tape, with the recorded part, the loop and the play head.

## How it works
- **Everything lives in RAM.** 4 tracks x 6 minutes x 48 kHz x 16 bit = 138 MB, allocated with
  `calloc` so pages are only committed once used (unless the process is `mlockall`ed, in which case
  all of it is resident; still fine within the Pi 2B's 921 MB). Playback never touches the SD card.
- **Signal path:** synth -> tape (+ take capture, audition and click) -> master volume. While recording, the synth output is written into
  the armed track (added to it in overdub mode, replacing it in replace mode; in replace mode that
  track's old audio is muted while it is overwritten). The 4 tracks, times their levels, are added to
  the live synth.
- **Saving:** a background thread (`tape-saver`) writes each changed track to
  `data/tape/track1.wav` ... `track4.wav` (16-bit mono WAV) 2 seconds after recording stops, and at
  most once a minute during a long recording. Loop points go to `data/tape/tape.json`. Files are written
  to a `.tmp` file, `fsync`ed and renamed, so pulling the power never leaves a half-written track.
  Only the recorded length (up to the furthest point ever recorded) is written.
- **Loading:** the tracks are read at startup. A full 6-minute tape is 138 MB, so a full tape adds
  a few seconds to startup on the Pi's SD card. Any 16-bit PCM WAV can be dropped in; stereo files
  use the left channel. The sample rate is not converted.
- Track levels, the armed track and overdub/replace are saved with the rest of OTTO's state
  (`data/state.json`, written on a clean exit). The tape is not part of a sound slot.
- Erasing a track runs on the saver thread, since clearing up to 35 MB in the audio thread would
  cause a dropout. The track is muted until it is done.
- CPU: a few multiply-adds per track per sample, well under 1% of a Cortex-A7 core.

## Settings (`ottoconf.json`)
```json
"Tape": { "minutes": 6, "save_delay_seconds": 2, "save_interval_seconds": 60 }
```

## Limitations / known issues
- Records the internal synth only. The JustBoom DAC has no input; external audio needs a USB audio
  interface or an ADC HAT (the RtAudio driver already handles an input when there is one).
- Punching in or out in replace mode is a hard cut and can click.
- Tracks are mono, like the synth.
- `action::Wind` (hold-to-wind at a speed) exists in the engine but no key uses it yet; it is meant for
  dedicated rewind / fast-forward keys once the Pico key map is decided.
- No undo. SHIFT + RECORD erases the armed track for good (only while stopped).
