/*
 * probe.h - shared declarations for ironman2_probe.
 *
 * ironman2_probe is a compile/link/hardware-diagnostic probe for the Nintendo
 * Switch port of Iron Man 2 (Gameloft, 2010).  It exists to prove, before any
 * real porting work, that:
 *   - the devkitPro + libnx + mesa(EGL/GLES1) stack compiles and links to .nro,
 *   - an OpenGL ES 1.x EGL context can be created from a plain libnx NWindow,
 *   - the GLES1 fixed-function entry points we need are linkable,
 *   - a log file can be produced on the SD card without libnx console output,
 *   - the fixed-address guest-memory mapping strategy behaves as expected.
 *
 * Everything is verified by compiling and linking only; no Switch hardware is
 * available in this environment.
 */
#ifndef IRONMAN2_PROBE_H
#define IRONMAN2_PROBE_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Open (or re-open) the probe log file.  Idempotent: the first successful call
 * opens sdmc:/switch/ironman2/probe.log, line-buffers it and duplicates stdout
 * and stderr into it.  Returns 0 on success, -1 if no log file could be opened.
 */
int probeLogOpen(void);

/* Flush and close the probe log file.  Safe to call more than once. */
void probeLogClose(void);

/* printf-style logging to the probe log (also to stdout once redirected). */
void probeLog(const char *fmt, ...);

/*
 * Fixed-address guest-memory mapping probe: svcGetInfo address-space facts,
 * pointer-width evidence and svcCreateTransferMemory()/svcMapTransferMemory()
 * attempts at 0x98000000 / 0xA0000000 / 0x80000000 / 0x40000000.
 *
 * Must only be called after probeLogOpen() succeeded (it never runs during
 * libnx startup by itself).
 */
void probeMemory(void);

#ifdef __cplusplus
}
#endif

#endif /* IRONMAN2_PROBE_H */
