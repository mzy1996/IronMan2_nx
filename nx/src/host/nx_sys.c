// NX_SYS_* dispatch: the "kernel" the interpreted ARM32 runtime talks to.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pthread.h>
#include <time.h>

#include "nx_host.h"
#include "../cpu/cpu_arm.h"
#include "../../shim/include/nx_syscalls.h"

extern uint32_t nx_gl_call(uint32_t fn, uint32_t nargs, const uint32_t *args);

// ---------------------------------------------------------------- guest layouts (mirror of the shim headers)
typedef struct {
    uint16_t year, month, day, hour, minute, second;
    uint32_t microsecond;
} g_datetime;

typedef struct {
    uint32_t st_mode;
    uint32_t st_attr;
    uint64_t st_size;
    g_datetime st_ctime_, st_atime_, st_mtime_;
    uint32_t st_private[6];
} g_iostat;

typedef struct {
    g_iostat d_stat;
    char d_name[256];
    void *d_private;
    int dummy;
} g_iodirent;

typedef struct {
    uint32_t timeStamp;
    uint32_t buttons;
    uint8_t lx, ly, rx, ry;
    uint8_t lt, rt;
    uint8_t reserved[4];
} g_ctrl;

typedef struct {
    uint64_t timeStamp;
    uint32_t status;
    uint32_t reportNum;
    struct { uint8_t id, force; int16_t x, y; int16_t reserved; } report[8];
} g_touch;

// ---------------------------------------------------------------- heap
static uint32_t g_sbrk = NX_SBRK_START;

// ---------------------------------------------------------------- files
#define MAX_FILES 64
static FILE *g_files[MAX_FILES];

static void fill_stat(g_iostat *st, uint32_t size, uint32_t is_dir, uint32_t mtime) {
    memset(st, 0, sizeof(*st));
    st->st_mode = is_dir ? 0040755 : 0100644;
    st->st_size = size;
    st->st_mtime_.year = 2024;
    st->st_mtime_.month = 1;
    st->st_mtime_.day = 1;
    st->st_mtime_.hour = 12;
}

// ---------------------------------------------------------------- semaphores
typedef struct {
    int used;
    int count;
    pthread_mutex_t m;
    pthread_cond_t cv;
} g_sema;

static g_sema g_semas[64];

