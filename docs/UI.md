# BEEPBOOP screen look

The screens share one look, built in `src/lib/graphics/ui.{hpp,cpp}`:

- **Palette** (`ui::col`): near-black background, dark panels, amber for titles and selection, and the four
  encoder colours (blue, green, yellow, red) for whatever each encoder changes. `enc_dark` holds the matching
  dark shades for unlit segments and tabs.
- **14-segment readouts** (`ui::seg_text`): numbers and short words drawn as LCD segments, with the unlit
  segments faintly visible (`ghost`). Same segment style as the BEEPBOOP lettering on the case.
- **Status bar** (`ui::header`, 22 px): screen title, a sub-title, page tabs A-D, and the tape transport and time
  on every screen (fed by `ui::status()`, which the tape engine writes).
- **Encoder legend** (`ui::footer`, 18 px): what each encoder does on this screen. While the keys stand in for the
  encoders (`KeyEncoderLayer`), the tab of the encoder that PLUS / MINUS turn is filled in.
- **Live scope** (`ui::Scope`): the audio callback pushes the master output into a lock-free ring (every 4th
  sample); screens draw the latest ~25 ms, triggered on a rising zero crossing, with a glow.
- Building blocks: `ladder` (LED ladder), `hbar`, `adsr` (envelope curve with stage handles and play position),
  `readouts` (four value + bar + name columns), `glow`, `grid`, `panel`.

Layout: content goes between y = 22 and y = 222 (`ui::content`). Screens draw the background, header and footer
themselves, so an overlay (the slots screen) can draw over the screen below it.

## Cost on the Pi 2B

Everything is plain strokes and fills: no blur, no image filters, no offscreen layers. The glow is a wide
translucent stroke under a thin one. Text and paths are rebuilt every frame, which is cheap at 320x240.
`OTTO_FRAME_STATS=1` makes the `fbdev` driver log the average and worst frame time every 5 s. On an x86 desktop a
frame takes 0.5-1 ms; measure on the Pi before adding anything heavier.

## Screenshots

`OTTO_SNAPSHOT=/tmp/otto.ppm` writes the current frame about once a second (see BUILD.md). With
`--dev-console` you can script it: `key synth`, `press seq0`, `enc blue 3`, `release seq0`.
