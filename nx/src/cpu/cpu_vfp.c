// VFPv2 (cp10/cp11) for the guest, including the short-vector mode (FPSCR.LEN/STRIDE) that the Vita
// port had to rewrite to NEON: an interpreter can run the original ARMv6 vector code, so the game
// image stays byte-identical to the IPA.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../host/nx_log.h"
#include "cpu_arm.h"

static inline uint32_t sbits(Cpu *c, int n) { return c->s[n & 31]; }
static void reg_trace(Cpu *c, int n, uint32_t bits);   // definida abajo

static inline void set_s(Cpu *c, int n, uint32_t v) {
    reg_trace(c, n & 31, v);   // captura TODAS las escrituras, incluidas las cargas vldr/vldm
    c->s[n & 31] = v;
}

static inline float sget(Cpu *c, int n) { float f; uint32_t b = sbits(c, n); memcpy(&f, &b, 4); return f; }
// NX_REG_TRACE=<n>: registra cada escritura al registro single n (pc + valor), para encontrar la
// instruccion que introduce un valor corrupto en un calculo.
static void reg_trace(Cpu *c, int n, uint32_t bits) {
    static int want = -2;
    if (want == -2) {
        const char *e = getenv("NX_REG_TRACE");
        want = e ? atoi(e) : -1;
    }
    if (want < 0 || n != want) return;
    static int budget = 400;
    if (budget-- <= 0) return;
    nx_logf("[REG] s%d <- %08X pc=%08X lr=%08X", n, bits, c->last_pc, c->r[14]);
}

static inline void sput(Cpu *c, int n, float f) {
    uint32_t b;
    memcpy(&b, &f, 4);
    set_s(c, n, b);
}

static inline double dget(Cpu *c, int d) {
    uint64_t b = (uint64_t)sbits(c, d * 2) | ((uint64_t)sbits(c, d * 2 + 1) << 32);
    double v;
    memcpy(&v, &b, 8);
    return v;
}
static inline void dput(Cpu *c, int d, double v) {
    uint64_t b;
    memcpy(&b, &v, 8);
    set_s(c, d * 2, (uint32_t)b);
    set_s(c, d * 2 + 1, (uint32_t)(b >> 32));
}

// The 4-bit register fields hold the double-register number; for single precision the low bit of the
// s index comes from the D / N / M bits.
static inline int vd_d(uint32_t i) { return ((i >> 12) & 0xF) | (((i >> 22) & 1) << 4); }
static inline int vn_d(uint32_t i) { return ((i >> 16) & 0xF) | (((i >> 7) & 1) << 4); }
static inline int vm_d(uint32_t i) { return (i & 0xF) | (((i >> 5) & 1) << 4); }
static inline int vd_s(uint32_t i) { return (((i >> 12) & 0xF) << 1) | ((i >> 22) & 1); }
static inline int vn_s(uint32_t i) { return (((i >> 16) & 0xF) << 1) | ((i >> 7) & 1); }
static inline int vm_s(uint32_t i) { return ((i & 0xF) << 1) | ((i >> 5) & 1); }

// Diagnostico (NX_NAN_TRACE=1): registra el primer punto donde una operacion VFP produce NaN a partir
// de entradas que no lo eran.  Es la forma de encontrar quien envenena un calculo del juego.
static void vfp_nan_check(Cpu *c, const char *op, double a, double b, double r) {
    static int budget = -1;
    if (budget < 0) budget = getenv("NX_NAN_TRACE") ? 12 : 0;
    // inf tambien: un 0/0 o una division por cero envenena el resto del calculo
    int is_nan = (r != r), is_inf = (!is_nan && (r > 1e308 || r < -1e308));
    if (budget <= 0 || (!is_nan && !is_inf)) return;
    if ((a != a || a > 1e308 || a < -1e308) && (b != b || b > 1e308 || b < -1e308)) return; // ya venian mal
    budget--;
    nx_logf("[NAN] %s a=%g b=%g r=%g pc=0x%08X lr=0x%08X fpscr=0x%08X", op, a, b, r, c->last_pc, c->r[14],
            c->fpscr);
    if (getenv("NX_NAN_RING")) nx_ring_dump("NaN");
}
static void fpscr_set_nz(Cpu *c, int n, int z) {
    c->fpscr = (c->fpscr & ~(FPSCR_N | FPSCR_Z)) | (n ? FPSCR_N : 0) | (z ? FPSCR_Z : 0);
}

