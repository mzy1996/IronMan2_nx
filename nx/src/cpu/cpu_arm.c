// ARM state interpreter for the ARMv6 user-mode subset used by the iOS Mach-O (armv6 slices of
// Iron Man 2 1.0.3 and 1.0.5).  Thumb state lives in cpu_thumb.c, VFP in cpu_vfp.c.
//
// Conventions:
//  * c->r[15] holds the address of the instruction being executed while inside a step; the step
//    advances it to the next instruction before decoding.  PC-as-operand reads use pc + 8.
//  * Loads / LDM that write r15 are interworking (ARMv5+ behaviour).
//  * Unsupported encodings are reported with their raw word; add them one by one when they appear.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../host/nx_log.h"
#include "cpu_arm.h"

uint64_t g_insn_total;
int g_cpu_trace;

// ---------------------------------------------------------------- instruction ring buffer
NxRing g_nx_ring[NX_RING];
uint32_t g_nx_ring_pos;

void nx_ring_dump(const char *why) {
    nx_logf("[RING] %s: ultimas %d instrucciones", why, NX_RING);
    for (int i = 0; i < NX_RING; i++) {
        NxRing *e = &g_nx_ring[(g_nx_ring_pos + i) % NX_RING];
        if (!e->pc) continue;
        nx_logf("[RING]  pc=%08X insn=%08X r0=%08X r1=%08X r2=%08X r3=%08X", e->pc, e->insn, e->r0, e->r1,
                e->r2, e->r3);
    }
}
// ---------------------------------------------------------------- debug watchpoints
NxWatch g_nx_watch[NX_MAX_WATCH];
int g_nx_watch_count;

int nx_watch_add(uint32_t pc, int hits, int skip, int reg, int off, int words) {
    if (g_nx_watch_count >= NX_MAX_WATCH) return -1;
    NxWatch *w = &g_nx_watch[g_nx_watch_count++];
    w->pc = pc;
    w->hits = hits;
    w->skip = skip < 0 ? 0 : skip;
    w->reg = reg;
    w->off = off;
    w->words = words;
    w->seen = 0;
    return 0;
}

int nx_watch_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || !*p) continue;
        if (!strncmp(p, "store", 5)) { // store watchpoint: store <addr> <hits>
            char *end;
            unsigned long addr = strtoul(p + 5, &end, 0);
            long hits = strtol(end, &end, 0);
            if (nx_store_watch_add((uint32_t)addr, (int)hits) == 0) {
                n++;
                nx_logf("[WATCH] store 0x%08lX hits=%ld", addr, hits);
            }
            continue;
        }
        char *end;
        unsigned long pc = strtoul(p, &end, 0);
        int v[5];
        int ok = end != p;
        for (int i = 0; i < 5 && ok; i++) {
            p = end;
            long x = strtol(p, &end, 0);
            ok = end != p;
            v[i] = (int)x;
        }
        if (!ok) {
            nx_logf("[WATCH] linea invalida: %s", line);
            continue;
        }
        if (nx_watch_add((uint32_t)pc, v[0], v[1], v[2], v[3], v[4]) == 0) {
            n++;
            nx_logf("[WATCH] 0x%08lX hits=%d skip=%d reg=r%d off=%d words=%d", pc, v[0], v[1], v[2], v[3],
                    v[4]);
        }
    }
    fclose(f);
    return n;
}

// ---------------------------------------------------------------- store watchpoints
NxStoreWatch g_nx_store_watch[NX_MAX_STORE_WATCH];
int g_nx_store_watch_count;

int nx_store_watch_add(uint32_t addr, int hits) {
    if (g_nx_store_watch_count >= NX_MAX_STORE_WATCH) return -1;
    NxStoreWatch *w = &g_nx_store_watch[g_nx_store_watch_count++];
    w->addr = addr;
    w->hits = hits;
    w->seen = 0;
    w->size = 4;
    return 0;
}

void nx_store_watch_hit(Cpu *c, uint32_t addr, uint32_t val, int size) {
    for (int i = 0; i < g_nx_store_watch_count; i++) {
        NxStoreWatch *w = &g_nx_store_watch[i];
        if (w->hits == 0) continue;
        if (!(addr <= w->addr && w->addr < addr + (uint32_t)size)) continue;
        w->seen++;
        if (w->hits > 0) w->hits--;
        nx_logf("[STORE] 0x%08X <- 0x%08X (%d B, pc=0x%08X lr=0x%08X sp=0x%08X r0=0x%08X r1=0x%08X r2=0x%08X)",
                addr, val, size, c->last_pc, c->r[14], c->r[13], c->r[0], c->r[1], c->r[2]);
    }
}

void nx_mem_watch_load(Cpu *c, uint32_t addr, uint32_t val, int size) {
    for (int i = 0; i < g_nx_store_watch_count; i++) {
        NxStoreWatch *w = &g_nx_store_watch[i];
        if (w->hits == 0) continue;
        if (!(addr <= w->addr && w->addr < addr + (uint32_t)size)) continue;
        if (w->hits > 0) w->hits--;
        nx_logf("[LOAD ] 0x%08X = 0x%08X (%d B, pc=0x%08X lr=0x%08X sp=0x%08X r0=0x%08X r1=0x%08X)",
                addr, val, size, c->last_pc, c->r[14], c->r[13], c->r[0], c->r[1]);
    }
}

