#!/usr/bin/env python3
"""Draw the gesture-study figures from a recorded session (for docs/GESTURES.md).

  uv run --with matplotlib tools/gestures/figures.py [session.csv[.gz]]   # default: newest in build/gestures-sessions
  (the first session is kept in docs/journey/gestures/data/session-2026-12-19.csv.gz)

Writes PNGs to ../docs/journey/gestures/:
  session-timeline.png   the whole session: how hard the board shook, with each gesture's stretch labelled
  same-scale.png         one example of every gesture and every noise, all on the same scale
  closeup-*.png          single events up close: raw x/y/z and the "jerk" the detector uses
  signatures.png         first 6 ms of every tap (direction) + how each one rings (single vs double)
"""
import csv
import glob
import math
import os
import statistics as st
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.abspath(os.path.join(ROOT, "..", "docs", "journey", "gestures"))
sys.path.insert(0, HERE)
from analyze import detect_events  # noqa: E402

BG, PANEL, GRID, INK, MUTED, DIM = "#0b0a10", "#0f0d14", "#2a2633", "#ece8e3", "#a8a29b", "#77716b"
COL = {"tap-right": "#5fd4e6", "tap-left": "#f472b6", "tap-top": "#f5b971", "tap-bottom": "#f2994a",
       "knock-back": "#a78bfa", "double-tap-right": "#34d399", "noise-typing": "#9a948d",
       "noise-mouse": "#8a847e", "noise-desk": "#7a746e", "noise-screen-tap": "#b0aaa3"}
TAPS = ["tap-right", "tap-left", "tap-top", "tap-bottom", "knock-back", "double-tap-right"]
NOISE = ["noise-typing", "noise-mouse", "noise-desk", "noise-screen-tap"]
AXC = ("#ff6b6b", "#5fd4e6", "#a3e635")  # x red, y cyan, z green

plt.rcParams.update({"font.family": "Helvetica", "text.color": INK, "axes.labelcolor": MUTED,
                     "xtick.color": DIM, "ytick.color": DIM, "axes.edgecolor": "#3a3642",
                     "axes.facecolor": PANEL, "figure.facecolor": BG})


def load_session(path):
    rows = []
    import gzip
    with (gzip.open(path, "rt") if path.endswith(".gz") else open(path)) as f:
        for r in csv.DictReader(f):
            rows.append((int(r["t_us"]), float(r["ax"]), float(r["ay"]), float(r["az"]),
                         float(r["gx"]), float(r["gy"]), float(r["gz"]), r["label"]))
    return rows


def jerk(s):
    return [0.0] + [math.dist(s[k][1:4], s[k - 1][1:4]) for k in range(1, len(s))]


def by_label(rows):
    out = {}
    for r in rows:
        out.setdefault(r[7], []).append(r[:7])
    return out


def save(fig, name):
    os.makedirs(OUT, exist_ok=True)
    p = os.path.join(OUT, name)
    fig.savefig(p, dpi=110, facecolor=BG)
    plt.close(fig)
    print("wrote", os.path.relpath(p, os.path.join(ROOT, "..")))


def timeline(rows):
    t0 = rows[0][0]
    j = jerk(rows)
    fig, ax = plt.subplots(figsize=(15, 4.4))
    fig.subplots_adjust(left=0.05, right=0.99, top=0.80, bottom=0.16)
    t = [(r[0] - t0) / 1e6 for r in rows]
    ax.plot(t, j, color=INK, lw=0.6)
    # label bands
    start = 0
    for k in range(1, len(rows) + 1):
        if k == len(rows) or rows[k][7] != rows[start][7]:
            lab = rows[start][7]
            if not lab.startswith("_"):
                ax.axvspan(t[start], t[k - 1], color=COL.get(lab, DIM), alpha=0.18, lw=0)
                ax.text((t[start] + t[k - 1]) / 2, 3.05, lab.replace("noise-", "noise:\n").replace("double-tap", "double\ntap"),
                        color=COL.get(lab, DIM), ha="center", va="bottom", fontsize=8.5)
            start = k
    ax.axhline(0.30, color="#f5b971", lw=0.8, ls="--")
    ax.text(t[-1], 0.36, "tap threshold 0.30 g", color="#f5b971", ha="right", fontsize=9)
    ax.set_ylim(0, 3.0)
    ax.set_xlim(0, t[-1])
    ax.set_xlabel("seconds into the session")
    ax.set_ylabel("jerk (g per 2 ms)")
    fig.text(0.05, 0.93, "One recording session, every gesture in a row", color="#f5b971", fontsize=15, weight="bold")
    save(fig, "session-timeline.png")


