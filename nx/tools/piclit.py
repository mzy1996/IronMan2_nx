"""Resuelve los selectores/literales PIC de un rango de funcion del Mach-O.

Uso: python -I nx/tools/piclit.py 0x51474 0x514b0

Para cada palabra del pool: valor -> direccion (no se puede saber el pc exacto, se prueban los
consumidores tipicos) y, si la palabra apunta a un selref, imprime el selector.
"""
import struct
import sys

sys.path.insert(0, __file__.rsplit('/', 1)[0].rsplit('\\', 1)[0] + '/tools')
from dis import parse  # noqa: E402

d, segs, sects, symtab = parse('data/103/IronMan2')


def r32(va):
    for s in segs:
        if s['vmaddr'] <= va < s['vmaddr'] + s['filesize']:
            return struct.unpack_from('<I', d, s['fileoff'] + va - s['vmaddr'])[0]
    return None


def cstr(va):
    for s in segs:
        if s['vmaddr'] <= va < s['vmaddr'] + s['filesize']:
            o = s['fileoff'] + va - s['vmaddr']
            return d[o:d.index(b'\0', o)][:48].decode('latin1')
    return '?'


a = int(sys.argv[1], 0)
b = int(sys.argv[2], 0)
# el pool suele empezar en un limite de 4 al final de la funcion; probamos los pc consumidores
for lit in range(a, b, 4):
    v = r32(lit)
    if v is None:
        continue
    for consumer in (lit - 8, lit - 4):
        if consumer < 0:
            continue
        t = (consumer + 8 + v) & 0xFFFFFFFF
        val = r32(t)
        # selref: apunta a una cadena
        s = cstr(val) if val is not None else '?'
        if val is not None and 0x4A0000 <= val < 0x4C3000 and all(32 <= ord(ch) < 127 for ch in s):
            print(f'pool {lit:#08x} = {v:#08x} -> {t:#08x} -> selref -> "{s}"  (consumidor {consumer:#08x})')
            break
