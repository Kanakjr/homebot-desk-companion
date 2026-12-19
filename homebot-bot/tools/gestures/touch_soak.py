"""Figure for docs/GESTURES.md: touch dropouts per 5 minutes, hands-off, for each way of reading taps on the board.

Numbers are from the soak runs on 2026-12-19/20 (serial perf log; a dropout = the FT3168 touch chip refusing
reads for ~4 s). Run: uv run --with matplotlib python3 tools/gestures/touch_soak.py
"""
import os
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.abspath(os.path.join(HERE, "..", "..", "..", "docs", "journey", "gestures", "touch-dropouts.png"))
BG, PANEL, GRID, INK, MUTED, DIM = "#0b0a10", "#0f0d14", "#2a2633", "#ece8e3", "#a8a29b", "#77716b"
BAR = "#5fd4e6"

rows = [  # label, dropouts per 5 min (hands-off, after a power cycle)
    ("2.4 firmware\nsensor read 10x/s at 62 Hz", 1),
    ("Tap build, sensor read 10x/s", 4),
    ("Tap build, sensor read 500x/s\n(what our tap rules need)", 17),
    ("Sensor's own tap detector\npolled 20x/s, sensor at 500 Hz", 3),
]
plt.rcParams.update({"font.family": "Helvetica", "text.color": INK, "xtick.color": DIM, "ytick.color": MUTED})
fig, ax = plt.subplots(figsize=(9, 4.2), dpi=160)
fig.patch.set_facecolor(BG); ax.set_facecolor(PANEL)
y = list(range(len(rows)))[::-1]
ax.barh(y, [r[1] for r in rows], height=0.5, color=BAR)
for yi, (_, v) in zip(y, rows):
    ax.text(v + 0.3, yi, str(v), va="center", color=INK, fontsize=12)
ax.set_yticks(y, [r[0] for r in rows], fontsize=10)
ax.set_xlim(0, 19); ax.set_xticks(range(0, 19, 3)); ax.set_xlabel("touch dropouts in 5 minutes, nobody touching (each ~4 s of dead touch)", color=MUTED)
ax.grid(axis="x", color=GRID, linewidth=0.6); ax.set_axisbelow(True)
for s in ax.spines.values(): s.set_visible(False)
ax.tick_params(length=0)
fig.suptitle("Reading taps on the board cost the touch screen", x=0.02, ha="left", color=INK, fontsize=14, y=0.97)
fig.tight_layout(rect=(0, 0, 1, 0.93))
fig.savefig(OUT, facecolor=BG)
print(OUT)
