// Thumb-1 interpreter (ARMv6).  iOS armv6 binaries are a mix of ARM and Thumb functions; Thumb-2
// does not exist on ARMv6, so the 16-bit subset plus the BL/BLX pair is enough.
#include "../host/nx_log.h"
#include "cpu_arm.h"

#define R(i) c->r[i]

static inline void tset_nz(Cpu *c, uint32_t v) {
    c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z)) | (v & CPSR_N) | (v == 0 ? CPSR_Z : 0);
}

static inline void tflags_add(Cpu *c, uint32_t a, uint32_t b, uint32_t cin, uint32_t res) {
    uint64_t sum = (uint64_t)a + b + cin;
    c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V)) | (res & CPSR_N) | (res == 0 ? CPSR_Z : 0) |
              ((sum >> 32) ? CPSR_C : 0) | ((((a ^ res) & (b ^ res)) >> 31) ? CPSR_V : 0);
}

static inline void tflags_sub(Cpu *c, uint32_t a, uint32_t b, uint32_t cin, uint32_t res) {
    uint64_t diff = (uint64_t)a - b - (cin ? 0 : 1);
    c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V)) | (res & CPSR_N) | (res == 0 ? CPSR_Z : 0) |
              ((diff >> 32) ? 0 : CPSR_C) | ((((a ^ b) & (a ^ res)) >> 31) ? CPSR_V : 0);
}

static inline void tb(Cpu *c, uint32_t target) {
    if (target & 1) { c->cpsr |= CPSR_T; c->r[15] = target & ~1u; }
    else { c->cpsr &= ~CPSR_T; c->r[15] = target & ~3u; }
}

