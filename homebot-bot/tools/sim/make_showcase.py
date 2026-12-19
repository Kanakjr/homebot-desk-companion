#!/usr/bin/env python3
"""Generate dark-themed 4-up horizontal showcase strips for README.md from LVGL simulator PNGs."""
import math
import os
import sys
from PIL import Image, ImageDraw, ImageFont

FONT_PATH = "/System/Library/Fonts/SFNS.ttf"
BG = (11, 11, 14)         # #0b0b0e
PANEL_BORDER = (32, 32, 42)
BEZEL_RING = (38, 38, 48)
TITLE_COL = (243, 236, 229)
SUB_COL = (139, 133, 128)
ACCENT = (224, 122, 95)

# Exact 12x10 Stepped Chonk Cat bitmasks from src/chonk_cat_stencils.h
CHONK = {
    "idle_0": ([0x000,0x220,0x7f0,0x7f0,0xdbc,0xffd,0xffd,0x7fc,0x318,0x000], [0x004,0,0,0,0,0,0,0,0,0]),
    "work_1": ([0x000,0x000,0x220,0x7f0,0xdbc,0xffd,0xffc,0x7fc,0x318,0x000], [0x00a,0,0,0,0,0,0,0,0,0]),
    "wait_0": ([0x000,0x000,0x220,0x7f0,0xdbd,0xffd,0x7fc,0x318,0x000,0x000], [0x040,0x040,0,0,0,0,0,0,0,0]),
    "run_1":  ([0x220,0x7f0,0x7f0,0xdbd,0xffd,0x7fc,0x318,0x000,0x000,0x000], [0,0,0,0,0,0,0,0,0,0]),
    "happy":  ([0x000,0x220,0x7f0,0xdbd,0xffd,0xffc,0x7fc,0x60c,0x000,0x000], [0x404,0,0,0,0,0,0,0,0,0]),
    "music":  ([0x000,0x220,0x7f0,0xdbd,0xffd,0xffc,0x7fc,0x60c,0x000,0x000], [0x404,0,0,0,0,0,0,0,0,0]),
    "error":  ([0x000,0x000,0x7fc,0xd5c,0xebc,0xffd,0x7fc,0x318,0x000,0x000], [0x802,0,0,0,0,0,0,0,0,0]),
    "sleep":  ([0x000,0x000,0x000,0x000,0x220,0x7fc,0xffe,0xffe,0x7fc,0x000], [0x006,0x002,0x006,0,0,0,0,0,0,0]),
}


def load_font(size):
    try:
        return ImageFont.truetype(FONT_PATH, size)
    except OSError:
        return ImageFont.load_default()


def hex_rgb(h):
    h = h.lstrip("#")
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def pixel_arc(draw, cx, cy, r, block_sz, d0, d1, col):
    span = d1 - d0
    if span <= 0:
        return
    arc_len = 2 * math.pi * r * (span / 360.0)
    step = block_sz + max(4, int(block_sz * 0.45))
    count = max(1, int(arc_len / step))
    half = block_sz // 2
    for i in range(count):
        deg = d0 + ((i + 0.5) / count) * span
        rad = math.radians(deg - 90)
        x = int(cx + math.cos(rad) * r)
        y = int(cy + math.sin(rad) * r)
        draw.rectangle([x - half, y - half, x - half + block_sz - 1, y - half + block_sz - 1], fill=col)


