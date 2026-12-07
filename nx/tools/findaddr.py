"""Busca codigo que calcula una direccion de imagen (idioma PIC de Apple).

Uso: python -I nx/tools/findaddr.py 0x4f3a28 [...]

Para cada palabra w en __text, si (a+8+w) == objetivo (o (a+4+w)), imprime la instruccion y el
simbolo que la contiene. Tambien lista los stores `str rX,[pc,rY]` cercanos.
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
    targets = set(int(x, 0) for x in sys.argv[1:])
    d, segs, sects, symtab = parse(MACHO)
    syms = load_syms(d, symtab)
    values = [v for v, _ in syms]

    def symof(a):
        i = bisect.bisect_right(values, a) - 1
        return f'{syms[i][1]}+{a - syms[i][0]:#x}' if i >= 0 else '?'

    text = next(s for s in sects if s['name'] == '__text')
    n = text['size'] // 4
    words = struct.unpack_from(f'<{n}I', d, text['offset'])
    for i, w in enumerate(words):
        a = text['addr'] + i * 4
        if ((a + 8 + w) & 0xFFFFFFFF) in targets or ((a + 4 + w) & 0xFFFFFFFF) in targets:
            print(f'{a:#08x}  literal 0x{w:08x}  ({symof(a)})')


if __name__ == '__main__':
    main()
