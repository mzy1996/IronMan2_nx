"""Genera el icono del .nro (256x256 JPEG) a partir del iTunesArtwork del IPA.

Uso:
    python -I nx/tools/make_icon.py <ruta al iTunesArtwork o al .app> [salida]

Ejemplo:
    python -I nx/tools/make_icon.py extract_103/iTunesArtwork nx/ironman2.jpg

El resultado no se versiona: es arte del juego (Marvel/Gameloft) y el repositorio no incluye material
derivado del IPA.  El Makefile solo pasa --icon si el fichero existe, asi que un clon limpio compila
igual, sin icono propio.
"""
import os
import sys

try:
    from PIL import Image
except ImportError:
    sys.exit("Hace falta Pillow (PIL) para generar el icono")


def find_source(path):
    """Acepta el iTunesArtwork o un .app y devuelve el mejor icono disponible."""
    if os.path.isdir(path):
        for name in ("iTunesArtwork", "iTunesArtwork@2x",
                     "Icon-72@2x.png", "Icon@2x.png", "Icon-60@2x.png", "Icon.png"):
            cand = os.path.join(path, name)
            if os.path.isfile(cand):
                return cand
        return None
    return path if os.path.isfile(path) else None


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src = find_source(sys.argv[1])
    if not src:
        sys.exit(f"No encuentro el icono en {sys.argv[1]}")
    out = sys.argv[2] if len(sys.argv) > 2 else "ironman2.jpg"

    im = Image.open(src)
    if im.mode != "RGB":
        im = im.convert("RGB")
    if im.size != (256, 256):
        im = im.resize((256, 256), Image.LANCZOS)
    im.save(out, "JPEG", quality=92)
    print(f"{out}: 256x256 JPEG desde {src} ({im.size[0]}x{im.size[1]}, {os.path.getsize(out)} bytes)")


if __name__ == "__main__":
    main()
