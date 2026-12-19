#!/usr/bin/env python3
"""Find the taps in recorded takes and show what tells them apart.

  python3 tools/gestures/analyze.py [build/gestures]

For every take (build/gestures/<label>/*.csv from recorder.py) it finds events (sharp jerks), then per
event: which accelerometer axis moves first and in which direction, the peak jerk, the gyro's main axis
and sign, and how long it rings. It prints one table per label, how often each label's events agree
on their "signature" (first axis + sign), how many events the noise labels produce at each threshold,
and writes build/gestures/report.png (every event of every label, overlaid, aligned at the onset).
A good gesture has one signature most of the time and noise labels rarely reach its threshold.
"""
import collections
import csv
import glob
import math
import os
import statistics
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AX = ("x", "y", "z")


def load(path):
    with open(path) as f:
        r = csv.reader(f)
        next(r)
        return [(int(row[0]), *map(float, row[1:])) for row in r]


def detect_events(s, min_jerk=0.12, gap_ms=220):
    """Indices of event onsets: sample-to-sample accel change (g) well above the take's own noise."""
    if len(s) < 20:
        return []
    jerk = [0.0] + [math.dist(s[i][1:4], s[i - 1][1:4]) for i in range(1, len(s))]
    med = statistics.median(jerk)
    mad = statistics.median(abs(j - med) for j in jerk) or 1e-4
    thr = max(min_jerk, med + 12 * mad)
    out, last_t = [], -10**12
    for i, j in enumerate(jerk):
        if j >= thr and s[i][0] - last_t > gap_ms * 1000:
            out.append(i)
            last_t = s[i][0]
    return out


def features(s, i):
    """Signature of the event starting at sample i."""
    pre = s[max(0, i - 25):max(1, i - 5)]  # ~40 ms before: the resting vector
    base = [statistics.mean(p[k] for p in pre) for k in (1, 2, 3)] if pre else list(s[i][1:4])
    win = s[i - 2:i + 60]  # ~120 ms
    dev = [[p[k + 1] - base[k] for k in range(3)] for p in win]
    peak = max(max(abs(d) for d in v) for v in dev) or 1e-6
    # first axis to cross 40% of the peak, and its sign
    first_axis, sign = 0, 1
    for v in dev:
        k = max(range(3), key=lambda a: abs(v[a]))
        if abs(v[k]) >= 0.4 * peak:
            first_axis, sign = k, (1 if v[k] > 0 else -1)
            break
    g = [[p[k] for k in (4, 5, 6)] for p in win]
    gpk = [max(gs[k] for gs in g) if abs(max(gs[k] for gs in g)) > abs(min(gs[k] for gs in g)) else min(gs[k] for gs in g) for k in range(3)]
    gaxis = max(range(3), key=lambda k: abs(gpk[k]))
    jerk = max(math.dist(win[n][1:4], win[n - 1][1:4]) for n in range(1, len(win)))
    above = [n for n, v in enumerate(dev) if max(abs(d) for d in v) > 0.2 * peak]
    ring_ms = (win[above[-1]][0] - win[above[0]][0]) / 1000 if above else 0
    return {
        "sig": ("+" if sign > 0 else "-") + AX[first_axis],
        "peak_g": round(peak, 2),
        "jerk_g": round(jerk, 2),
        "gyro": ("+" if gpk[gaxis] > 0 else "-") + AX[gaxis],
        "gyro_dps": round(abs(gpk[gaxis])),
        "ring_ms": round(ring_ms),
        "trace": dev,
    }


def main():
    base = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "gestures"))
    labels = sorted(d for d in os.listdir(base) if os.path.isdir(os.path.join(base, d))) if os.path.isdir(base) else []
    if not labels:
        sys.exit(f"no takes in {base}: record some with recorder.py first")
    allev = {}
    for lab in labels:
        evs = []
        for f in sorted(glob.glob(os.path.join(base, lab, "*.csv"))):
            s = load(f)
            evs += [features(s, i) for i in detect_events(s) if 25 <= i < len(s) - 60]
        allev[lab] = evs
        sigs = collections.Counter(e["sig"] for e in evs)
        gy = collections.Counter(e["gyro"] for e in evs)
        top, n = sigs.most_common(1)[0] if sigs else ("-", 0)
        print(f"\n{lab}: {len(evs)} events")
        if not evs:
            continue
        med = lambda k: statistics.median(e[k] for e in evs)  # noqa: E731
        print(f"  accel first move: {dict(sigs)}   -> '{top}' in {100 * n // len(evs)}%")
        print(f"  gyro main axis:   {dict(gy)}")
        print(f"  median peak {med('peak_g')} g, jerk {med('jerk_g')} g/sample, gyro {med('gyro_dps')} dps, rings {med('ring_ms')} ms")

    print("\nnoise check: events per noise take at a jerk threshold")
    taps = [l for l in labels if not l.startswith("noise")]
    noise = [l for l in labels if l.startswith("noise")]
    if taps and noise:
        tap_j = sorted(e["jerk_g"] for l in taps for e in allev[l])
        for q in (0.1, 0.25, 0.5):
            thr = tap_j[int(q * (len(tap_j) - 1))] if tap_j else 0
            fp = {l: sum(e["jerk_g"] >= thr for e in allev[l]) for l in noise}
            print(f"  thr {thr:.2f} g (keeps {100 - int(q * 100)}% of taps): noise events {fp}")

    try:
        draw(allev, os.path.join(base, "report.png"))
    except ImportError:
        print("(pip install pillow for report.png)")


def draw(allev, path):
    from PIL import Image, ImageDraw
    labs = list(allev)
    W, Hrow = 900, 150
    im = Image.new("RGB", (W, Hrow * len(labs) + 10), (12, 11, 16))
    d = ImageDraw.Draw(im)
    col = [(255, 107, 107), (95, 212, 230), (163, 230, 53)]
    for r, lab in enumerate(labs):
        y0 = r * Hrow + 10
        d.text((10, y0), f"{lab} ({len(allev[lab])})", fill=(236, 232, 227))
        for e in allev[lab][:40]:
            tr = e["trace"]
            for k in range(3):
                pts = [(200 + n * 11, y0 + Hrow / 2 - max(-1, min(1, v[k] / 2)) * (Hrow / 2 - 12)) for n, v in enumerate(tr)]
                d.line(pts, fill=col[k], width=1)
        d.line([(200, y0 + Hrow / 2), (W - 10, y0 + Hrow / 2)], fill=(60, 56, 70))
    im.save(path)
    print(f"\nwrote {path} (x red, y cyan, z green; 2 ms per step, +-2 g)")


if __name__ == "__main__":
    main()
