# Drums

`DRUMS` is a sample-player drum machine. It is the third engine in the synth selector, next to FM and
ANALOGUE, so it lives in a sound slot like any synth (one slot can be a drum kit, another a synth).

## Playing

Pick it with **SHIFT + SYNTH** (the engine selector), then PLUS / MINUS (or the blue encoder) to DRUMS.

Every key plays a pad. The pad is the note's pitch class, so each octave of the keyboard is the same
12 pads and the octave doesn't matter:

| Note | 808 | ACOUSTIC | BRUSHES |
|---|---|---|---|
| C | KICK | KICK | KICK |
| C# | RIM | STICK (side stick) | STICK |
| D | SNARE | SNARE | SNARE (brush) |
| D# | CLAP | RIMSHOT | MALLET (snare, mallet) |
| E | COWBELL | RIDE | RIDE (brush) |
| F | LO TOM | FLOOR (18" tom) | FLOOR |
| F# | CL HAT | CL HAT | CL HAT |
| G | MID TOM | LO TOM (15") | LO TOM |
| G# | MARACAS | PEDAL (hi-hat foot) | PEDAL |
| A | HI TOM | HI TOM (14") | HI TOM |
| A# | OP HAT | OP HAT | OP HAT |
| B | CYMBAL | CRASH | CRASH |

C = kick matches General MIDI (note 36), so a MIDI keyboard or a GM drum pattern lines up for the
first half of the map. On the BEEPBOOP keys the bottom row runs B C D E F G A B C ..., so the 2nd and
9th keys are kicks; the top row holds the sharps (hats, rim, clap).

The closed hat and pedal hat cut off a ringing open hat (choke group), like a real hi-hat.

## Rolls: hold pads to repeat them

Turn the **ARP** on (**SHIFT + ARP**). While it's on, holding pads repeats them at the tempo, and holding
several cycles through them (STYLE picks the order; CHORD hits them all together, RANDOM shuffles).
The first hit plays the moment you press, and the roll stops when you let go.

| ARP encoder | Page A | Page B |
|---|---|---|
| Blue | STYLE | STYLE |
| Green | OCTAVE | OCTAVE |
| Yellow | TEMPO (40-300 BPM, quarter notes) | TEMPO |
| Red | RATE: 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 | LENGTH (gate, for synths) |

Hold PLUS / MINUS to change the tempo faster. Page B is FN + the PAGE B key. The ARP setting is part of the
sound slot, so a drum slot can roll while a synth slot doesn't. The rolled hits use the velocity of the last
key pressed. Octave modes like +1 add a copy an octave up, which on drums is the same pad again (a flam).

## Screens

| Key | Screen | Blue | Green | Yellow | Red |
|---|---|---|---|---|---|
| SYNTH | pads + selected pad | KIT | TUNE (semitones) | DECAY (NAT = the sample's own length) | LEVEL |
| ENVELOPE | MIX | VOLUME | TONE (left = darker, right = thinner) | DRIVE | PAD (select without playing) |
| VOICES | KITS (list, license, source) | KIT | KIT | | |

The pad you play last becomes the selected pad, so: hit the snare, then PLUS / MINUS on TUNE retunes the
snare. Without encoders, press the screen's key again to step through the encoders (see BUILD.md).

## Kits

Kits are folders in `data/drums/`, each with a `kit.json` and its WAV files. OTTO finds them at start-up
and loads a kit the first time it is selected (off the audio thread). A loaded kit stays in memory.

| Kit | Size in RAM | Made from | License |
|---|---|---|---|
| 808 | 0.9 MB | synthesized by `scripts/drums/make_808.py` (oscillators + noise, no samples) | CC0-1.0 |
| ACOUSTIC | 10.5 MB | Karoryfer Samples, [Big Rusty Drums](https://github.com/sfzinstruments/karoryfer.big-rusty-drums), sticks | CC0-1.0 |
| BRUSHES | 10.6 MB | the same library, brushes / mallets | CC0-1.0 |

Big Rusty Drums is a deeply multisampled kit (up to 14 velocity layers, 4 round robins, several mics).
`scripts/drums/make_acoustic.py` keeps 3 velocity layers x 2 round robins per pad, mixes the close and
overhead mics to mono, and trims the tails. The keys send velocity 64, which plays the middle layer; a
MIDI keyboard reaches all three. Round robins alternate on repeated hits so a fast roll doesn't sound like
a machine gun.

To rebuild the kits (needs `numpy scipy soundfile`):
```sh
python3 scripts/drums/make_808.py
git clone --depth 1 --filter=blob:none --no-checkout \
    https://github.com/sfzinstruments/karoryfer.big-rusty-drums /tmp/brd
python3 scripts/drums/make_acoustic.py /tmp/brd
```

### Adding your own kit

Make `data/drums/<folder>/kit.json`:
```json
{
  "name": "MY KIT",
  "license": "CC0-1.0",
  "source": "where the samples came from",
  "pads": [
    {"name": "KICK", "layers": [["kick_soft.wav"], ["kick_hard_1.wav", "kick_hard_2.wav"]], "choke": 0},
    ... 12 pads, C to B ...
  ]
}
```
`layers` go from soft to hard and split the velocity range evenly; each layer lists one or more takes
played in turn. `choke`: pads with the same non-zero number cut each other off. WAVs can be 8/16/24/32-bit
PCM or 32-bit float, any sample rate, mono or stereo (mixed to mono). Keep names short (about 7
characters) so they fit on the pad grid. Up to 32 kits.

## Cost on the Pi 2B

Playback is linear-interpolated 16-bit samples, 16 voices, plus a one-pole tone filter: much cheaper than
one voice of the synths. Selecting ACOUSTIC or BRUSHES the first time reads ~11 MB from the SD card on
the logic thread (about a second on a Pi 2B); the sound keeps playing while it loads.

![DRUMS main screen](ui-screens/drums.png) ![DRUMS mix screen](ui-screens/drums_mix.png)