// ---------------------------------------------------------------- dispatch
uint32_t nx_sys_dispatch(Cpu *c) {
    uint32_t n = c->r[7];
    { static int dbg = -1; if (dbg < 0) dbg = getenv("NX_SYS_TRACE") ? 2000 : 0; if (dbg > 0) { dbg--; nx_logf("[SYS] %u a0=0x%08X a1=0x%08X a2=0x%08X", n, c->r[0], c->r[1], c->r[2]); } }
    uint32_t a0 = c->r[0], a1 = c->r[1], a2 = c->r[2], a3 = c->r[3], a4 = c->r[4], a5 = c->r[5];
    {
        // Blocking-ish syscalls: log the first few with the thread, so a stalled guest thread can be
        // identified from the tail of the log.
        static int blk;
        if (blk < 400 && (n == NX_SYS_SLEEP || n == NX_SYS_THREAD_JOIN || n == NX_SYS_SEMA_WAIT ||
                          n == NX_SYS_SEMA_SIGNAL || n == NX_SYS_READ || n == NX_SYS_WRITE)) {
            blk++;
            nx_logf("[SYS] t=%08X n=%u a0=0x%08X a1=0x%08X", c->tpidruro, n, a0, a1);
        }
    }
    switch (n) {
    case NX_SYS_EXIT:
        nx_logf("[SYS] exit(%u) desde 0x%08X", a0, c->svc_pc);
        for (int _i = 0; _i < 96; _i++) {
            uint32_t _a = c->r[13] + (uint32_t)_i * 4;
            if (!nx_guest_ok(_a, 4)) break;
            uint32_t _v = *(const uint32_t *)nx_gptr(_a);
            if (_v >= 0x90000000u && _v < 0x90200000u) nx_logf("[EXITSTK] +%d = 0x%08X", _i * 4, _v);
        }
        c->stopped = 1;
        c->stop_reason = CPU_STOP_EXIT;
        return 0;

    case NX_SYS_LOG: {
        const char *s = nx_gstr(a1);
        // The thread tag makes it possible to tell which guest thread is doing what (the runtime has
        // a main run loop plus the game/audio/background threads).
        nx_logf("[GUEST] t=%05X %s", c->tpidruro >> 12, s);
        (void)a0;
        return 0;
    }

    case NX_SYS_TIME_US: {
        uint64_t t = nx_plat_time_us();
        c->r[1] = (uint32_t)(t >> 32);
        return (uint32_t)t;
    }

    case NX_SYS_SBRK: {
        uint32_t size = a0;
        uint32_t old = g_sbrk;
        size = (size + 15u) & ~15u;
        if (g_sbrk + size > NX_SBRK_END) {
            nx_logf("[SYS] sbrk sin memoria (+%u, usado %u MB)", size, (g_sbrk - NX_SBRK_START) >> 20);
            return 0;
        }
        g_sbrk += size;
        return old;
    }

    case NX_SYS_OPEN: {
        const char *path = nx_gstr(a0);
        uint32_t f = a1;
        const char *mode = (f & 3) == 1 ? "rb" : ((f & 3) == 2 ? "wb" : "rb+");
        char p[1024];
        extern void nx_map_path_pub(const char *in, char *out, size_t n);
        nx_map_path_pub(path, p, sizeof(p));
        FILE *fp = fopen(p, mode);
        if (!fp && (f & 4)) fp = fopen(p, "wb+");
        if (!fp) { nx_logf("[FS] no se puede abrir %s", p); return (uint32_t)-1; }
        {   // Lista de ficheros abiertos con exito (una vez cada uno): sirve para ver que carga el juego.
            static char seen[96][160];
            static int nseen;
            int got = 0;
            for (int k = 0; k < nseen; k++) if (!strcmp(seen[k], p)) { got = 1; break; }
            if (!got && nseen < 96) {
                snprintf(seen[nseen++], sizeof seen[0], "%s", p);
                fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
                nx_logf("[FS] abierto %s (%ld bytes)", p, sz);
            }
        }
        for (int i = 0; i < MAX_FILES; i++)
            if (!g_files[i]) {
                g_files[i] = fp;
                return (uint32_t)(i + 1);
            }
        fclose(fp);
        return (uint32_t)-1;
    }

    case NX_SYS_READ: {
        if (a0 == 0 || a0 > MAX_FILES || !g_files[a0 - 1]) return (uint32_t)-1;
        if (!nx_guest_ok(a1, a2)) { nx_logf("[SYS] READ con buffer invalido 0x%08X len %u", a1, a2); return (uint32_t)-1; }
        return (uint32_t)fread(nx_gptr(a1), 1, a2, g_files[a0 - 1]);
    }
    case NX_SYS_WRITE: {
        if (a0 == 0 || a0 > MAX_FILES || !g_files[a0 - 1]) return (uint32_t)-1;
        if (!nx_guest_ok(a1, a2)) { nx_logf("[SYS] WRITE con buffer invalido 0x%08X len %u", a1, a2); return (uint32_t)-1; }
        return (uint32_t)fwrite(nx_gptr(a1), 1, a2, g_files[a0 - 1]);
    }
    case NX_SYS_LSEEK: {
        if (a0 == 0 || a0 > MAX_FILES || !g_files[a0 - 1]) return (uint32_t)-1;
        int whence = (int)a2 == 0 ? SEEK_SET : ((int)a2 == 1 ? SEEK_CUR : SEEK_END);
        if (fseek(g_files[a0 - 1], (long)(int32_t)a1, whence) != 0) return (uint32_t)-1;
        return (uint32_t)ftell(g_files[a0 - 1]);
    }
    case NX_SYS_CLOSE: {
        if (a0 == 0 || a0 > MAX_FILES || !g_files[a0 - 1]) return (uint32_t)-1;
        fclose(g_files[a0 - 1]);
        g_files[a0 - 1] = NULL;
        return 0;
    }
    case NX_SYS_STAT: {
        uint32_t size = 0, is_dir = 0, mtime = 0;
        if (nx_plat_stat(nx_gstr(a0), &size, &is_dir, &mtime) != 0) return (uint32_t)-1;
        if (a1) fill_stat((g_iostat *)nx_gptr(a1), size, is_dir, mtime);
        return 0;
    }
    case NX_SYS_MKDIR: return (uint32_t)nx_plat_mkdir(nx_gstr(a0));
    case NX_SYS_UNLINK: return (uint32_t)nx_plat_unlink(nx_gstr(a0));

    case NX_SYS_OPENDIR: return (uint32_t)(uintptr_t)nx_plat_opendir(nx_gstr(a0));
    case NX_SYS_READDIR: {
        if (!nx_guest_ok(a1, 300)) { nx_logf("[SYS] READDIR con buffer invalido 0x%08X", a1); return 0; }
        nx_dirent d;
        memset(&d, 0, sizeof(d));
        if (nx_plat_readdir((void *)(uintptr_t)a0, &d) != 1) return 0;
        g_iodirent *out = (g_iodirent *)nx_gptr(a1);
        memset(out, 0, sizeof(*out));
        fill_stat(&out->d_stat, d.size, d.is_dir, d.mtime);
        snprintf(out->d_name, sizeof(out->d_name), "%s", d.name);
        return 1;
    }
    case NX_SYS_CLOSEDIR: nx_plat_closedir((void *)(uintptr_t)a0); return 0;

    case NX_SYS_THREAD_CREATE: {
        void *h = nx_plat_thread_create(a0, a1, a2, a3, "guest");
        return (uint32_t)(uintptr_t)h;
    }
    case NX_SYS_THREAD_JOIN: nx_plat_thread_join((void *)(uintptr_t)a0); return 0;
    case NX_SYS_THREAD_EXIT:
        c->stopped = 1;
        c->stop_reason = CPU_STOP_EXIT;
        return 0;
    case NX_SYS_THREAD_SELF: return nx_plat_thread_self();
    case NX_SYS_SLEEP: nx_plat_sleep_us(a0); return 0;

    case NX_SYS_SEMA_CREATE: {
        for (int i = 0; i < 64; i++)
            if (!g_semas[i].used) {
                g_semas[i].used = 1;
                g_semas[i].count = (int)a0;
                pthread_mutex_init(&g_semas[i].m, NULL);
                pthread_cond_init(&g_semas[i].cv, NULL);
                return (uint32_t)(i + 1);
            }
        return 0;
    }
    case NX_SYS_SEMA_WAIT: {
        { static int d; if (d < 30) { d++; nx_logf("[SEM] wait id=%u to=%u", a0, a1); } }
        int i = (int)a0 - 1;
        if (i < 0 || i >= 64 || !g_semas[i].used) return (uint32_t)-1;
        g_sema *s = &g_semas[i];
        pthread_mutex_lock(&s->m);
        if (a1 == 0) { // poll
            int ok = s->count > 0;
            if (ok) s->count--;
            pthread_mutex_unlock(&s->m);
            return ok ? 0 : (uint32_t)-1;
        }
        if (a1 == 0xFFFFFFFFu) {
            while (s->count <= 0) pthread_cond_wait(&s->cv, &s->m);
        } else {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += a1 / 1000000u;
            ts.tv_nsec += (long)(a1 % 1000000u) * 1000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            while (s->count <= 0) {
                if (pthread_cond_timedwait(&s->cv, &s->m, &ts) != 0) {
                    pthread_mutex_unlock(&s->m);
                    return (uint32_t)-1; // timeout (the guest expects ETIMEDOUT-style failure)
                }
            }
        }
        s->count--;
        pthread_mutex_unlock(&s->m);
        return 0;
    }
    case NX_SYS_SEMA_SIGNAL: {
        { static int d; if (d < 30) { d++; nx_logf("[SEM] signal id=%u", a0); } }
        int i = (int)a0 - 1;
        if (i < 0 || i >= 64 || !g_semas[i].used) return (uint32_t)-1;
        pthread_mutex_lock(&g_semas[i].m);
        g_semas[i].count++;
        pthread_cond_signal(&g_semas[i].cv);
        pthread_mutex_unlock(&g_semas[i].m);
        return 0;
    }
    case NX_SYS_SEMA_DELETE: {
        int i = (int)a0 - 1;
        if (i >= 0 && i < 64) g_semas[i].used = 0;
        return 0;
    }

    case NX_SYS_GL: {
        // NX_GLSTACK=1: volcar la pila del invitado en la primera llamada de cada funcion GL, para
        // saber desde que codigo del juego se llama (util para las matrices corruptas).
        {
            static int seen[256];
            uint32_t fn = a0 & 0xFF;
            if (getenv("NX_GLSTACK") && fn < 256 && !seen[fn]) {
                seen[fn] = 1;
                uint32_t sp = c->r[13];
                nx_logf("[GLSTK] gl#%u sp=0x%08X lr=0x%08X", fn, sp, c->r[14]);
                for (int i = 0; i < 512; i++) {
                    uint32_t v = 0;
                    if (nx_guest_ok(sp + i * 4, 4)) { memcpy(&v, nx_guest_ptr(sp + i * 4), 4); }
                    if (v >= 0x98001000u && v < 0x984C8000u) nx_logf("[GLSTK]   +%02d 0x%08X (codigo)", i * 4, v);
                }
            }
        }
        return nx_gl_call(a0, a1, (const uint32_t *)nx_gptr(a2));
    }
    case NX_SYS_GL_HOST: return (uint32_t)nx_gl_host(a0, a1, a2);

    case NX_SYS_INPUT: {
        if (a0) memset(nx_gptr(a0), 0, sizeof(g_ctrl));
        if (a1) memset(nx_gptr(a1), 0, sizeof(g_touch));
        return 0;
    }
    case NX_SYS_AUDIO_OPEN: return 1;
    case NX_SYS_AUDIO_OUT: {
        static uint32_t out_count;
        if ((out_count++ & 3) == 0) nx_plat_sleep_us(1000);
        return 0;
    }
    case NX_SYS_AUDIO_CLOSE: return 0;

    case NX_SYS_INFO:
        switch (a0) {
        case NX_INFO_SYSTEM_LANG: return 1; // English
        case NX_INFO_SCREEN_W: return 1280;
        case NX_INFO_SCREEN_H: return 720;
        case NX_INFO_DEBUG_TRACE: return getenv("NX_OBJC_TRACE") ? 1 : 0;
        default: return 0;
        }

    case NX_SYS_ZLIB: return (uint32_t)nx_plat_inflate(nx_gptr(a0), (uint32_t *)(uintptr_t)a1, nx_gptr(a2), a3, (int)a4);

    case NX_SYS_FATAL:
        nx_logf("[SYS] fatal(%u) pc=0x%08X", a0, c->svc_pc);
        c->stopped = 1;
        c->stop_reason = CPU_STOP_EXIT;
        return 0;

    default:
        nx_logf("[SYS] syscall %u sin implementar (pc 0x%08X)", n, c->svc_pc);
        return 0;
    }
}
