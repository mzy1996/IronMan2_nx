// Nintendo Switch platform layer for the Iron Man 2 port.
//
// Implements the nx_plat_* / nx_gl_host interface declared in nx_host.h on top of libnx:
//   - guest arena          : one calloc'd 768 MB window (the interpreter translates guest -> host)
//   - log                  : sdmc:/switch/ironman2/log.txt
//   - time / sleep         : svcGetSystemTick() (armGetSystemTickFreq) and svcSleepThread()
//   - guest threads        : libnx threadCreate()/threadStart(), each running the interpreter
//   - file system          : libnx's newlib devoptabs (fopen/opendir on "sdmc:...")
//   - zlib                 : portlibs zlib (CgBI PNG textures)
//   - GL                   : EGL + mesa GLES1 (the same libraries nx/tools/probe links against)
//
// The GL *backend* stays where it already was: nx/src/host/nx_gl_dispatch.c maps the guest's GLES1
// calls to real GLES1 entry points, so this file only owns the EGL lifecycle and the swap.
#ifdef __SWITCH__

#include <EGL/egl.h>
#include <GLES/gl.h>
#include <switch.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <zlib.h>

#include "nx_host.h"
#include "../cpu/cpu_arm.h"

// ---------------------------------------------------------------- log
static FILE *g_log;

void nx_log_open(const char *path) {
    g_log = fopen(path, "w");
    if (!g_log) g_log = stdout;
}

void nx_log_raw(const char *s) {
    if (g_log) {
        fputs(s, g_log);
        fflush(g_log);
    }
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
}

void nx_log_close(void) {
    if (g_log && g_log != stdout) fclose(g_log);
    g_log = NULL;
}

// ---------------------------------------------------------------- time
static uint64_t g_t0_ticks;

void nx_plat_init(void) {
    // The libnx socket/fs services are initialised by the .nro entry (main_switch.c) before this.
    g_t0_ticks = svcGetSystemTick();
}

uint64_t nx_plat_time_us(void) {
    uint64_t f = armGetSystemTickFreq(); // Hz
    uint64_t dt = svcGetSystemTick() - g_t0_ticks;
    return f ? (dt * 1000000ull) / f : 0;
}

void nx_plat_sleep_us(uint32_t us) {
    if (!us) {
        svcSleepThread(0);
        return;
    }
    svcSleepThread((s64)us * 1000);
}

void nx_plat_sleep_frames(void) { svcSleepThread(1000000); }

// ---------------------------------------------------------------- threads
typedef struct {
    uint32_t entry, stack, argp, arglen;
    uint32_t id;
    Cpu *cpu;
    volatile int done;
    Thread th;
    void *host_stack;
} switch_thread;
static uint32_t g_next_thread_id = 1;

static void switch_thread_entry(void *p) {
    switch_thread *t = (switch_thread *)p;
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
}

void *nx_plat_thread_create(uint32_t entry, uint32_t stack, uint32_t argp, uint32_t arglen, const char *name) {
    (void)name;
    switch_thread *t = (switch_thread *)calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->entry = entry;
    t->stack = stack;
    t->argp = argp;
    t->arglen = arglen;
    t->id = g_next_thread_id++;
    // libnx needs its own host stack for the thread; the guest stack lives in the arena.
    const size_t host_stack_sz = 256 * 1024;
    t->host_stack = aligned_alloc(0x1000, host_stack_sz);
    if (!t->host_stack) {
        free(t);
        return NULL;
    }
    if (R_FAILED(threadCreate(&t->th, switch_thread_entry, t, t->host_stack, host_stack_sz, 0x2C, -2))) {
        free(t->host_stack);
        free(t);
        return NULL;
    }
    if (R_FAILED(threadStart(&t->th))) {
        threadClose(&t->th);
        free(t->host_stack);
        free(t);
        return NULL;
    }
    return t;
}