def first_event(s, lab):
    idx = detect_events(s, min_jerk=0.1, gap_ms=900)
    if idx:
        return idx[min(1, len(idx) - 1)]  # the 2nd try: past the "first one" nerves
    j = jerk(s)
    return max(range(40, len(s) - 300), key=lambda k: j[k])


def same_scale(lab_rows):
    labs = TAPS + NOISE
    fig, axs = plt.subplots(2, 5, figsize=(16, 6.6), sharey=True)
    fig.subplots_adjust(left=0.05, right=0.99, top=0.84, bottom=0.09, hspace=0.42, wspace=0.08)
    for ax, lab in zip(axs.flat, labs):
        s = lab_rows.get(lab)
        if not s:
            ax.set_visible(False)
            continue
        i = first_event(s, lab)
        seg = s[max(0, i - 50):i + 300]
        base = [st.mean(p[k] for p in s[max(0, i - 60):i - 10]) for k in (1, 2, 3)]
        tt = [(p[0] - s[i][0]) / 1000 for p in seg]
        for k in range(3):
            ax.plot(tt, [p[k + 1] - base[k] for p in seg], color=AXC[k], lw=0.9)
        ax.set_title(lab, color=COL[lab], fontsize=11, loc="left")
        ax.set_ylim(-4, 4)
        ax.axhline(0, color=GRID, lw=0.8)
        ax.set_xlabel("ms")
    axs[0][0].set_ylabel("accel change (g)")
    axs[1][0].set_ylabel("accel change (g)")
    fig.text(0.05, 0.93, "Every gesture on the same scale: taps vs. normal desk life", color="#f5b971", fontsize=15, weight="bold")
    fig.text(0.05, 0.895, "x (up/down) red · y (left/right) cyan · z (into the monitor) green · 0.7 s window", color=DIM, fontsize=10)
    save(fig, "same-scale.png")


def closeup(lab_rows, lab, name, title, note, ylim=None):
    s = lab_rows.get(lab)
    if not s:
        return
    i = first_event(s, lab)
    seg = s[max(0, i - 40):i + 300]
    base = [st.mean(p[k] for p in s[max(0, i - 60):i - 10]) for k in (1, 2, 3)]
    gb = [st.mean(p[k] for p in s[max(0, i - 60):i - 10]) for k in (4, 5, 6)]
    tt = [(p[0] - s[i][0]) / 1000 for p in seg]
    j = jerk(seg)
    fig, (a1, a2, a3) = plt.subplots(3, 1, figsize=(11, 7.6), sharex=True)
    fig.subplots_adjust(left=0.09, right=0.98, top=0.86, bottom=0.08, hspace=0.12)
    for k, n in enumerate("xyz"):
        a1.plot(tt, [p[k + 1] - base[k] for p in seg], color=AXC[k], lw=1.1, label=n)
        a2.plot(tt, [p[k + 4] - gb[k] for p in seg], color=AXC[k], lw=1.1)
    a3.fill_between(tt, j, color=COL[lab], alpha=0.5, lw=0)
    a3.plot(tt, j, color=COL[lab], lw=0.8)
    a3.axhline(0.30, color="#f5b971", lw=0.8, ls="--")
    a1.set_ylabel("accel (g)")
    a2.set_ylabel("gyro (deg/s)")
    a3.set_ylabel("jerk (g / 2 ms)")
    a3.set_xlabel("ms after the first hit")
    if ylim:
        a1.set_ylim(*ylim)
        a3.set_ylim(0, max(0.4, max(j) * 1.15))
    a1.legend(loc="upper right", facecolor="#14121a", edgecolor=GRID, labelcolor=INK, fontsize=9, ncols=3)
    for a in (a1, a2, a3):
        a.axhline(0, color=GRID, lw=0.7)
    fig.text(0.09, 0.935, title, color=COL[lab], fontsize=15, weight="bold")
    fig.text(0.09, 0.895, note, color=MUTED, fontsize=10.5)
    save(fig, name)


