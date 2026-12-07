// Vita SDK functions re-implemented over the nx syscall ABI (guest side, ARM32).
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "kubridge.h"
#include "psp2/nx_vita.h"

void nx_sys_exit(int code) __attribute__((noreturn));
uint32_t nx_sys6(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

// ---------------------------------------------------------------- logging
static void log_write(int level, const char *s) { nx_sys2(NX_SYS_LOG, (uint32_t)level, (uint32_t)s); }

void sceClibPrintf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    log_write(2, buf);
}

int sceClibSnprintf(char *s, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}

void nx_guest_log(int level, const char *s) { log_write(level, s); }

// ---------------------------------------------------------------- time / threads
uint64_t nx_sys_time_us(void);

int sceKernelGetProcessTimeWide(void) { return (int)nx_sys_time_us(); }
uint64_t sceKernelGetProcessTimeWide64(void) { return nx_sys_time_us(); }
void sceKernelDelayThread(SceUInt usec) { nx_sys1(NX_SYS_SLEEP, usec); }
void sceKernelExitProcess(int code) { nx_sys1(NX_SYS_EXIT, (uint32_t)code); nx_sys_exit(code); }
SceUID sceKernelGetThreadId(void) { return (SceUID)nx_sys0(NX_SYS_THREAD_SELF); }

typedef struct {
    int used;
    SceKernelThreadEntry entry;
    uint32_t stack_base, stack_size;
    uint32_t host_id;
    int priority;
    char name[32];
} th_rec;

static th_rec th[32];
static SceUID next_uid = 100;

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, int stackSize, int attr,
                             int cpuAffinityMask, const SceKernelThreadOptParam *opt) {
    (void)cpuAffinityMask;
    (void)attr;
    (void)opt;
    for (int i = 0; i < 32; i++) {
        if (!th[i].used) {
            th[i].used = 1;
            th[i].entry = entry;
            th[i].priority = priority;
            th[i].stack_size = (uint32_t)(stackSize > 0x10000 ? stackSize : 0x10000);
            th[i].stack_base = nx_sys1(NX_SYS_SBRK, th[i].stack_size);
            th[i].host_id = 0;
            snprintf(th[i].name, sizeof(th[i].name), "%s", name ? name : "guest");
            return next_uid++;
        }
    }
    return -1;
}

int sceKernelStartThread(SceUID thid, SceSize arglen, void *argp) {
    int i = (int)(thid - 100);
    if (i < 0 || i >= 32 || !th[i].used) return -1;
    uint32_t sp = (th[i].stack_base + th[i].stack_size) & ~7u;
    th[i].host_id = nx_sys4(NX_SYS_THREAD_CREATE, (uint32_t)th[i].entry, sp, (uint32_t)argp, arglen);
    return th[i].host_id ? 0 : -1;
}

int sceKernelWaitThreadEnd(SceUID thid, int *status, SceUInt *timeout) {
    (void)timeout;
    if (status) *status = 0;
    int i = (int)(thid - 100);
    if (i < 0 || i >= 32 || !th[i].used) return -1;
    nx_sys1(NX_SYS_THREAD_JOIN, th[i].host_id);
    th[i].used = 0;
    return 0;
}

int sceKernelWaitThreadEndCB(SceUID thid, int *status, SceUInt *timeout) { return sceKernelWaitThreadEnd(thid, status, timeout); }

int sceKernelDeleteThread(SceUID thid) {
    int i = (int)(thid - 100);
    if (i >= 0 && i < 32) th[i].used = 0;
    return 0;
}

// ---------------------------------------------------------------- semaphores / mutexes
static uint32_t sem_ids[64];
static int sem_used[64];
static SceUID next_sem = 200;

SceUID sceKernelCreateSema(const char *name, unsigned int attr, int init, int max, const SceKernelSemaOptParam *opt) {
    (void)name;
    (void)attr;
    (void)max;
    (void)opt;
    for (int i = 0; i < 64; i++) {
        if (!sem_used[i]) {
            sem_used[i] = 1;
            sem_ids[i] = nx_sys1(NX_SYS_SEMA_CREATE, (uint32_t)init);
            return next_sem++;
        }
    }
    return -1;
}

static int sem_index(SceUID id) {
    int i = (int)(id - 200);
    return (i >= 0 && i < 64 && sem_used[i]) ? i : -1;
}