void nx_plat_thread_join(void *handle) {
    switch_thread *t = (switch_thread *)handle;
    if (!t) return;
    threadWaitForExit(&t->th);
    threadClose(&t->th);
    free(t->host_stack);
    free(t);
}

uint32_t nx_plat_thread_self(void) {
    // Opaque id for the guest; the main thread is 0 so the guest's "main" checks keep working.
    return (uint32_t)(uintptr_t)threadGetCurHandle();
}

// ---------------------------------------------------------------- file system
// Everything the guest sees as "ironman2/..." lives under sdmc:/switch/ironman2/.  The game bundle
// (IronMan2.app) is expected at sdmc:/switch/ironman2/game_app/.
static char g_data_root[256] = "sdmc:/switch/ironman2";
static char g_game_app[256] = "sdmc:/switch/ironman2/game_app";

void nx_set_paths(const char *data_root, const char *game_app) {
    if (data_root && *data_root) snprintf(g_data_root, sizeof(g_data_root), "%s", data_root);
    if (game_app && *game_app) snprintf(g_game_app, sizeof(g_game_app), "%s", game_app);
}

void nx_map_path_pub(const char *in, char *out, size_t n) {
    const char *p2 = in;
    if (!strncmp(p2, "/ironman2/", 10)) p2 += 1;
    if (!strncmp(p2, "ironman2/game_app", 17)) {
        const char *rest = p2 + 17;
        if (*rest == '/') rest++;
        if (*rest) snprintf(out, n, "%s/%s", g_game_app, rest);
        else snprintf(out, n, "%s", g_game_app);
        return;
    }
    if (!strncmp(p2, "ironman2/", 9)) {
        snprintf(out, n, "%s/%s", g_data_root, p2 + 9);
        return;
    }
    snprintf(out, n, "%s", in);
}

int nx_plat_stat(const char *path, uint32_t *size, uint32_t *is_dir, uint32_t *mtime) {
    char p[1024];
    nx_map_path_pub(path, p, sizeof(p));
    struct stat st;
    if (stat(p, &st) != 0) return -1;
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
} switch_dir;

void *nx_plat_opendir(const char *path) {
    char p[1024];
    nx_map_path_pub(path, p, sizeof(p));
    DIR *d = opendir(p);
    if (!d) return NULL;
    switch_dir *h = (switch_dir *)calloc(1, sizeof(*h));
    if (!h) {
        closedir(d);
        return NULL;
    }
    h->d = d;
    snprintf(h->path, sizeof(h->path), "%s", p);
    return h;
}

int nx_plat_readdir(void *vh, nx_dirent *out) {
    switch_dir *h = (switch_dir *)vh;
    if (!h || !out) return 0;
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
    switch_dir *h = (switch_dir *)vh;
    if (!h) return;
    closedir(h->d);
    free(h);
}

// ---------------------------------------------------------------- zlib (CgBI PNG textures)
int nx_plat_inflate(void *dst, uint32_t *dst_len, const void *src, uint32_t src_len, int window_bits) {
    z_stream s;
    memset(&s, 0, sizeof(s));
    if (inflateInit2(&s, window_bits ? window_bits : 15) != Z_OK) return -1;
    s.next_in = (Bytef *)src;
    s.avail_in = src_len;
    s.next_out = (Bytef *)dst;
    s.avail_out = *dst_len;
    int r = inflate(&s, Z_FINISH);
    *dst_len = (uint32_t)s.total_out;
    inflateEnd(&s);
    return (r == Z_STREAM_END || r == Z_OK) ? 0 : -1;
}

