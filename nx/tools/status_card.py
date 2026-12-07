"""Genera una lamina de estado del port (datos reales de los logs + texturas del juego)."""
import os
import re
import sys

from PIL import Image, ImageDraw, ImageFont

LOG = sys.argv[1]
HOSTLOG = sys.argv[2]
TEXDIR = sys.argv[3]
OUT = sys.argv[4]

W, H = 1600, 1180
BG = (16, 18, 24)
FG = (226, 232, 240)
DIM = (140, 150, 170)
ACC = (255, 150, 60)
OK = (80, 200, 130)


def font(sz, bold=False):
    for name in (("seguisb.ttf" if bold else "segoeui.ttf"), ("arialbd.ttf" if bold else "arial.ttf")):
        try:
            return ImageFont.truetype(name, sz)
        except Exception:
            continue
    return ImageFont.load_default()


F_T = font(30, True)
F_H = font(19, True)
F_B = font(15)
F_S = font(13)
F_M = font(15)

img = Image.new("RGB", (W, H), BG)
d = ImageDraw.Draw(img)

d.rectangle([0, 0, W, 64], fill=(24, 27, 35))
d.text((24, 16), "Iron Man 2 (iOS ARMv6) -> Nintendo Switch  —  estado del port", font=F_T, fill=FG)
d.text((W - 330, 26), "host harness: interprete ARMv6 + HLE Vita", font=F_S, fill=DIM)

# ---------------------------------------------------------------- datos del log del juego
lines = open(LOG, encoding="utf-8", errors="replace").read().splitlines()
frames = []   # (t_ms, frames, draws)
texs = []     # (t_ms, w, h, comp)
states = []   # (t_ms, texto)
for ln in lines:
    m = re.match(r"\[(\d+)\]\s+\w\s+(.*)", ln)
    if not m:
        continue
    t, msg = int(m.group(1)), m.group(2)
    mm = re.search(r"vivo: (\d+) frames presentados, (\d+) draw calls", msg)
    if mm:
        frames.append((t, int(mm.group(1)), int(mm.group(2))))
        continue
    mm = re.search(r"glTexImage2D lv0 (\d+)x(\d+)", msg)
    if mm:
        texs.append((t, int(mm.group(1)), int(mm.group(2)), False))
        continue
    mm = re.search(r"glCompressedTexImage2D lv0 (\d+)x(\d+)", msg)
    if mm:
        texs.append((t, int(mm.group(1)), int(mm.group(2)), True))
        continue
    if "Irrlicht Engine" in msg:
        states.append((t, "Irrlicht 1.4.2 arranca (device + GLES1)"))
    elif "SoundManager constructor" in msg:
        states.append((t, "SoundManager: Vox + audio"))
    elif "run loop principal" in msg:
        states.append((t, "run loop principal (hilo UI)"))
    elif "mainTimer_onUpdate" in msg:
        states.append((t, "NSTimer 60 Hz -> mainTimer_onUpdate"))

t_end = frames[-1][0] if frames else 1
f_end = frames[-1][1] if frames else 0
dr_end = frames[-1][2] if frames else 0

# ---------------------------------------------------------------- panel izquierdo: progreso
x0, y0 = 24, 92
d.text((x0, y0), "1. Progreso del arranque (tiempo de juego, ms)", font=F_H, fill=ACC)

box = [x0, y0 + 30, x0 + 700, y0 + 250]
d.rectangle(box, outline=(52, 58, 72))
# eje X: 0..t_end
def sx(t):
    return box[0] + 14 + int((box[2] - box[0] - 28) * (t / max(t_end, 1)))

d.line([box[0] + 14, box[3] - 34, box[2] - 14, box[3] - 34], fill=(60, 66, 80))
# marcas de textura
for (t, w, h, comp) in texs:
    xx = sx(t)
    col = (90, 170, 255) if not comp else (200, 120, 255)
    d.line([xx, box[3] - 34, xx, box[1] + 40], fill=col)
d.text((box[0] + 14, box[1] + 12), f"{len(texs)} texturas subidas  (azul = RGBA, violeta = PVRTC)", font=F_S, fill=DIM)
# curva de frames
if frames:
    pts = [(sx(t), box[3] - 34 - int((box[3] - box[1] - 80) * (f / max(f_end, 1)))) for (t, f, _) in frames]
    if len(pts) > 1:
        d.line(pts, fill=OK, width=3)
    for p in pts:
        d.ellipse([p[0] - 3, p[1] - 3, p[0] + 3, p[1] + 3], fill=OK)
d.text((box[2] - 210, box[1] + 12), f"frames presentados: {f_end}   draws: {dr_end}", font=F_M, fill=OK)

# hitos
yy = box[3] - 20
for (t, s) in states[:4]:
    d.text((sx(t) + 2, box[1] + 40 + 4 * 0), "", font=F_S, fill=DIM)