void nx_watch_hit(Cpu *c, uint32_t pc) {
    for (int i = 0; i < g_nx_watch_count; i++) {
        NxWatch *w = &g_nx_watch[i];
        if (w->pc != pc || w->hits == 0) continue;
        if (w->skip > 0 && (w->seen % (w->skip + 1)) != 0) {
            w->seen++;
            continue;
        }
        w->seen++;
        if (w->hits > 0) w->hits--;
        nx_logf("[WATCH] 0x%08X r0=0x%08X r1=0x%08X r2=0x%08X r3=0x%08X r4=0x%08X r5=0x%08X sp=0x%08X "
                "lr=0x%08X cpsr=0x%08X",
                pc, c->r[0], c->r[1], c->r[2], c->r[3], c->r[4], c->r[5], c->r[13], c->r[14], c->cpsr);
        nx_logf("[WATCH]   r6=0x%08X r7=0x%08X r8=0x%08X r9=0x%08X r10=0x%08X r11=0x%08X r12=0x%08X",
                c->r[6], c->r[7], c->r[8], c->r[9], c->r[10], c->r[11], c->r[12]);
        { // VFP doubles d0..d15 (raw bits) - arguments, results and locals like `end`
            char b[200];
            for (int half = 0; half < 2; half++) {
                int k = 0;
                for (int j = half * 8; j < half * 8 + 8; j++)
                    k += snprintf(b + k, sizeof(b) - k, " d%d=%08X%08X", j, c->s[2 * j + 1], c->s[2 * j]);
                nx_logf("[WATCH]  %s", b);
            }
        }
        if (w->reg >= 0 && w->reg < 16 && w->words > 0) {
            uint32_t a = c->r[w->reg] + (uint32_t)w->off;
            char buf[20 * 8];
            int k = 0;
            for (int j = 0; j < w->words && j < 8; j++) {
                uint32_t v = nx_guest_ok(a + j * 4, 4) ? *(const uint32_t *)nx_guest_ptr(a + j * 4) : 0;
                k += snprintf(buf + k, sizeof(buf) - k, " %08X", v);
                if (k >= (int)sizeof(buf) - 12) break;
            }
            nx_logf("[WATCH]   [r%d%+d]%s", w->reg, w->off, buf);
            uint32_t a2 = a + 8 * 4;
            k = 0;
            for (int j = 8; j < w->words && j < 16; j++) {
                uint32_t v = nx_guest_ok(a2 + (j - 8) * 4, 4) ? *(const uint32_t *)nx_guest_ptr(a2 + (j - 8) * 4) : 0;
                k += snprintf(buf + k, sizeof(buf) - k, " %08X", v);
                if (k >= (int)sizeof(buf) - 12) break;
            }
            if (w->words > 8) nx_logf("[WATCH]   [+%d]%s", w->off + 32, buf);
        }
    }
}

#define R(i) c->r[i]

static inline int cond_ok(uint32_t cpsr, uint32_t cond) {
    int n = (cpsr & CPSR_N) != 0, z = (cpsr & CPSR_Z) != 0;
    int c = (cpsr & CPSR_C) != 0, v = (cpsr & CPSR_V) != 0;
    switch (cond) {
    case 0x0: return z;
    case 0x1: return !z;
    case 0x2: return c;
    case 0x3: return !c;
    case 0x4: return n;
    case 0x5: return !n;
    case 0x6: return v;
    case 0x7: return !v;
    case 0x8: return c && !z;
    case 0x9: return !c || z;
    case 0xA: return n == v;
    case 0xB: return n != v;
    case 0xC: return !z && n == v;
    case 0xD: return z || n != v;
    case 0xE: return 1;
    default: return 1;
    }
}

static inline void set_nz(Cpu *c, uint32_t v) {
    c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z)) | (v & CPSR_N) | (v == 0 ? CPSR_Z : 0);
}

static inline uint32_t shift_imm(uint32_t v, int type, uint32_t amt, uint32_t *carry) {
    switch (type) {
    case 0: // LSL
        if (amt == 0) return v;
        if (amt < 32) { *carry = (v >> (32 - amt)) & 1; return v << amt; }
        *carry = (amt == 32) ? (v & 1) : 0;
        return 0;
    case 1: // LSR (amt 0 means 32)
        if (amt == 0) amt = 32;
        if (amt < 32) { *carry = (v >> (amt - 1)) & 1; return v >> amt; }
        *carry = v >> 31;
        return 0;
    case 2: // ASR (amt 0 means 32)
        if (amt == 0) amt = 32;
        if (amt < 32) { *carry = (v >> (amt - 1)) & 1; return (uint32_t)((int32_t)v >> amt); }
        *carry = v >> 31;
        return (uint32_t)((int32_t)v >> 31);
    default: // ROR; amt 0 means RRX
        if (amt == 0) {
            uint32_t cin = *carry;
            *carry = v & 1;
            return (v >> 1) | (cin << 31);
        }
        amt &= 31;
        if (amt == 0) return v;
        *carry = (v >> (amt - 1)) & 1;
        return (v >> amt) | (v << (32 - amt));
    }
}

static inline uint32_t shift_reg(uint32_t v, int type, uint32_t amt, uint32_t *carry) {
    if (amt == 0) return v;
    if (amt > 32) amt = 33;
    return shift_imm(v, type, amt == 33 ? 33 : amt, carry);
}

static inline void branch_exchange(Cpu *c, uint32_t target) {
    if (target & 1) {
        c->cpsr |= CPSR_T;
        c->r[15] = target & ~1u;
    } else {
        c->cpsr &= ~CPSR_T;
        c->r[15] = target & ~3u;
    }
}