// VFP comparisons (VCMP/VCMPE) set all four flags: N = less than, Z = equal, C = greater-or-equal or
// unordered, V = unordered.  Only setting N/Z leaves C/V stale, and then conditions like `ble`
// (Z==1 or N!=V) or `bgt` (Z==0 and N==V) can keep a loop running forever - that is exactly what made
// bg_runloop() never return once a float op had left V set.
static void fpscr_set_cmp(Cpu *c, double a, double b) {
    int unordered = (a != a) || (b != b);
    int less = !unordered && (a < b);
    int eq = !unordered && (a == b);
    int greater = !unordered && (a > b);
    c->fpscr = (c->fpscr & ~(FPSCR_N | FPSCR_Z | FPSCR_C | FPSCR_V)) | (less ? FPSCR_N : 0) |
               (eq ? FPSCR_Z : 0) | ((greater || unordered) ? FPSCR_C : 0) | (unordered ? FPSCR_V : 0);
}

static int32_t vfp_to_i32(double d, uint32_t mode, int is_signed, int *inexact) {
    double r;
    if (mode == 0) r = nearbyint(d);
    else if (mode == 1) r = ceil(d);
    else if (mode == 2) r = floor(d);
    else r = trunc(d);
    *inexact = (r != d);
    if (is_signed) {
        if (r > 2147483647.0) return 0x7FFFFFFF;
        if (r < -2147483648.0) return (int32_t)0x80000000;
        return (int32_t)r;
    }
    if (r < 0) return 0;
    if (r > 4294967295.0) return (int32_t)0xFFFFFFFF;
    return (int32_t)(uint32_t)r;
}

// Conversions mix precision, so they run before the single/double split.
static int vfp_convert(Cpu *c, uint32_t insn, uint32_t opc2, uint32_t opc3, uint32_t sz) {
    int vds = vd_s(insn), vms = vm_s(insn), vdd = vd_d(insn), vmd = vm_d(insn);
    switch (opc2) {
    case 0x7: // VCVT.f64.f32 / VCVT.f32.f64
        if (opc3 != 3) return 0;
        if (sz == 0) dput(c, vdd, (double)sget(c, vms));
        else sput(c, vds, (float)dget(c, vmd));
        return 1;
    case 0x8: { // integer -> float; bit7 selects a signed source
        int is_s = (insn >> 7) & 1;
        double v = is_s ? (double)(int32_t)sbits(c, vms) : (double)(uint32_t)sbits(c, vms);
        if (sz == 0) sput(c, vds, (float)v);
        else dput(c, vdd, v);
        return 1;
    }
    case 0xC: case 0xD: { // float -> integer; destination is always single
        int is_s = (opc2 == 0xD);
        uint32_t mode = ((insn >> 7) & 1) ? 3u : 0u; // bit7=1: round towards zero (C cast), 0: FPSCR mode
        int inexact = 0;
        double src = sz ? dget(c, vmd) : (double)sget(c, vms);
        int32_t iv = vfp_to_i32(src, mode, is_s, &inexact);
        set_s(c, vds, (uint32_t)iv);
        if (inexact) c->fpscr |= FPSCR_IXC;
        return 1;
    }
    default:
        return 0;
    }
}

