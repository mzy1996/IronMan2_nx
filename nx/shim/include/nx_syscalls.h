// Syscall ABI between the ARM32 guest runtime (nx/shim, built with devkitARM) and the host
// (nx/src/host, AArch64 for Switch or x86-64 for the host test).
//
//   r7 = number, r0..r5 = arguments, svc #0, result in r0 (r1 too for 64-bit values).
//
// Guest pointers are 32-bit guest addresses; the host translates them with nx_guest_ptr().
#pragma once

#include <stdint.h>

enum {
    NX_SYS_EXIT = 0,        // (code)                        noreturn
    NX_SYS_LOG = 1,         // (level, const char *msg)
    NX_SYS_TIME_US = 2,     // () -> u64
    NX_SYS_SBRK = 3,        // (size) -> ptr
    NX_SYS_OPEN = 4,        // (path, flags, mode) -> fd
    NX_SYS_READ = 5,        // (fd, buf, len) -> n
    NX_SYS_WRITE = 6,       // (fd, buf, len) -> n
    NX_SYS_LSEEK = 7,       // (fd, off, whence) -> off
    NX_SYS_CLOSE = 8,       // (fd) -> 0
    NX_SYS_STAT = 9,        // (path, SceIoStat *) -> 0
    NX_SYS_MKDIR = 10,      // (path, mode)
    NX_SYS_UNLINK = 11,     // (path)
    NX_SYS_OPENDIR = 12,    // (path) -> handle
    NX_SYS_READDIR = 13,    // (handle, SceIoDirent *) -> 1 if filled
    NX_SYS_CLOSEDIR = 14,   // (handle)
    NX_SYS_THREAD_CREATE = 15, // (entry, stack, argp, arglen, name) -> id
    NX_SYS_THREAD_JOIN = 16,   // (id) -> 0
    NX_SYS_THREAD_EXIT = 17,   // (code)   ends the current guest thread
    NX_SYS_THREAD_SELF = 18,   // () -> id
    NX_SYS_SLEEP = 19,         // (microseconds)
    NX_SYS_SEMA_CREATE = 20,   // (initial) -> id
    NX_SYS_SEMA_WAIT = 21,     // (id, timeout_us) -> 0 ok / -1
    NX_SYS_SEMA_SIGNAL = 22,   // (id)
    NX_SYS_SEMA_DELETE = 23,   // (id)
    NX_SYS_GL = 24,            // (fn, nargs, uint32_t *args) -> ret
    NX_SYS_INPUT = 25,         // (pad_out, touch_out) -> buttons
    NX_SYS_AUDIO_OPEN = 26,    // (samples, freq) -> port
    NX_SYS_AUDIO_OUT = 27,     // (port, buf) -> 0
    NX_SYS_AUDIO_CLOSE = 28,   // (port)
    NX_SYS_INFO = 29,          // (op, a, b, c) -> value
    NX_SYS_FATAL = 30,         // (code)  stops the whole runtime
    NX_SYS_ZLIB = 31,          // (dst, &dstLen, src, srcLen, windowBits) -> 0 ok
    NX_SYS_GL_HOST = 32,       // (op, a, b) -> value  (EGL lifecycle / present)
};

// Generic 6-argument syscall (implemented in nx_sys.S).
uint32_t nx_sys6(uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f);

static inline uint32_t nx_sys0(uint32_t n) { return nx_sys6(n, 0, 0, 0, 0, 0, 0); }
static inline uint32_t nx_sys1(uint32_t n, uint32_t a) { return nx_sys6(n, a, 0, 0, 0, 0, 0); }
static inline uint32_t nx_sys2(uint32_t n, uint32_t a, uint32_t b) { return nx_sys6(n, a, b, 0, 0, 0, 0); }
static inline uint32_t nx_sys3(uint32_t n, uint32_t a, uint32_t b, uint32_t c) {
    return nx_sys6(n, a, b, c, 0, 0, 0);
}
static inline uint32_t nx_sys4(uint32_t n, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return nx_sys6(n, a, b, c, d, 0, 0);
}

// 64-bit result (time): the ABI returns it in r0:r1.
uint64_t nx_sys_time_us(void);

// Info queries.
enum {
    NX_INFO_KIND = 0,      // 0 = host test, 1 = Switch
    NX_INFO_SCREEN_W = 1,
    NX_INFO_SCREEN_H = 2,
    NX_INFO_SYSTEM_LANG = 3,
    NX_INFO_ARGV0 = 4,
    NX_INFO_DEBUG_TRACE = 5, // 1 si el host pide trazas de depuracion (NX_OBJC_TRACE)
};