static inline void flags_add(Cpu *c, uint32_t a, uint32_t b, uint32_t carry, uint32_t res) {
    uint64_t sum = (uint64_t)a + b + carry;
    c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V)) | (res & CPSR_N) | (res == 0 ? CPSR_Z : 0) |
              ((sum >> 32) ? CPSR_C : 0) | (((a ^ res) & (b ^ res)) >> 31 ? CPSR_V : 0);
}

static inline void flags_sub(Cpu *c, uint32_t a, uint32_t b, uint32_t carry, uint32_t res) {
    uint64_t diff = (uint64_t)a - b - (carry ? 0 : 1);
    c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V)) | (res & CPSR_N) | (res == 0 ? CPSR_Z : 0) |
              ((diff >> 32) ? 0 : CPSR_C) | ((((a ^ b) & (a ^ res)) >> 31) ? CPSR_V : 0);
}

static inline uint32_t sat_s32(int64_t v, int bits) {
    int64_t max = (int64_t)1 << (bits - 1);
    if (v > max - 1) return (uint32_t)(max - 1);
    if (v < -max) return (uint32_t)(-max);
    return (uint32_t)v;
}

static inline uint32_t sat_u32(int64_t v, int bits) {
    int64_t max = (int64_t)1 << bits;
    if (v < 0) return 0;
    if (v > max - 1) return (uint32_t)(max - 1);
    return (uint32_t)v;
}

