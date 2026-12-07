"""Busca el stub de import de un simbolo y los BL del juego que lo llaman.

Uso: python -I nx/tools/findimport.py _CFRunLoopRunInMode
"""
import struct
import sys

sys.path.insert(0, __file__.rsplit('/', 1)[0].rsplit('\\', 1)[0] + '/tools')
from dis import parse, load_syms  # noqa: E402

NAME = sys.argv[1]
d, segs, sects, symtab = parse('data/103/IronMan2')


def r32(va):
    for s in segs:
        if s['vmaddr'] <= va < s['vmaddr'] + s['filesize']:
            return struct.unpack_from('<I', d, s['fileoff'] + va - s['vmaddr'])[0]
    return None


# 1) slot del import en binds.bin
b = open('data/103vita/binds.bin', 'rb').read()
slots = []
i = 0
while i < len(b):
    vm, addend = struct.unpack_from('<II', b, i)
    end = b.index(b'\0', i + 9)
    name = b[i + 9:end].decode('latin1')
    if name == NAME:
        slots.append(vm)
    i = end + 1
print('slots:', [hex(s) for s in slots])

# 2) stub en __symbol_stub4 que carga ese slot
stub = next(s for s in sects if s['name'] == '__symbol_stub4')
for a in range(stub['addr'], stub['addr'] + stub['size'], 4):
    w = r32(a)
    if w is None:
        continue
    # ldr r12,[pc]  = e59fc000 ; el literal esta en a+8
    if (w & 0xFFFFF000) == 0xE59FC000:
        lit = r32(a + 8)
        if lit in slots:
            # ldr pc,[r12] sigue
            print(f'stub 0x{a:08x} -> slot 0x{lit:08x}')
            stubs = [a]
            # 3) BL a ese stub
            text = next(s for s in sects if s['name'] == '__text')
            words = struct.unpack_from(f'<{text["size"] // 4}I', d, text['offset'])
            for j, ww in enumerate(words):
                aa = text['addr'] + j * 4
                if (ww >> 24) & 0x0F == 0x0B:
                    off = ww & 0xFFFFFF
                    if off & 0x800000:
                        off -= 0x1000000
                    t = (aa + 8 + off * 4) & 0xFFFFFFFF
                    if t == a:
                        syms = load_syms(d, symtab)
                        import bisect
                        vals = [v for v, _ in syms]
                        k = bisect.bisect_right(vals, aa) - 1
                        print(f'  BL en 0x{aa:08x}  ({syms[k][1]}+{aa - syms[k][0]:#x})')
