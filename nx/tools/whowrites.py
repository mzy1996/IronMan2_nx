#!/usr/bin/env python3
"""Encuentra quien ESCRIBE (o lee) una direccion de imagen en el Mach-O del juego.

Uso: python -I nx/tools/whowrites.py 0x4f3a28 [0x...]

Sigue el idioma PIC de Apple dentro de __text (`ldr rX,[pc,#n]` + `add rY,pc,rX` /
`ldr rY,[pc,rX]` / `str rY,[pc,rX]`) y avisa de los accesos cuyo destino calculado coincide con la
direccion pedida.  Tambien imprime las funciones que contienen esos accesos.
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
OBJDUMP = r'C:/devkitPro/devkitARM/bin/arm-none-eabi-objdump.exe'

sys.path.insert(0, HERE)
from dis import parse, load_syms  # noqa: E402


def main():
    targets = set(int(x, 0) for x in sys.argv[1:])
    if not targets:
        sys.exit(__doc__)
    d, segs, sects, symtab = parse(MACHO)
    syms = load_syms(d, symtab)
    values = [v for v, _ in syms]
    by_name = {n: v for v, n in syms}

    def symof(a):
        i = bisect.bisect_right(values, a) - 1
        if i < 0:
            return '?'
        return syms[i][1] if syms[i][0] == a else f'{syms[i][1]}+{a - syms[i][0]:#x}'

    def r32(va):
        for s in segs:
            if s['vmaddr'] <= va < s['vmaddr'] + s['filesize']:
                return struct.unpack_from('<I', d, s['fileoff'] + va - s['vmaddr'])[0]
        return None

    text = next(s for s in sects if s['name'] == '__text')
    with tempfile.NamedTemporaryFile(suffix='.bin', delete=False) as f:
        f.write(d[text['offset']:text['offset'] + text['size']])
        tmp = f.name
    try:
        out = subprocess.run([OBJDUMP, '-D', '-b', 'binary', '-m', 'armv6', '-M', 'reg-names-std',
                              f'--adjust-vma={text["addr"]:#x}', tmp],
                             capture_output=True, text=True).stdout
    finally:
        os.unlink(tmp)

    regs = {}
    hits = 0
    for line in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S+)\s*(.*)', line)
        if not m:
            continue
        a = int(m.group(1), 16)
        op = m.group(3)
        args = m.group(4).split('@')[0].strip()

        def val_of(r):
            v = regs.get(r)
            return v[1] if v else None

        # ldr rX, [pc, #n]  -> literal
        mm = re.match(r'(r\d+|r12|sl|fp|ip|lr|sp), \[pc, #(0x[0-9a-f]+|\d+)\]', args)
        if op == 'ldr' and mm:
            lit = ((a + 8) & ~3) + int(mm.group(2), 0)
            regs[mm.group(1)] = ('imm', r32(lit))
            continue
        # ldr rX, [pc, rY]  -> *(pc + rY)
        mm = re.match(r'(r\d+|r12|sl|fp|ip|lr), \[pc, (r\d+|r12|sl|fp|ip|lr)\]', args)
        if op == 'ldr' and mm and val_of(mm.group(2)) is not None:
            t = (a + 8 + val_of(mm.group(2))) & 0xFFFFFFFF
            if t in targets:
                print(f'READ  {a:#08x}  ldr {mm.group(1)},[{t:#08x}]   en {symof(a)}')
                hits += 1
            regs[mm.group(1)] = ('mem', t)
            continue
        # str rX, [pc, rY] / str rX, [rY] / str rX, [rY, #n]
        mm = re.match(r'(r\d+|r12|sl|fp|ip|lr), \[pc, (r\d+|r12|sl|fp|ip|lr)\]', args)
        if op == 'str' and mm and val_of(mm.group(2)) is not None:
            t = (a + 8 + val_of(mm.group(2))) & 0xFFFFFFFF
            if t in targets:
                print(f'WRITE {a:#08x}  str ... -> {t:#08x}   en {symof(a)}')
                hits += 1
            continue
        mm = re.match(r'(r\d+|r12|sl|fp|ip|lr), \[(r\d+|r12|sl|fp|ip|lr)(?:, #(0x[0-9a-f]+|\d+))?\]', args)
        if op in ('str', 'strb', 'strh', 'ldr', 'ldrb', 'ldrh') and mm:
            base = val_of(mm.group(2))
            if base is not None:
                t = (base + int(mm.group(3) or '0', 0)) & 0xFFFFFFFF
                if t in targets:
                    kind = 'WRITE' if op.startswith('str') else 'READ '
                    print(f'{kind} {a:#08x}  {op} -> {t:#08x}   en {symof(a)}')
                    hits += 1
            if op.startswith('ldr'):
                regs[mm.group(1)] = ('mem', None)
            continue
        # add rX, pc, rY  -> direccion
        mm = re.match(r'(r\d+|r12|sl|fp|ip|lr), pc, (r\d+|r12|sl|fp|ip|lr)', args)
        if op == 'add' and mm and val_of(mm.group(2)) is not None:
            regs[mm.group(1)] = ('addr', (a + 8 + val_of(mm.group(2))) & 0xFFFFFFFF)
            continue
        # cualquier otra escritura a un registro lo invalida
        dst = args.split(',')[0].strip() if args else ''
        if dst:
            regs.pop(dst, None)
    print(f'--- {hits} accesos a {", ".join(hex(t) for t in targets)}')


if __name__ == '__main__':
    main()