// One VFP data-processing operation, scalar (no vector mode).
static void vfp_op_scalar(Cpu *c, uint32_t insn, uint32_t opc1, uint32_t opc2, uint32_t opc3, uint32_t sz) {
    // In dyadic VFP operations bit 7 is N (Vn high bit) and bit 6 selects add/subtract.
    uint32_t sub = (insn >> 6) & 1;
    if (sz) {
        int vd = vd_d(insn), vn = vn_d(insn), vm = vm_d(insn);
        double a = dget(c, vn), b = dget(c, vm), r = 0;
        switch (opc1) {
        case 0x0: r = sub ? dget(c, vd) - a * b : dget(c, vd) + a * b; break;
        case 0x1: r = sub ? -(dget(c, vd) + a * b) : -(dget(c, vd) - a * b); break;
        case 0x2: r = sub ? -(a * b) : a * b; break;
        case 0x3: r = sub ? a - b : a + b; break;
        case 4: r = a / b; break;
        case 5: r = sub ? -(dget(c, vd) + a * b) : -(dget(c, vd) - a * b); break;
        case 7:
            switch (opc2) {
            case 0x0: dput(c, vd, b); return;
            case 0x1:
                if (opc3 == 1) { dput(c, vd, -b); return; }
                dput(c, vd, sqrt(b));
                return;
            case 0x4: case 0x5: {
                // VCMP/VCMPE: los operandos son Vd (primer registro) y Vm, no Vn.
                double x = (opc2 == 0x5) ? 0.0 : b;
                fpscr_set_cmp(c, dget(c, vd), x);
                return;
            }
            case 0x7: { // VMOV.f64 immediate
                if (opc3 != 0) return;
                uint32_t imm8 = (((insn >> 16) & 0xF) << 4) | (insn & 0xF);
                uint32_t b7 = (imm8 >> 7) & 1, c6 = (imm8 >> 6) & 1;
                uint64_t v = ((uint64_t)b7 << 63) | ((uint64_t)(!c6) << 62) |
                             ((uint64_t)(c6 ? 0xFF : 0) << 54) | ((uint64_t)(imm8 & 0x3F) << 48);
                double dd;
                memcpy(&dd, &v, 8);
                dput(c, vd, dd);
                return;
            }
            default: return;
            }
            break;
        default: return;
        }
        vfp_nan_check(c, "f64", a, b, r);
        dput(c, vd, r);
        return;
    }
    int vd = vd_s(insn), vn = vn_s(insn), vm = vm_s(insn);
    float a = sget(c, vn), b = sget(c, vm), r = 0;
    switch (opc1) {
    case 0x0: r = sub ? sget(c, vd) - a * b : sget(c, vd) + a * b; break;
    case 0x1: r = sub ? -(sget(c, vd) + a * b) : -(sget(c, vd) - a * b); break;
    case 0x2: r = sub ? -(a * b) : a * b; break;
    case 0x3: r = sub ? a - b : a + b; break;
    case 4: r = a / b; break;
    case 5: r = sub ? -(sget(c, vd) + a * b) : -(sget(c, vd) - a * b); break;
    case 7:
        switch (opc2) {
        case 0x0: sput(c, vd, b); return;
        case 0x1:
            if (opc3 == 1) { sput(c, vd, -b); return; }
            sput(c, vd, sqrtf(b));
            return;
        case 0x4: case 0x5: {
            // VCMP/VCMPE (single): operandos Vd y Vm.
            float x = (opc2 == 0x5) ? 0.0f : b;
            fpscr_set_cmp(c, (double)sget(c, vd), (double)x);
            return;
        }
        case 0x7: { // VMOV.f32 immediate
            if (opc3 != 0) return;
            uint32_t imm8 = (((insn >> 16) & 0xF) << 4) | (insn & 0xF);
            uint32_t b7 = (imm8 >> 7) & 1, c6 = (imm8 >> 6) & 1;
            uint32_t v = (b7 << 31) | (((c6 ? 0u : 1u)) << 30) | ((c6 ? 0x1Fu : 0u) << 25) |
                         ((imm8 & 0x3F) << 19);
            set_s(c, vd, v);
            return;
        }
        default: return;
        }
        break;
    default: return;
    }
    vfp_nan_check(c, "f32", (double)a, (double)b, (double)r);
    sput(c, vd, r);
}

