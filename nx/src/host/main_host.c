// Host test harness: runs the ARM32 guest runtime (nx/shim/build/shim.elf) on the interpreter, with
// the syscall layer and a null GL backend.  This is how the port is debugged without a Switch.
//
// The body runs inside a pthread with a large explicit stack: the interpreter + libc call chains are
// deeper than the default Windows/Cygwin stack on some hosts, and a stack exhaustion there presents
// as a silent fast exit (no atexit, no signal).
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nx_host.h"
#include "../cpu/cpu_arm.h"

static void raw_note(const char *path, const char *text) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        ssize_t r = write(fd, text, strlen(text));
        (void)r;
        close(fd);
    }
}

static void on_sig(int s) {
    char b[64];
    snprintf(b, sizeof(b), "signal=%d\n", s);
    raw_note("host_sig.txt", b);
    _Exit(3);
}

static void host_atexit(void) { raw_note("host_atexit.txt", "atexit\n"); }

static int g_argc;
static char **g_argv;
static int g_rc;

static void *body(void *unused) {
    (void)unused;
    const char *shim = g_argc > 1 ? g_argv[1] : "build/shim.elf";
    const char *log = g_argc > 2 ? g_argv[2] : "host_log.txt";
    const char *data_root = g_argc > 3 ? g_argv[3] : ".";
    const char *game_app = g_argc > 4 ? g_argv[4] : NULL;

    nx_plat_init();
    nx_set_paths(data_root, game_app);
    nx_log_open(log);
    nx_logf("[HOST] Iron Man 2 -> Switch, host test (interprete ARMv6)");
    nx_logf("[HOST] shim: %s", shim);
    {
        // Optional debug watchpoints (see cpu_arm.h).  Absent file = no watches.
        const char *wf = getenv("NX_WATCHES");
        if (nx_watch_load(wf && *wf ? wf : "watches.txt") > 0) nx_logf("[HOST] watches: %s", wf && *wf ? wf : "watches.txt");
    }

    g_guest_base = NX_GUEST_BASE;
    g_guest_size = NX_GUEST_SIZE;
    g_guest_mem = (uint8_t *)calloc(1, NX_GUEST_SIZE);
    if (!g_guest_mem) {
        nx_logf("[HOST] sin memoria para el arena (%u MB)", NX_GUEST_SIZE >> 20);
        g_rc = 1;
        return NULL;
    }

    uint32_t entry = nx_load_elf(shim);
    if (!entry) {
        g_rc = 1;
        return NULL;
    }

    Cpu *c = (Cpu *)calloc(1, sizeof(Cpu));
    c->r[13] = NX_MAIN_STACK;
    c->tpidruro = NX_MAIN_STACK;
    nx_logf("[HOST] ejecutando...");
    nx_cpu_run(c, entry, NULL, 0);
    raw_note("host_end.txt", "main returned normally\n");
    nx_logf("[HOST] fin: reason=%d pc=0x%08X lr=0x%08X insns=%llu", c->stop_reason, c->last_pc, c->r[14],
            (unsigned long long)c->insn_count);
    g_rc = 0;
    return NULL;
}

int main(int argc, char **argv) {
    atexit(host_atexit);
    signal(SIGSEGV, on_sig);
    signal(SIGABRT, on_sig);
    signal(SIGFPE, on_sig);
    g_argc = argc;
    g_argv = argv;

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 64u * 1024u * 1024u);
    pthread_t th;
    if (pthread_create(&th, &attr, body, NULL) != 0) {
        fprintf(stderr, "no se pudo crear el hilo principal\n");
        return 1;
    }
    pthread_join(th, NULL);
    return g_rc;
}
