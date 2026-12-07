// Platform services for the host test (Windows/macOS/Linux).  The Switch version lives in
// nx_plat_switch.c and implements the same interface with libnx.
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "nx_host.h"
#include "../cpu/cpu_arm.h"

// ---------------------------------------------------------------- log
static FILE *g_log;
static int g_log_lines;

void nx_log_open(const char *path) {
    g_log = fopen(path, "w");
    if (!g_log) g_log = stderr;
}

void nx_log_raw(const char *s) {
    if (g_log) { fputs(s, g_log); fflush(g_log); }
}

void nx_logf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (g_log) {
        vfprintf(g_log, fmt, ap);
        fputc('\n', g_log);
        fflush(g_log);
    }
    va_end(ap);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
    g_log_lines++;
}

void nx_log_close(void) {
    if (g_log && g_log != stderr) fclose(g_log);
    g_log = NULL;
}

// ---------------------------------------------------------------- time / sleep
static uint64_t g_t0;

void nx_plat_init(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    g_t0 = (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

uint64_t nx_plat_time_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
    return now - g_t0;
}

void nx_plat_sleep_us(uint32_t us) {
    if (us == 0) {
        sched_yield();
        return;
    }
    usleep(us);
}

void nx_plat_sleep_frames(void) { usleep(1000); }

uint32_t nx_plat_thread_self(void) { return (uint32_t)(uintptr_t)pthread_self(); }

// ---------------------------------------------------------------- threads
typedef struct {
    uint32_t entry, stack, argp, arglen;
    Cpu *cpu;
    volatile int done;
} thread_start;

// Guest-visible handles must fit in 32 bits, so they are table indices, never host pointers.
#define MAX_GTHREADS 32
static thread_start *g_threads[MAX_GTHREADS];

static void *thread_trampoline(void *p) {
    thread_start *t = (thread_start *)p;
    Cpu *c = (Cpu *)calloc(1, sizeof(Cpu));
    c->r[13] = t->stack;
    c->r[0] = t->arglen;
    c->r[1] = t->argp;
    c->r[14] = 0;
    c->tpidruro = t->stack;
    t->cpu = c;
    nx_logf("[HOST] hilo de invitado 0x%08X sp=0x%08X", t->entry, t->stack);
    nx_cpu_run(c, t->entry, NULL, 0);
    nx_logf("[HOST] hilo de invitado terminado (reason %d pc 0x%08X)", c->stop_reason, c->last_pc);
    free(c);
    t->cpu = NULL;
    t->done = 1;
    return NULL;
}

void *nx_plat_thread_create(uint32_t entry, uint32_t stack, uint32_t argp, uint32_t arglen, const char *name) {
    (void)name;
    int slot = -1;
    for (int i = 0; i < MAX_GTHREADS; i++)
        if (!g_threads[i]) { slot = i; break; }
    if (slot < 0) return NULL;
    thread_start *t = (thread_start *)calloc(1, sizeof(*t));
    t->entry = entry;
    t->stack = stack;
    t->argp = argp;
    t->arglen = arglen;
    g_threads[slot] = t;
    pthread_t th;
    if (pthread_create(&th, NULL, thread_trampoline, t) != 0) {
        g_threads[slot] = NULL;
        free(t);
        return NULL;
    }
    pthread_detach(th);
    return (void *)(uintptr_t)(slot + 1);
}

void nx_plat_thread_join(void *handle) {
    int slot = (int)(uintptr_t)handle - 1;
    if (slot < 0 || slot >= MAX_GTHREADS || !g_threads[slot]) return;
    thread_start *t = g_threads[slot];
    while (!t->done) usleep(1000);
    g_threads[slot] = NULL;
    free(t);
}

// ---------------------------------------------------------------- file system
// Guest paths look like "/ironman2/game_app/..." (the runtime's DATA_PATH).  NX_DATA_ROOT maps them
// to the host directory that holds `ironman2/`.
static const char *g_data_root = ".";
static const char *g_game_app;
void nx_set_paths(const char *data_root, const char *game_app) {
    if (data_root) g_data_root = data_root;
    if (game_app) g_game_app = game_app;
}
static const char *data_root(void) { return g_data_root; }

void nx_map_path_pub(const char *in, char *out, size_t n) {
    const char *p2 = in;
    if (!strncmp(p2, "/ironman2/", 10)) p2 += 1;
    const char *app = g_game_app;
    if (app && !strncmp(p2, "ironman2/game_app", 17)) {
        const char *rest = p2 + 17;
        if (*rest == '/') rest++;
        if (*rest) snprintf(out, n, "%s/%s", app, rest);
        else snprintf(out, n, "%s", app);
        return;
    }
    if (!strncmp(p2, "ironman2/", 9))
        snprintf(out, n, "%s/ironman2/%s", data_root(), p2 + 9);
    else if (!strncmp(in, "sdmc:/switch/ironman2/", 22))
        snprintf(out, n, "%s/ironman2/%s", data_root(), in + 22);
    else if (!strncmp(in, "ux0:data/ironman2/", 18))
        snprintf(out, n, "%s/ironman2/%s", data_root(), in + 18);
    else
        snprintf(out, n, "%s", in);
}

int nx_plat_stat(const char *path, uint32_t *size, uint32_t *is_dir, uint32_t *mtime) {
    char p[1024];
    nx_map_path_pub(path, p, sizeof(p));
    struct stat st;
    if (stat(p, &st) != 0) { nx_logf("[FS] stat %s -> %s: fallo", path, p); return -1; }
    if (size) *size = (uint32_t)st.st_size;
    if (is_dir) *is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
    if (mtime) *mtime = (uint32_t)st.st_mtime;
    return 0;
}

int nx_plat_mkdir(const char *path) {
    char p[1024];
    nx_map_path_pub(path, p, sizeof(p));
    return mkdir(p, 0777) == 0 ? 0 : -1;
}

int nx_plat_unlink(const char *path) {
    char p[1024];
    nx_map_path_pub(path, p, sizeof(p));
    return remove(p) == 0 ? 0 : -1;
}

typedef struct {
    DIR *d;
    char path[1024];
} nx_dirh;

#define MAX_GDIRS 32
static nx_dirh *g_dirs[MAX_GDIRS];

void *nx_plat_opendir(const char *path) {
    char p[1024];
    nx_map_path_pub(path, p, sizeof(p));
    DIR *d = opendir(p);
    if (!d) {
        nx_logf("[FS] opendir %s -> %s: fallo", path, p);
        return NULL;
    }
    int slot = -1;
    for (int i = 0; i < MAX_GDIRS; i++)
        if (!g_dirs[i]) { slot = i; break; }
    if (slot < 0) { closedir(d); return NULL; }
    nx_dirh *h = (nx_dirh *)calloc(1, sizeof(*h));
    h->d = d;
    snprintf(h->path, sizeof(h->path), "%s", p);
    g_dirs[slot] = h;
    return (void *)(uintptr_t)(slot + 1);
}

int nx_plat_readdir(void *vh, nx_dirent *out) {
    int slot = (int)(uintptr_t)vh - 1;
    if (slot < 0 || slot >= MAX_GDIRS || !g_dirs[slot]) return 0;
    nx_dirh *h = g_dirs[slot];
    struct dirent *e;
    while ((e = readdir(h->d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(out->name, sizeof(out->name), "%s", e->d_name);
        char p[2048];
        snprintf(p, sizeof(p), "%s/%s", h->path, e->d_name);
        struct stat st;
        if (stat(p, &st) == 0) {
            out->size = (uint32_t)st.st_size;
            out->is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
            out->mtime = (uint32_t)st.st_mtime;
        } else {
            out->size = 0;
            out->is_dir = 0;
            out->mtime = 0;
        }
        return 1;
    }
    return 0;
}

void nx_plat_closedir(void *vh) {
    int slot = (int)(uintptr_t)vh - 1;
    if (slot < 0 || slot >= MAX_GDIRS || !g_dirs[slot]) return;
    nx_dirh *h = g_dirs[slot];
    closedir(h->d);
    free(h);
    g_dirs[slot] = NULL;
}

// ---------------------------------------------------------------- inflate
// CgBI PNGs (src/source/cgbi.c) ask the host for the raw-deflate step; nx_inflate.c implements it so
// the host test can decode them too (it used to answer -1, leaving every CgBI texture undecoded).
int nx_inflate_raw(void *dst, uint32_t *dst_len, const void *src, uint32_t src_len);

int nx_plat_inflate(void *dst, uint32_t *dst_len, const void *src, uint32_t src_len, int window_bits) {
    (void)window_bits; // raw deflate: zlib is called with -15 and so is this
    return nx_inflate_raw(dst, dst_len, src, src_len);
}
