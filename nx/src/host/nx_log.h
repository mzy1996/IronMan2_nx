// Logging for the Switch port.  Guest-side runtime (compiled for ARM32) cannot use stdio, so the
// original l_info() goes through a syscall; the host side writes to a file (and to nxlink on Switch).
#pragma once

#include <stdarg.h>
#include <stdint.h>

void nx_log_open(const char *path);
void nx_log_close(void);
void nx_logf(const char *fmt, ...);
void nx_logv(const char *fmt, va_list ap);

// Guest -> host log bridge (syscall).  `level` 0 = info .. 4 = fatal.
void nx_log_guest(int level, const char *msg);

extern int g_log_verbose;