// ================================================================== space 000 specials
// Returns 1 if the word was consumed, 0 if it must be treated as data processing.
static int arm_space0(Cpu *c, uint32_t insn, uint32_t pc) {
    uint32_t op = insn & 0x0F000000u;

    // ---- multiply / multiply-long (bits27:22 = 000000 / 000001)
    if ((insn & 0x0FC000F0) == 0x00000090) { // MUL / MLA
        uint32_t rd = (insn >> 16) & 0xF, rn = (insn >> 12) & 0xF, rs = (insn >> 8) & 0xF, rm = insn & 0xF;
        uint32_t res = R(rm) * R(rs);
        if (insn & (1u << 21)) res += R(rn);
        R(rd) = res;
        if (insn & (1u << 20)) set_nz(c, res);
        return 1;
    }
    if ((insn & 0x0F8000F0) == 0x00800090) { // UMULL / UMLAL / SMULL / SMLAL
        uint32_t rdhi = (insn >> 16) & 0xF, rdlo = (insn >> 12) & 0xF, rs = (insn >> 8) & 0xF, rm = insn & 0xF;
        int is_signed = (insn & (1u << 22)) != 0;
        int acc = (insn & (1u << 21)) != 0;
        int s = (insn & (1u << 20)) != 0;
        uint64_t res;
        if (is_signed) res = (uint64_t)((int64_t)(int32_t)R(rm) * (int64_t)(int32_t)R(rs));
        else res = (uint64_t)R(rm) * (uint64_t)R(rs);
        if (acc) res += ((uint64_t)R(rdhi) << 32) | R(rdlo);
        R(rdlo) = (uint32_t)res;
        R(rdhi) = (uint32_t)(res >> 32);
        if (s) {
            c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z)) | (((res >> 32) & 0x80000000u) ? CPSR_N : 0) |
                      (res == 0 ? CPSR_Z : 0);
        }
        return 1;
    }
    // ---- LDREX / STREX (exclusive monitor; the runtime is effectively single-threaded per guest CPU)
    if ((insn & 0x0FF00FFF) == 0x01900F9F) { // LDREX Rd, [Rn]
        uint32_t rn = (insn >> 16) & 0xF, rd = (insn >> 12) & 0xF;
        c->excl_addr = R(rn);
        c->excl_valid = 1;
        R(rd) = cpu_ld32(c, R(rn));
        return 1;
    }
    if ((insn & 0x0FF00FF0) == 0x01800F90) { // STREX Rd, Rt, [Rn]
        // [19:16] = Rn (address), [15:12] = Rd (status), [3:0] = Rt (value)
        uint32_t rn = (insn >> 16) & 0xF, rd = (insn >> 12) & 0xF, rt = insn & 0xF;
        if (c->excl_valid && c->excl_addr == R(rn)) {
            cpu_st32(c, R(rn), R(rt));
            R(rd) = 0;
        } else {
            R(rd) = 1;
        }
        c->excl_valid = 0;
        return 1;
    }
    // ---- SWP / SWPB
    if ((insn & 0x0FB00FF0) == 0x01000090) {
        uint32_t rn = (insn >> 16) & 0xF, rd = (insn >> 12) & 0xF, rm = insn & 0xF;
        uint32_t addr = R(rn);
        if (insn & (1u << 22)) {
            uint8_t v = cpu_ld8(c, addr);
            cpu_st8(c, addr, (uint8_t)R(rm));
            R(rd) = v;
        } else {
            uint32_t v = cpu_ld32(c, addr);
            cpu_st32(c, addr, R(rm));
            R(rd) = v;
        }
        return 1;
    }
    // ---- extra load/store (LDRH/STRH/LDRSB/LDRSH/LDRD/STRD)
    if ((insn & 0x90) == 0x90 && (insn & (1u << 25)) == 0) {
        uint32_t p = (insn >> 24) & 1, u = (insn >> 23) & 1, i = (insn >> 22) & 1, w = (insn >> 21) & 1;
        uint32_t l = (insn >> 20) & 1, rn = (insn >> 16) & 0xF, rd = (insn >> 12) & 0xF;
        uint32_t s = (insn >> 6) & 1, h = (insn >> 5) & 1;
        uint32_t imm = ((insn >> 8) & 0xF) << 4 | (insn & 0xF);
        uint32_t offset = i ? imm : R(insn & 0xF);
        uint32_t base = R(rn), addr = base;
        if (p) addr = u ? base + offset : base - offset;
        int wb = (!p || w);
        uint32_t newbase = u ? base + offset : base - offset;
        if (s == 0 && h == 1) {
            if (l) {
                uint32_t v = cpu_ld16(c, addr);
                if (c->stopped) return 1;
                if (wb) R(rn) = newbase;
                R(rd) = v;
            } else {
                cpu_st16(c, addr, (uint16_t)R(rd));
                if (wb) R(rn) = newbase;
            }
            return 1;
        }
        if (s == 1 && h == 0 && l == 1) { R(rd) = (uint32_t)(int32_t)(int8_t)cpu_ld8(c, addr); if (wb) R(rn) = newbase; return 1; }
        if (s == 1 && h == 1 && l == 1) { R(rd) = (uint32_t)(int32_t)(int16_t)cpu_ld16(c, addr); if (wb) R(rn) = newbase; return 1; }
        if (s == 1 && h == 0 && l == 0) { // LDRD
            uint32_t lo = cpu_ld32(c, addr), hi = cpu_ld32(c, addr + 4);
            if (wb) R(rn) = newbase;
            R(rd) = lo;
            R(rd + 1) = hi;
            return 1;
        }
        if (s == 1 && h == 1 && l == 0) { // STRD
            cpu_st32(c, addr, R(rd));
            cpu_st32(c, addr + 4, R(rd + 1));
            if (wb) R(rn) = newbase;
            return 1;
        }
    }
    // ---- DSP multiplies
    if ((insn & 0x0FF00090) == 0x01000080) { // SMLAxy
        uint32_t rd = (insn >> 16) & 0xF, rn = (insn >> 12) & 0xF, rs = (insn >> 8) & 0xF, rm = insn & 0xF;
        uint32_t a = R(rm), b = R(rs);
        if (insn & (1u << 6)) a >>= 16;
        if (insn & (1u << 5)) b >>= 16;
        R(rd) = (uint32_t)((int32_t)(int16_t)a * (int32_t)(int16_t)b) + R(rn);
        return 1;
    }
    if ((insn & 0x0FF00090) == 0x01600080) { // SMULxy
        uint32_t rd = (insn >> 16) & 0xF, rs = (insn >> 8) & 0xF, rm = insn & 0xF;
        uint32_t a = R(rm), b = R(rs);
        if (insn & (1u << 6)) a >>= 16;
        if (insn & (1u << 5)) b >>= 16;
        R(rd) = (uint32_t)((int32_t)(int16_t)a * (int32_t)(int16_t)b);
        return 1;
    }
    if ((insn & 0x0FF00090) == 0x01400080) { // SMLALxy
        uint32_t rdhi = (insn >> 16) & 0xF, rdlo = (insn >> 12) & 0xF, rs = (insn >> 8) & 0xF, rm = insn & 0xF;
        uint32_t a = R(rm), b = R(rs);
        if (insn & (1u << 6)) a >>= 16;
        if (insn & (1u << 5)) b >>= 16;
        int64_t acc = (int64_t)(((uint64_t)R(rdhi) << 32) | R(rdlo));
        acc += (int64_t)(int32_t)(int16_t)a * (int32_t)(int16_t)b;
        R(rdlo) = (uint32_t)acc;
        R(rdhi) = (uint32_t)(acc >> 32);
        return 1;
    }
    if ((insn & 0x0FF000B0) == 0x012000A0) { // SMULWy
        uint32_t rd = (insn >> 16) & 0xF, rs = (insn >> 8) & 0xF, rm = insn & 0xF;
        int64_t p = (int64_t)(int32_t)R(rm) * (int32_t)(int16_t)(R(rs) >> 16);
        R(rd) = (uint32_t)(p >> 16);
        return 1;
    }
    if ((insn & 0x0FF000B0) == 0x01200080) { // SMLAWy
        uint32_t rd = (insn >> 16) & 0xF, rn = (insn >> 12) & 0xF, rs = (insn >> 8) & 0xF, rm = insn & 0xF;
        int64_t p = (int64_t)(int32_t)R(rm) * (int32_t)(int16_t)(R(rs) >> 16);
        R(rd) = (uint32_t)((p >> 16) + R(rn));
        return 1;
    }
    // ---- QADD / QSUB / QDADD / QDSUB
    if ((insn & 0x0FF000F0) == 0x01000050) {
        uint32_t rd = (insn >> 12) & 0xF, rn = (insn >> 16) & 0xF, rm = insn & 0xF;
        int32_t a = (int32_t)R(rm), b = (int32_t)R(rn);
        int op = (insn >> 21) & 3;
        int64_t r;
        switch (op) {
        case 0: r = (int64_t)a + b; break;
        case 1: r = (int64_t)b - a; break;
        case 2: r = (int64_t)a + 2 * (int64_t)b; break;
        default: r = 2 * (int64_t)b - a; break;
        }
        if (r > INT32_MAX) { R(rd) = 0x7FFFFFFFu; c->cpsr |= CPSR_Q; }
        else if (r < INT32_MIN) { R(rd) = 0x80000000u; c->cpsr |= CPSR_Q; }
        else R(rd) = (uint32_t)r;
        return 1;
    }
    // ---- CLZ
    if ((insn & 0x0FFF0FF0) == 0x016F0F10) {
        uint32_t rd = (insn >> 12) & 0xF, v = R(insn & 0xF), n = 32;
        if (v) { n = 0; while (!(v & 0x80000000u)) { v <<= 1; n++; } }
        R(rd) = n;
        return 1;
    }
    // ---- MRS / MSR
    if ((insn & 0x0FFF0FFF) == 0x010F0000) { R((insn >> 12) & 0xF) = c->cpsr; return 1; }
    if ((insn & 0x0FFF0FFF) == 0x014F0000) { R((insn >> 12) & 0xF) = c->spsr; return 1; }
    if ((insn & 0x0FF0FFF0) == 0x0120F000) {
        uint32_t mask = (insn >> 16) & 0xF, v = R(insn & 0xF), m = 0;
        if (mask & 8) m |= 0xFF000000u;
        if (mask & 4) m |= 0x00FF0000u;
        if (mask & 2) m |= 0x0000FF00u;
        if (mask & 1) m |= 0x000000FFu;
        if (!(insn & (1u << 22))) c->cpsr = (c->cpsr & ~m) | (v & m);
        else c->spsr = v;
        return 1;
    }
    if ((insn & 0x0FF0F000) == 0x0320F000) {
        uint32_t mask = (insn >> 16) & 0xF, rot = ((insn >> 8) & 0xF) * 2, imm = insn & 0xFF;
        uint32_t v = rot ? ((imm >> rot) | (imm << (32 - rot))) : imm, m = 0;
        if (mask & 8) m |= 0xFF000000u;
        if (mask & 4) m |= 0x00FF0000u;
        if (mask & 2) m |= 0x0000FF00u;
        if (mask & 1) m |= 0x000000FFu;
        if (!(insn & (1u << 22))) c->cpsr = (c->cpsr & ~m) | (v & m);
        else c->spsr = v;
        return 1;
    }
    // ---- BX / BLX / BXJ
    if ((insn & 0x0FFFFFF0) == 0x012FFF10) { branch_exchange(c, R(insn & 0xF)); return 1; }
    if ((insn & 0x0FFFFFF0) == 0x012FFF30) { uint32_t t = R(insn & 0xF); R(14) = c->r[15]; branch_exchange(c, t); return 1; }
    if ((insn & 0x0FFFFFF0) == 0x012FFF20) { branch_exchange(c, R(insn & 0xF)); return 1; }
    // ---- BKPT
    if ((insn & 0x0FF000F0) == 0x01200070) { nx_cpu_fault(c, insn, "BKPT"); return 1; }
    (void)op;
    return 0;
}

