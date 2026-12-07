// ------------------------------------------------------------------ media (011 space)
// ARMv6 DSP/media instructions.  Only the encodings a 2010 armv6 iOS game actually emits are
// implemented; anything else is reported with its raw word so it can be added on demand.
static void arm_media(Cpu *c, uint32_t insn) {
    uint32_t rd = (insn >> 12) & 0xF, rn = (insn >> 16) & 0xF, rm = insn & 0xF, rs = (insn >> 8) & 0xF;

    // REV / REV16 / REVSH / RBIT
    if ((insn & 0x0FF00FF0) == 0x06BF0F30) { R(rd) = __builtin_bswap32(R(rm)); return; }
    if ((insn & 0x0FF00FF0) == 0x06BF0FB0) {
        uint32_t v = R(rm);
        R(rd) = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
        return;
    }
    if ((insn & 0x0FF00FF0) == 0x06FF0FB0) {
        int32_t sv = (int16_t)(R(rm) & 0xFFFF);
        R(rd) = (uint32_t)(((sv & 0xFF) << 8) | ((sv >> 8) & 0xFF));
        return;
    }
    if ((insn & 0x0FF00FF0) == 0x06FF0F30) {
        uint32_t v = R(rm), r = 0;
        for (int i = 0; i < 32; i++) r |= ((v >> i) & 1) << (31 - i);
        R(rd) = r;
        return;
    }
    // CLZ
    if ((insn & 0x0FFF0FF0) == 0x016F0F10) {
        uint32_t v = R(rm), n = 32;
        if (v) { n = 0; while (!(v & 0x80000000u)) { v <<= 1; n++; } }
        R(rd) = n;
        return;
    }
    // MRS / MSR
    if ((insn & 0x0FBF0FFF) == 0x010F0000) { R(rd) = c->cpsr; return; }
    if ((insn & 0x0FBF0FFF) == 0x014F0000) { R(rd) = c->spsr; return; }
    if ((insn & 0x0FB0FFF0) == 0x0120F000) {
        uint32_t mask = (insn >> 16) & 0xF, v = R(rm), m = 0;
        if (mask & 8) m |= 0xFF000000u;
        if (mask & 4) m |= 0x00FF0000u;
        if (mask & 2) m |= 0x0000FF00u;
        if (mask & 1) m |= 0x000000FFu;
        if (!(insn & (1u << 22))) c->cpsr = (c->cpsr & ~m) | (v & m);
        else c->spsr = v;
        return;
    }
    if ((insn & 0x0FB0F000) == 0x0320F000) {
        uint32_t mask = (insn >> 16) & 0xF, rot = ((insn >> 8) & 0xF) * 2, imm = insn & 0xFF;
        uint32_t v = rot ? ((imm >> rot) | (imm << (32 - rot))) : imm, m = 0;
        if (mask & 8) m |= 0xFF000000u;
        if (mask & 4) m |= 0x00FF0000u;
        if (mask & 2) m |= 0x0000FF00u;
        if (mask & 1) m |= 0x000000FFu;
        if (!(insn & (1u << 22))) c->cpsr = (c->cpsr & ~m) | (v & m);
        else c->spsr = v;
        return;
    }
    // BX / BLX / BXJ
    if ((insn & 0x0FFFFFF0) == 0x012FFF10) { branch_exchange(c, R(rm)); return; }
    if ((insn & 0x0FFFFFF0) == 0x012FFF30) { uint32_t t = R(rm); R(14) = c->r[15]; branch_exchange(c, t); return; }
    if ((insn & 0x0FFFFFF0) == 0x012FFF20) { branch_exchange(c, R(rm)); return; }
    // BKPT
    if ((insn & 0x0FF000F0) == 0x01200070) { nx_cpu_fault(c, insn, "BKPT"); return; }

    // Sign/zero extend: SXTB/SXTH/UXTB/UXTH (rotated) and the *TAB/*TAH add forms, plus *TB16.
    if ((insn & 0x0F800070) == 0x06800070) {
        int is_u = (insn & (1u << 22)) != 0;
        uint32_t v = R(rm);
        uint32_t ext;
        if (insn & (1u << 21)) { // 8/16-bit single extend (bit20: 0=byte, 1=halfword)
            uint32_t rot = ((insn >> 10) & 3) * 8;
            if (rot) v = (v >> rot) | (v << (32 - rot));
            if (insn & (1u << 20)) ext = is_u ? (v & 0xFFFF) : (uint32_t)(int32_t)(int16_t)v;
            else ext = is_u ? (v & 0xFF) : (uint32_t)(int32_t)(int8_t)v;
        } else { // 16-bit halves
            uint32_t lo, hi;
            if (is_u) {
                lo = v & 0xFFFF; hi = (v >> 16) & 0xFFFF;
            } else {
                lo = (uint32_t)(int32_t)(int16_t)(v & 0xFFFF);
                hi = (uint32_t)((int32_t)(int16_t)(v >> 16) << 16);
            }
            ext = (lo & 0xFFFF) | (hi & 0xFFFF0000u);
        }
        if (rn == 0xF) R(rd) = ext;
        else R(rd) = R(rn) + ext;
        return;
    }
    // PKHBT / PKHTB
    if ((insn & 0x0FF00030) == 0x06800010) {
        uint32_t sh = (insn >> 7) & 0x1F;
        uint32_t carry = C_FLAG ? 1 : 0;
        uint32_t v = shift_imm(R(rm), (insn & (1u << 6)) ? 2 : 0, sh, &carry);
        if (insn & (1u << 6)) R(rd) = (R(rn) & 0xFFFF0000u) | (v & 0xFFFF);      // PKHTB
        else R(rd) = (R(rn) & 0xFFFFu) | (v & 0xFFFF0000u);                       // PKHBT
        return;
    }
    // SEL
    if ((insn & 0x0FF00FF0) == 0x06800FB0) {
        R(rd) = (R(rn) & 0xFFFFu) | (R(rm) & 0xFFFF0000u);
        return;
    }
    // QADD/QSUB/QDADD/QDSUB
    if ((insn & 0x0FF000F0) == 0x01000050) {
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
        return;
    }
    // SSAT / USAT
    if ((insn & 0x0FB00010) == 0x06A00010) {
        uint32_t sat = (insn >> 16) & 0x1F;
        int is_u = (insn & (1u << 22)) != 0;
        uint32_t carry = C_FLAG ? 1 : 0;
        uint32_t v = shift_imm(R(rm), (insn >> 5) & 3, (insn >> 7) & 0x1F, &carry);
        if (is_u) R(rd) = sat_u32((int64_t)(int32_t)v, sat ? (int)sat : 32);
        else if (sat == 0) R(rd) = v;
        else R(rd) = sat_s32((int64_t)(int32_t)v, (int)sat + 1);
        return;
    }
    // DSP multiplies
    if ((insn & 0x0FF00090) == 0x01000080) { // SMLAxy
        uint32_t a = R(rm), b = R(rs);
        if (insn & (1u << 6)) a >>= 16;
        if (insn & (1u << 5)) b >>= 16;
        R(rd) = (uint32_t)((int32_t)(int16_t)a * (int32_t)(int16_t)b) + R(rn);
        return;
    }
    if ((insn & 0x0FF00090) == 0x01600080) { // SMULxy
        uint32_t a = R(rm), b = R(rs);
        if (insn & (1u << 6)) a >>= 16;
        if (insn & (1u << 5)) b >>= 16;
        R(rd) = (uint32_t)((int32_t)(int16_t)a * (int32_t)(int16_t)b);
        return;
    }
    if ((insn & 0x0FF00090) == 0x01400080) { // SMLALxy
        uint32_t a = R(rm), b = R(rs);
        if (insn & (1u << 6)) a >>= 16;
        if (insn & (1u << 5)) b >>= 16;
        int64_t acc = (int64_t)(((uint64_t)R(rn) << 32) | R(rd));
        acc += (int64_t)(int32_t)(int16_t)a * (int32_t)(int16_t)b;
        R(rd) = (uint32_t)acc;
        R(rn) = (uint32_t)(acc >> 32);
        return;
    }
    if ((insn & 0x0FF000B0) == 0x012000A0) { // SMULWy
        int64_t p = (int64_t)(int32_t)R(rm) * (int32_t)(int16_t)(R(rs) >> 16);
        R(rd) = (uint32_t)(p >> 16);
        return;
    }
    if ((insn & 0x0FF000B0) == 0x01200080) { // SMLAWy
        int64_t p = (int64_t)(int32_t)R(rm) * (int32_t)(int16_t)(R(rs) >> 16);
        R(rd) = (uint32_t)((p >> 16) + R(rn));
        return;
    }
    nx_cpu_fault(c, insn, "media 011");
}
