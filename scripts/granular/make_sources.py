"""Synthesize the GRAIN engine's built-in sources (data/granular/*.wav).

Everything is generated from scratch with numpy, so the files carry no third-party license.
All sources are tuned to C, so notes played on the keys stay in key (C4 = the source's own pitch).

    python3 scripts/granular/make_sources.py [out_dir]
"""
import sys
import wave
from pathlib import Path

import numpy as np

SR = 48000
LEN = 5.0
rng = np.random.default_rng(1234)
t = np.arange(int(SR * LEN)) / SR


def hz(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


def write(path, x, peak=0.89):
    x = x - np.mean(x)
    # short fades so a grain that wraps around the end doesn't click
    n = int(0.01 * SR)
    x[:n] *= np.linspace(0, 1, n)
    x[-n:] *= np.linspace(1, 0, n)
    y = np.clip(x / (np.max(np.abs(x)) or 1) * peak, -1, 1)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((y * 32767).astype("<i2").tobytes())


def onepole_lp(x, fc):
    a = 1 - np.exp(-2 * np.pi * fc / SR)
    y = np.empty_like(x)
    acc = 0.0
    for i, v in enumerate(x):
        acc += a * (v - acc)
        y[i] = acc
    return y


def vox():
    """A small choir singing a C major chord, the vowel moving from 'ah' to 'oo' and back."""
    formants = {  # (f1, f2, f3)
        "a": (800, 1150, 2900),
        "o": (450, 800, 2830),
        "u": (325, 700, 2530),
        "e": (400, 1600, 2700),
    }
    path = ["a", "o", "u", "e", "a"]
    pos = t / LEN * (len(path) - 1)
    idx = np.minimum(pos.astype(int), len(path) - 2)
    frac = pos - idx
    f = np.array([[formants[path[i]][k] for k in range(3)] for i in range(len(path))])
    fmt = f[idx] * (1 - frac)[:, None] + f[idx + 1] * frac[:, None]
    out = np.zeros_like(t)
    for note in (48, 55, 60, 64, 67):
        for singer in range(3):
            f0 = hz(note) * (1 + rng.normal(0, 0.003))
            vib = 1 + 0.004 * np.sin(2 * np.pi * (5 + rng.random()) * t + rng.random() * 6)
            ph = 2 * np.pi * np.cumsum(f0 * vib) / SR
            for h in range(1, int(4000 / f0)):
                fh = f0 * h
                amp = sum(1 / (1 + ((fh - fmt[:, k]) / (80 + 40 * k)) ** 2) * (1, 0.6, 0.25)[k] for k in range(3))
                out += amp / h**0.7 * np.sin(h * ph)
    return out * (0.6 + 0.4 * np.sin(np.pi * t / LEN))


def bells():
    """Overlapping bell strikes on C, E, G and B."""
    out = np.zeros_like(t)
    ratios = [(0.5, 1.0, 3.0), (1.0, 1.0, 1.6), (1.19, 0.6, 1.4), (1.56, 0.5, 1.2), (2.0, 0.4, 0.9), (2.74, 0.3, 0.7),
              (3.76, 0.2, 0.5)]
    notes = [72, 76, 79, 84, 71, 74, 79, 72, 67, 76]
    for i, note in enumerate(notes):
        start = 0.05 + i * 0.47 + rng.random() * 0.06
        tt = t - start
        on = tt >= 0
        for r, a, d in ratios:
            out[on] += a * np.sin(2 * np.pi * hz(note) * r * tt[on]) * np.exp(-tt[on] / d)
    return out


def strings():
    """Detuned saw ensemble on C-G-C-E, slowly swelling and opening up."""
    out = np.zeros_like(t)
    for note in (36, 43, 48, 52, 55, 60):
        for d in (-0.08, 0.0, 0.07):
            f0 = hz(note) * 2 ** (d / 12)
            ph = (f0 * t + rng.random()) % 1.0
            out += 2 * ph - 1
    swell = 0.4 + 0.6 * np.sin(np.pi * t / LEN) ** 0.5
    return onepole_lp(onepole_lp(out * swell, 1800), 3500)


def wind():
    """Noise through slowly sweeping resonators (tuned around C)."""
    noise = rng.normal(0, 1, len(t))
    out = np.zeros_like(t)
    for note, rate in ((60, 0.13), (67, 0.21), (72, 0.17)):
        fc = hz(note) * 2 ** (0.5 * np.sin(2 * np.pi * rate * t + rng.random() * 6))
        q = 30.0
        y1 = y2 = 0.0
        y = np.empty_like(t)
        for i in range(len(t)):
            w0 = 2 * np.pi * fc[i] / SR
            alpha = np.sin(w0) / (2 * q)
            # two-pole resonator (all-pole band-pass)
            a0 = 1 + alpha
            a1 = -2 * np.cos(w0)
            a2 = 1 - alpha
            v = (alpha * noise[i] - a1 * y1 - a2 * y2) / a0
            y[i] = v
            y2, y1 = y1, v
        out += y
    return out + 0.05 * onepole_lp(noise, 600)


def musicbox():
    """A plucked music-box melody in C major."""
    out = np.zeros_like(t)
    melody = [72, 76, 79, 84, 83, 79, 76, 74, 72, 79, 77, 76, 74, 71, 72, 67]
    step = LEN / len(melody)
    for i, note in enumerate(melody):
        tt = t - i * step
        on = tt >= 0
        f0 = hz(note)
        env = np.exp(-tt[on] / 0.9)
        out[on] += env * (np.sin(2 * np.pi * f0 * tt[on]) + 0.3 * np.sin(2 * np.pi * f0 * 3.01 * tt[on])
                          * np.exp(-tt[on] / 0.2) + 0.15 * np.sin(2 * np.pi * f0 * 5.4 * tt[on]) * np.exp(-tt[on] / 0.08))
    return out


def main():
    out_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "data" / "granular"
    out_dir.mkdir(parents=True, exist_ok=True)
    for name, fn in (("01_vox", vox), ("02_bells", bells), ("03_strings", strings), ("04_wind", wind),
                     ("05_music_box", musicbox)):
        write(out_dir / f"{name}.wav", fn())
        print("wrote", out_dir / f"{name}.wav")


if __name__ == "__main__":
    main()
