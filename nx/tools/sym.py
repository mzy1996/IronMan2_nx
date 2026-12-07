#!/usr/bin/env python3
"""Resuelve direcciones de invitado a simbolos.

Uso:
  python -I nx/tools/sym.py game <addr|0xaddr> [...]      # direcciones 0x98xxxxxx (Mach-O del juego)
  python -I nx/tools/sym.py shim <addr|0xaddr> [...]      # direcciones 0x90xxxxxx (shim.elf, via addr2line)

El Mach-O del juego se mapea en 0x98000000 (slide = 0x98000000 - vmaddr_min), por lo que la
direccion de imagen es addr - 0x98000000. El shim.elf esta enlazado exactamente en 0x90000000.
"""
import bisect
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__).replace('\\', '/'))
ROOT = os.path.dirname(HERE)                 # nx/
MACHO = os.path.join(ROOT, 'data', '103', 'IronMan2')
SHIM = os.path.join(ROOT, 'shim', 'build', 'shim.elf')
ADDR2LINE = r'C:/devkitPro\devkitARM\bin\arm-none-eabi-addr2line.exe'

LC_SEGMENT, LC_SYMTAB, LC_DYSYMTAB = 0x1, 0x2, 0xB


def parse_macho(path):
    d = open(path, 'rb').read()
    magic, _cpu, _sub, _f, ncmds, _sz, _fl = struct.unpack_from('<7I', d, 0)
    assert magic == 0xFEEDFACE, 'se espera Mach-O de 32 bits'
    segs, symtab = [], None
    off = 28
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<2I', d, off)
        if cmd == LC_SEGMENT:
            name = d[off + 8:off + 24].rstrip(b'\0').decode()
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<4I', d, off + 24)
            segs.append(dict(name=name, vmaddr=vmaddr, vmsize=vmsize,
                             fileoff=fileoff, filesize=filesize))
        elif cmd == LC_SYMTAB:
            symtab = struct.unpack_from('<4I', d, off + 8)
        off += size
    return d, segs, symtab


def load_syms(path):
    d, segs, (symoff, nsyms, stroff, _strsize) = parse_macho(path)
    out = []
    for i in range(nsyms):
        strx, ntype, nsect, _ndesc, value = struct.unpack_from('<IBBhI', d, symoff + i * 12)
        n = d[stroff + strx:d.index(b'\0', stroff + strx)].decode('latin1')
        if ntype & 0xE0 or (ntype & 0x0E) != 0x0E or nsect == 0:
            continue
        out.append((value & ~1, n, bool(value & 1)))
    out.sort()
    return out, min(s['vmaddr'] for s in segs if s['vmsize'] and s['name'] != '__PAGEZERO')


def game(addrs):
    syms, base = load_syms(MACHO)
    values = [v for v, _, _ in syms]
    for a in addrs:
        va = a - 0x98000000
        i = bisect.bisect_right(values, va) - 1
        if i < 0:
            print(f'{a:#010x}  (fuera de la imagen)')
            continue
        v, n, thumb = syms[i]
        print(f'{a:#010x}  va={va:#08x}  {n}+{va - v:#x}  ({"thumb" if thumb else "arm"})')


def shim(addrs):
    if not os.path.exists(ADDR2LINE):
        sys.exit(f'falta {ADDR2LINE}')
    args = [ADDR2LINE, '-f', '-e', SHIM] + [hex(a) for a in addrs]
    out = subprocess.run(args, capture_output=True, text=True).stdout.splitlines()
    for i, a in enumerate(addrs):
        fn = out[2 * i] if 2 * i < len(out) else '?'
        loc = out[2 * i + 1] if 2 * i + 1 < len(out) else '?'
        print(f'{a:#010x}  {fn}  {loc}')


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ('game', 'shim'):
        sys.exit(__doc__)
    addrs = [int(x, 0) for x in sys.argv[2:]]
    (game if sys.argv[1] == 'game' else shim)(addrs)


if __name__ == '__main__':
    main()
