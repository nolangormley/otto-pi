#!/usr/bin/env python3
"""Build the ACOUSTIC and BRUSHES kits in data/drums/ from Karoryfer's "Big Rusty Drums" (CC0-1.0).

Big Rusty Drums is a deeply multisampled acoustic kit (several mics, up to 14 velocity layers, 4 round robins).
That's far more than a Pi 2B needs, so for each pad this picks 3 velocity layers x 2 round robins, mixes the
close and overhead mics down to mono, resamples to 48 kHz, trims the tails and writes 16-bit WAVs.

Source: https://github.com/sfzinstruments/karoryfer.big-rusty-drums (CC0-1.0, Karoryfer Samples)

Usage:
  git clone --depth 1 --filter=blob:none --no-checkout \
      https://github.com/sfzinstruments/karoryfer.big-rusty-drums /tmp/brd
  python3 scripts/drums/make_acoustic.py /tmp/brd [out_root]
Needs numpy, scipy and soundfile (pip install numpy scipy soundfile). With a --no-checkout partial clone the
script checks out only the ~400 files it uses.
"""
import re
import subprocess
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy import signal

from common import SR, trim_tail, write_kit, write_wav

SOURCE = "https://github.com/sfzinstruments/karoryfer.big-rusty-drums"

# Mic balance, roughly the library's default mix (close 100 / overhead 70)
CLOSE, OH, BTM = 1.0, 0.6, 0.3


def pad(name, sample_dir, mics, layers, max_s, choke=0):
    """sample_dir under Samples/; mics = {subdir: gain}; layers = velocity layer numbers, soft to hard."""
    return dict(name=name, dir=sample_dir, mics=mics, layers=layers, max_s=max_s, choke=choke)


KICK = pad("KICK", "kick_24/kick", {"kick": CLOSE, "oh": OH}, [5, 9, 13], 1.2)

KITS = {
    "acoustic": ("ACOUSTIC", [
        KICK,
        pad("STICK", "snare_14/sidestick", {"top": CLOSE, "oh": OH}, [2, 3, 4], 0.6),
        pad("SNARE", "snare_14/center", {"top": CLOSE, "btm": BTM, "oh": OH}, [4, 7, 9], 1.2),
        pad("RIMSHOT", "snare_14/rimshot", {"top": CLOSE, "btm": BTM, "oh": OH}, [2, 4, 6], 1.4),
        pad("RIDE", "ride_22/rd", {"cl": CLOSE, "oh": OH}, [4, 7, 9], 3.0),
        pad("FLOOR", "tom_18/center", {"cl": CLOSE, "oh": OH}, [3, 6, 8], 2.0),
        pad("CL HAT", "hihat_14/cl", {"cl": CLOSE, "oh": OH}, [2, 4, 6], 0.7, choke=1),
        pad("LO TOM", "tom_15/center", {"cl": CLOSE, "oh": OH}, [3, 5, 7], 1.8),
        pad("PEDAL", "hihat_14/chik", {"cl": CLOSE, "oh": OH}, [2, 4, 5], 0.5, choke=1),
        pad("HI TOM", "tom_14/center", {"cl": CLOSE, "oh": OH}, [2, 4, 6], 1.6),
        pad("OP HAT", "hihat_14/open", {"cl": CLOSE, "oh": OH}, [2, 4, 6], 1.8, choke=1),
        pad("CRASH", "crash_17/cr", {"cl": CLOSE, "oh": OH}, [2, 4, 5], 3.5),
    ]),
    "brushes": ("BRUSHES", [
        pad("KICK", "kick_24/kick", {"kick": CLOSE, "oh": OH}, [3, 6, 9], 1.2),
        pad("STICK", "snare_14/sidestick", {"top": CLOSE, "oh": OH}, [1, 2, 3], 0.6),
        pad("SNARE", "snare_14/brush", {"top": CLOSE, "btm": BTM, "oh": OH}, [3, 5, 8], 1.2),
        pad("MALLET", "snare_14/mallet", {"top": CLOSE, "btm": BTM, "oh": OH}, [3, 5, 8], 1.4),
        pad("RIDE", "ride_22/brush", {"cl": CLOSE, "oh": OH}, [2, 3, 4], 3.0),
        pad("FLOOR", "tom_18/brush", {"cl": CLOSE, "oh": OH}, [2, 3, 4], 2.0),
        pad("CL HAT", "hihat_14/cl_brush", {"cl": CLOSE, "oh": OH}, [2, 3, 5], 0.7, choke=1),
        pad("LO TOM", "tom_15/brush", {"cl": CLOSE, "oh": OH}, [2, 3, 5], 1.8),
        pad("PEDAL", "hihat_14/chik", {"cl": CLOSE, "oh": OH}, [1, 2, 3], 0.5, choke=1),
        pad("HI TOM", "tom_14/brush", {"cl": CLOSE, "oh": OH}, [2, 3, 5], 1.6),
        pad("OP HAT", "hihat_14/open_brush", {"cl": CLOSE, "oh": OH}, [2, 3, 4], 1.8, choke=1),
        pad("CRASH", "crash_17/brush", {"cl": CLOSE, "oh": OH}, [2, 3, 4], 3.5),
    ]),
}
ROUND_ROBINS = [1, 2]


