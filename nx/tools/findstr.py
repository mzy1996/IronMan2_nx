#!/usr/bin/env python3
"""Busca una cadena en el Mach-O del juego y las funciones que la referencian.

Uso: python -I nx/tools/findstr.py "SoundManager constructor" [...]

Para cada ocurrencia imprime el va (direccion de imagen) y luego, mediante el idioma PIC de Apple
(`ldr rX,[pc,#n]; add rY,pc,rX`), las instrucciones que cargan esa direccion.
"""
import bisect
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__).replace('\\', '/'))
MACHO = os.path.join(os.path.dirname(HERE), 'data', '103', 'IronMan2')

sys.path.insert(0, HERE)
from dis import parse, load_syms  # noqa: E402


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    needles = [n.encode() for n in sys.argv[1:]]
    d = open(MACHO, 'rb').read()
    _, segs, sects, symtab = parse(MACHO)
    syms = load_syms(d, symtab)
    values = [v for v, _ in syms]

    def symof(a):
        i = bisect.bisect_right(values, a) - 1
        return f'{syms[i][1]}+{a - syms[i][0]:#x}' if i >= 0 else '?'

    targets = {}
    for needle in needles:
        start = 0
        while True:
            o = d.find(needle, start)
            if o < 0:
                break
            start = o + 1
            for s in segs:
                if s['fileoff'] <= o < s['fileoff'] + s['filesize']:
                    va = s['vmaddr'] + (o - s['fileoff'])
                    targets[va] = needle.decode()
                    print(f'"{needle.decode()}" en va 0x{va:08x}')

    text = next(s for s in sects if s['name'] == '__text')
    n = text['size'] // 4
    base = text['offset']
    words = struct.unpack_from(f'<{n}I', d, base)
    for i, w in enumerate(words):
        a = text['addr'] + i * 4
        for t, _txt in targets.items():
            if (a + 8 + w) & 0xFFFFFFFF == t or (a + 4 + w) & 0xFFFFFFFF == t:
                print(f'  ldr-literal en {a:#08x}  ({symof(a)})')
    # tambien punteros directos en datos (tablas)
    for s in sects:
        if s['name'] == '__text':
            continue
        for i in range(s['size'] // 4):
            w = struct.unpack_from('<I', d, s['offset'] + i * 4)[0]
            if w in targets:
                print(f'  puntero en {s["name"]}:{s["addr"] + i * 4:#08x}')


if __name__ == '__main__':
    main()