// ================================================================== data processing
static void arm_dataproc(Cpu *c, uint32_t insn, uint32_t pc) {
    uint32_t opc = (insn >> 21) & 0xF, s = (insn >> 20) & 1;
    uint32_t rn = (insn >> 16) & 0xF, rd = (insn >> 12) & 0xF;
    uint32_t op2, carry = (c->cpsr & CPSR_C) ? 1 : 0;
    if (insn & (1u << 25)) {
        uint32_t rot = ((insn >> 8) & 0xF) * 2, imm = insn & 0xFF;
        op2 = rot ? ((imm >> rot) | (imm << (32 - rot))) : imm;
    } else {
        uint32_t rm = insn & 0xF, v = (rm == 15) ? pc + 8 : R(rm);
        if (insn & 0x10) {
            uint32_t rs = (insn >> 8) & 0xF;
            uint32_t amt = (rs == 15) ? pc + 8 : R(rs);
            op2 = shift_reg(v, (insn >> 5) & 3, amt & 0xFF, &carry);
        } else {
            op2 = shift_imm(v, (insn >> 5) & 3, (insn >> 7) & 0x1F, &carry);
        }
    }
    uint32_t a = (rn == 15) ? pc + 8 : R(rn), res = 0, cin = (c->cpsr & CPSR_C) ? 1 : 0;
    int logical = 1, sub = 0;
    switch (opc) {
    case 0x0: res = a & op2; break;
    case 0x1: res = a ^ op2; break;
    case 0x2: res = a - op2; logical = 0; sub = 1; break;
    case 0x3: res = op2 - a; logical = 0; sub = 1; break;
    case 0x4: res = a + op2; logical = 0; break;
    case 0x5: res = a + op2 + cin; logical = 0; break;
    case 0x6: res = a - op2 - (cin ? 0 : 1); logical = 0; sub = 1; break;
    case 0x7: res = op2 - a - (cin ? 0 : 1); logical = 0; sub = 1; break;
    case 0x8: res = a & op2; break;
    case 0x9: res = a ^ op2; break;
    case 0xA: res = a - op2; logical = 0; sub = 1; break;
    case 0xB: res = a + op2; logical = 0; break;
    case 0xC: res = a | op2; break;
    case 0xD: res = op2; break;
    case 0xE: res = a & ~op2; break;
    default: res = ~op2; break;
    }
    if (s) {
        if (logical) {
            c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C)) | (res & CPSR_N) | (res == 0 ? CPSR_Z : 0) |
                      (carry ? CPSR_C : 0);
        } else if (opc == 0x5 || opc == 0x6) {
            // ADC/SBC take the carry flag as a carry-in; SUB/ADD/RSB/CMP/CMN do not.
            if (opc == 0x6) flags_sub(c, a, op2, cin, res);
            else flags_add(c, a, op2, cin, res);
        } else if (opc == 0x7) {
            flags_sub(c, op2, a, cin, res);
        } else if (opc == 0x2 || opc == 0xA) {
            flags_sub(c, a, op2, 1, res);
        } else if (opc == 0x3) {
            flags_sub(c, op2, a, 1, res);
        } else {
            flags_add(c, a, op2, 0, res);
        }
    }
    if (opc >= 0x8 && opc <= 0xB) return;
    if (rd == 15) {
        c->r[15] = res & ~3u;
        return;
    }
    R(rd) = res;
}

