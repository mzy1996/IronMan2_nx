#!/usr/bin/env python3
"""Busca referencias directas a una direccion de imagen en el Mach-O del juego (ARMv6).

Uso: python -I nx/tools/xref.py 0x998bc [0x...] [...]

Detecta: BL/BLX inmediatos, y palabras literales (tablas de punteros a funciones, vtables) cuyo
valor sea la direccion.  Imprime la direccion que referencia y el simbolo que la contiene.
"""
import bisect
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__).replace('\\', '/'))
MACHO = os.path.join(os.path.dirname(HERE), 'data', '103', 'IronMan2')

LC_SEGMENT, LC_SYMTAB = 0x1, 0x2


def parse(path):
    d = open(path, 'rb').read()
    magic, _cpu, _sub, _f, ncmds, _sz, _fl = struct.unpack_from('<7I', d, 0)
    assert magic == 0xFEEDFACE, 'se espera Mach-O de 32 bits'
    segs, sects, symtab = [], [], None
    off = 28
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<2I', d, off)
        if cmd == LC_SEGMENT:
            name = d[off + 8:off + 24].rstrip(b'\0').decode()
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<4I', d, off + 24)
            nsects = struct.unpack_from('<I', d, off + 48)[0]
            segs.append(dict(name=name, vmaddr=vmaddr, vmsize=vmsize, fileoff=fileoff,
                             filesize=filesize))
            so = off + 56
            for _ in range(nsects):
                sn = d[so:so + 16].rstrip(b'\0').decode()
                addr, ssize, soff = struct.unpack_from('<3I', d, so + 32)
                sects.append(dict(seg=name, name=sn, addr=addr, size=ssize, offset=soff))
                so += 68
        elif cmd == LC_SYMTAB:
            symtab = struct.unpack_from('<4I', d, off + 8)
        off += size
    return d, segs, sects, symtab


def load_syms(d, symtab):
    symoff, nsyms, stroff, _ = symtab
    out = []
    for i in range(nsyms):
        strx, ntype, nsect, _nd, value = struct.unpack_from('<IBBhI', d, symoff + i * 12)
        n = d[stroff + strx:d.index(b'\0', stroff + strx)].decode('latin1')
        if ntype & 0xE0 or (ntype & 0x0E) != 0x0E or nsect == 0:
            continue
        out.append((value & ~1, n))
    out.sort()
    return out


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    targets = set(int(a, 0) for a in sys.argv[1:])
    d, segs, sects, symtab = parse(MACHO)
    syms = load_syms(d, symtab)
    values = [v for v, _ in syms]

    def symof(a):
        i = bisect.bisect_right(values, a) - 1
        return f'{syms[i][1]}+{a - syms[i][0]:#x}' if i >= 0 else '?'

    text = next(s for s in sects if s['name'] == '__text')
    for sec in sects:
        if not sec['size'] or sec['name'] in ('__text',):
            continue
        base = sec['offset']
        for i in range(sec['size'] // 4):
            w = struct.unpack_from('<I', d, base + i * 4)[0]
            if w in targets:
                secname = f"{sec['seg']}.{sec['name']}"
                print(f'literal  {secname}:{sec["addr"] + i * 4:#08x} = {w:#x}  ({symof(w)})')
    base = text['offset']
    n = text['size'] // 4
    words = struct.unpack_from(f'<{n}I', d, base)
    for i, w in enumerate(words):
        a = text['addr'] + i * 4
        if (w >> 24) & 0x0F == 0x0B:  # BL/BLX (cond != 0xF)
            off = w & 0xFFFFFF
            if off & 0x800000:
                off -= 0x1000000
            if (w >> 24) & 1:
                off = (off << 2) | ((w >> 24) & 1)
            t = (a + 8 + off * 4) & 0xFFFFFFFF
            if t in targets:
                print(f'bl       {a:#08x} -> {t:#08x}   ({symof(a)})')
    for t in targets:
        print(f'--- {t:#x} = {symof(t)}')


if __name__ == '__main__':
    main()
