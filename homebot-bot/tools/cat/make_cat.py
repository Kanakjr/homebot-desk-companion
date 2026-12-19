#!/usr/bin/env python3
"""Renders Pumpkin, the orange tabby, into sprite packs for the board.

The art is the "Pumpkin" vector face Kanak picked (design page "Cat face variations"): a chubby
orange tabby with forehead stripes, a cream muzzle and round green eyes, filling the round
466x466 screen. Each animation frame is built here as SVG and rasterised with resvg, so the
board only ever decodes and copies pixels.
The pupils are NOT in the art: the board draws them live so the gaze follows touch and tilt.

Two packs, same clips:
  face   364x364, Pumpkin on the Home screen (~78% of the screen, leaves a rim band for the collar)
  movie  210x210, the cat in movie mode (leaves room for the ring, buttons and title)

Output:
  src/cat_pack.h     palettes (RGB565), per-frame metadata and RLE data (const, in flash)
  <out>/*.png        every frame of the face pack plus a contact sheet, for review
  stdout             pack sizes

Frame format (decoded in src/cat.cpp): 8-bit palette indices (255 = keep), run-length coded per
row as (count 1..255, index) byte pairs. Frame 0 of each clip is a key frame (the whole window);
the rest cover only the rectangle that changed, with "keep" runs for the unchanged pixels inside.

Usage (needs resvg; the Makefile runs it through uv):
  uv run --with resvg-py --with pillow --with numpy python tools/cat/make_cat.py [--out DIR]
"""
import argparse
import io
import math
import os
import sys

import numpy as np
from PIL import Image

try:
    import resvg_py
except ImportError:
    sys.exit("needs resvg-py: uv run --with resvg-py --with pillow --with numpy python tools/cat/make_cat.py")

FPS = 15
KEEP = 255
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))

# ---- Pumpkin (coordinates in the 466 design space) ----
C, EY, NY = 233, 255, 318
EX = 80
HEAD = "#f2994a"
STRIPE = "#c8641c"
CREAM = "#fde7c8"
EYE = "#9ad14b"
LINE = "#4a2a12"
NOSE = "#ea7a8c"
EAR_IN = "#ffc8a8"
BLUSH = "#ff8a6a"
WHISKER = "#fff1dc"
PUPIL_RX, PUPIL_RY = 13, 22
EYE_RX, EYE_RY = 32, 34
EAR_O = "M78 230 L112 58 Q119 44 132 52 L212 136 Z"
EAR_I = "M104 192 L124 88 L186 142 Z"
# Ear twitch pivots: the CSS transform-origin (70% / 30% of the ear's box, bottom edge).
EAR_PIVOT_L = (172, 230)
EAR_PIVOT_R = (466 - 172, 230)


def ear(rot, pivot, mirror):
    e = (f'<path d="{EAR_O}" fill="{HEAD}" stroke="{HEAD}" stroke-width="16" stroke-linejoin="round"/>'
         f'<path d="{EAR_I}" fill="{EAR_IN}"/>')
    if mirror:
        e = f'<g transform="translate(466,0) scale(-1,1)">{e}</g>'
    return f'<g transform="rotate({rot} {pivot[0]} {pivot[1]})">{e}</g>'


