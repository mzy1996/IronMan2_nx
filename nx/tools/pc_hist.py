#!/usr/bin/env python3
"""Histograma de las muestras de PC del host harness (`[PC] t=.. pc=.. lr=..`).

Uso: python -I nx/tools/pc_hist.py nx/hosttest/host_log.txt [--top N] [--thread T]

Resuelve cada PC: 0x98xxxxxx -> tabla de simbolos del Mach-O del juego; 0x90xxxxxx -> shim.elf
(addr2line).  Agrupa por hilo y por funcion.
"""
import collections
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__).replace('\\', '/'))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import sym  # noqa: E402  (rutas y tablas compartidas)

MACHO_SLIDE = 0x98000000


def main():
    log = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'hosttest', 'host_log.txt')
    top = int(sys.argv[sys.argv.index('--top') + 1]) if '--top' in sys.argv else 25
    only = sys.argv[sys.argv.index('--thread') + 1] if '--thread' in sys.argv else None

    game_syms, _ = sym.load_syms(sym.MACHO)
    gvals = [v for v, _, _ in game_syms]

    import bisect
    shim_cache = {}
    samples = collections.Counter()
    per_thread = collections.Counter()
    for line in open(log, 'r', errors='replace'):
        m = re.match(r'\[PC\] t=([0-9A-Fa-f]+) pc=([0-9A-Fa-f]+) lr=([0-9A-Fa-f]+)', line)
        if not m:
            continue
        t, pc = int(m.group(1), 16), int(m.group(2), 16)
        per_thread[t] += 1
        samples[(t, pc)] += 1

    def name(pc):
        if 0x98000000 <= pc < 0x99000000:
            va = pc - MACHO_SLIDE
            i = bisect.bisect_right(gvals, va) - 1
            if i >= 0:
                return game_syms[i][1] + (f'+{va - game_syms[i][0]:#x}' if va != game_syms[i][0] else '')
            return f'{pc:#x} (fuera)'
        if pc not in shim_cache:
            out = subprocess.run([sym.ADDR2LINE, '-f', '-e', sym.SHIM, hex(pc)],
                                 capture_output=True, text=True).stdout.splitlines()
            shim_cache[pc] = out[0] if out else '?'
        return shim_cache[pc]

    print('=== hilos (muestras) ===')
    for t, n in per_thread.most_common():
        print(f'  t={t:08X}  {n}')
    for t, _ in per_thread.most_common():
        if only and t != int(only, 0):
            continue
        print(f'\n=== hilo {t:08X}: top {top} ===')
        funcs = collections.Counter()
        addrs = collections.Counter()
        for (tt, pc), n in samples.items():
            if tt != t:
                continue
            addrs[pc] += n
            funcs[name(pc).split('+')[0]] += n
        for f, n in funcs.most_common(top):
            print(f'  {n:5d}  {f}')
        print('  --- direcciones ---')
        for pc, n in addrs.most_common(8):
            print(f'  {n:5d}  {pc:08X}  {name(pc)}')


if __name__ == '__main__':
    main()