// ================================================================== load/store word/byte
static void arm_ldst(Cpu *c, uint32_t insn, uint32_t pc) {
    uint32_t i = (insn >> 25) & 1, p = (insn >> 24) & 1, u = (insn >> 23) & 1, b = (insn >> 22) & 1;
    uint32_t w = (insn >> 21) & 1, l = (insn >> 20) & 1, rn = (insn >> 16) & 0xF, rd = (insn >> 12) & 0xF;
    uint32_t offset;
    if (i) {
        uint32_t rm = insn & 0xF, v = (rm == 15) ? pc + 8 : R(rm), carry = (c->cpsr & CPSR_C) ? 1 : 0;
        offset = shift_imm(v, (insn >> 5) & 3, (insn >> 7) & 0x1F, &carry);
    } else {
        offset = insn & 0xFFF;
    }
    uint32_t base = (rn == 15) ? pc + 8 : R(rn);
    uint32_t addr = p ? (u ? base + offset : base - offset) : base;
    uint32_t wb = u ? base + offset : base - offset;
    if (l) {
        uint32_t v = b ? cpu_ld8(c, addr) : cpu_ld32(c, addr);
        if (c->stopped) return;
        if (!p || w) R(rn) = wb;
        if (rd == 15) { branch_exchange(c, v); return; }
        R(rd) = v;
    } else {
        uint32_t v = (rd == 15) ? pc + 8 : R(rd);
        if (b) cpu_st8(c, addr, (uint8_t)v); else cpu_st32(c, addr, v);
        if (!p || w) R(rn) = wb;
    }
}

// ================================================================== LDM/STM
static void arm_ldm_stm(Cpu *c, uint32_t insn, uint32_t pc) {
    uint32_t p = (insn >> 24) & 1, u = (insn >> 23) & 1, s = (insn >> 22) & 1, w = (insn >> 21) & 1;
    uint32_t l = (insn >> 20) & 1, rn = (insn >> 16) & 0xF, list = insn & 0xFFFF;
    int n = 0;
    for (uint32_t m = list; m; m >>= 1) n += m & 1;
    if (!n) { nx_cpu_fault(c, insn, "LDM/STM sin registros"); return; }
    uint32_t base = R(rn);
    uint32_t start = p ? (u ? base + 4 : base - 4 * n) : (u ? base : base - 4 * (n - 1));
    uint32_t wb = u ? base + 4 * n : base - 4 * n;
    uint32_t addr = start;
    int loaded_pc = 0, pc_val = 0;
    for (int i = 0; i < 16; i++) {
        if (!(list & (1u << i))) continue;
        if (l) {
            uint32_t v = cpu_ld32(c, addr);
            if (c->stopped) return;
            if (i == 15) { loaded_pc = 1; pc_val = v; }
            else R(i) = v;
        } else {
            cpu_st32(c, addr, (i == 15) ? pc + 8 : R(i));
        }
        addr += 4;
    }
    if (w && !(l && (list & (1u << rn)))) R(rn) = wb;
    if (loaded_pc) {
        if (s) c->cpsr = (c->cpsr & ~0x1Fu) | (c->spsr & 0x1Fu);
        branch_exchange(c, pc_val);
    }
}

// ================================================================== branches
static void arm_branch(Cpu *c, uint32_t insn, uint32_t pc) {
    int32_t off = (int32_t)(insn << 8) >> 6;
    uint32_t target = pc + 8 + (uint32_t)off;
    if (insn & (1u << 24)) R(14) = pc + 4;
    c->r[15] = target;
}