def files_for(repo: Path, p, vl, rr):
    """The sample file of each mic for one velocity layer and round robin."""
    pat = re.compile(rf"_vl{vl}_rr{rr}\.(flac|wav)$")
    out = {}
    for mic, gain in p["mics"].items():
        listing = subprocess.run(["git", "-C", str(repo), "ls-tree", "--name-only", "HEAD",
                                  f"Samples/{p['dir']}/{mic}/"], capture_output=True, text=True, check=True)
        match = [f for f in listing.stdout.split() if pat.search(f)]
        if len(match) != 1:
            raise SystemExit(f"{p['name']}: expected one file for {mic} vl{vl} rr{rr}, got {match}")
        out[match[0]] = gain
    return out


def load_mono(path: Path):
    x, sr = sf.read(path, dtype="float64", always_2d=True)
    x = x.mean(axis=1)
    if sr != SR:
        g = np.gcd(sr, SR)
        x = signal.resample_poly(x, SR // g, sr // g)
    return x


def render(repo: Path, p):
    """[[layer0 rr1, layer0 rr2], ...] as float arrays, in their natural relative loudness."""
    layers = []
    for vl in p["layers"]:
        rrs = []
        for rr in ROUND_ROBINS:
            parts = [load_mono(repo / f) * g for f, g in files_for(repo, p, vl, rr).items()]
            n = max(len(x) for x in parts)
            mix = sum(np.pad(x, (0, n - len(x))) for x in parts)
            rrs.append(trim_tail(mix, -62, p["max_s"]))
        layers.append(rrs)
    return layers


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    repo = Path(sys.argv[1])
    out_root = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parents[2] / "data/drums"

    # Partial clone: check out just the files we need
    needed = sorted({f for _, pads in KITS.values() for p in pads for vl in p["layers"] for rr in ROUND_ROBINS
                     for f in files_for(repo, p, vl, rr)})
    missing = [f for f in needed if not (repo / f).exists()]
    if missing:
        print(f"checking out {len(missing)} sample files")
        for i in range(0, len(missing), 100):
            subprocess.run(["git", "-C", str(repo), "checkout", "HEAD", "--", *missing[i:i + 100]], check=True)

    for dirname, (kit_name, pads) in KITS.items():
        out = out_root / dirname
        out.mkdir(parents=True, exist_ok=True)
        for old in out.glob("*.wav"):
            old.unlink()
        entries = []
        for p in pads:
            layers = render(repo, p)
            # One gain per pad: the loudest take peaks at 0.9, softer layers keep their natural level
            peak = max(np.max(np.abs(x)) for rrs in layers for x in rrs)
            stem = p["name"].lower().replace(" ", "_")
            names = []
            for li, rrs in enumerate(layers):
                row = []
                for ri, x in enumerate(rrs):
                    fname = f"{stem}_v{li + 1}_{ri + 1}.wav"
                    sf.write(out / fname, np.clip(x / peak * 0.9, -1, 1), SR, subtype="PCM_16")
                    row.append(fname)
                names.append(row)
            entries.append({"name": p["name"], "layers": names, "choke": p["choke"]})
        write_kit(out, kit_name, entries, {
            "license": "CC0-1.0",
            "source": f"Karoryfer Samples, Big Rusty Drums ({SOURCE}), mixed down by scripts/drums/make_acoustic.py",
        })
        print("wrote", out)


if __name__ == "__main__":
    main()
