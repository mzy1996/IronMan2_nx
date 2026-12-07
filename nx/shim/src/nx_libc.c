// newlib glue for the guest runtime: every request becomes an nx syscall.
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>

#include <reent.h>

#include "nx_syscalls.h"

// newlib needs a valid per-process reent before any stdio/errno call; with -nostartfiles nothing
// initialises it (and a NULL _impure_ptr crashes on errno at offset 0x34).
extern struct _reent _impure_data;
void __sinit(struct _reent *);
int _fstat(int fd, struct stat *st);
int _stat(const char *path, struct stat *st);
int _mkdir(const char *path, int mode);
void nx_devoptab_install(void);
void nx_shim_init(void) {
    nx_devoptab_install();
    {
        char b[160];
        snprintf(b, sizeof b, "selftest int=%d uint=%u ll=%llu hex=%08X str=%s", 320, 480u,
                 1234567890123ull, 0xABCDEF, "ok");
        nx_sys2(NX_SYS_LOG, 0, (uint32_t)b);
    }
    { // libm/VFP dobles: gameswf calcula la capacidad de sus hash con log2() (import _log2).
        // NOTA (round 46): log2() del guest devuelve 0 aunque log() es correcto; ver PORT_STATUS.
        char b[120];
        union {
            double d;
            uint32_t u[2];
        } r;
        r.d = log2(15.0);
        snprintf(b, sizeof b, "selftest log2(15)=%08X.%08X", r.u[1], r.u[0]);
        nx_sys2(NX_SYS_LOG, 0, (uint32_t)b);
    }
    _impure_ptr = &_impure_data;
    __sinit(_impure_ptr);
}

#define SYS(n, a) nx_sys6((n), (a), 0, 0, 0, 0, 0)

void * _sbrk(ptrdiff_t incr) {
    uint32_t p = (uint32_t)nx_sys1(NX_SYS_SBRK, (uint32_t)incr);
    if (!p) {
        errno = ENOMEM;
        return (void *)-1;
    }
    return (void *)p;
}

// newlib's malloc uses the reentrant form, which libgloss provides as a weak symbol growing from
// the linker's nd.  Force it onto the nx heap so there is a single allocator.
void *_sbrk_r(struct _reent *r, ptrdiff_t incr) {
    (void)r;
    return _sbrk(incr);
}

int _write(int fd, const char *buf, int len) { return (int)nx_sys3(NX_SYS_WRITE, (uint32_t)fd, (uint32_t)buf, (uint32_t)len); }
int _read(int fd, char *buf, int len) { return (int)nx_sys3(NX_SYS_READ, (uint32_t)fd, (uint32_t)buf, (uint32_t)len); }
int _close(int fd) { return (int)nx_sys1(NX_SYS_CLOSE, (uint32_t)fd); }
int _lseek(int fd, int off, int whence) { return (int)nx_sys3(NX_SYS_LSEEK, (uint32_t)fd, (uint32_t)off, (uint32_t)whence); }
int _open(const char *path, int flags, int mode) {
    (void)mode;
    return (int)nx_sys2(NX_SYS_OPEN, (uint32_t)path, ((flags & 3) == 0) ? 1 : (uint32_t)flags);
}
// newlib's mkdir goes through the devoptab "FindDevice" path, which crashes on the guest's relative
// paths; this public override talks to nx directly.
int mkdir(const char *path, mode_t mode) {
    (void)mode;
    return (int)nx_sys2(NX_SYS_MKDIR, (uint32_t)path, 0777);
}


int _mkdir(const char *path, int mode) {
    (void)mode;
    return (int)nx_sys2(NX_SYS_MKDIR, (uint32_t)path, 0777);
}
int _chdir(const char *path) {
    (void)path;
    return 0;
}
char *_getcwd(char *buf, size_t len) {
    if (buf && len) buf[0] = 0;
    return buf;
}
int _unlink(const char *path) { return (int)nx_sys1(NX_SYS_UNLINK, (uint32_t)path); }
int _stat(const char *path, struct stat *st) {
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    uint32_t info[8];
    memset(info, 0, sizeof(info));
    int r = (int)nx_sys2(NX_SYS_STAT, (uint32_t)path, (uint32_t)info);
    if (r < 0) return r;
    st->st_size = (off_t)info[0];
    st->st_mode = (mode_t)(info[2] ? (S_IFDIR | 0755) : (S_IFREG | 0644));
    return 0;
}
int _fstat(int fd, struct stat *st) {
    (void)fd;
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    st->st_mode = S_IFCHR | 0644;
    return 0;
}
int _isatty(int fd) {
    (void)fd;
    return 1;
}
int _kill(int pid, int sig) {
    (void)pid;
    (void)sig;
    return -1;
}
int _getpid(void) { return 1; }

// Depuracion: el host decide si quiere trazas (NX_OBJC_TRACE) y objc.c muestrea los mensajes.
int nx_objc_trace_on(void) {
    static int v = -1;
    if (v < 0) v = (int)nx_sys1(NX_SYS_INFO, NX_INFO_DEBUG_TRACE);
    return v;
}
void nx_debug_msg(const char *cls, const char *sel) {
    char b[200];
    snprintf(b, sizeof b, "msg %s [%s]", cls ? cls : "?", sel ? sel : "?");
    nx_sys2(NX_SYS_LOG, 0, (uint32_t)(uintptr_t)b);
}

// Wall-clock time.  arm-none-eabi libgloss leaves _gettimeofday_r unimplemented (returns -1), and the
// guest's own System::CurrentTimeMillis() turns a failed gettimeofday into 0 - which makes the game's
// frame limiter (`while (now - last <= 24) ...`) spin forever.
//
// IMPORTANT: the guest is an iOS ARM32 binary, so its `struct timeval` is 8 bytes (32-bit time_t).
// This newlib is built with a 64-bit time_t, so using the header's struct here would write 16 bytes
// and clobber the caller's stack (it clobbered the frame pointer of Irrlicht's device ctor).  Fill
// the Darwin layout by hand.
#define NX_EPOCH_BASE 1262304000u // 2010-01-01T00:00:00Z
int _gettimeofday_r(struct _reent *r, struct timeval *tv, void *tz) {
    (void)r;
    (void)tz;
    if (!tv) {
        errno = EFAULT;
        return -1;
    }
    uint64_t us = nx_sys_time_us();
    uint32_t *p = (uint32_t *)(void *)tv; // { u32 tv_sec, u32 tv_usec }
    p[0] = NX_EPOCH_BASE + (uint32_t)(us / 1000000u);
    p[1] = (uint32_t)(us % 1000000u);
    return 0;
}
int _times(struct tms *t) {
    (void)t;
    return -1;
}
int _link(const char *a, const char *b) {
    (void)a;
    (void)b;
    return -1;
}
int _rename(const char *a, const char *b) {
    (void)a;
    (void)b;
    return -1;
}
void _exit(int code) {
    SYS(NX_SYS_EXIT, (uint32_t)code);
    for (;;) {}
}
