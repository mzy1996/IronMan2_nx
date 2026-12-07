// Iron Man 2 -> Nintendo Switch : ARMv6(+VFPv2) guest CPU.
//
// The iOS executable is a 32-bit ARMv6 Mach-O; Switch userland is AArch64 only (Horizon has no
// 32-bit EL0), so the original port's "map the Mach-O and jump into it" trick cannot work.  This
// interpreter executes the guest image instead.  It is deliberately a *plain* interpreter (no JIT):
// the goal is a correct, debuggable port; speed work comes after it boots.
//
// Design notes:
//  * Guest addresses are 32-bit and translated to host pointers by the arena window (see below), so
//    the guest image does not have to live below 4 GB on the host.  All guest memory accesses go
//    through this file, so guest pointers stay 32-bit values everywhere (no 32/64 pointer mixing).
//  * VFP short-vector mode (FPSCR.LEN != 0) is implemented natively.  The Vita port had to rewrite
//    those 162 blocks to NEON because the Cortex-A9 lacks VFPv2 vectors; an interpreter has no such
//    problem and this keeps the guest image byte-identical to the IPA.
//  * Host services (files, threads, GL, audio, ...) are reached with `svc #0`, r7 = syscall number,
//    r0..r5 = arguments (see nx/shim/include/nx_syscalls.h).  That keeps the guest-side runtime
//    (the original HLE layer) ABI-identical to the Vita build.
#pragma once

#include <stddef.h>
#include <stdint.h>

// ---------------------------------------------------------------- CPSR / FPSCR bits
#define CPSR_N 0x80000000u
#define CPSR_Z 0x40000000u
#define CPSR_C 0x20000000u
#define CPSR_V 0x10000000u
#define CPSR_Q 0x08000000u
#define CPSR_T 0x00000020u
#define CPSR_MODE_USER 0x10u

#define FPSCR_N 0x80000000u
#define FPSCR_Z 0x40000000u
#define FPSCR_C 0x20000000u
#define FPSCR_V 0x10000000u
#define FPSCR_QC 0x08000000u
#define FPSCR_IDC 0x00800000u
#define FPSCR_IXC 0x00000010u
#define FPSCR_UFC 0x00000008u
#define FPSCR_OFC 0x00000004u
#define FPSCR_DZC 0x00000002u
#define FPSCR_IOC 0x00000001u
#define FPSCR_RMODE (3u << 22)
#define FPSCR_STRIDE (3u << 20)
#define FPSCR_LEN (7u << 16)

typedef struct Cpu {
    uint32_t r[16];  // r13 = SP, r14 = LR, r15 = address of the instruction being executed
    uint32_t cpsr;
    uint32_t spsr;   // only SVC/und use it, and we intercept both
    uint32_t tpidruro; // CP15 c13,c0,3 (Darwin thread pointer), per guest thread

    // Exclusive monitor for LDREX/STREX (single-threaded approximation: address tag only).
    uint32_t excl_addr;
    int excl_valid;

    uint32_t s[32];  // VFP single registers as raw bit patterns (dN = s[2N+1]:s[2N])
    uint32_t fpscr;
    uint32_t fpexc;
    uint32_t fpsid;

    // Bookkeeping for diagnostics / syscalls.
    uint32_t svc_num;
    uint32_t svc_pc;
    uint32_t last_pc;   // PC of the last executed instruction (crash reports)
    uint32_t insn_count; // instructions retired (profiling)
    int      stopped;   // non-zero: cpu_run() must return
    int      stop_reason; // 0 = normal, 1 = svc exit, 2 = undefined instruction, 3 = bad memory
    int      irq_pending; // cooperative interrupt (used by the scheduler hook)
} Cpu;

enum {
    CPU_STOP_NONE = 0,
    CPU_STOP_EXIT = 1,
    CPU_STOP_UNDEF = 2,
    CPU_STOP_MEM = 3,
    CPU_STOP_BREAK = 4,
};

// ---------------------------------------------------------------- guest arena
// One contiguous window maps guest address space.  g_guest_base is the guest-side start (must be
// low enough that every guest pointer fits in 32 bits), g_guest_mem the host pointer.
extern uint8_t *g_guest_mem;
extern uint32_t g_guest_base;
extern uint32_t g_guest_size;

static inline int nx_guest_ok(uint32_t addr, uint32_t len) {
    return addr >= g_guest_base && (uint64_t)addr + len <= (uint64_t)g_guest_base + g_guest_size;
}

