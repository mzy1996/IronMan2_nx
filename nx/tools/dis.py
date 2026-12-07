#!/usr/bin/env python3
"""Desensambla una funcion del Mach-O del juego (ARMv6) con objdump y anota los BL.

Uso:
  python -I nx/tools/dis.py <simbolo|0xADDR> [--len N] [--no-annot]

Las direcciones son de imagen (0x000000.., las mismas que usa annotate.py); usa `sym.py game`
para traducir 0x98xxxxxx. Los destinos de BL se resuelven contra la tabla de simbolos que el
binario trae (no esta strip).
"""
import bisect
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__).replace('\\', '/'))
MACHO = os.path.join(os.path.dirname(HERE), 'data', '103', 'IronMan2')
OBJDUMP = r'C:/devkitPro\devkitARM\bin\arm-none-eabi-objdump.exe'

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
            segs.append(dict(name=name, vmaddr=vmaddr, vmsize=vmsize,
                             fileoff=fileoff, filesize=filesize))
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
    want = sys.argv[1]
    d, segs, sects, symtab = parse(MACHO)
    syms = load_syms(d, symtab)
    values = [v for v, _ in syms]
    by_name = {n: v for v, n in syms}
    text = next(s for s in sects if s['name'] == '__text')

    if want.startswith('0x') or want.startswith('0X'):
        start = int(want, 16)
    else:
        if want not in by_name:
            hits = [n for n in by_name if want in n][:20]
            sys.exit('simbolo no encontrado; candidatos: ' + ', '.join(hits))
        start = by_name[want]
    i = bisect.bisect_right(values, start) - 1
    if i < 0:
        sys.exit('direccion fuera de la tabla de simbolos')
    print(f'; {syms[i][1]}+{start - syms[i][0]:#x} @ {start:#08x}')

    length = None
    if '--len' in sys.argv:
        length = int(sys.argv[sys.argv.index('--len') + 1], 0)
    if length is None:
        nxt = next((v for v in values if v > start), text['addr'] + text['size'])
        length = nxt - start
    length = (length + 3) & ~3
    if start < text['addr'] or start + length > text['addr'] + text['size']:
        print(f'; AVISO: rango fuera de __text ({start:#x}+{length:#x})')

    off = text['offset'] + (start - text['addr'])
    raw = d[off:off + length]
    annotate = '--no-annot' not in sys.argv
    with tempfile.NamedTemporaryFile(suffix='.bin', delete=False) as f:
        f.write(raw)
        tmp = f.name
    try:
        out = subprocess.run([OBJDUMP, '-D', '-b', 'binary', '-m', 'armv6', '-M', 'reg-names-std',
                              f'--adjust-vma={start:#x}', tmp],
                             capture_output=True, text=True).stdout
    finally:
        os.unlink(tmp)
    for line in out.splitlines():
        if line.startswith(' ') and '\t' in line and annotate:
            m = re.match(r'\s*([0-9a-f]+):\s+\S+\s+(bl|blx|b|ldr)\s+(0x[0-9a-f]+)', line)
            if m:
                t = int(m.group(3), 16)
                j = bisect.bisect_right(values, t) - 1
                if j >= 0:
                    line += f'   ; {syms[j][1]}+{t - syms[j][0]:#x}'
        print(line)


if __name__ == '__main__':
    main()
