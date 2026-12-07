// Host side of the Switch port: the tiny "OS" the interpreted ARM32 runtime runs on.
#pragma once

#include <stdint.h>
#include <stddef.h>

#include "../cpu/cpu_arm.h"

// Arena: the whole 32-bit guest address space that the runtime uses.
#define NX_GUEST_BASE 0x90000000u
#define NX_GUEST_SIZE 0x30000000u // 768 MB: runtime at 0x90000000, game at 0x98000000, heap 0xA0000000+
#define NX_SHIM_ADDR 0x90000000u
#define NX_MAIN_STACK 0xAFF00000u
#define NX_SBRK_START 0xA0000000u
#define NX_SBRK_END 0xAF000000u

// Log.
void nx_log_open(const char *path);
void nx_logf(const char *fmt, ...);
void nx_log_raw(const char *s);

// Platform services (host-specific implementations).
void nx_plat_init(void);
void nx_set_paths(const char *data_root, const char *game_app);
void nx_plat_shutdown(void);
uint64_t nx_plat_time_us(void);
void nx_plat_sleep_us(uint32_t us);
uint32_t nx_plat_thread_self(void);
void *nx_plat_thread_create(uint32_t entry, uint32_t stack, uint32_t argp, uint32_t arglen, const char *name);
void nx_plat_thread_join(void *handle);
void nx_plat_sleep_frames(void);

// Directory iteration (SceIoDirent equivalent).
typedef struct {
    char name[256];
    uint32_t size;
    uint32_t is_dir;
    uint32_t mtime;
} nx_dirent;

void *nx_plat_opendir(const char *path);
int nx_plat_readdir(void *h, nx_dirent *out);
void nx_plat_closedir(void *h);
int nx_plat_stat(const char *path, uint32_t *size, uint32_t *is_dir, uint32_t *mtime);
int nx_plat_mkdir(const char *path);
int nx_plat_unlink(const char *path);
int nx_plat_inflate(void *dst, uint32_t *dst_len, const void *src, uint32_t src_len, int window_bits);

// GL (host backend).
uint32_t nx_gl_call(uint32_t fn, uint32_t nargs, const uint32_t *args);
int nx_gl_host(uint32_t op, uint32_t a, uint32_t b);

// Guest memory helpers.
static inline uint8_t *nx_gptr(uint32_t a) { return nx_guest_ptr(a); }
static inline const char *nx_gstr(uint32_t a) { return (const char *)nx_guest_ptr(a); }

// Loader: loads the guest runtime ELF into the arena and returns its entry point.
uint32_t nx_load_elf(const char *path);

// Syscall dispatch used by the interpreter (SVC handler).
uint32_t nx_sys_dispatch_impl(Cpu *c);
