"""Comprueba si el ejecutable de un .app (FAT o thin) esta encriptado (LC_ENCRYPTION_INFO. cryptid).

Uso: python -I nx/tools/check_crypt.py <ruta al ejecutable>
"""
import struct
import sys

NAMES = {6: "armv6", 7: "armv6m", 9: "armv7", 11: "armv7s", 12: "arm"}


def slices(d):
    magic = struct.unpack_from("<I", d, 0)[0]
    if magic in (0xBEBAFECA, 0xCAFEBABE):  # FAT (little o big endian en el fichero)
        n = struct.unpack_from(">I", d, 4)[0]
        for i in range(n):
            cpu, sub, off, size, _al = struct.unpack_from(">5I", d, 8 + i * 20)
            yield cpu, sub, off, size
    else:
        yield None, None, 0, len(d)


def main():
    path = sys.argv[1]
    d = open(path, "rb").read()
    print(f"{path}  ({len(d)} bytes)")
    any_enc = False
    for i, (cpu, sub, off, size) in enumerate(slices(d)):
        s = d[off:off + size]
        ft, nc = struct.unpack_from("<2I", s, 12)
        tag = f"slice {i}: cputype={cpu} ({NAMES.get(cpu, '?')}) subtype={sub} off={off} size={size}"
        print(tag)
        o, found = 28, False
        for _ in range(nc):
            cmd, csz = struct.unpack_from("<2I", s, o)
            if cmd in (0x21, 0x2C):  # LC_ENCRYPTION_INFO / _64
                co, cs, cid = struct.unpack_from("<3I", s, o + 8)
                any_enc |= bool(cid)
                print(f"    LC_ENCRYPTION_INFO cryptoff={co} cryptsize={cs} CRYPTID={cid}"
                      + ("  -> ENCRIPTADO" if cid else "  -> NO encriptado"))
                found = True
            o += csz
        if not found:
            print("    sin LC_ENCRYPTION_INFO (se asume NO encriptado)")
    print("RESULTADO:", "ENCRIPTADO" if any_enc else "NO encriptado")


if __name__ == "__main__":
    main()
