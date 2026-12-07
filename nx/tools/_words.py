import struct
import sys

sys.path.insert(0, 'tools')
from dis import parse  # noqa: E402

d, segs, sects, symtab = parse('data/103/IronMan2')


def r32(va):
    for s in segs:
        if s['vmaddr'] <= va < s['vmaddr'] + s['filesize']:
            return struct.unpack_from('<I', d, s['fileoff'] + va - s['vmaddr'])[0]
    return None


for a in (0x127ac, 0x127b8, 0x128fc, 0x12930, 0x12938):
    print(f'{a:#08x}: {r32(a):#010x}')