void nx_thumb_step(Cpu *c) {
    uint32_t pc = c->r[15];
    c->last_pc = pc;
    if (!nx_guest_ok(pc, 2)) {
        nx_logf("[CPU] fetch Thumb fuera del arena 0x%08X", pc);
        c->stop_reason = CPU_STOP_MEM;
        c->stopped = 1;
        return;
    }
    uint32_t insn = *(const uint16_t *)nx_guest_ptr(pc);
    c->r[15] = pc + 2;

    if ((insn & 0xF800) == 0x1800) { // 00011: add/subtract register/immediate (format 2)
        uint32_t i = (insn >> 10) & 1, op = (insn >> 9) & 1;
        uint32_t rn = (insn >> 6) & 7, rs = (insn >> 3) & 7, rd = insn & 7;
        uint32_t operand = i ? rn : R(rn);
        uint32_t a = R(rs);
        uint32_t res = op ? a - operand : a + operand;
        if (op) tflags_sub(c, a, operand, 1, res); else tflags_add(c, a, operand, 0, res);
        R(rd) = res;
        return;
    }
    if ((insn & 0xE000) == 0x0000) { // format 1: move shifted register
        uint32_t op = (insn >> 11) & 3, off = (insn >> 6) & 0x1F, rs = (insn >> 3) & 7, rd = insn & 7;
        uint32_t v = R(rs), carry = (c->cpsr & CPSR_C) ? 1 : 0, res;
        switch (op) {
        case 0: // LSL
            if (off == 0) { res = v; }
            else { carry = (v >> (32 - off)) & 1; res = v << off; }
            break;
        case 1: // LSR
            if (off == 0) { carry = v >> 31; res = 0; }
            else { carry = (v >> (off - 1)) & 1; res = v >> off; }
            break;
        case 2: // ASR
            if (off == 0) { carry = v >> 31; res = (uint32_t)((int32_t)v >> 31); }
            else { carry = (v >> (off - 1)) & 1; res = (uint32_t)((int32_t)v >> off); }
            break;
        default: // reserved (format 1 op=3 is add/sub)
            nx_cpu_fault(c, insn, "thumb format1 op3");
            return;
        }
        c->cpsr = (c->cpsr & ~CPSR_C) | (carry ? CPSR_C : 0);
        R(rd) = res;
        tset_nz(c, res);
        return;
    }
    if ((insn & 0xE000) == 0x2000) { // format 3: mov/cmp/add/sub immediate
        uint32_t op = (insn >> 11) & 3, rd = (insn >> 8) & 7, imm = insn & 0xFF;
        uint32_t a = R(rd), res;
        switch (op) {
        case 0: res = imm; R(rd) = res; tset_nz(c, res); return; // MOV
        case 1: res = a - imm; tflags_sub(c, a, imm, 1, res); return; // CMP
        case 2: res = a + imm; R(rd) = res; tflags_add(c, a, imm, 0, res); return; // ADD
        default: res = a - imm; R(rd) = res; tflags_sub(c, a, imm, 1, res); return; // SUB
        }
    }
    if ((insn & 0xFC00) == 0x4000) { // format 4: ALU operations
        uint32_t op = (insn >> 6) & 0xF, rs = (insn >> 3) & 7, rd = insn & 7;
        uint32_t a = R(rd), b = R(rs), res = 0, carry = (c->cpsr & CPSR_C) ? 1 : 0;
        int setflags = 1;
        switch (op) {
        case 0x0: res = a & b; break;                        // AND
        case 0x1: res = a ^ b; break;                        // EOR
        case 0x2: { uint32_t s = a & 0xFF;                  // LSL
            if (s == 0) { res = b; }
            else if (s < 32) { carry = (b >> (32 - s)) & 1; res = b << s; }
            else { carry = (s == 32) ? (b & 1) : 0; res = 0; }
            break; }
        case 0x3: { uint32_t s = a & 0xFF;                 // LSR
            if (s == 0) { res = b; }
            else if (s < 32) { carry = (b >> (s - 1)) & 1; res = b >> s; }
            else { carry = (s == 32) ? (b >> 31) : 0; res = 0; }
            break; }
        case 0x4: { uint32_t s = a & 0xFF;                 // ASR
            if (s == 0) { res = b; }
            else if (s < 32) { carry = (b >> (s - 1)) & 1; res = (uint32_t)((int32_t)b >> s); }
            else { carry = b >> 31; res = (uint32_t)((int32_t)b >> 31); }
            break; }
        case 0x5: res = a + b + carry; tflags_add(c, a, b, carry, res); R(rd) = res; return; // ADC
        case 0x6: res = a - b - (carry ? 0 : 1); tflags_sub(c, a, b, carry, res); R(rd) = res; return; // SBC
        case 0x7: { uint32_t t = b & 0x1F;                 // ROR
            if (t == 0) { res = b; }
            else { carry = (b >> (t - 1)) & 1; res = (b >> t) | (b << (32 - t)); }
            break; }
        case 0x8: res = a & b; tset_nz(c, res); return;      // TST
        case 0x9: res = (uint32_t)(0 - (uint32_t)b); R(rd) = res; tflags_sub(c, 0, b, 1, res); return; // NEG
        case 0xA: res = a - b; tflags_sub(c, a, b, 1, res); return; // CMP
        case 0xB: res = a + b; tflags_add(c, a, b, 0, res); return; // CMN
        case 0xC: res = a | b; break;                        // ORR
        case 0xD: res = a * b; R(rd) = res; tset_nz(c, res); return; // MUL
        case 0xE: res = a & ~b; break;                       // BIC
        default: res = ~b; break;                            // MVN
        }
        R(rd) = res;
        c->cpsr = (c->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C)) | (res & CPSR_N) | (res == 0 ? CPSR_Z : 0) |
                  (carry ? CPSR_C : 0);
        (void)setflags;
        return;
    }
    if ((insn & 0xFC00) == 0x4400) { // format 5: hi register ops / BX
        uint32_t op = (insn >> 8) & 3, h1 = (insn >> 7) & 1, h2 = (insn >> 6) & 1;
        uint32_t rs = (insn >> 3) & 7, rd = insn & 7;
        if (h2) rs |= 8;
        if (h1) rd |= 8;
        uint32_t a = R(rd);
        uint32_t b = (op == 0 || op == 1) ? R(rs) : R(rs);
        if (op == 3) { // BX
            tb(c, b);
            return;
        }
        switch (op) {
        case 0: { uint32_t res = a + b; if (rd == 15) { c->r[15] = res & ~3u; return; } R(rd) = res; return; } // ADD
        case 1: { uint32_t res = a - b; tflags_sub(c, a, b, 1, res); if (rd == 15) { c->r[15] = res & ~3u; return; } R(rd) = res; return; } // CMP
        default: { // MOV
            if (rd == 15) { c->r[15] = b & ~3u; return; }
            R(rd) = b;
            return;
        }
        }
    }
    if ((insn & 0xF800) == 0x4800) { // format 6: PC-relative load
        uint32_t rd = (insn >> 8) & 7, word8 = insn & 0xFF;
        uint32_t addr = ((pc + 4) & ~3u) + word8 * 4;
        R(rd) = cpu_ld32(c, addr);
        return;
    }
    if ((insn & 0xF000) == 0x5000) { // format 7/8: load/store with register offset
        uint32_t l = (insn >> 11) & 1, bb = (insn >> 10) & 1, sign = (insn >> 9) & 1;
        uint32_t ro = (insn >> 6) & 7, rb = (insn >> 3) & 7, rd = insn & 7;
        uint32_t addr = R(rb) + R(ro);
        if (!sign) {
            if (l && bb) R(rd) = cpu_ld8(c, addr);
            else if (l) R(rd) = cpu_ld32(c, addr);
            else if (bb) cpu_st8(c, addr, (uint8_t)R(rd));
            else cpu_st32(c, addr, R(rd));
        } else {
            if (l && bb) R(rd) = (uint32_t)(int32_t)(int16_t)cpu_ld16(c, addr);
            else if (l) R(rd) = cpu_ld16(c, addr);
            else if (bb) R(rd) = (uint32_t)(int32_t)(int8_t)cpu_ld8(c, addr);
            else cpu_st16(c, addr, (uint16_t)R(rd));
        }
        return;
    }
    if ((insn & 0xE000) == 0x6000) { // format 9: load/store immediate offset
        uint32_t b = (insn >> 12) & 1, l = (insn >> 11) & 1;
        uint32_t off = (insn >> 6) & 0x1F, rb = (insn >> 3) & 7, rd = insn & 7;
        uint32_t addr = R(rb) + (b ? off : off * 4);
        if (b) { if (l) R(rd) = cpu_ld8(c, addr); else cpu_st8(c, addr, (uint8_t)R(rd)); }
        else { if (l) R(rd) = cpu_ld32(c, addr); else cpu_st32(c, addr, R(rd)); }
        return;
    }
    if ((insn & 0xF800) == 0x8000) { // format 10: load/store halfword immediate
        uint32_t l = (insn >> 11) & 1, off = (insn >> 6) & 0x1F, rb = (insn >> 3) & 7, rd = insn & 7;
        uint32_t addr = R(rb) + off * 2;
        if (l) R(rd) = cpu_ld16(c, addr); else cpu_st16(c, addr, (uint16_t)R(rd));
        return;
    }
    if ((insn & 0xF000) == 0x9000) { // format 11: SP-relative load/store
        uint32_t l = (insn >> 11) & 1, rd = (insn >> 8) & 7, word8 = insn & 0xFF;
        uint32_t addr = R(13) + word8 * 4;
        if (l) R(rd) = cpu_ld32(c, addr); else cpu_st32(c, addr, R(rd));
        return;
    }
    if ((insn & 0xF000) == 0xA000) { // format 12: load address
        uint32_t sp = (insn >> 11) & 1, rd = (insn >> 8) & 7, word8 = insn & 0xFF;
        R(rd) = (sp ? R(13) : ((pc + 4) & ~3u)) + word8 * 4;
        return;
    }
    if ((insn & 0xFF00) == 0xB000) { // format 13: add offset to SP
        uint32_t s = (insn >> 7) & 1, word7 = insn & 0x7F;
        uint32_t off = word7 * 4;
        R(13) = s ? R(13) - off : R(13) + off;
        return;
    }
    if ((insn & 0xF600) == 0xB400) { // format 14: push/pop
        uint32_t l = (insn >> 11) & 1, r = (insn >> 8) & 1, list = insn & 0xFF;
        int n = 0;
        for (uint32_t m = list; m; m >>= 1) n += m & 1;
        if (r) n++;
        if (!l) { // PUSH
            uint32_t sp = R(13) - 4 * n;
            R(13) = sp;
            for (int i = 0; i < 8; i++) if (list & (1 << i)) { cpu_st32(c, sp, R(i)); sp += 4; }
            if (r) cpu_st32(c, sp, R(14));
        } else { // POP
            uint32_t sp = R(13);
            for (int i = 0; i < 8; i++) if (list & (1 << i)) { R(i) = cpu_ld32(c, sp); sp += 4; }
            if (r) { uint32_t v = cpu_ld32(c, sp); sp += 4; R(13) = sp; tb(c, v); return; }
            R(13) = sp;
        }
        return;
    }
    if ((insn & 0xF000) == 0xC000) { // format 15: multiple load/store
        uint32_t l = (insn >> 11) & 1, rb = (insn >> 8) & 7, list = insn & 0xFF;
        uint32_t addr = R(rb);
        int n = 0;
        for (uint32_t m = list; m; m >>= 1) n += m & 1;
        for (int i = 0; i < 8; i++) if (list & (1 << i)) {
            if (l) R(i) = cpu_ld32(c, addr); else cpu_st32(c, addr, R(i));
            addr += 4;
        }
        if (!l || !(list & (1 << rb))) R(rb) = addr;
        return;
    }
    if ((insn & 0xF000) == 0xD000) { // format 16: conditional branch
        uint32_t cond = (insn >> 8) & 0xF;
        int32_t off = (int32_t)(int8_t)(insn & 0xFF) * 2;
        uint32_t target = pc + 4 + (uint32_t)off;
        int take;
        switch (cond) {
        case 0x0: take = (c->cpsr & CPSR_Z) != 0; break;
        case 0x1: take = (c->cpsr & CPSR_Z) == 0; break;
        case 0x2: take = (c->cpsr & CPSR_C) != 0; break;
        case 0x3: take = (c->cpsr & CPSR_C) == 0; break;
        case 0x4: take = (c->cpsr & CPSR_N) != 0; break;
        case 0x5: take = (c->cpsr & CPSR_N) == 0; break;
        case 0x6: take = (c->cpsr & CPSR_V) != 0; break;
        case 0x7: take = (c->cpsr & CPSR_V) == 0; break;
        case 0x8: take = (c->cpsr & CPSR_C) && !(c->cpsr & CPSR_Z); break;
        case 0x9: take = !(c->cpsr & CPSR_C) || (c->cpsr & CPSR_Z); break;
        case 0xA: take = ((c->cpsr & CPSR_N) != 0) == ((c->cpsr & CPSR_V) != 0); break;
        case 0xB: take = ((c->cpsr & CPSR_N) != 0) != ((c->cpsr & CPSR_V) != 0); break;
        case 0xC: take = !(c->cpsr & CPSR_Z) && (((c->cpsr & CPSR_N) != 0) == ((c->cpsr & CPSR_V) != 0)); break;
        case 0xD: take = (c->cpsr & CPSR_Z) || (((c->cpsr & CPSR_N) != 0) != ((c->cpsr & CPSR_V) != 0)); break;
        default: take = 1; break; // 0xE is SWI, 0xF is SWI on ARMv6
        }
        if (cond == 0xE || cond == 0xF) { // SWI
            c->svc_pc = pc;
            c->svc_num = c->r[7];
            c->r[0] = nx_sys_dispatch(c);
            return;
        }
        if (take) c->r[15] = target;
        return;
    }
    if ((insn & 0xF800) == 0xE000) { // format 18: unconditional branch
        int32_t off = (int32_t)(insn << 21) >> 20;
        c->r[15] = pc + 4 + (uint32_t)off;
        return;
    }
    if ((insn & 0xF000) == 0xF000) { // format 19: long branch with link
        uint32_t first = insn;
        if (!nx_guest_ok(pc + 2, 2)) { nx_cpu_fault(c, insn, "thumb BL truncado"); return; }
        uint32_t second = *(const uint16_t *)nx_guest_ptr(pc + 2);
        int32_t off = (int32_t)(((first & 0x7FF) << 11) | (second & 0x7FF) << 1);
        off = (off << 9) >> 9; // sign extend 22-bit byte offset
        uint32_t next = pc + 4;
        R(14) = next | 1;
        if ((second & 0xF800) == 0xF800) { // BL
            c->r[15] = next + (uint32_t)off;
            return;
        }
        if ((second & 0xF800) == 0xE800) { // BLX
            uint32_t target = (next & ~3u) + (uint32_t)off;
            c->cpsr &= ~CPSR_T;
            c->r[15] = target & ~3u;
            return;
        }
        nx_cpu_fault(c, insn, "thumb long branch");
        return;
    }
    nx_cpu_fault(c, insn, "thumb");
}