int sceKernelWaitSema(SceUID semaid, int signal, SceUInt *timeout) {
    (void)signal;
    int i = sem_index(semaid);
    if (i < 0) return -1;
    uint32_t to = timeout ? *timeout : 0xFFFFFFFFu;
    return (int)nx_sys2(NX_SYS_SEMA_WAIT, sem_ids[i], to);
}

int sceKernelPollSema(SceUID semaid, int signal) {
    (void)signal;
    int i = sem_index(semaid);
    if (i < 0) return -1;
    return (int)nx_sys2(NX_SYS_SEMA_WAIT, sem_ids[i], 0);
}

int sceKernelSignalSema(SceUID semaid, int signal) {
    int i = sem_index(semaid);
    if (i < 0) return -1;
    for (int s = 0; s < signal; s++) nx_sys1(NX_SYS_SEMA_SIGNAL, sem_ids[i]);
    return 0;
}

int sceKernelDeleteSema(SceUID semaid) {
    int i = sem_index(semaid);
    if (i < 0) return -1;
    nx_sys1(NX_SYS_SEMA_DELETE, sem_ids[i]);
    sem_used[i] = 0;
    return 0;
}

SceUID sceKernelCreateMutex(const char *name, unsigned int attr, int init, const SceKernelMutexOptParam *opt) {
    return sceKernelCreateSema(name, attr, init ? 1 : 0, 1, NULL);
}
int sceKernelLockMutex(SceUID id, int count, SceUInt *timeout) {
    (void)count;
    return sceKernelWaitSema(id, 1, timeout);
}
int sceKernelUnlockMutex(SceUID id, int count) {
    (void)count;
    return sceKernelSignalSema(id, 1);
}
int sceKernelDeleteMutex(SceUID id) { return sceKernelDeleteSema(id); }

// ---------------------------------------------------------------- file system
int sceIoOpen(const char *file, int flags, SceMode mode) {
    (void)mode;
    uint32_t f = 0;
    if (flags & SCE_IO_O_RDONLY) f |= 1;
    if (flags & SCE_IO_O_WRONLY) f |= 2;
    if (flags & SCE_IO_O_RDWR) f |= 3;
    if (flags & SCE_IO_O_CREAT) f |= 4;
    if (flags & SCE_IO_O_TRUNC) f |= 8;
    if (flags & SCE_IO_O_APPEND) f |= 16;
    return (int)nx_sys3(NX_SYS_OPEN, (uint32_t)file, f, 0);
}
int sceIoClose(SceUID fd) { return (int)nx_sys1(NX_SYS_CLOSE, (uint32_t)fd); }
int sceIoRead(SceUID fd, void *data, SceSize size) {
    return (int)nx_sys3(NX_SYS_READ, (uint32_t)fd, (uint32_t)data, size);
}
int sceIoWrite(SceUID fd, const void *data, SceSize size) {
    return (int)nx_sys3(NX_SYS_WRITE, (uint32_t)fd, (uint32_t)data, size);
}
SceOff sceIoLseek(SceUID fd, SceOff offset, int whence) {
    return (SceOff)(int32_t)nx_sys3(NX_SYS_LSEEK, (uint32_t)fd, (uint32_t)offset, (uint32_t)whence);
}
int sceIoMkdir(const char *dir, SceMode mode) { return (int)nx_sys2(NX_SYS_MKDIR, (uint32_t)dir, mode); }
int sceIoRmdir(const char *dir) { return (int)nx_sys1(NX_SYS_UNLINK, (uint32_t)dir); }
int sceIoGetstat(const char *file, SceIoStat *stat) {
    if (!stat) return -1;
    memset(stat, 0, sizeof(*stat));
    return (int)nx_sys2(NX_SYS_STAT, (uint32_t)file, (uint32_t)stat);
}
SceUID sceIoDopen(const char *dirname) { return (SceUID)nx_sys1(NX_SYS_OPENDIR, (uint32_t)dirname); }
int sceIoDread(SceUID fd, SceIoDirent *dir) { return (int)nx_sys2(NX_SYS_READDIR, (uint32_t)fd, (uint32_t)dir); }
int sceIoDclose(SceUID fd) { return (int)nx_sys1(NX_SYS_CLOSEDIR, (uint32_t)fd); }

