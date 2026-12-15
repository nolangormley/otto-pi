#!/usr/bin/env python3
"""Synthesize the BEEPBOOP 808-style kit into data/drums/808/.

Everything is generated from oscillators and noise here (no samples), so the output is our own work and is
released as CC0. The voices follow the classic analogue drum machine recipes: a pitch-swept sine for the kick
and toms, tone + filtered noise for the snare, noise bursts for the clap, and six detuned square waves through
band-pass filters for the hats and cymbal.

Usage: python3 scripts/drums/make_808.py [out_dir]   (needs numpy + scipy)
"""
import sys
from pathlib import Path

import numpy as np
from scipy import signal

from common import SR, trim_tail, write_kit, write_wav

rng = np.random.default_rng(808)
OS = 4  # oversampling for the square-wave voices


def t_axis(seconds, sr=SR):
    return np.arange(int(seconds * sr)) / sr


def sweep_sine(f_of_t, sr=SR):
    return np.sin(2 * np.pi * np.cumsum(f_of_t) / sr)


def bp(x, lo, hi, order=2, sr=SR):
    sos = signal.butter(order, [lo, hi], btype="bandpass", fs=sr, output="sos")
    return signal.sosfilt(sos, x)


def hp(x, f, order=2, sr=SR):
    return signal.sosfilt(signal.butter(order, f, btype="highpass", fs=sr, output="sos"), x)


def lp(x, f, order=2, sr=SR):
    return signal.sosfilt(signal.butter(order, f, btype="lowpass", fs=sr, output="sos"), x)


def noise(seconds):
    return rng.uniform(-1, 1, int(seconds * SR))


def squares(freqs, seconds):
    """Sum of square waves, rendered oversampled and decimated so they don't alias badly."""
    t = t_axis(seconds, SR * OS)
    x = sum(signal.square(2 * np.pi * f * t + rng.uniform(0, 2 * np.pi)) for f in freqs)
    return signal.resample_poly(x, 1, OS)


METAL = [205.3, 304.4, 369.6, 522.7, 540.0, 800.0]  # the 808's six cymbal/hat oscillators (Hz)


def kick():
    t = t_axis(1.4)
    f = 47 + 95 * np.exp(-t / 0.010) + 8 * np.exp(-t / 0.08)
    body = sweep_sine(f) * np.exp(-t / 0.38)
    click = hp(noise(0.004), 2000) * np.exp(-t_axis(0.004) / 0.0007) * 0.5
    body[: len(click)] += click
    return np.tanh(1.3 * body)


def tom(f0, decay):
    t = t_axis(decay * 4.5)
    f = f0 * (1 + 0.3 * np.exp(-t / 0.025))
    x = sweep_sine(f) * np.exp(-t / decay)
    x += lp(noise(len(t) / SR), 3000) * np.exp(-t / 0.01) * 0.12
    return x


def snare():
    t = t_axis(0.45)
    tone = 0.65 * sweep_sine(np.full_like(t, 184)) * np.exp(-t / 0.055)
    tone += 0.35 * sweep_sine(np.full_like(t, 331)) * np.exp(-t / 0.035)
    snap = hp(lp(noise(0.45), 11000), 1800) * np.exp(-t / 0.075)
    return np.tanh(1.2 * (0.9 * tone + 0.75 * snap))


def clap():
    t = t_axis(0.55)
    n = bp(noise(0.55), 850, 1600, order=2)
    env = np.zeros_like(t)
    for start in (0.0, 0.010, 0.020):
        dt = t - start
        env += np.where(dt >= 0, np.exp(-np.clip(dt, 0, None) / 0.0035), 0)
    dt = t - 0.030
    env += np.where(dt >= 0, np.exp(-np.clip(dt, 0, None) / 0.11), 0)
    return n * env


def rim():
    t = t_axis(0.09)
    x = 0.6 * sweep_sine(np.full_like(t, 1667)) + 0.5 * sweep_sine(np.full_like(t, 455))
    x = hp(np.tanh(3 * x), 300) * np.exp(-t / 0.0075)
    return x


def cowbell():
    t = t_axis(0.6)
    x = bp(squares([540.0, 800.0], 0.6), 650, 3200, order=2)
    return x * (0.6 * np.exp(-t / 0.012) + 0.4 * np.exp(-t / 0.13))


def maracas():
    t = t_axis(0.09)
    att = np.clip(t / 0.002, 0, 1)
    return hp(noise(0.09), 5500, order=3) * att * np.exp(-t / 0.018)


def hat(open_):
    length = 0.9 if open_ else 0.16
    t = t_axis(length)
    m = bp(squares(METAL, length), 6500, 14000, order=2)
    m = hp(m, 7000)
    env = np.exp(-t / (0.16 if open_ else 0.016))
    return m * env


def cymbal():
    t = t_axis(2.8)
    m = squares(METAL, 2.8)
    hi = hp(bp(m, 5000, 15000), 6000) * np.exp(-t / 0.55)
    mid = bp(m, 3000, 6000) * np.exp(-t / 0.22) * 0.5
    return hi + mid


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "data/drums/808"
    out.mkdir(parents=True, exist_ok=True)
    # name, render, output peak (sets the balance between pads), choke group
    voices = [
        ("KICK", kick, 0.95, 0),
        ("RIM", rim, 0.55, 0),
        ("SNARE", snare, 0.8, 0),
        ("CLAP", clap, 0.75, 0),
        ("COWBELL", cowbell, 0.5, 0),
        ("LO TOM", lambda: tom(82, 0.22), 0.85, 0),
        ("CL HAT", lambda: hat(False), 0.5, 1),
        ("MID TOM", lambda: tom(122, 0.19), 0.8, 0),
        ("MARACAS", maracas, 0.45, 0),
        ("HI TOM", lambda: tom(168, 0.16), 0.75, 0),
        ("OP HAT", lambda: hat(True), 0.5, 1),
        ("CYMBAL", cymbal, 0.55, 0),
    ]
    pads = []
    for name, fn, peak, choke in voices:
        fname = name.lower().replace(" ", "_") + ".wav"
        # 0.45: the 808 voices are dense, so they sit at about the acoustic kits' loudness
        write_wav(out / fname, trim_tail(fn(), -66), peak * 0.45)
        pads.append({"name": name, "layers": [[fname]], "choke": choke})
    write_kit(out, "808", pads, {
        "license": "CC0-1.0",
        "source": "Synthesized by scripts/drums/make_808.py (BEEPBOOP)",
    })
    print("wrote", out)


if __name__ == "__main__":
    main()