static inline uint8_t *nx_guest_ptr(uint32_t addr) { return g_guest_mem + (addr - g_guest_base); }

// Little-endian guest accessors (unaligned is allowed on ARMv6 for LDR/STR; LDRD/STRD need 4).
uint8_t  cpu_ld8(Cpu *c, uint32_t addr);
uint16_t cpu_ld16(Cpu *c, uint32_t addr);
uint32_t cpu_ld32(Cpu *c, uint32_t addr);
uint64_t cpu_ld64(Cpu *c, uint32_t addr);
void     cpu_st8(Cpu *c, uint32_t addr, uint8_t v);
void     cpu_st16(Cpu *c, uint32_t addr, uint16_t v);
void     cpu_st32(Cpu *c, uint32_t addr, uint32_t v);
void     cpu_st64(Cpu *c, uint32_t addr, uint64_t v);

// Host services.
uint32_t nx_sys_dispatch(Cpu *c); // reads r7 (number) and r0..r5, returns value for r0

// Run guest code.  `fn` may have bit 0 set (Thumb).  Returns 0 on CPU_STOP_EXIT (see c->stop_reason).
int  nx_cpu_run(Cpu *c, uint32_t fn, const uint32_t *args, int nargs);

// Interpreter entry points (cpu_arm.c handles both instruction sets).
void nx_arm_step(Cpu *c);
void nx_thumb_step(Cpu *c);

// VFP (cpu_vfp.c).
int  nx_vfp_mcr_mrc(Cpu *c, uint32_t insn, int is_read); // returns 1 if handled
void nx_vfp_cdp(Cpu *c, uint32_t insn);
int  nx_vfp_ldst(Cpu *c, uint32_t insn); // coprocessor load/store, returns 1 if handled

// Undefined-instruction reporting (implemented per platform; must not return).
void nx_cpu_fault(Cpu *c, uint32_t insn, const char *why);


// ---------------------------------------------------------------- instruction ring buffer
// Keeps the last N decoded instructions so a fault or a NaN can be traced back to the instruction that
// introduced the bad value (NX_NAN_TRACE / faults).
#define NX_RING 64
typedef struct {
    uint32_t pc, insn, r0, r1, r2, r3;
} NxRing;
extern NxRing g_nx_ring[NX_RING];
extern uint32_t g_nx_ring_pos;
void nx_ring_dump(const char *why);
// Statistics used by the log / profiler.
extern uint64_t g_insn_total;

// ---------------------------------------------------------------- debug watchpoints
// A watch logs the guest registers when the guest executes a given PC, optionally dumping a memory
// window relative to a register.  It is the cheapest way to observe game state without modifying the
// guest image: the host harness loads the list from `watches.txt` (see nx_arm_step / nx_watch_add).
// Format of each line:  pc  hits  skip  reg  offset  words
//   pc      address to match (exact)
//   hits    how many times to log (0 = disabled, -1 = unlimited)
//   skip    log only every (skip + 1)-th hit (0 = all)
//   reg     register used as the memory base, -1 = no memory dump
//   offset  byte offset from that register
//   words   number of 32-bit words to dump
#define NX_MAX_WATCH 16
typedef struct NxWatch {
    uint32_t pc;
    int hits, skip, reg, off, words;
    int seen;   // internal: hits so far
} NxWatch;

extern NxWatch g_nx_watch[NX_MAX_WATCH];
extern int g_nx_watch_count;

int  nx_watch_add(uint32_t pc, int hits, int skip, int reg, int off, int words);
int  nx_watch_load(const char *path); // returns the number of watches loaded, -1 if the file is absent
void nx_watch_hit(Cpu *c, uint32_t pc);

// Store watchpoints: log the pc/value of every store that writes a given guest address (use it to
// find who sets a game global).  Line syntax in watches.txt:  store <addr> <hits>
#define NX_MAX_STORE_WATCH 8
typedef struct NxStoreWatch {
    uint32_t addr;
    int hits, seen;
    int size; // width of the watched cell (1, 2 or 4)
} NxStoreWatch;

extern NxStoreWatch g_nx_store_watch[NX_MAX_STORE_WATCH];
extern int g_nx_store_watch_count;

int  nx_store_watch_add(uint32_t addr, int hits);
void nx_store_watch_hit(Cpu *c, uint32_t addr, uint32_t val, int size);
void nx_mem_watch_load(Cpu *c, uint32_t addr, uint32_t val, int size);