def svg(p, size):
    """One frame. p: mood idle|happy|sleepy, eye (0..1 vertical scale), earL/earR (deg), dy, zz."""
    m = p["mood"]
    xs = (C - EX, C + EX)
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 466 466" width="{size}" height="{size}">',
           '<rect width="466" height="466" fill="#000"/>',
           f'<g transform="translate(0 {p["dy"]:.2f})">',
           ear(p["earL"], EAR_PIVOT_L, False), ear(p["earR"], EAR_PIVOT_R, True),
           f'<ellipse cx="233" cy="282" rx="215" ry="165" fill="{HEAD}"/>',
           f'<g stroke="{STRIPE}" stroke-width="14" stroke-linecap="round" fill="none"><path d="M233 122 v42"/>'
           '<path d="M198 128 q8 20 6 36"/><path d="M268 128 q-8 20 -6 36"/><path d="M30 250 h50"/>'
           '<path d="M28 284 h46"/><path d="M436 250 h-50"/><path d="M438 284 h-46"/></g>',
           f'<ellipse cx="206" cy="330" rx="40" ry="30" fill="{CREAM}"/><ellipse cx="260" cy="330" rx="40" ry="30" fill="{CREAM}"/>'
           f'<ellipse cx="233" cy="356" rx="30" ry="18" fill="{CREAM}"/>']
    wh = []
    for s in (-1, 1):
        for a, b in ((-14, -8), (0, 0), (14, 8)):
            wh.append(f'<path d="M{C + s * 100} {NY + a / 2} L{C + s * 178} {NY + a + b}"/>')
    out.append(f'<g stroke="{WHISKER}" stroke-width="4" stroke-linecap="round" opacity=".8">{"".join(wh)}</g>')
    bl = 1.0 if m == "happy" else 0.6
    for x in xs:
        out.append(f'<ellipse cx="{x + (-30 if x < C else 30)}" cy="{NY - 2}" rx="30" ry="15" fill="{BLUSH}" opacity="{bl}"/>')
    if m == "idle":
        s = max(p["eye"], 0.08)
        for x in xs:
            out.append(f'<g transform="translate({x} {EY}) scale(1 {s:.3f}) translate({-x} {-EY})">'
                       f'<ellipse cx="{x}" cy="{EY}" rx="{EYE_RX}" ry="{EYE_RY}" fill="{EYE}" stroke="{LINE}" stroke-width="5"/></g>')
    else:
        for x in xs:
            d = f"M{x - 30} {EY + 10} q30 -42 60 0" if m == "happy" else f"M{x - 30} {EY} q30 24 60 0"
            out.append(f'<path d="{d}" stroke="{LINE}" stroke-width="10" stroke-linecap="round" fill="none"/>')
    out.append(f'<path d="M{C - 13} {NY - 7} h26 q-4 11 -13 15 q-9 -4 -13 -15z" fill="{NOSE}" stroke="{NOSE}" '
               'stroke-width="4" stroke-linejoin="round"/>')
    if m == "happy":
        out.append(f'<path d="M{C - 28} {NY + 12} q28 46 56 0 z" fill="#a3324a" stroke="{LINE}" stroke-width="6" '
                   f'stroke-linejoin="round"/><ellipse cx="{C}" cy="{NY + 26}" rx="12" ry="6" fill="#f07a8a"/>')
    elif m == "sleepy":
        out.append(f'<path d="M{C - 11} {NY + 16} q11 7 22 0" stroke="{LINE}" stroke-width="6" fill="none" stroke-linecap="round"/>')
    else:
        out.append(f'<path d="M{C - 28} {NY + 12} q14 14 28 0 q14 14 28 0" stroke="{LINE}" stroke-width="6" fill="none" '
                   'stroke-linecap="round"/>')
    out.append("</g>")
    if p.get("zz") is not None:
        # Three z's float up and fade, one a second (3 s loop), like the design.
        for k, (x, y, fs) in enumerate(((340, 120, 34), (372, 96, 26), (396, 76, 20))):
            t = (p["zz"] - k / 3) % 1.0
            op = t / 0.2 if t < 0.2 else (1 - t) / 0.8
            out.append(f'<text x="{x + 26 * t:.1f}" y="{y - 60 * t:.1f}" font-family="Helvetica, Arial, sans-serif" '
                       f'font-weight="bold" font-size="{fs}" fill="{WHISKER}" opacity="{op:.2f}">z</text>')
    out.append("</svg>")
    return "".join(out)


