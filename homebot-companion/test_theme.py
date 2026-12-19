import os
import struct
import tempfile
import unittest

import theme


def write_bmp(path, w, h, color_at):
    row = (w * 3 + 3) & ~3
    px = bytearray()
    for y in range(h):
        for x in range(w):
            r, g, b = color_at(x, y)
            px += bytes((b, g, r))
        px += b"\0" * (row - w * 3)
    hdr = struct.pack("<2sIHHI", b"BM", 54 + len(px), 0, 0, 54)
    info = struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(px), 2835, 2835, 0, 0)
    with open(path, "wb") as f:
        f.write(hdr + info + px)


class ThemeTest(unittest.TestCase):
    def test_vivid_red_cover(self):
        acc, acc2 = theme.accent_from_pixels([(200, 30, 40)] * 900 + [(10, 10, 10)] * 124)
        r, g, b = (int(acc[i:i + 2], 16) for i in (1, 3, 5))
        self.assertEqual(r, 255)
        self.assertLess(g, 120)
        self.assertNotEqual(acc, acc2)

    def test_grey_cover_is_default(self):
        self.assertIsNone(theme.accent_from_pixels([(128, 128, 128)] * 1024))
        self.assertIsNone(theme.accent_from_pixels([(0, 0, 0)] * 1024))

    def test_dominant_hue_wins(self):
        acc, _ = theme.accent_from_pixels([(20, 60, 220)] * 700 + [(230, 200, 20)] * 300)
        b = int(acc[5:7], 16)
        self.assertEqual(b, 255)  # blue cover -> blue accent

    def test_bmp_reader(self):
        with tempfile.TemporaryDirectory() as td:
            p = os.path.join(td, "a.bmp")
            write_bmp(p, 5, 3, lambda x, y: (x * 50, y * 80, 7))
            px = theme._read_bmp(p)
            self.assertEqual(len(px), 15)
            self.assertIn((200, 160, 7), px)

    def test_only_spotify_cdn(self):
        self.assertTrue(theme._allowed("https://i.scdn.co/image/ab67616d0000b273abc"))
        self.assertFalse(theme._allowed("http://i.scdn.co/image/x"))
        self.assertFalse(theme._allowed("https://192.168.1.2/x"))
        self.assertFalse(theme._allowed("file:///etc/passwd"))
        self.assertIsNone(theme.theme_for_artwork("https://evil.example/x.jpg"))

    def test_tracker_only_on_change(self):
        t = theme.ThemeTracker()
        self.assertIsNone(t.update(None))  # already default
        orig = theme.theme_for_artwork
        theme.theme_for_artwork = lambda url: {"t": "theme", "accent": "#ff0000", "accent2": "#ff4400", "src": "spotify"}
        try:
            m = t.update({"art": "https://i.scdn.co/image/1"})
            self.assertEqual(m["accent"], "#ff0000")
            self.assertIsNone(t.update({"art": "https://i.scdn.co/image/1"}))
            self.assertEqual(t.update(None), theme.DEFAULT)
        finally:
            theme.theme_for_artwork = orig


if __name__ == "__main__":
    unittest.main()
