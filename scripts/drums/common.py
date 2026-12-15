"""Shared helpers for the drum kit generators: WAV writing and kit.json."""
import json
from pathlib import Path

import numpy as np
from scipy.io import wavfile

SR = 48000  # OTTO's sample rate

# Pads in pitch-class order: note % 12 picks the pad (C = kick, like General MIDI's 36 = kick).
PAD_NOTES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]


def fade_out(x, ms=5.0):
    n = min(len(x), int(SR * ms / 1000))
    if n > 0:
        x = x.copy()
        x[-n:] *= np.linspace(1, 0, n) ** 2
    return x


def trim_tail(x, thresh_db=-60.0, max_s=None):
    """Cut trailing silence (below thresh relative to peak) and cap the length."""
    peak = np.max(np.abs(x)) or 1.0
    above = np.nonzero(np.abs(x) > peak * 10 ** (thresh_db / 20))[0]
    end = above[-1] + 1 if len(above) else len(x)
    if max_s:
        end = min(end, int(max_s * SR))
    return fade_out(x[:end], 20 if end > SR // 2 else 3)


def write_wav(path: Path, x, peak=0.9):
    m = np.max(np.abs(x)) or 1.0
    y = np.clip(x / m * peak, -1, 1)
    wavfile.write(path, SR, (y * 32767).astype(np.int16))


def write_kit(dirpath: Path, name: str, pads, meta: dict):
    """pads: 12 dicts {name, layers: [[file, ...], ...], choke?, gain?} in PAD_NOTES order."""
    assert len(pads) == 12
    kit = {"name": name, **meta, "pads": pads}
    (dirpath / "kit.json").write_text(json.dumps(kit, indent=2) + "\n")