def signatures(lab_rows):
    fig = plt.figure(figsize=(14, 7.2))
    ax = fig.add_axes([0.06, 0.12, 0.40, 0.74])
    ax.axhline(0, color=GRID, lw=1)
    ax.axvline(0, color=GRID, lw=1)
    for lab in TAPS:
        s = lab_rows.get(lab)
        if not s:
            continue
        xs, ys = [], []
        for i in detect_events(s, min_jerk=0.1, gap_ms=900):
            base = [st.mean(p[k] for p in s[i - 30:i - 5]) for k in (1, 2, 3)]
            a = [max((s[n][k + 1] - base[k] for n in range(i - 1, i + 3)), key=abs) for k in range(3)]
            xs.append(a[1])
            ys.append(a[2])
        ax.scatter(xs, ys, s=110, color=COL[lab], label=lab, edgecolors=BG, linewidths=1.5, zorder=3)
    first = True
    for lab in NOISE:
        s = lab_rows.get(lab)
        if not s:
            continue
        j = jerk(s)
        i = max(range(40, len(s) - 5), key=lambda k: j[k])
        base = [st.mean(p[k] for p in s[i - 30:i - 5]) for k in (1, 2, 3)]
        ax.scatter([s[i][2] - base[1]], [s[i][3] - base[2]], s=60, color=DIM, marker="x", zorder=4,
                   label="noise (worst moment)" if first else None)
        first = False
    ax.set_xlabel("sideways kick (g):  left (-)  /  right (+)")
    ax.set_ylabel("front/back kick (g):  toward you (-)  /  into the monitor (+)")
    ax.set_title("First 6 ms of every tap", color=INK, fontsize=14, loc="left", pad=10)
    ax.legend(loc="lower left", facecolor="#14121a", edgecolor=GRID, labelcolor=INK, fontsize=9)
    ax2 = fig.add_axes([0.54, 0.12, 0.42, 0.74])
    for r, lab in enumerate(TAPS):
        s = lab_rows.get(lab)
        if not s:
            continue
        j = jerk(s)
        for i in detect_events(s, min_jerk=0.1, gap_ms=900):
            seg = j[i - 5:i + 250]
            pk = max(seg)
            ax2.plot([(n - 5) * 2 for n in range(len(seg))], [len(TAPS) - 1 - r + 0.85 * v / pk for v in seg],
                     color=COL[lab], lw=0.9, alpha=0.7)
        ax2.text(505, len(TAPS) - 1 - r + 0.25, lab, color=COL[lab], fontsize=10, va="center")
    ax2.axvspan(150, 450, color="#ffffff", alpha=0.04)
    ax2.text(300, len(TAPS) - 0.05, "2nd hit window", color=DIM, ha="center", fontsize=9)
    ax2.set_xlim(-10, 620)
    ax2.set_yticks([])
    ax2.set_xlabel("ms after the hit")
    ax2.set_title("How each one rings (5 tries overlaid)", color=INK, fontsize=14, loc="left", pad=10)
    fig.text(0.06, 0.94, "Tap gestures on the mounted board: 500 Hz motion data, one session", color="#f5b971",
             fontsize=16, weight="bold")
    save(fig, "signatures.png")


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else sorted(glob.glob(os.path.join(ROOT, "build", "gestures-sessions", "*.csv")))[-1]
    rows = load_session(path)
    lab_rows = by_label(rows)
    timeline(rows)
    same_scale(lab_rows)
    signatures(lab_rows)
    closeup(lab_rows, "double-tap-right", "closeup-double-tap-right.png", "Double tap, right side",
            "Two hits ~0.2 s apart with a quiet gap between: the detector waits up to 450 ms for the second.")
    closeup(lab_rows, "knock-back", "closeup-knock-back.png", "Knock-knock on the monitor behind it",
            "The board is thrown toward you (z goes negative first): the opposite of tapping its front.")
    closeup(lab_rows, "tap-left", "closeup-tap-left.png", "Tap on the left side",
            "A sharp sideways kick (y negative) that rings out in about 0.1 s.")
    closeup(lab_rows, "noise-screen-tap", "closeup-noise-screen-tap.png", "Tapping the touch screen (noise)",
            "The closest thing to a tap that isn't one: about 0.15 g at most, half the tap threshold. Same scale as the others.",
            ylim=(-2.5, 2.5))
    closeup(lab_rows, "noise-typing", "closeup-noise-typing.png", "Typing on the desk (noise)",
            "Barely visible on the same scale: 0.01 g. The board doesn't feel the keyboard at all.", ylim=(-2.5, 2.5))


if __name__ == "__main__":
    main()
