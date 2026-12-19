# Tap gestures: teaching a desk gadget to feel a knock

The board sits on my monitor, and touching a 36 mm screen there is awkward. But the board also has
a motion sensor (an accelerometer and a gyroscope), so it can *feel* being tapped. This page is the
study behind tap gestures: tap the side of the board, or knock on the monitor behind it, instead of
reaching for the screen.

No machine learning, no guessing at thresholds: record real taps, look at them, then write rules
small enough to run on the board. Everything here is from **one recording session on 19 Dec 2026**,
with the board mounted as it's used every day. Part of [the project journey](JOURNEY.md).

![One recording session](journey/gestures/session-timeline.png)

*The whole 2-minute session. Each spike is a tap; the dashed line is the 0.30 g tap threshold. The
grey stretches on the right are 40 s of typing, mouse, bumping the desk and tapping the screen:
nothing gets near the line.*

---

## The setup

1. **The board streams raw motion at 500 Hz** over USB (`imu on` on the serial port): six numbers
   every 2 ms. Normally the sensor runs much slower; this mode exists only for studying gestures.
2. **A recorder page** on the Mac guides one continuous session. It shows one gesture at a time in
   big letters, counts taps live (a dot per tap) and moves on after five. Noise steps just run for
   10 seconds while you type, use the mouse or bump the desk. One take, no fiddling with files.
3. **The session is saved with a label on every sample**, then split per gesture for analysis.

![The recorder during a session](journey/gestures/recorder-tap-step.png)

*The recorder mid-gesture: four taps counted, one to go; the live trace underneath is the
accelerometer (top) and the "jerk" the counter uses (bottom). (Screenshot taken on simulated data.)*

## What was recorded

| Gesture | What I did | Why it's interesting |
|---|---|---|
| tap-right / tap-left | tap the side of the board's case | the obvious "next / previous" |
| tap-top / tap-bottom | tap the top or bottom edge | can a mounted board tell up from down? |
| knock-back | knock on the monitor right behind the board | no need to touch the board at all |
| double-tap-right | tap-tap on the right side | a second action from the same spot |
| noise: typing, mouse, desk, screen-tap | normal desk life, 10 s each | anything that triggers here is a false alarm |

## Finding 1: a tap is unmistakable

The detector doesn't look at how far the board moves; it looks at how *suddenly* it moves: the
change in acceleration between two readings 2 ms apart ("jerk"). A tap is a sharp blow, so jerk spikes;
everything else on a desk is slow.

| | Strongest jerk seen |
|---|---|
| typing | **0.01 g** |
| mouse | **0.06 g** |
| bumping the desk, putting a mug down | **0.07 g** |
| tapping the touch screen | **0.15 g** |
| weakest real tap | **0.30 g** |
| typical tap | **0.5 – 2.8 g** |

**Zero false triggers** across all 40 seconds of noise. Typing doesn't even register: the keyboard
is on the desk, the board is on the monitor, and the monitor's stand soaks it up.

![All gestures on the same scale](journey/gestures/same-scale.png)

*Every gesture and every noise, on the same scale. Note screen-tap: the board does move about
±0.5 g when you press its screen, but slowly, so its jerk stays low. That's why jerk, not raw
acceleration, is the right signal.*

| Tapping the screen (noise) | Typing (noise) |
|---|---|
| ![](journey/gestures/closeup-noise-screen-tap.png) | ![](journey/gestures/closeup-noise-typing.png) |

## Finding 2: the first 6 ms say where you tapped

Which way the board is *first* thrown says where it was hit. The board hangs upright, so its axes are:
**x** up/down (gravity), **y** left/right, **z** into the monitor.

![Signatures](journey/gestures/signatures.png)

*Left: the first kick of every tap. Each gesture lands in its own region, and the noise (×) sits in
the middle. Right: how each one rings afterwards, five tries overlaid.*

- **Left vs right:** a clean sideways kick, opposite signs. Left was 5/5; right 4/5 (one tap landed
  more on the front of the case).
- **Knock on the monitor:** the board is thrown *toward* me (z negative) and rocks backwards: the
  exact opposite of pressing its front. 5/5.
- **Top vs bottom: can't be told apart.** On the mount the board can't move up or down, so both just
  push it into the monitor. They'd have to be one gesture ("tap the front").

![Tap on the left side](journey/gestures/closeup-tap-left.png)

## Finding 3: I knock twice without thinking

Every knock in the session came as "knock-knock", the second ~0.2 s after the first. At first that
looked like the mount ringing; the close-up shows otherwise: a real quiet gap, then a fresh, strong hit.
The double-tap has the same rhythm.

![Knock-knock](journey/gestures/closeup-knock-back.png)
![Double tap](journey/gestures/closeup-double-tap-right.png)

A single tap rings out in about 0.1 s (one bottom-edge tap rebounded for 0.4 s), so "a second hit 0.06 – 0.45 s later, after a
quiet stretch" separates doubles from singles cleanly. The double-tap's first hit, though, was soft
(just at the threshold), which is why only 3 of 5 doubles were caught.

## The classifier

Small enough for the board, no training step:

1. **Onset:** jerk ≥ 0.30 g.
2. **Direction** from the first 6 ms: a strong sideways kick → *left* or *right*; otherwise, thrown
   toward me or rocked backwards → *back*; otherwise *front*.
3. **Double:** a second hit within 0.45 s after the ringing dies down.

Scored on the session ([`classify.py`](../homebot-bot/tools/gestures/classify.py)):

| Gesture | Right | Notes |
|---|---|---|
| tap-left | **5 / 5** | |
| tap-right | **4 / 5** | one read as "front" |
| knock-knock on the monitor | **5 / 5** | the cleanest of all |
| front (top + bottom merged) | **8 / 10** | one read as "right", one picked up a rebound as a double |
| double-tap-right | **3 / 5** | first hit too soft twice |
| any noise | **0 triggers** | |

**25 of 30 overall, and zero false alarms.**

## What ships first

- **Knock-knock on the monitor** — reliable, impossible to do by accident, and you don't touch the
  board at all.
- **Tap left / tap right** — reliable, and they can fire immediately (nothing else starts with a side
  tap), so there's no lag.
- **Not yet:** front taps (too close to pressing the screen; the board would at least need to ignore
  motion while the screen is touched) and double-tap-right (needs a firmer second recording).
- Same rule as the rest of the board: **motion gestures never switch hardware.** They navigate, play,
  pause and skip; anything that turns something off still needs a hold on the screen.

## Reproduce it

```bash
cd homebot-bot
uv run --with pyserial tools/gestures/recorder.py           # record (board plugged in), http://127.0.0.1:8490
python3 tools/gestures/analyze.py                           # per-gesture table + noise check
python3 tools/gestures/classify.py                          # score the rule-based classifier
uv run --with matplotlib tools/gestures/figures.py \
    ../docs/journey/gestures/data/session-2026-12-19.csv.gz # redraw every figure on this page
```

The raw session (every sample, labelled) is in
[`journey/gestures/data/session-2026-12-19.csv.gz`](journey/gestures/data/session-2026-12-19.csv.gz).
