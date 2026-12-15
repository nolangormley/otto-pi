#!/usr/bin/env python3
"""Build the UPRIGHT piano in data/instruments/upright/ from FreePats' "Upright Piano KW" (CC0-1.0).

Upright Piano KW is a Kawai upright recorded with an XY stereo recorder: one sample every minor third
from A0 to C8, two velocity layers (soft up to velocity 80, hard above), 24-bit 44.1 kHz stereo, with
sustain loops on the lower notes. This script reads its SFZ file and, for each region:

- mixes the stereo pair down to mono (XY is mono-safe) and keeps 44.1 kHz, so the loop points stay exact
- bakes in the SFZ's fixed 2-pole low-pass on the few soft samples that have one
- cuts looped samples just after the loop end (the rest never plays) and trims silent tails on the others
- scales every sample by the same factor, so the soft and hard layers keep their real loudness difference
- writes 16-bit mono WAVs plus an instrument.json for the PIANO engine (see docs/PIANO.md)

Source: https://github.com/freepats/upright-piano-KW (CC0-1.0, FreePats project, recorded by Gonzalo and Roberto)

Usage:
  git clone --depth 1 https://github.com/freepats/upright-piano-KW /tmp/upright
  python3 scripts/piano/make_upright.py /tmp/upright [out_dir]
Needs numpy, scipy and soundfile (pip install numpy scipy soundfile).
"""
import json
import re
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy import signal

SOURCE = "https://github.com/freepats/upright-piano-KW"
PEAK = 0.9


def parse_sfz(text):
    """Minimal SFZ reader: <global>/<group>/<region> headers with inherited opcodes. Returns region dicts."""
    text = re.sub(r"//[^\n]*", "", text)
    regions = []
    glob, group, cur = {}, {}, None
    for tok in re.finditer(r"<(\w+)>|(\w+)=(\S+)", text):
        header, key, val = tok.groups()
        if header:
            if cur is not None:
                regions.append(cur)
                cur = None
            if header == "global":
                glob, group = {}, {}
                target = glob
            elif header == "group":
                group = dict(glob)
                target = group
            elif header == "region":
                cur = dict(group or glob)
                target = cur
            else:
                target = {}
            continue
        target[key] = val
    if cur is not None:
        regions.append(cur)
    out = []
    for r in regions:
        if "key" in r:
            r.setdefault("lokey", r["key"])
            r.setdefault("hikey", r["key"])
            r.setdefault("pitch_keycenter", r["key"])
        out.append(r)
    return out


def trim_tail(x, sr, thresh_db=-62.0):
    peak = np.max(np.abs(x)) or 1.0
    above = np.nonzero(np.abs(x) > peak * 10 ** (thresh_db / 20))[0]
    end = above[-1] + 1 if len(above) else len(x)
    x = x[:end].copy()
    n = min(len(x), int(sr * 0.05))
    x[-n:] *= np.linspace(1, 0, n) ** 2
    return x


def main(src, out):
    src, out = Path(src), Path(out)
    sfz = next(src.glob("*.sfz"))
    regions = parse_sfz(sfz.read_text())
    release = float(regions[0].get("ampeg_release", 0.6))
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob("*.wav"):
        old.unlink()

    processed = []
    for r in regions:
        x, sr = sf.read(src / r["sample"], dtype="float64", always_2d=True)
        x = x.mean(axis=1)
        if "cutoff" in r:
            sos = signal.butter(2, float(r["cutoff"]), "low", fs=sr, output="sos")
            x = signal.sosfilt(sos, x)
        looped = r.get("loop_mode") == "loop_continuous" and "loop_end" in r
        if looped:
            x = x[: int(r["loop_end"]) + 2]
        else:
            x = trim_tail(x, sr)
        processed.append((r, x, sr, looped))

    gain = PEAK / max(np.max(np.abs(x)) for _, x, _, _ in processed)
    entries = []
    total = 0
    for r, x, sr, looped in processed:
        name = Path(r["sample"]).stem.replace("#", "s") + ".wav"
        y = np.clip(x * gain, -1, 1)
        sf.write(out / name, (y * 32767).round().astype(np.int16), sr, subtype="PCM_16")
        total += len(y) * 2
        e = {
            "file": name,
            "lokey": int(r["lokey"]),
            "hikey": int(r["hikey"]),
            "root": int(r["pitch_keycenter"]),
            "lovel": int(r.get("lovel", 0)),
            "hivel": int(r.get("hivel", 127)),
        }
        if looped:
            e["loop_start"] = int(r["loop_start"])
            e["loop_end"] = int(r["loop_end"])
        entries.append(e)

    entries.sort(key=lambda e: (e["lovel"], e["lokey"]))
    inst = {
        "name": "UPRIGHT",
        "license": "CC0-1.0",
        "source": f"FreePats, Upright Piano KW ({SOURCE}), mixed to mono by scripts/piano/make_upright.py",
        "release": release,
        "regions": entries,
    }
    (out / "instrument.json").write_text(json.dumps(inst, indent=1) + "\n")
    print(f"{len(entries)} regions, {total / 1e6:.1f} MB of 16-bit audio in {out}")


if __name__ == "__main__":
    repo = Path(__file__).resolve().parents[2]
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else repo / "data" / "instruments" / "upright")