// ---------------------------------------------------------------- misc
int scePowerSetArmClockFrequency(int f) {
    (void)f;
    return 0;
}
int scePowerSetBusClockFrequency(int f) {
    (void)f;
    return 0;
}
int scePowerSetGpuClockFrequency(int f) {
    (void)f;
    return 0;
}
int scePowerSetGpuXbarClockFrequency(int f) {
    (void)f;
    return 0;
}
int sceSysmoduleLoadModule(int id) {
    (void)id;
    return 0;
}
int sceSysmoduleUnloadModule(int id) {
    (void)id;
    return 0;
}

int sceAppUtilInit(SceAppUtilInitParam *init, SceAppUtilBootParam *boot) {
    (void)init;
    (void)boot;
    return 0;
}
int sceAppUtilSystemParamGetInt(int id, int *value) {
    if (!value) return -1;
    *value = (int)nx_sys1(NX_SYS_INFO, (id == SCE_SYSTEM_PARAM_ID_LANG) ? NX_INFO_SYSTEM_LANG : NX_INFO_KIND);
    return 0;
}
int sceCommonDialogConfigParamInit(SceCommonDialogConfigParam *cfg) {
    if (cfg) memset(cfg, 0, sizeof(*cfg));
    return 0;
}
int sceCommonDialogSetConfigParam(const SceCommonDialogConfigParam *cfg) {
    (void)cfg;
    return 0;
}

int sceCtrlSetSamplingMode(int mode) {
    (void)mode;
    return 0;
}
int sceCtrlPeekBufferPositive(int port, SceCtrlData *pad, int count) {
    (void)port;
    (void)count;
    return (int)nx_sys2(NX_SYS_INPUT, (uint32_t)pad, 0);
}
int sceTouchSetSamplingState(int port, int state) {
    (void)port;
    (void)state;
    return 0;
}
int sceTouchPeek(int port, SceTouchData *data, int count) {
    (void)port;
    (void)count;
    return (int)nx_sys2(NX_SYS_INPUT, 0, (uint32_t)data);
}

int sceAudioOutOpenPort(int type, int len, int freq, int mode) {
    (void)type;
    (void)mode;
    return (int)nx_sys2(NX_SYS_AUDIO_OPEN, (uint32_t)len, (uint32_t)freq);
}
int sceAudioOutOutput(int port, const void *buf) { return (int)nx_sys2(NX_SYS_AUDIO_OUT, (uint32_t)port, (uint32_t)buf); }
int sceAudioOutReleasePort(int port) { return (int)nx_sys1(NX_SYS_AUDIO_CLOSE, (uint32_t)port); }
int sceAudioOutSetVolume(int port, int flag, int *vol) {
    (void)port;
    (void)flag;
    (void)vol;
    return 0;
}

// IME dialogs are not available; the game falls back to its own text field.
int sceImeDialogParamInit(SceImeDialogParam *p) {
    if (p) memset(p, 0, sizeof(*p));
    return 0;
}
int sceImeDialogInit(const SceImeDialogParam *p) {
    (void)p;
    return -1;
}
int sceImeDialogGetStatus(void) { return 0; }
int sceImeDialogGetResult(SceImeDialogResult *r) {
    if (r) memset(r, 0, sizeof(*r));
    return -1;
}
int sceImeDialogTerm(void) { return 0; }

// Entry point for game threads created through the Vita API (see darwin.c d_pthread_create on NX).
extern int thread_tramp_guest(void *t);
int nx_guest_thread_entry(SceSize args, void *argp) {
    void *t = *(void **)argp;
    (void)args;
    return thread_tramp_guest(t);
}

// ---------------------------------------------------------------- kubridge
static uintptr_t g_last_memblock;
int kuKernelAllocMemBlock(const char *name, int type, int size, SceKernelAllocMemBlockKernelOpt *opt) {
    (void)name;
    (void)type;
    (void)size;
    g_last_memblock = opt ? (uintptr_t)opt->field_C : 0;
    return 0; // the whole guest arena is already mapped by the host
}
int sceKernelGetMemBlockBase(int id, void **base) {
    (void)id;
    if (base) *base = (void *)g_last_memblock;
    return 0;
}
int kuKernelGetMemBlockBase(int id, void **base) {
    (void)id;
    (void)base;
    return -1; // macho.c only uses the requested address (opt.field_C)
}
void *kuKernelCpuUnrestrictedMemcpy(void *dst, const void *src, int len) {
    memcpy(dst, src, (size_t)len);
    return dst;
}
void kuKernelFlushCaches(const void *ptr, int len) {
    (void)ptr;
    (void)len;
}