def eyes_meta(p, scale):
    """Where the board draws the pupils (window pixels)."""
    open_ = p["eye"] if p["mood"] == "idle" else 0.0
    return [dict(x=x * scale, y=(EY + p["dy"]) * scale, rx=EYE_RX * scale, ry=EYE_RY * open_ * scale,
                 prx=PUPIL_RX * scale, pry=PUPIL_RY * scale, open=open_) for x in (C - EX, C + EX)]


def P(**kw):
    p = dict(mood="idle", eye=1.0, earL=0, earR=0, dy=0, zz=None)
    p.update(kw)
    return p


def clips():
    tw = (0, -14, -6, 3, -5, -2, 0)  # CSS keyframes: 30% -14, 60% +3, 80% -5
    out = [
        ("idle", [P()], True),
        ("blink", [P(eye=e) for e in (1.0, 0.5, 0.08, 0.08, 0.5, 1.0)], False),
        ("earL", [P(earL=a) for a in tw], False),
        ("earR", [P(earR=-a) for a in tw], False),
    ]
    # happy: the ^ ^ face with an open mouth, two little hops (0.9 s each), then back
    fr = []
    n = 27
    for i in range(n):
        t = i / (n - 1)
        fr.append(P(mood="happy", dy=-6 * abs(math.sin(2 * math.pi * t))))
    fr.append(P())
    out.append(("happy", fr, False))
    # sleep: eyes closed, small mouth, floating z's (3 s loop)
    out.append(("sleep", [P(mood="sleepy", zz=i / 45) for i in range(45)], True))
    return out


def rgb565(c):
    r, g, b = c
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def rle_rows(idx):
    data = bytearray()
    for row in idx:
        x, n = 0, len(row)
        while x < n:
            v = row[x]
            k = 1
            while x + k < n and row[x + k] == v and k < 255:
                k += 1
            data += bytes((k, int(v)))
            x += k
    return data


def bbox(mask):
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return None
    return (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max()))


def render(p, size):
    png = resvg_py.svg_to_bytes(svg_string=svg(p, size))
    return Image.open(io.BytesIO(bytes(png))).convert("RGB")