// ------------------------------------------------------------------ data processing (CDP)
void nx_vfp_cdp(Cpu *c, uint32_t insn) {
    // bit 22 is the Vd high bit (D), not part of the opcode
    uint32_t opc1 = (((insn >> 23) & 1) << 2) | (((insn >> 21) & 1) << 1) | ((insn >> 20) & 1);
    uint32_t opc2 = (insn >> 16) & 0xF;
    uint32_t sz = (insn >> 8) & 1, opc3 = (insn >> 6) & 3;
    if (opc1 == 7 && vfp_convert(c, insn, opc2, opc3, sz)) return;

    // Short-vector mode: FPSCR.LEN != 0 and STRIDE 1/2, single precision only.  Re-issue the same
    // operation per element with LEN cleared.
    int vector_ok = (sz == 0) &&
                    (opc1 <= 3 || opc1 == 4 || opc1 == 5 ||
                     (opc1 == 7 && (opc2 == 0x0 || opc2 == 0x1 || opc2 == 0x4 || opc2 == 0x5)));
    if (vector_ok && (c->fpscr & FPSCR_LEN)) {
        int stride = (((c->fpscr >> 20) & 3) == 1) ? 2 : 1;
        int n = (int)((c->fpscr >> 16) & 7) + 1;
        int vd = vd_s(insn), vn = vn_s(insn), vm = vm_s(insn);
        { static int d; if (d < 6 && getenv("NX_SV")) { d++; nx_logf("[SV] fpscr=%08X n=%d stride=%d insn=%08X", c->fpscr, n, stride, insn); } }
        uint32_t saved = c->fpscr;
        c->fpscr &= ~FPSCR_LEN;
        for (int i = 0; i < n; i++) {
            int d = vd + i * stride, a = vn + i * stride, b = vm + i * stride;
            uint32_t ni = insn;
            ni = (ni & ~0x0000F000u) | ((uint32_t)((d >> 1) & 0xF) << 12);
            ni = (ni & ~(1u << 22)) | ((uint32_t)(d & 1) << 22);
            ni = (ni & ~0x000F0000u) | ((uint32_t)((a >> 1) & 0xF) << 16);
            ni = (ni & ~(1u << 7)) | ((uint32_t)(a & 1) << 7);
            ni = (ni & ~0x0000000Fu) | ((uint32_t)((b >> 1) & 0xF));
            ni = (ni & ~(1u << 5)) | ((uint32_t)(b & 1) << 5);
            { static int g; if (g < 40 && getenv("NX_SV2")) { g++; nx_logf("[SV2] i=%d d=s%d a=s%d b=s%d va=%g vb=%g vd=%g", i, d, a, b, (double)sget(c, a), (double)sget(c, b), (double)sget(c, d)); } }
            vfp_op_scalar(c, ni, opc1, opc2, opc3, sz);
        }
        c->fpscr = saved;
        return;
    }
    vfp_op_scalar(c, insn, opc1, opc2, opc3, sz);
}

// ------------------------------------------------------------------ MCR / MRC (cp10)
int nx_vfp_mcr_mrc(Cpu *c, uint32_t insn, int is_read) {
    uint32_t opc1 = (insn >> 21) & 7, crn = (insn >> 16) & 0xF, rt = (insn >> 12) & 0xF;
    if (opc1 == 7) {
        if (is_read) {
            uint32_t v = 0;
            switch (crn) {
            case 0: v = c->fpsid; break;
            case 1: v = c->fpscr; break;
            case 6: v = 0x00110000; break; // MVFR0
            case 7: v = 0x00000000; break; // MVFR1
            case 8: v = c->fpexc; break;
            default: v = 0; break;
            }
            if (rt == 15) {
                uint32_t f = c->fpscr;
                c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V)) |
                          ((f & FPSCR_N) ? CPSR_N : 0) | ((f & FPSCR_Z) ? CPSR_Z : 0) |
                          ((f & FPSCR_C) ? CPSR_C : 0) | ((f & FPSCR_V) ? CPSR_V : 0);
            } else {
                c->r[rt] = v;
            }
        } else {
            uint32_t v = c->r[rt];
            switch (crn) {
            case 1: c->fpscr = v; break;
            case 8: c->fpexc = v; break;
            default: break;
            }
        }
        return 1;
    }
    if (opc1 != 0) return 0;
    // VMOV entre un registro ARM y uno *single*: el registro es (Vn << 1) | N, con N = bit 7
    // (`vmov s12, r0` = 0xEE060A10 -> Vn=6, N=0 -> s12). Usar Vn a secas escribia s6.
    {
        int vs = (int)((crn << 1) | ((insn >> 7) & 1));
        if (is_read) c->r[rt] = sbits(c, vs);
        else set_s(c, vs, c->r[rt]);
    }
    return 1;
}

