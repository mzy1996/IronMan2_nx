"""Simula, instruccion por instruccion y segun la ISA, el bloque de multiplicacion de matrices de
COpenGLESDriver::setRenderStates2DMode, y compara el resultado con M1*M2 y con lo que el juego acaba
cargando en GL."""
import struct

M1_BITS = [0x3BCCCCCD, 0x00000000, 0x00000000, 0x00000000,
           0x00000000, 0xBB888889, 0x00000000, 0x00000000,
           0x00000000, 0x00000000, 0x80000000, 0xBF800000,
           0xBF800000, 0x3F800000, 0x00000000, 0x3F800000]
M2_BITS = [0xB33BBD2E, 0x3F800000, 0x80000000, 0x00000000,
           0xBF800000, 0xB33BBD2E, 0x00000000, 0x00000000,
           0x00000000, 0x00000000, 0x3F800000, 0x00000000,
           0x43A00000, 0x00000000, 0x00000000, 0x3F800000]

OBS = [-2.73196e-10, -1.0, 0.0, 4.37114e-08,
       -0.00625, 0.00625, 0.0, 0.0,
       0.0, 319.996, 0.0, 0.0,
       1.0, 0.00625, 0.0, 0.0]


def tof(bits):
    return [struct.unpack('<f', struct.pack('<I', b))[0] for b in bits]


s = [0.0] * 32
M1 = tof(M1_BITS)
M2 = tof(M2_BITS)
out = [0.0] * 16


def vload(reg, vals):
    for i, v in enumerate(vals):
        s[reg + i] = v


def vop(dst, a, b, add):
    """LEN=3 (4 elementos), STRIDE=1: Vd[i] op= Vn[i] * Vm[i]"""
    for i in range(4):
        if add:
            s[dst + i] = s[dst + i] + s[a + i] * s[b + i]
        else:
            s[dst + i] = s[a + i] * s[b + i]


def vstore(reg, dst_off):
    for i in range(4):
        out[dst_off + i] = s[reg + i]


def block(m1, m2):
    global s, out
    s = [0.0] * 32
    out = [0.0] * 16
    p = 0  # indice de lectura de M2
    vload(8, m1)                      # 1
    vload(0, m2[0:4]); p += 4         # 2
    vop(24, 8, 0, False)              # 3
    vop(24, 12, 1, True)              # 4
    vload(4, m2[4:8]); p += 4         # 5
    vop(24, 16, 2, True)              # 6
    vop(24, 20, 3, True)              # 7
    vstore(24, 0)                     # 8
    vop(28, 8, 4, False)              # 9
    vop(28, 12, 5, True)              # 10
    vload(0, m2[8:12]); p += 4        # 11
    vop(28, 16, 6, True)              # 12
    vop(28, 20, 7, True)              # 13
    vstore(28, 4)                     # 14
    vop(24, 8, 0, False)              # 15
    vop(24, 12, 1, True)              # 16
    vload(4, m2[12:16])               # 17 (sin writeback: lr ya apunta a M2[12] tras los dos !)
    vop(24, 16, 2, True)              # 18
    vop(24, 20, 3, True)              # 19
    vstore(24, 8)                     # 20
    vop(28, 8, 4, False)              # 21
    vop(28, 12, 5, True)              # 22
    vop(28, 16, 6, True)              # 23
    vop(28, 20, 7, True)              # 24
    vstore(28, 12)                    # 25
    return out


def mul_colmajor(a, b):
    r = [0.0] * 16
    for c in range(4):
        for row in range(4):
            r[c * 4 + row] = sum(a[k * 4 + row] * b[c * 4 + k] for k in range(4))
    return r


res = block(M1, M2)
prod = mul_colmajor(M1, M2)
print('producto esperado M1*M2 (column-major):')
for r in range(4):
    print('   ', ['%12.6g' % prod[r * 4 + c] for c in range(4)])
print('resultado del bloque segun la ISA:')
for r in range(4):
    print('   ', ['%12.6g' % res[r * 4 + c] for c in range(4)])
print('cargado en GL (observado):')
for r in range(4):
    print('   ', ['%12.6g' % OBS[r * 4 + c] for c in range(4)])
print()
print('error bloque vs observado: %.6g' % sum(abs(res[i] - OBS[i]) for i in range(16)))
print('error producto vs observado: %.6g' % sum(abs(prod[i] - OBS[i]) for i in range(16)))