def build_pack(name, size, cl, out_dir):
    scale = size / 466
    frames = []
    for cname, fr, loop in cl:
        for i, p in enumerate(fr):
            img = render(p, size)
            frames.append((cname, i, img, eyes_meta(p, scale)))
            if out_dir:
                img.save(os.path.join(out_dir, f"{name}_{cname}_{i:02d}.png"))
    strip = Image.new("RGB", (size, size * len(frames)))
    for k, f in enumerate(frames):
        strip.paste(f[2], (0, k * size))
    q = strip.quantize(colors=254, method=Image.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q.getpalette()[: 254 * 3]
    pal = [(0, 0, 0)] + [tuple(pal[i * 3: i * 3 + 3]) for i in range(254)] + [(0, 0, 0)]
    ref = Image.new("P", (1, 1))
    ref.putpalette([c for rgb in pal[:255] for c in rgb])

    data, packed, prev = bytearray(), [], None
    for cname, i, img, eyes in frames:
        idx = np.array(img.quantize(palette=ref, dither=Image.Dither.NONE), dtype=np.uint8)
        idx[np.array(img).max(axis=2) < 4] = 0
        if i == 0:
            rect, region = (0, 0, size - 1, size - 1), idx
        else:
            rect = bbox(idx != prev) or (0, 0, 0, 0)
            x1, y1, x2, y2 = rect
            region = idx[y1:y2 + 1, x1:x2 + 1].copy()
            region[region == prev[y1:y2 + 1, x1:x2 + 1]] = KEEP
        off = len(data)
        data += rle_rows(region)
        prev = idx
        packed.append(dict(clip=cname, i=i, off=off, rect=rect, eyes=eyes))
    return dict(name=name, size=size, pal=pal, frames=packed, data=data, clips=cl, imgs=[f[2] for f in frames])


def emit(fh, pk):
    N = pk["name"].upper()
    fh.write(f"static const uint16_t CAT_{N}_PALETTE[256] = {{" + ",".join(str(rgb565(c)) for c in pk["pal"]) + "};\n")
    fh.write(f"static const CatClip CAT_{N}_CLIPS[] = {{\n")
    k = 0
    for name, fr, loop in pk["clips"]:
        fh.write(f'  {{"{name}", {k}, {len(fr)}, {1 if loop else 0}}},\n')
        k += len(fr)
    fh.write("};\n")
    fh.write(f"static const CatFrame CAT_{N}_FRAMES[] = {{\n")
    for f in pk["frames"]:
        ey = ",".join(f"{{{round(e['x'])},{round(e['y'])},{round(e['rx'])},{round(e['ry'])},{round(e['prx'])},"
                      f"{round(e['pry'])},{int(e['open'] * 255)}}}" for e in f["eyes"])
        fh.write(f"  {{{f['off']}, {{{','.join(map(str, f['rect']))}}}, {{{ey}}}}},  // {f['clip']} {f['i']}\n")
    fh.write("};\n")
    fh.write(f"static const uint8_t CAT_{N}_DATA[{len(pk['data'])}] = {{")
    for j, v in enumerate(pk["data"]):
        fh.write(("\n  " if j % 32 == 0 else "") + f"{v},")
    fh.write("\n};\n")
    fh.write(f"static const CatPack CAT_PACK_{N} = {{{pk['size']}, {pk['size']}, CAT_{N}_PALETTE, CAT_{N}_CLIPS, "
             f"{len(pk['clips'])}, CAT_{N}_FRAMES, CAT_{N}_DATA}};\n\n")


FACE_PX = 364   # Home: x 51, y 74 on the 466 screen
MOVIE_PX = 210


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "cat"))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    cl = clips()
    packs = [build_pack("face", FACE_PX, cl, a.out), build_pack("movie", MOVIE_PX, cl, None)]

    hdr = os.path.join(ROOT, "src", "cat_pack.h")
    with open(hdr, "w") as fh:
        fh.write("// Generated by tools/cat/make_cat.py (Pumpkin). Do not edit.\n#pragma once\n#include <stdint.h>\n\n")
        fh.write(f"#define CAT_FPS {FPS}\n#define CAT_KEEP {KEEP}\n#define CAT_MAX_W {FACE_PX}\n#define CAT_MAX_H {FACE_PX}\n\n")
        fh.write("// Eye centre and size in window pixels; pupil radii; open 0..255 (0 = no pupils).\n")
        fh.write("struct CatEye { int16_t x, y; uint8_t rx, ry, prx, pry, open; };\n")
        fh.write("// rect: area this frame rewrites (x1, y1, x2, y2); frame 0 of a clip is the whole window.\n")
        fh.write("struct CatFrame { uint32_t data; int16_t rect[4]; CatEye eye[2]; };\n")
        fh.write("struct CatClip { const char *name; uint16_t first, count; uint8_t loop; };\n")
        fh.write("struct CatPack { int16_t w, h; const uint16_t *palette; const CatClip *clips; uint8_t nclips;\n"
                 "                 const CatFrame *frames; const uint8_t *data; };\n\n")
        for pk in packs:
            emit(fh, pk)

    imgs = packs[0]["imgs"]
    cols = 8
    rows = (len(imgs) + cols - 1) // cols
    th = 160
    sheet = Image.new("RGB", (cols * th, rows * th))
    for k, im in enumerate(imgs):
        sheet.paste(im.resize((th, th)), ((k % cols) * th, (k // cols) * th))
    sheet.save(os.path.join(a.out, "sheet.png"))
    n = len(packs[0]["frames"])
    for pk in packs:
        print(f"{pk['name']}: {pk['size']}px, {n} frames, {len(cl)} clips, {len(pk['data']) / 1024:.0f} KB")
    print(f"wrote {hdr}; previews in {a.out}")


if __name__ == "__main__":
    main()
