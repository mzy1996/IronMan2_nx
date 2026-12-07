import struct
import sys

sys.path.insert(0, 'tools')
from dis import parse  # noqa: E402

d, segs, sects, symtab = parse('data/103/IronMan2')
b = open('data/103vita/binds.bin', 'rb').read()
names = {}
i = 0
while i < len(b):
    vm, addend = struct.unpack_from('<II', b, i)
    end = b.index(b'\0', i + 9)
    names[vm] = b[i + 9:end].decode('latin1')
    i = end + 1


def r32(va):
    for s in segs:
        if s['vmaddr'] <= va < s['vmaddr'] + s['filesize']:
            return struct.unpack_from('<I', d, s['fileoff'] + va - s['vmaddr'])[0]
    return None


for a in (int(x, 0) for x in sys.argv[1:]):
    slot = r32(a)
    print(f'{a:#08x}: slot={slot:#08x} {names.get(slot, "(sin bind)")}')
