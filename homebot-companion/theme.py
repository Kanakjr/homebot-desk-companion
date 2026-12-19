"""Album-art themes for the board's Music card.

When Spotify plays a new track, fetch its cover (Spotify's own CDN only), shrink it to 32x32
with macOS `sips`, and pick an accent colour from it: the most common vivid hue, lifted so it
reads on a black AMOLED. A second colour (a neighbouring hue) feeds the equalizer gradient.

    hub -> board   {"t": "theme", "accent": "#rrggbb", "accent2": "#rrggbb", "src": "spotify"}
                   {"t": "theme", "accent": null}        (back to the default cyan)

Stdlib only. Every failure (no network, odd image) just means "no theme": the card keeps cyan.
"""
import colorsys
import logging
import os
import struct
import subprocess
import tempfile
import urllib.parse
import urllib.request

log = logging.getLogger("companion.theme")

# Only Spotify's image CDN: the URL comes from the Spotify app, but never fetch anything else.
ALLOWED_HOSTS = ("i.scdn.co", "mosaic.scdn.co", "image-cdn-ak.spotifycdn.com", "image-cdn-fa.spotifycdn.com")
MAX_BYTES = 2 * 1024 * 1024


def _allowed(url):
    try:
        u = urllib.parse.urlparse(url)
    except ValueError:
        return False
    return u.scheme == "https" and u.hostname in ALLOWED_HOSTS


def _fetch(url, timeout=4.0):
    req = urllib.request.Request(url, headers={"User-Agent": "homebot-companion"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        data = r.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise ValueError("artwork too large")
    return data


def _read_bmp(path):
    """Pixels [(r, g, b)] of an uncompressed 24/32-bit BMP (what `sips -s format bmp` writes)."""
    with open(path, "rb") as f:
        d = f.read()
    if d[:2] != b"BM":
        raise ValueError("not a BMP")
    off = struct.unpack_from("<I", d, 10)[0]
    w, h = struct.unpack_from("<ii", d, 18)
    bpp = struct.unpack_from("<H", d, 28)[0]
    comp = struct.unpack_from("<I", d, 30)[0]
    if bpp not in (24, 32) or comp not in (0, 3):
        raise ValueError(f"unsupported BMP {bpp} bpp, compression {comp}")
    step = bpp // 8
    row = (w * step + 3) & ~3
    px = []
    for y in range(abs(h)):
        base = off + y * row
        for x in range(w):
            b, g, r = d[base + x * step: base + x * step + 3]
            px.append((r, g, b))
    return px


def accent_from_pixels(px):
    """(accent, accent2) as '#rrggbb', or None for a grey / black-and-white cover."""
    bins = [0.0] * 24  # 15 degree hue buckets, weighted by how vivid each pixel is
    hues = [[] for _ in range(24)]
    for r, g, b in px:
        h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
        if s < 0.25 or v < 0.2:
            continue
        k = int(h * 24) % 24
        w = s * v
        bins[k] += w
        hues[k].append(h)
    total = sum(bins)
    if total < len(px) * 0.03:  # under ~3 % vivid pixels: monochrome art, keep the default
        return None
    k = max(range(24), key=lambda i: bins[i] + 0.5 * (bins[i - 1] + bins[(i + 1) % 24]))
    hs = hues[k] or [k / 24]
    h = sum(hs) / len(hs)

    def col(hue, s, v):
        r, g, b = colorsys.hsv_to_rgb(hue % 1.0, s, v)
        return "#%02x%02x%02x" % (round(r * 255), round(g * 255), round(b * 255))

    # lift it for a black background: saturated enough to be a colour, bright enough to read
    accent = col(h, 0.70, 1.0)
    accent2 = col(h + 0.08, 0.60, 0.95)  # a neighbouring hue for the EQ gradient
    return accent, accent2


def theme_for_artwork(url):
    """The theme message for a cover URL, or None if it can't be worked out."""
    if not url or not _allowed(url):
        return None
    try:
        data = _fetch(url)
        with tempfile.TemporaryDirectory() as td:
            src, dst = os.path.join(td, "art"), os.path.join(td, "art.bmp")
            with open(src, "wb") as f:
                f.write(data)
            subprocess.run(["sips", "-s", "format", "bmp", "-z", "32", "32", src, "--out", dst],
                           capture_output=True, timeout=5, check=True)
            pair = accent_from_pixels(_read_bmp(dst))
    except Exception as e:  # network, sips, parsing: no theme this time
        log.info("artwork theme failed: %s", e)
        return None
    if not pair:
        return None
    return {"t": "theme", "accent": pair[0], "accent2": pair[1], "src": "spotify"}


DEFAULT = {"t": "theme", "accent": None}


class ThemeTracker:
    """Works out a new theme only when the cover changes; remembers the last one for new boards."""

    def __init__(self):
        self.url = None
        self.current = DEFAULT

    def update(self, spotify):
        """Returns a message to broadcast, or None when nothing changed. Blocking (run in a thread)."""
        url = (spotify or {}).get("art") or None
        if url == self.url:
            return None
        self.url = url
        msg = theme_for_artwork(url) if url else None
        msg = msg or DEFAULT
        if msg == self.current:
            return None
        self.current = msg
        return msg
