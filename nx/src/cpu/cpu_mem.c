// Guest memory: one contiguous window in the host address space.  Guest addresses are 32-bit and
// are translated here, so the game image / heap can live anywhere on the host (incl. 64-bit).
#include <string.h>

#include "cpu_arm.h"
#include "../host/nx_log.h"

uint8_t *g_guest_mem;
uint32_t g_guest_base;
uint32_t g_guest_size;

void nx_cpu_fault(Cpu *c, uint32_t insn, const char *why) {
    nx_logf("[CPU] instruccion no implementada: %s insn=0x%08X pc=0x%08X lr=0x%08X", why, insn, c->last_pc, c->r[14]);
    c->stop_reason = CPU_STOP_UNDEF;
    c->stopped = 1;
}

static void bad_access(Cpu *c, uint32_t addr, const char *what) {
    nx_logf("[CPU] fault: %s en 0x%08X (pc 0x%08X, lr 0x%08X)", what, addr, c->last_pc, c->r[14]);
    c->stop_reason = CPU_STOP_MEM;
    c->stopped = 1;
}

uint8_t cpu_ld8(Cpu *c, uint32_t a) {
    if (!nx_guest_ok(a, 1)) { bad_access(c, a, "load8"); return 0; }
    return *(const uint8_t *)nx_guest_ptr(a);
}

uint16_t cpu_ld16(Cpu *c, uint32_t a) {
    if (!nx_guest_ok(a, 2)) { bad_access(c, a, "load16"); return 0; }
    const uint8_t *p = nx_guest_ptr(a);
    return (uint16_t)(p[0] | (p[1] << 8));
}

uint32_t cpu_ld32(Cpu *c, uint32_t a) {
    if (!nx_guest_ok(a, 4)) { bad_access(c, a, "load32"); return 0; }
    const uint8_t *p = nx_guest_ptr(a);
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    if (g_nx_store_watch_count) nx_mem_watch_load(c, a, v, 4);
    return v;
}

uint64_t cpu_ld64(Cpu *c, uint32_t a) {
    if (!nx_guest_ok(a, 8)) { bad_access(c, a, "load64"); return 0; }
    const uint8_t *p = nx_guest_ptr(a);
    uint64_t lo = cpu_ld32(c, a), hi = cpu_ld32(c, a + 4);
    (void)p;
    return lo | (hi << 32);
}

void cpu_st8(Cpu *c, uint32_t a, uint8_t v) {
    if (!nx_guest_ok(a, 1)) { bad_access(c, a, "store8"); return; }
    if (g_nx_store_watch_count) nx_store_watch_hit(c, a, v, 1);
    *(uint8_t *)nx_guest_ptr(a) = v;
}

void cpu_st16(Cpu *c, uint32_t a, uint16_t v) {
    if (!nx_guest_ok(a, 2)) { bad_access(c, a, "store16"); return; }
    if (g_nx_store_watch_count) nx_store_watch_hit(c, a, v, 2);
    uint8_t *p = nx_guest_ptr(a);
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

void cpu_st32(Cpu *c, uint32_t a, uint32_t v) {
    if (!nx_guest_ok(a, 4)) { bad_access(c, a, "store32"); return; }
    if (g_nx_store_watch_count) nx_store_watch_hit(c, a, v, 4);
    uint8_t *p = nx_guest_ptr(a);
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void cpu_st64(Cpu *c, uint32_t a, uint64_t v) {
    if (!nx_guest_ok(a, 8)) { bad_access(c, a, "store64"); return; }
    cpu_st32(c, a, (uint32_t)v);
    cpu_st32(c, a + 4, (uint32_t)(v >> 32));
}