// ---------------------------------------------------------------- GL entry points mesa does not link
// libGLESv1_CM.a on Switch does not export the OES framebuffer-object / vertex-array / GLES2 entry
// points the dispatch table needs (PORT_STATUS round 19).  Resolve them through eglGetProcAddress on
// first use instead of dropping them.
#define GLFN(name, ret, args, callargs)                     \
    ret name args {                                         \
        static ret (*fn) args;                              \
        if (!fn) fn = (ret(*) args)eglGetProcAddress(#name); \
        if (fn) return fn callargs;                         \
        return (ret)0;                                      \
    }
#define GLFNV(name, args, callargs)                     \
    void name args {                                    \
        static void (*fn) args;                         \
        if (!fn) fn = (void(*) args)eglGetProcAddress(#name); \
        if (fn) fn callargs;                            \
    }

GLFNV(glBindFramebuffer, (unsigned target, unsigned fb), (target, fb))
GLFNV(glBindRenderbuffer, (unsigned target, unsigned rb), (target, rb))
GLFNV(glBlendEquation, (unsigned mode), (mode))
GLFNV(glBlendFuncSeparate, (unsigned a, unsigned b, unsigned c, unsigned d), (a, b, c, d))
GLFNV(glDeleteFramebuffers, (int n, const unsigned *ids), (n, ids))
GLFNV(glDeleteRenderbuffers, (int n, const unsigned *ids), (n, ids))
GLFNV(glGenFramebuffers, (int n, unsigned *ids), (n, ids))
GLFNV(glGenRenderbuffers, (int n, unsigned *ids), (n, ids))
GLFNV(glFramebufferRenderbuffer, (unsigned t, unsigned a, unsigned b, unsigned rb), (t, a, b, rb))
GLFNV(glFramebufferTexture2D, (unsigned t, unsigned a, unsigned b, unsigned tex, int lvl), (t, a, b, tex, lvl))
GLFNV(glRenderbufferStorage, (unsigned t, unsigned f, int w, int h), (t, f, w, h))
GLFNV(glGenerateMipmap, (unsigned t), (t))
GLFNV(glDeleteProgram, (unsigned p), (p))
GLFNV(glEnableVertexAttribArray, (unsigned i), (i))
GLFNV(glDisableVertexAttribArray, (unsigned i), (i))
GLFNV(glVertexAttribPointer, (unsigned i, int sz, unsigned type, unsigned char norm, int stride, const void *p),
      (i, sz, type, norm, stride, p))
GLFNV(glVertexAttrib4f, (unsigned i, float x, float y, float z, float w), (i, x, y, z, w))

// ---------------------------------------------------------------- EGL / GLES1
static EGLDisplay g_dpy = EGL_NO_DISPLAY;
static EGLContext g_ctx = EGL_NO_CONTEXT;
static EGLSurface g_surf = EGL_NO_SURFACE;

// Called by nx_gl_host(0, w, h): create the EGL display/context/surface with mesa's GLES1.
int nx_gl_host(uint32_t op, uint32_t a, uint32_t b) {
    if (op == 0) {
        g_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (g_dpy == EGL_NO_DISPLAY) return -1;
        if (!eglInitialize(g_dpy, NULL, NULL)) return -2;
        if (!eglBindAPI(EGL_OPENGL_ES_API)) return -3;

        const EGLint cfg_attr[] = {
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT,
            EGL_NONE
        };
        EGLConfig cfg;
        EGLint n = 0;
        if (!eglChooseConfig(g_dpy, cfg_attr, &cfg, 1, &n) || n < 1) return -4;

        const EGLint win_attr[] = {EGL_NONE};
        g_surf = eglCreateWindowSurface(g_dpy, cfg, nwindowGetDefault(), win_attr);
        if (g_surf == EGL_NO_SURFACE) return -5;

        const EGLint ctx_attr[] = {EGL_CONTEXT_CLIENT_VERSION, 1, EGL_NONE};
        g_ctx = eglCreateContext(g_dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
        if (g_ctx == EGL_NO_CONTEXT) return -6;
        if (!eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx)) return -7;
        nx_logf("[GL] EGL up: %s | %s", glGetString(GL_VENDOR), glGetString(GL_VERSION));
        return 0;
    }
    if (op == 1) { // swap
        if (g_dpy != EGL_NO_DISPLAY && g_surf != EGL_NO_SURFACE) eglSwapBuffers(g_dpy, g_surf);
        return 0;
    }
    return 0;
}

#endif // __SWITCH__