// ================================================================== media (011 space)
static void arm_media(Cpu *c, uint32_t insn, uint32_t pc) {
    uint32_t rd = (insn >> 12) & 0xF, rn = (insn >> 16) & 0xF, rm = insn & 0xF;
    // REV / REV16 / REVSH / RBIT
    if ((insn & 0x0FFF0FF0) == 0x06BF0F30) { R(rd) = __builtin_bswap32(R(rm)); return; }
    if ((insn & 0x0FFF0FF0) == 0x06BF0FB0) {
        uint32_t v = R(rm);
        R(rd) = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
        return;
    }
    if ((insn & 0x0FFF0FF0) == 0x06FF0FB0) {
        int32_t sv = (int16_t)(R(rm) & 0xFFFF);
        R(rd) = (uint32_t)(((sv & 0xFF) << 8) | ((sv >> 8) & 0xFF));
        return;
    }
    if ((insn & 0x0FFF0FF0) == 0x06FF0F30) {
        uint32_t v = R(rm), r = 0;
        for (int i = 0; i < 32; i++) r |= ((v >> i) & 1) << (31 - i);
        R(rd) = r;
        return;
    }
    // SXTB/SXTH/UXTB/UXTH (+rotate) and SXTAB/SXTAH/UXTAB/UXTAH; SXTB16/UXTB16
    if ((insn & 0x0F800070) == 0x06800070) {
        int is_u = (insn & (1u << 22)) != 0;
        uint32_t v = R(rm), ext;
        if (insn & (1u << 21)) {
            uint32_t rot = ((insn >> 10) & 3) * 8;
            if (rot) v = (v >> rot) | (v << (32 - rot));
            if (insn & (1u << 20)) ext = is_u ? (v & 0xFFFF) : (uint32_t)(int32_t)(int16_t)v;
            else ext = is_u ? (v & 0xFF) : (uint32_t)(int32_t)(int8_t)v;
        } else {
            if (is_u) ext = (v & 0xFFFF) | ((v >> 16) & 0xFFFF0000u);
            else ext = (uint32_t)(int32_t)(int16_t)(v & 0xFFFF) |
                       (uint32_t)((int32_t)(int16_t)(v >> 16) << 16);
            ext &= 0xFFFFFFFFu;
        }
        R(rd) = (rn == 0xF) ? ext : R(rn) + ext;
        return;
    }
    // PKHBT / PKHTB
    if ((insn & 0x0FF00030) == 0x06800010) {
        uint32_t sh = (insn >> 7) & 0x1F, carry = (c->cpsr & CPSR_C) ? 1 : 0;
        uint32_t v = shift_imm(R(rm), (insn & (1u << 6)) ? 2 : 0, sh, &carry);
        if (insn & (1u << 6)) R(rd) = (R(rn) & 0xFFFF0000u) | (v & 0xFFFF);
        else R(rd) = (R(rn) & 0xFFFFu) | (v & 0xFFFF0000u);
        return;
    }
    // SEL (GE flags are not tracked; treat as all-true)
    if ((insn & 0x0FF00FF0) == 0x06800FB0) {
        R(rd) = (R(rn) & 0xFFFFu) | (R(rm) & 0xFFFF0000u);
        return;
    }
    // SSAT / USAT
    if ((insn & 0x0FB00010) == 0x06A00010) {
        uint32_t sat = (insn >> 16) & 0x1F, carry = (c->cpsr & CPSR_C) ? 1 : 0;
        int is_u = (insn & (1u << 22)) != 0;
        uint32_t v = shift_imm(R(rm), (insn >> 5) & 3, (insn >> 7) & 0x1F, &carry);
        if (is_u) R(rd) = sat_u32((int64_t)(int32_t)v, sat ? (int)sat : 32);
        else if (sat == 0) R(rd) = v;
        else R(rd) = sat_s32((int64_t)(int32_t)v, (int)sat + 1);
        return;
    }
    nx_cpu_fault(c, insn, "media 011");
}

// ================================================================== coprocessor
static void arm_coproc(Cpu *c, uint32_t insn, uint32_t pc) {
    uint32_t cp = (insn >> 8) & 0xF, l = (insn >> 20) & 1, rd = (insn >> 12) & 0xF;
    if ((insn & 0x0E000000) == 0x0C000000) { // coprocessor load/store
        if (cp == 10 || cp == 11) {
            if (!nx_vfp_ldst(c, insn)) nx_cpu_fault(c, insn, "VFP load/store");
            return;
        }
        nx_cpu_fault(c, insn, "LDC/STC");
        return;
    }
    if ((insn & 0x0F000000) == 0x0E000000) {
        if (insn & 0x10) { // MCR / MRC
            if (cp == 10 || cp == 11) {
                if (!nx_vfp_mcr_mrc(c, insn, l)) nx_cpu_fault(c, insn, "VFP MCR/MRC");
                return;
            }
            if (cp == 15) {
                uint32_t crn = (insn >> 16) & 0xF, crm = insn & 0xF, opc2 = (insn >> 5) & 7;
                if (l) {
                    if (crn == 0) R(rd) = 0x413FC090u;
                    else if (crn == 13) { R(rd) = c->tpidruro; (void)crm; (void)opc2; }
                    else { nx_logf("[CPU] MRC p15 c%d c%d opc2=%d -> 0 (pc 0x%08X)", crn, crm, opc2, pc); R(rd) = 0; }
                }
                return;
            }
            nx_cpu_fault(c, insn, "MCR/MRC cp");
            return;
        }
        if (cp == 10 || cp == 11) { nx_vfp_cdp(c, insn); return; }
        nx_cpu_fault(c, insn, "CDP");
        return;
    }
    nx_cpu_fault(c, insn, "coproc");
}

// ================================================================== unconditional
static void arm_unconditional(Cpu *c, uint32_t insn, uint32_t pc) {
    if ((insn & 0xFE000000) == 0xFA000000) { // BLX immediate
        int32_t off = (int32_t)((insn & 0xFFFFFF) << 8) >> 6;
        uint32_t target = pc + 8 + (uint32_t)off + ((insn >> 23) & 2);
        R(14) = pc + 4;
        branch_exchange(c, target | 1);
        return;
    }
    if ((insn & 0xFD70F000) == 0xF550F000) { c->r[15] = pc + 4; return; } // PLD
    if ((insn & 0xFE000000) == 0xFC000000) { c->r[15] = pc + 4; return; } // MCRR/MRRC
    nx_cpu_fault(c, insn, "unconditional");
}