def render_profile_dial(frame_key, accent_hex, spark_hex, caption, rim_pcts):
    img = Image.new("RGB", (466, 466), (0, 0, 0))
    draw = ImageDraw.Draw(img)
    cx = cy = 233

    # Dimmed Pixel-Block segmented rim matching UI v2 Home
    cols = [(52, 211, 153), (96, 165, 250), (167, 139, 250), (245, 158, 11)]
    for i, (pct, col) in enumerate(zip(rim_pcts, cols)):
        a0 = 7 + i * 90
        pixel_arc(draw, cx, cy, 214, 7, a0, a0 + 76, mix((0, 0, 0), (34, 36, 44), 0.7))
        pixel_arc(draw, cx, cy, 214, 7, a0, a0 + int(76 * pct), mix((0, 0, 0), col, 0.48))

    body, spark = CHONK[frame_key]
    px, gap = 20, 2
    x0 = cx - 6 * px + gap // 2
    y0 = cy - 5 * px - 18 + gap // 2
    bc, sc = hex_rgb(accent_hex), hex_rgb(spark_hex)
    for r in range(10):
        for c in range(12):
            bit = 1 << (11 - c)
            if body[r] & bit:
                draw.rectangle([x0 + c * px, y0 + r * px, x0 + (c + 1) * px - 1 - gap, y0 + (r + 1) * px - 1 - gap], fill=bc)
            elif spark[r] & bit:
                draw.rectangle([x0 + c * px, y0 + r * px, x0 + (c + 1) * px - 1 - gap, y0 + (r + 1) * px - 1 - gap], fill=sc)

    f_cap = load_font(20)
    bbox = draw.textbbox((0, 0), caption, font=f_cap)
    tw = bbox[2] - bbox[0]
    draw.text((cx - tw // 2, 344), caption, fill=(214, 208, 202), font=f_cap)
    return img


def mask_round_bezel(src, size=340):
    img = src.convert("RGB").resize((size, size), Image.Resampling.LANCZOS)
    # Render 2x supersampled mask for silky smooth anti-aliased round bezel
    hi = size * 2
    mask = Image.new("L", (hi, hi), 0)
    md = ImageDraw.Draw(mask)
    pad = 4
    md.ellipse([pad, pad, hi - pad, hi - pad], fill=255)
    mask = mask.resize((size, size), Image.Resampling.LANCZOS)

    out = Image.new("RGBA", (size + 12, size + 12), (0, 0, 0, 0))
    od = ImageDraw.Draw(out)
    od.ellipse([0, 0, size + 11, size + 11], fill=BEZEL_RING)
    out.paste(img, (6, 6), mask)
    return out


def make_strip(out_path, heading, tag, items):
    W, H = 1720, 500
    canvas = Image.new("RGB", (W, H), BG)
    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle([1, 1, W - 2, H - 2], radius=24, fill=BG, outline=PANEL_BORDER, width=2)

    f_head = load_font(24)
    f_tag = load_font(15)
    f_title = load_font(19)
    f_sub = load_font(14)

    draw.ellipse([36, 29, 46, 39], fill=ACCENT)
    draw.text((58, 20), heading, fill=TITLE_COL, font=f_head)
    tb = draw.textbbox((0, 0), tag, font=f_tag)
    draw.text((W - 36 - (tb[2] - tb[0]), 26), tag, fill=SUB_COL, font=f_tag)

    dial_sz = 336
    gap = (W - 4 * (dial_sz + 12)) // 5
    y_dial = 68

    for idx, (img, title, sub) in enumerate(items):
        x = gap + idx * (dial_sz + 12 + gap)
        bezel = mask_round_bezel(img, dial_sz)
        canvas.paste(bezel, (x, y_dial), bezel)
        cx = x + (dial_sz + 12) // 2

        tb1 = draw.textbbox((0, 0), title, font=f_title)
        draw.text((cx - (tb1[2] - tb1[0]) // 2, y_dial + dial_sz + 24), title, fill=TITLE_COL, font=f_title)
        tb2 = draw.textbbox((0, 0), sub, font=f_sub)
        draw.text((cx - (tb2[2] - tb2[0]) // 2, y_dial + dial_sz + 50), sub, fill=SUB_COL, font=f_sub)

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    canvas.save(out_path, "PNG", optimize=True)
    print("wrote", out_path, os.path.getsize(out_path), "bytes")


def main():
    sim_dir = sys.argv[1] if len(sys.argv) > 1 else "/tmp/homebot-sim"
    out_dir = sys.argv[2] if len(sys.argv) > 2 else "assets"

    def sim(name):
        return Image.open(os.path.join(sim_dir, name))

    make_strip(
        os.path.join(out_dir, "strip-1-core.png"),
        "Core Pixel-Block UI",
        "466x466 ROUND AMOLED · LVGL 8.4",
        [
            (render_profile_dial("idle_0", "#e07a5f", "#ffd166", "All good · CPU 28%", [0.28, 0.58, 0.49, 0.25]), "Home · Avatar-First",  "Dim rim + smart caption"),
            (sim("p4_stats_crosshair.png"), "Stats-Up · Crosshair", "Tap center or edge"),
            (sim("p1_room.png"),           "Room · Quadrant Arcs", "Swipe right from Home"),
            (sim("p3_action_wheel.png"),   "Action Wheel · 1-Thumb", "Swipe down from Home"),
        ],
    )

    make_strip(
        os.path.join(out_dir, "strip-2-agents-media.png"),
        "AI Crew, Media & Cinema Mode",
        "CLAUDE CODE + GEMINI + SPOTIFY + CINEMA",
        [
            (sim("p2_crew.png"),          "Crew · Claude + Gemini", "Swipe up · Dual quota arcs"),
            (sim("p5_music_pixel.png"),   "Media · Pixel Volume",   "Swipe left · Square knob"),
            (sim("m0_movie_playing.png"), "Movie Mode · Playing",   "Amber cat + pixel reel"),
            (sim("m1_movie_paused.png"),  "Movie Mode · Paused",    "Auto-loafs asleep"),
        ],
    )

    make_strip(
        os.path.join(out_dir, "strip-3-alerts-seek.png"),
        "Live Seek, Pop-In Alerts & States",
        "REAL-TIME HOOKS + TELEMETRY",
        [
            (sim("m3_movie_seek.png"),  "Movie Seek · Drag Reel", "Guard prevents stray taps"),
            (sim("p0_chonk_popin.png"), "Pop-In Alert · Waiting", "Top-layer instant toast"),
            (render_profile_dial("error", "#f97316", "#ef4444", "Hot · CPU 96%", [0.96, 0.89, 0.49, 0.92]), "Thermal Alert · Hot", "CPU >= 92% crimson rim"),
            (sim("m2_episode_end.png"), "Episode End · Next Up",  "Auto-shows Next chip"),
        ],
    )

    make_strip(
        os.path.join(out_dir, "strip-4-profiles.png"),
        "Stepped Chonk Cat Context Profiles",
        "12x10 BITMASK STENCILS · 640 B FLASH",
        [
            (render_profile_dial("music",  "#5fd4e6", "#a5f3fc", "Midnight City · M83",    [0.26, 0.58, 0.49, 0.25]), "Music / Spotify", "Live track groove bob"),
            (render_profile_dial("work_1", "#34d399", "#ffd166", "homebot-bot · 2 agents", [0.46, 0.71, 0.49, 0.35]), "Coding / Focus",  "Cursor · Xcode · Terminal"),
            (render_profile_dial("wait_0", "#f59e0b", "#fde68a", "Input · homebot-bot",    [0.32, 0.65, 0.49, 0.30]), "Claude Waiting",  "Pinned amber alert"),
            (render_profile_dial("sleep",  "#818cf8", "#c7d2fe", "Quiet night · Air 12",   [0.14, 0.48, 0.49, 0.20]), "Night / Sleep",   "Calm loaf · dimmed OLED"),
        ],
    )


if __name__ == "__main__":
    main()
