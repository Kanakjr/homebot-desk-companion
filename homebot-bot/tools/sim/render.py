"""Turn the simulator's .rgb dumps into round-masked PNGs plus a contact sheet."""
import glob
import os
import sys
from PIL import Image, ImageDraw

W = H = 466
out_dir = sys.argv[1]
frames = sorted(glob.glob(os.path.join(out_dir, "*.rgb")))
mask = Image.new("L", (W, H), 0)
ImageDraw.Draw(mask).ellipse((0, 0, W - 1, H - 1), fill=255)

pngs = []
for f in frames:
    img = Image.frombytes("RGB", (W, H), open(f, "rb").read())
    bezel = Image.new("RGB", (W + 40, H + 40), (40, 42, 46))
    ImageDraw.Draw(bezel).ellipse((0, 0, W + 39, H + 39), fill=(18, 18, 20))
    canvas = Image.new("RGB", (W + 40, H + 40), (235, 236, 238))
    cmask = Image.new("L", (W + 40, H + 40), 0)
    ImageDraw.Draw(cmask).ellipse((0, 0, W + 39, H + 39), fill=255)
    canvas.paste(bezel, (0, 0), cmask)
    canvas.paste(img, (20, 20), mask)
    p = f[:-4] + ".png"
    canvas.save(p)
    pngs.append(canvas)

cols = 3
rows = (len(pngs) + cols - 1) // cols
sheet = Image.new("RGB", (cols * (W + 60), rows * (H + 60)), (235, 236, 238))
for i, p in enumerate(pngs):
    sheet.paste(p, ((i % cols) * (W + 60) + 10, (i // cols) * (H + 60) + 10))
sheet.save(os.path.join(out_dir, "sheet.png"))
print("sheet:", os.path.join(out_dir, "sheet.png"))