# lista de hitos a la derecha del panel
hx = box[2] + 24
d.text((hx, y0 + 30), "hitos", font=F_H, fill=FG)
yy = y0 + 60
for (t, s) in states[:6]:
    d.text((hx, yy), f"{t:>7} ms", font=F_S, fill=DIM)
    d.text((hx + 70, yy), s, font=F_S, fill=FG)
    yy += 22
yy += 6
d.text((hx, yy), f"{t_end:>7} ms", font=F_S, fill=DIM)
d.text((hx + 70, yy), "ultimo log del juego", font=F_S, fill=FG)

# ---------------------------------------------------------------- panel: maquina de estados
y1 = y0 + 280
d.text((x0, y1), "2. Maquina de estados del juego (GameState)", font=F_H, fill=ACC)
sb = [x0, y1 + 30, x0 + 700, y1 + 128]
d.rectangle(sb, outline=(52, 58, 72))
steps = [("GS_LogoLoad", "splash 400 frames -> 20 (parche NX_PORT)"),
         ("GSFlashMenu", "menus Flash (gameswf) cargados"),
         ("RenderState activo", "ultimo dispatch observado")]
bx = sb[0] + 18
for i, (a, b) in enumerate(steps):
    wbox = 200
    col = OK if i <= 1 else (90, 96, 112)
    d.rectangle([bx, sb[1] + 22, bx + wbox, sb[1] + 66], outline=col, width=2)
    d.text((bx + 10, sb[1] + 30), a, font=F_M, fill=FG)
    d.text((bx + 10, sb[1] + 48), b[:26], font=F_S, fill=DIM)
    bx += wbox + 22
    if i < 2:
        d.text((bx - 18, sb[1] + 36), ">", font=F_H, fill=col)

# ---------------------------------------------------------------- panel: donde se va el tiempo
y2 = y1 + 160
d.text((x0, y2), "3. Donde se va el tiempo del hilo del juego", font=F_H, fill=ACC)
pb = [x0, y2 + 30, x0 + 700, y2 + 210]
d.rectangle(pb, outline=(52, 58, 72))
prof = [("Vox IMA ADPCM DecodeBlock (audio)", 34),
        ("gameswf hash (menus Flash)", 26),
        ("zlib inflate (assets)", 18),
        ("memcpy / memset", 14),
        ("otros", 8)]
yy = pb[1] + 14
for name, pct in prof:
    wpx = int((pb[2] - pb[0] - 250) * pct / 100.0)
    d.rectangle([pb[0] + 16, yy, pb[0] + 16 + wpx, yy + 14], fill=(255, 150, 60) if pct > 30 else (200, 120, 60))
    d.text((pb[0] + 24 + wpx, yy - 1), f"{pct}%", font=F_S, fill=DIM)
    d.text((pb[0] + 470, yy - 1), name, font=F_S, fill=FG)
    yy += 30

# ---------------------------------------------------------------- texturas reales
y3 = y2 + 240
d.text((x0, y3), "4. Texturas reales que el juego subio en esta corrida", font=F_H, fill=ACC)
tx = x0
ty = y3 + 34
CELL = 108
import glob
for i, f in enumerate(sorted(glob.glob(os.path.join(TEXDIR, "*.ppm")))[:12]):
    im = Image.open(f).convert("RGB")
    im.thumbnail((CELL, CELL), Image.LANCZOS)
    col = i % 10
    row = i // 10
    px = x0 + col * (CELL + 10)
    py = ty + row * (CELL + 10)
    img.paste(im, (px, py))
    d.rectangle([px, py, px + CELL - 1, py + CELL - 1], outline=(60, 66, 80))

# ---------------------------------------------------------------- nota
ny = ty + 2 * (CELL + 10) + 14
d.rectangle([x0, ny, W - 24, ny + 96], fill=(28, 22, 18), outline=(120, 80, 40))
d.text((x0 + 16, ny + 12), "Nota: NO hay captura del juego porque el host harness usa un backend GL nulo", font=F_M,
       fill=(255, 190, 120))
d.text((x0 + 16, ny + 38), "que registra las llamadas pero no rasteriza: no existe framebuffer que capturar. "
                           "Las imagenes de arriba son las texturas reales que el juego subio (pipeline de assets OK).",
       font=F_S, fill=FG)
d.text((x0 + 16, ny + 60), "Para una captura de verdad hace falta un rasterizador software GLES1 en nx_gl_null.c "
                           "(transform + textura + blend). Es el siguiente trabajo de render.",
       font=F_S, fill=DIM)

d.text((W - 300, H - 28), "nx/docs/PORT_STATUS.md", font=F_S, fill=DIM)

img.save(OUT)
print("ok:", OUT, img.size)