// ================================================================== single step
void nx_arm_step(Cpu *c) {
    uint32_t pc = c->r[15];
    c->last_pc = pc;
    if (g_nx_watch_count) nx_watch_hit(c, pc);
    if (pc & 3) { nx_logf("[CPU] pc no alineado 0x%08X", pc); nx_cpu_fault(c, 0, "pc misaligned"); return; }
    if (!nx_guest_ok(pc, 4)) {
        nx_logf("[CPU] fetch fuera del arena 0x%08X (lr 0x%08X)", pc, c->r[14]);
        c->stop_reason = CPU_STOP_MEM;
        c->stopped = 1;
        return;
    }
    uint32_t insn = *(const uint32_t *)nx_guest_ptr(pc);
    c->r[15] = pc + 4;
    {   // ring buffer: se actualiza con cada instruccion ARM (coste: 6 stores)
        NxRing *e = &g_nx_ring[g_nx_ring_pos & (NX_RING - 1)];
        e->pc = pc, e->insn = insn;
        e->r0 = c->r[0], e->r1 = c->r[1], e->r2 = c->r[2], e->r3 = c->r[3];
        g_nx_ring_pos++;
    }

    if (g_cpu_trace) nx_logf("pc=0x%08X insn=0x%08X r0=0x%08X r1=0x%08X r2=0x%08X r3=0x%08X sp=0x%08X lr=0x%08X", pc, insn, c->r[0], c->r[1], c->r[2], c->r[3], c->r[13], c->r[14]);
    uint32_t cond = insn >> 28;
    if (cond == 0xF) { arm_unconditional(c, insn, pc); return; }
    if (cond != 0xE && !cond_ok(c->cpsr, cond)) return;

    if ((insn & 0x0F000000) == 0x0F000000) { // SVC
        c->svc_pc = pc;
        c->svc_num = c->r[7];
        c->r[0] = nx_sys_dispatch(c); // syscall result goes back in r0 (r1 for 64-bit values)
        return;
    }
    switch ((insn >> 25) & 7) {
    case 0: // 000: data processing (register) / misc / extra ld-st / multiply / swap
        if (!arm_space0(c, insn, pc)) arm_dataproc(c, insn, pc);
        return;
    case 1: // 001: data processing with immediate operand
        arm_dataproc(c, insn, pc);
        return;
    case 2: // 010: load/store word/byte, immediate offset
        arm_ldst(c, insn, pc);
        return;
    case 3: // 011: load/store register offset (bit4=0) or media (bit4=1)
        if (insn & 0x10) arm_media(c, insn, pc);
        else arm_ldst(c, insn, pc);
        return;
    case 4:
        arm_ldm_stm(c, insn, pc);
        return;
    case 5:
        arm_branch(c, insn, pc);
        return;
    case 6:
    case 7:
        arm_coproc(c, insn, pc);
        return;
    }
}

// ================================================================== run loop
int nx_cpu_run(Cpu *c, uint32_t fn, const uint32_t *args, int nargs) {
    c->cpsr = CPSR_MODE_USER;
    c->fpscr = 0;
    c->fpexc = 0;
    c->stopped = 0;
    c->stop_reason = CPU_STOP_NONE;
    for (int i = 0; i < nargs && i < 4; i++) c->r[i] = args[i];
    c->r[15] = fn & ~1u;
    if (fn & 1) c->cpsr |= CPSR_T;
    while (!c->stopped) {
        if (c->cpsr & CPSR_T) nx_thumb_step(c);
        else nx_arm_step(c);
        g_insn_total++;
        c->insn_count++;
        if ((c->insn_count & 0xFFFFF) == 0) {
            // 1 sample per M instructions: enough for an offline histogram per thread (tpidruro).
            nx_logf("[PC] t=%08X pc=%08X lr=%08X", c->tpidruro, c->last_pc, c->r[14]);
            { // throughput: instructions per second on this thread (NX_PERF=1)
                // Weak: the standalone interpreter tests link this file without the platform layer.
                extern uint64_t nx_plat_time_us(void) __attribute__((weak));
                static uint64_t t0;
                static uint32_t n0;
                if (nx_plat_time_us && getenv("NX_PERF")) {
                    uint64_t now = nx_plat_time_us();
                    if (!t0) t0 = now, n0 = c->insn_count;
                    else if (now - t0 >= 5000000) {
                        nx_logf("[PERF] t=%08X %.2f MIPS (%.1f M insn in %.1f s)", c->tpidruro,
                                (double)(c->insn_count - n0) / (double)(now - t0),
                                (double)(c->insn_count - n0) / 1e6, (double)(now - t0) / 1e6);
                        t0 = now;
                        n0 = c->insn_count;
                    }
                }
            }
            { // guest return-address chain (values that look like code), for stack walking
                char b[220];
                int k = 0;
                int n = 0;
                for (int i = 0; i < 64 && n < 10; i++) {
                    uint32_t a = c->r[13] + (uint32_t)i * 4;
                    if (!nx_guest_ok(a, 4)) break;
                    uint32_t v = *(const uint32_t *)nx_guest_ptr(a);
                    if (v >= 0x90000000u && v < 0x98507000u && (v & 1u) == 0) {
                        k += snprintf(b + k, sizeof(b) - k, " %08X", v);
                        n++;
                        if (k >= (int)sizeof(b) - 12) break;
                    }
                }
                if (n) nx_logf("[PC]   stk=%s", b);
            }
            if (c->last_pc >= 0x90102400u && c->last_pc < 0x90102800u) {
                for (int _i = 0; _i < 160; _i++) {
                    uint32_t _a = c->r[13] + (uint32_t)_i * 4;
                    if (!nx_guest_ok(_a, 4)) break;
                    uint32_t _v = *(const uint32_t *)nx_guest_ptr(_a);
                    if (_v >= 0x90000000u && _v < 0x90186000u && (_v & 1u) == 0)
                        nx_logf("[STK] +%d = 0x%08X", _i * 4, _v);
                }
            }
        }
    }
    return c->stop_reason == CPU_STOP_EXIT ? 0 : -1;
}
