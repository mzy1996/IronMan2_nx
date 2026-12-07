// Host-side harness: runs a flat ARMv6 image through the interpreter and dumps the result array that
// the guest publishes at 0x980E0000.  Used to diff the interpreter against native x86 results.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "../src/cpu/cpu_arm.h"

#define GUEST_BASE 0x98000000u
#define GUEST_SIZE 0x00400000u
#define IMAGE_ADDR 0x98000000u
#define STACK_TOP 0x980C0000u
#define RESULTS_ADDR 0x980E0000u

static FILE *g_log;

void nx_log_open(const char *path) { g_log = fopen(path, "w"); }
void nx_log_close(void) { if (g_log) fclose(g_log); g_log = NULL; }

void nx_logf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
    if (g_log) {
        va_start(ap, fmt);
        vfprintf(g_log, fmt, ap);
        va_end(ap);
        fputc('\n', g_log);
        fflush(g_log);
    }
}



// Minimal syscalls: 0 = exit.
uint32_t nx_sys_dispatch(Cpu *c) {
    switch (c->r[7]) {
    case 0:
        c->stopped = 1;
        c->stop_reason = CPU_STOP_EXIT;
        return 0;
    default:
        fprintf(stderr, "[SYS] syscall %u sin implementar (pc 0x%08X)\n", c->r[7], c->last_pc);
        c->stopped = 1;
        c->stop_reason = CPU_STOP_EXIT;
        return 0;
    }
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 2) { fprintf(stderr, "uso: %s guest.bin\n", argv[0]); return 2; }

    g_guest_base = GUEST_BASE;
    g_guest_size = GUEST_SIZE;
    g_guest_mem = (uint8_t *)calloc(1, GUEST_SIZE);
    if (!g_guest_mem) { fprintf(stderr, "sin memoria\n"); return 2; }

    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "no se puede abrir %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || (uint32_t)sz > GUEST_SIZE / 2) { fprintf(stderr, "tamano raro %ld\n", sz); return 2; }
    if (fread(g_guest_mem + (IMAGE_ADDR - GUEST_BASE), 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "lectura corta\n");
        return 2;
    }
    fclose(f);
    fprintf(stderr, "[trace] imagen %ld bytes en 0x%08X\n", sz, IMAGE_ADDR);

    Cpu *c = (Cpu *)calloc(1, sizeof(Cpu));
    c->r[13] = STACK_TOP;
    c->r[14] = 0;
    c->tpidruro = STACK_TOP;
    fprintf(stderr, "[trace] run\n");
    { extern int g_cpu_trace; g_cpu_trace = getenv("NX_TRACE") != NULL; }
    // Optional watchpoints (NX_WATCHES): same file format as nx/hosttest/watches.txt.
    if (getenv("NX_WATCHES")) nx_watch_load(getenv("NX_WATCHES"));
    nx_cpu_run(c, IMAGE_ADDR, NULL, 0);
    fprintf(stderr, "[trace] fin: reason=%d pc=0x%08X insns=%llu\n", c->stop_reason, c->last_pc,
            (unsigned long long)c->insn_count);

    const int32_t *res = (const int32_t *)(g_guest_mem + (RESULTS_ADDR - GUEST_BASE));
    int n = res[0];
    printf("n=%d\n", n);
    if (n < 0 || n > 250) { fprintf(stderr, "n invalido\n"); return 1; }
    for (int i = 0; i < n; i++) printf("r[%d]=%d\n", i, res[1 + i]);
    return c->stop_reason == CPU_STOP_EXIT ? 0 : 1;
}