// ------------------------------------------------------------------ load/store (cp10/cp11)
int nx_vfp_ldst(Cpu *c, uint32_t insn) {
    uint32_t p = (insn >> 24) & 1, u = (insn >> 23) & 1, d = (insn >> 22) & 1, w = (insn >> 21) & 1;
    uint32_t l = (insn >> 20) & 1, rn = (insn >> 16) & 0xF, vdf = (insn >> 12) & 0xF;
    uint32_t sz = (insn >> 8) & 1, imm8 = insn & 0xFF;
    int vd = (int)(sz ? ((d << 4) | vdf) : ((vdf << 1) | d));
    int step = sz ? 8 : 4;

    if ((insn & 0x0FE00000) == 0x0C400000) { // MCRR / MRRC: VMOV entre dos registros ARM y un double
        uint32_t rt = (insn >> 12) & 0xF, rt2 = (insn >> 16) & 0xF, op = (insn >> 20) & 1;
        // El registro D es Vm: bits 3-0 + bit 5 como bit alto (NO los bits 15-12, que son Rt).
        int vm = (int)((insn & 0xF) | (((insn >> 5) & 1) << 4));
        if (op) { // MRRC: VFP -> r[rt]:r[rt2]
            uint64_t v = ((uint64_t)sbits(c, vm * 2) | ((uint64_t)sbits(c, vm * 2 + 1) << 32));
            c->r[rt] = (uint32_t)v;
            c->r[rt2] = (uint32_t)(v >> 32);
        } else { // MCRR: r[rt]:r[rt2] -> VFP (¡no leer los registros VFP, seria una no-op!)
            uint64_t v = ((uint64_t)c->r[rt2] << 32) | c->r[rt];
            set_s(c, vm * 2, (uint32_t)v);
            set_s(c, vm * 2 + 1, (uint32_t)(v >> 32));
        }
        return 1;
    }

    uint32_t base = (rn == 15) ? ((c->last_pc + 8) & ~3u) : c->r[rn];
    int nregs = 1;
    uint32_t start = base;
    // VLDR/VSTR (un solo registro) vs VLDM/VSTM (lista).  El discriminante es W (bit 21), NO el bit U:
    //   P=1, W=0            -> VLDR/VSTR, un registro, offset = +/-imm8*4 (signo del bit U)
    //   P=0                 -> VLDM/VSTM IA/DA (W solo indica writeback)
    //   P=1, W=1            -> VLDM/VSTM DB/IB
    // Con el criterio anterior (`p && !u`) un `vldr d7,[pc,#-932]` (P=1 U=0 W=0) entraba por la rama de
    // VLDM decrement-before con nregs = imm8/2 = 116 doubles, y sobrescribia s14..s244: praticamente
    // todo el banco VFP.  Ese era el origen de los flotantes basura y de los NaN.
    int is_single = (p && !w);
    if (is_single) {
        nregs = 1;
        start = u ? base + imm8 * 4 : base - imm8 * 4;
    } else {
        nregs = (int)(imm8 / (sz ? 2 : 1));
        if (!p && u) start = base;                            // IA
        else if (p && u) start = base + (uint32_t)step;        // IB
        else if (!p && !u) start = base - (uint32_t)(step * (nregs - 1)); // DA
        else start = base - (uint32_t)(step * nregs);          // DB
    }
    if (nregs <= 0) nregs = 1;
    if (nregs > 32) nregs = 32; // nunca mas registros de los que hay

    { static int g; if (g < 400 && getenv("NX_SV3") && rn != 15) { g++; nx_logf("[SV3] l=%u p=%u u=%u w=%u sz=%u imm8=%u nregs=%d vd=%d base=%08X start=%08X", l, p, u, w, sz, imm8, nregs, vd, base, start); } }
    if (l) {
        for (int i = 0; i < nregs; i++) {
            uint32_t a = start + (uint32_t)(step * i);
            if (sz) {
                uint64_t v = cpu_ld64(c, a);
                if (c->stopped) return 1;
                set_s(c, (vd + i) * 2, (uint32_t)v);
                set_s(c, (vd + i) * 2 + 1, (uint32_t)(v >> 32));
            } else {
                uint32_t v = cpu_ld32(c, a);
                if (c->stopped) return 1;
                set_s(c, vd + i, v);
            }
        }
    } else {
        for (int i = 0; i < nregs; i++) {
            uint32_t a = start + (uint32_t)(step * i);
            if (sz) cpu_st64(c, a, ((uint64_t)sbits(c, (vd + i) * 2) | ((uint64_t)sbits(c, (vd + i) * 2 + 1) << 32)));
            else cpu_st32(c, a, sbits(c, vd + i));
            if (c->stopped) return 1;
        }
    }
    if (w && rn != 15) {
        uint32_t delta = (uint32_t)(step * nregs);
        c->r[rn] = u ? base + delta : base - delta;
    }
    return 1;
}
