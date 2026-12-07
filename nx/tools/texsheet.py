"""Convierte los texdump/*.ppm a PNG y arma una hoja de contactos con las texturas del juego."""
import glob
import os
import sys

from PIL import Image

src = sys.argv[1]
out = sys.argv[2]
os.makedirs(out, exist_ok=True)

files = sorted(glob.glob(os.path.join(src, "*.ppm")))
imgs = []
for f in files:
    im = Image.open(f).convert("RGB")
    name = os.path.splitext(os.path.basename(f))[0]
    png = os.path.join(out, name + ".png")
    im.save(png)
    imgs.append((name, im))
    print(f"{name}: {im.size}")

if not imgs:
    sys.exit("sin texturas")

# Hoja de contactos: rejilla 4 columnas, cada celda 320x320 con la textura escalada
COLS, CELL, PAD = 4, 320, 12
rows = (len(imgs) + COLS - 1) // COLS
W = COLS * CELL + (COLS + 1) * PAD
H = rows * (CELL + 34) + PAD
sheet = Image.new("RGB", (W, H), (18, 20, 26))

from PIL import ImageDraw

draw = ImageDraw.Draw(sheet)
for i, (name, im) in enumerate(imgs):
    r, c = divmod(i, COLS)
    x = PAD + c * (CELL + PAD)
    y = PAD + r * (CELL + 34)
    thumb = im.copy()
    thumb.thumbnail((CELL, CELL), Image.LANCZOS)
    sheet.paste(thumb, (x + (CELL - thumb.width) // 2, y + (CELL - thumb.height) // 2))
    draw.rectangle([x, y, x + CELL, y + CELL], outline=(60, 66, 80))
    draw.text((x + 2, y + CELL + 8), f"{i:02d}  {im.width}x{im.height}", fill=(170, 180, 200))

path = os.path.join(out, "textures_sheet.png")
sheet.save(path)
print("hoja:", path, sheet.size)
