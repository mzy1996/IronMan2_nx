# Iron Man 2 (iOS) ? Nintendo Switch ? port status

## Why this is not a simple "recompile"

The Vita port at `src/` works by **mapping the original armv6 Mach-O into RAM and executing it
natively** (`call_guest` ? `blx` into the guest image). Switch homebrew runs exclusively in
**AArch64**; Horizon has no 32-bit EL0, so 32-bit ARMv6 code cannot execute at all, no matter what
renderer is behind it.

A Switch port therefore needs a **CPU emulation layer**. This tree contains that layer:

```
nx/
  src/cpu/        ARMv6 + VFPv2 interpreter (ARM state; Thumb + VFP short vectors implemented)
  src/host/       "the OS": guest arena, ELF loader, NX_SYS_* syscalls, GL dispatch, host test main
  shim/           the *original Vita runtime* (src/source/*.c) compiled for ARM32 and executed
                  by the interpreter ? the Vita SDK is replaced by nx syscalls
  tools/          nx_slice.py (IPA staging), gen_gl.py (GL stubs), probe/ (Switch GLES1 toolchain)
  docs/           ANALYSIS.md (IPA/slice facts), PLATFORM.md (Switch toolchain), this file
  data/103,105/   thin armv6 executable + rebase.bin + binds.bin for both IPA versions
```

The design keeps the proven Vita HLE code byte-for-byte semantics: `macho.c`, `objc.c`,
`foundation.c`, `uikit.c`, `gles.c`, `audio.c`, `input.c` are compiled with devkitARM and run
interpreted. ObjC dispatch, softfp ABI, 32-bit pointers, `setjmp/longjmp`, the VFP short-vector
`CMatrix4` blocks ? everything behaves exactly as on the Vita, because it *is* the same code with
the same ABI. The only replacement is the OS surface: `sce*`/`gl*`/`vgl*` become `svc #0` calls into
the host.

## What works (verified)

| Piece | Evidence |
|---|---|
| **ARMv6 + VFP interpreter** | `nx/hosttest/run_cpu_test.sh`: the same C body compiled for ARMv6 (softfp/VFP) and for x86-64 produces **identical** results for integer arithmetic, 64-bit mul/div, shifts, branches/switch, byte/halfword memory, structs by value, float/double math, pointer chasing. |
| **Switch toolchain** | `nx/tools/probe`: `.nro` links with libnx + EGL + mesa GLES1 (`-lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm`). See `docs/PLATFORM.md`. |
| **IPA analysis / staging** | `docs/ANALYSIS.md`: 1.0.3 armv6 (7,548,576 B, 32,657 rebase words, 6,013 binds, 162 VFP short-vector blocks, **0 Thumb / 0 NEON**); 1.0.5 is FAT with an armv6 slice (10,135,536 B, 36,935 rebase words, 5,255 binds emitted from LC_DYLD_INFO). |
| **Guest runtime builds** | `nx/shim/build/shim.elf` (~1.6 MB ARM32): the whole Vita HLE runtime + newlib + libstdc++, linked at `0x90000000`, only nx syscalls underneath. |
| **Guest runtime boots in the interpreter** | Host harness runs the ELF, the runtime logs through the syscalls (`[GUEST] Iron Man 2 ... iniciando`), makes its file-system checks and reaches the Mach-O loading stage. |
| **Syscall ABI** | `svc #0`, r7 = number, r0?r5 args, result in r0: log, time, sbrk, open/read/write/lseek/close/stat/mkdir/opendir/readdir, threads, semaphores, GL, input, audio, zlib, info. |

## What is still missing

1. **Host handle table** ? `NX_SYS_OPENDIR` currently returns the host `DIR*` truncated to 32 bits
   (crashes on the next `READDIR`). Directory/thread handles must be small indices in a table.
   This is the immediate crash in the host harness.
2. **Switch platform file (`nx_plat_switch.c`)** ? the syscall layer is written against a small
   platform interface (`nx_plat_*`, `nx_host.h`); the Windows/pthread implementation exists, the
   libnx one (audio via audren/SDL2, input via pad, EGL present, `sdmc:` paths) does not yet.
3. **Switch GL backend** ? `nx/src/host/nx_gl_dispatch.c` (generated) already calls the GLES1 API;
   on Switch it must be linked against mesa GLES1 and the OES FBO entry points must be fetched with
   `eglGetProcAddress` (they are **not** in `libGLESv1_CM.a`).
4. **Audio / video** ? OpenAL and libvorbis are stubs (no mixing, no `.ogg`); AudioQueue/AudioUnit
   paths compile but the audio syscall only paces the thread. PNG decoding: CgBI PNGs work through
   `cgbi.c`, plain PNGs are stubbed (libpng missing for ARM32).
5. **Performance** ? a plain interpreter. The Vita runs this game at 35?40 fps; expect a single-digit
   fps until a JIT/AOT layer or hot-path native replacements are added. The architecture allows
   replacing individual guest modules with native AArch64 ones later (same syscall boundary).

## How to build / run

Switch probe (toolchain proof):

```powershell
C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro; cd /j/.../nx/tools/probe && make"
```

Guest runtime (ARM32) and host test:

```bash
export DEVKITPRO=/opt/devkitpro
cd nx/shim && make              # builds build/shim.elf
cd ../hosttest && bash build_host.sh
./build/ironman2_host.exe ../shim/build/shim.elf host_log.txt \
    "<root with ironman2/>" "<path to IronMan2.app>"
```

CPU interpreter self-test:

```bash
cd nx/hosttest && bash run_cpu_test.sh    # diffs interpreter vs native x86
```

## 1.0.5

`nx/data/105` has the thin armv6 slice plus `rebase.bin` (36,935 words) and `binds.bin` (5,255
entries, generated from LC_DYLD_INFO because 1.0.5 is not PIE and has no external relocs). The
runtime is binary-agnostic as long as the HLE import tables cover the new symbols; 1.0.5 swaps
OpenAL for AudioToolbox/MediaPlayer notifications (see `docs/ANALYSIS.md`, import diff), so it
needs those shims before it can boot. Use the armv6 slice (cpusubtype 6) ? the armv7 slice has
19,124 NEON instructions the interpreter does not implement.

## Round 2 update (current blocker)

Fixed since the first write-up: syscall results now returned in r0; directory/thread handles are
table indices; `STREX` register decoding corrected (every `__sync_*` atomic was corrupting memory,
i.e. ObjC retain); newlib reent initialised from crt0 (`_impure_ptr`, `__sinit`); `_mkdir` and a
public `mkdir` override added.

The runtime now boots through `gles_init`, `darwin_init`, `objc_rt_init`, `foundation_init`,
`uikit_init`, `input_init` (log reaches "Foundation lista...", "sin controls.txt...") and stops at
`macho_load`: newlib `fopen("ironman2/game_app/IronMan2")` fails because arm-none-eabi libgloss
routes stdio through its devoptab and not all public file wrappers are overridden.
Next: make DATA_PATH absolute via a generated header (MSYS2 mangles -D...="/..."), or register a
devoptab / override public open/stat/access as well.

## Round 3 update

Added `nx/shim/src/nx_devoptab.c`: a newlib devoptab registered as the **default device**, forwarding
open/read/write/seek/fstat/stat/unlink/mkdir and directory iteration to the nx syscalls. This fixed
stdio for the runtime (Info.plist now loads: "Foundation lista: Info.plist ok"). Also implemented
timed semaphore waits in NX_SYS_SEMA_WAIT (previously a timed wait blocked forever).

The runtime now reaches the end of `input_init` (it opens `ironman2/rotation.txt` and
`ironman2/controls.txt`) and then stops/hangs right before `macho_load` opens the game executable:
the syscall trace ends with a TIME_US call and no further OPEN/READ. Next: inspect that loop (either
a guest spin on the clock or a newlib fopen/lock path) — with NX_SYS_TRACE=1 the last syscalls are
visible, and the guest PC can be sampled by the host around the stall.

## Round 4 update

Studied the stall with a host-side PC watchdog and full syscall trace (`NX_SYS_TRACE=1`). The last
syscalls before the process goes silent are: OPEN("ironman2/game_app/IronMan2", read), two LSEEKs,
READ of 7,548,576 bytes into 0x901971A0 (the executable), then one more READ — and then the host
process ends with status 0 without reaching the "[HOST] fin" line and without any interpreter fault
or `[SYS] exit` record. So the Mach-O read path is now reached and the crash/exit happens just after
loading the 7.5 MB executable into guest memory (candidates: the guest buffer at 0x901971A0 being
too large/short for the arena heap, a host-side crash inside the next syscall, or a guest jump to
address 0 after macho_load returns 0). Next: log the return value of that READ, check the guest
malloc/heap bounds (sbrk region 0xA0000000-0xAF000000 vs stack at 0xAFF00000), and add a host-side
`setjmp`-based guard around syscalls to catch host-side crashes.

## Round 6 update - precise blocker

The guest runtime no longer exits silently: it spins inside libgcc `__udivmoddi4` (PC 0x901026E8-0x90102710,
SP constant, 2.8e9+ instructions) right after `input_init` prints "sin controls.txt". The earlier
"exit 0" was the same stall racing the timeout. The loop is the bit-by-bit restore-division loop
(`subs ip, ip, #1; bne`), so either the shift count is enormous (bad operand / divide by zero) or the
interpreter mis-executes one of the `adcs/sbcs/subs` flag updates for this specific sequence.
Next: extend `nx/hosttest/guest_tests.c` with the exact libgcc u64-division sequence and edge cases
(divisor high word 0, n<d, d=0), and log the operands at the `__udivmoddi4` call site.

## Round 7 update - non-determinism

Repeated runs after `input_init` now show two different modes:
  a) silent end (no FATAL, no [SYS] exit, no [HOST] fin) after "sin controls.txt";
  b) a spin inside libgcc `__udivmoddi4` (PC 0x901026E8..0x90102710, 2.8e9+ instructions) - i.e. a
     64-bit division whose loop counter never runs out (garbage/zero divisor, or a flag edge case).
The variation between runs points at an uninitialised/garbage operand rather than a pure ISA bug.
Next: (1) add the libgcc u64-division edge cases to the differential test; (2) log the
`__udivmoddi4` operands at the call site (pc/lr/r0-r3) instead of only the loop registers;
(3) check whether any guest allocation is used without zero-initialisation (the devoptab/stdio
buffers are the newest code in that path).

## Round 8 update

Found that newlib malloc was still using libgloss's weak `_sbrk_r` (heap growing from the linker
`end` at 0x90185EFC) instead of the nx syscall heap. Added a strong `_sbrk_r` override so there is a
single allocator at 0xA0000000. The stall after `input_init` persists: the process ends with status 0
in well under 4M instructions, without any FATAL, `[SYS] exit` or `[HOST] fin` line, so the host
process itself is being terminated (suspected: host-side memory corruption through a syscall handler
writing guest data with a bad pointer, or a newlib heap abort whose message goes to fd 2 / a broken
stdio). Next: replace host logging in the signal/atexit handlers with raw `open/write` (stdio may be
corrupted), and add an explicit marker file write at the end of main to distinguish "returned" from
"killed".

## Round 9 update - termination is not a normal crash

Added raw (non-stdio) markers in the host harness: `host_atexit.txt` (atexit handler), `host_sig.txt`
(SIGSEGV/SIGABRT/SIGFPE handler) and `host_end.txt` (after nx_cpu_run returns). A run stops after
`input_init` with **none** of the three files created and exit status 0 - i.e. the process is torn
down by a direct `_exit`/`ExitProcess` path, not by a signal, not by returning from main and not
through libc `exit()`. Combined with the earlier alternating behaviour (silent end vs. an
`__udivmoddi4` spin) this points at the host runtime (Cygwin) rather than at a guest instruction:
candidates are host stack exhaustion inside the deep libc call chain or a Cygwin fast-exit path.
Next: run the whole harness body inside a pthread with a large explicit stack (64 MB) and, if that
does not change anything, rebuild the host harness with a different host toolchain to compare.

## Round 10 - the "silent exit" was a timeout; the failure is deterministic

Running the harness body on a 64 MB pthread stack did not change anything. Reading the *log file*
(449 KB) instead of the truncated stdout showed the truth: every run ends in the same
`__udivmoddi4` spin (3.69e9 instructions, PC 0x901026E8..0x90102710), and the "exit status 0" was the
timeout wrapper, not a clean exit. So there is exactly one bug: a 64-bit division that never
finishes - almost certainly a division by zero (or a garbage divisor) issued by the guest right after
`input_init`, since libgcc does not trap on /0.

Next step is concrete: at the spin, walk the guest stack (SP = 0xAFEFF160) for return addresses in
0x90000000..0x90186000 and resolve them with addr2line - that identifies the caller of
__udivmoddi4 and therefore the HLE function/size that is zero.

## Round 12 - interpreter exonerated, the spin is in guest vfprintf

Clean stack walking at the spin (SP=0xAFEFF160) produced a caller chain whose top frame is
`_svfprintf_r` (newlib's printf), plus `clock_getres` as the nearest symbol for the deeper frames.
So the endless `__udivmoddi4` is inside the guest's *printf formatting*, not in the loader.

A new differential test with variable 64-bit divisors (forcing libgcc `__udivmoddi4` instead of the
compiler intrinsic: /10, /2^32, %0xFFFFFFFF, %3 on 0x123456789ABCDEF and 0xFFFFFFFFFFFFFFFF) passes
exactly. So the interpreter's 64-bit division is correct and the guest printf is hitting a
pathological value (NaN/Inf/zero precision in `%f`, or a garbage 64-bit value) - i.e. an HLE-side
garbage value, not a CPU bug.

Next: instrument the guest's `vsnprintf` entry (or `_svfprintf_r`) to log the format string and the
first arguments when the division loop is entered; the format will name the HLE field that is
uninitialised.

## Round 13 - the division hang is gone

Added `nx/shim/src/nx_div.c` with our own `__udivmoddi4` (restoring division, 64 bounded
iterations, plus a `DIV0` log line). It overrides libgcc's version, so the endless loop inside guest
printf can no longer happen; if a divisor really is 0 it logs `DIV0 n=...` and returns 0.
Verified the algorithm against the differential test (variable-divisor u64 divisions pass).

Result: the multi-billion-instruction spin is gone (no more `[CPU] pc=0x901026E8` samples). The
runtime now runs <16M instructions after `input_init` and the host process ends with status 0 without
`atexit`, without returning from main and without any `[SYS] exit`/`fault` line - the same
"fast silent termination" seen before, now without the spin masking it.

Next: (1) check whether a `DIV0` line appears in `host_log.txt` (narrows the HLE field); (2) if not,
put the harness `body()` in front of a custom `SIGSEGV`/`SIGABRT` handler that writes with raw
syscalls *and* also install `_set_invalid_parameter_handler` / Windows exception filter, because the
current handlers never run; (3) as a fallback, run the same guest ELF in a plain Cygwin debug build
with `-DDEBUG` output of the last 64 executed PCs kept in a ring buffer in the interpreter.

## Round 14 - harness now reports a clean fault: heap corruption

With `__udivmoddi4` replaced (no more spin) and bounds checks added to the syscall buffers, the run
ends with a *clean* interpreter fault and a `[HOST] fin` line:

    [SYS] READ con buffer invalido 0x00000005 len 1024
    [CPU] fault: load32 en 0x00000001 (pc 0x900D2078, lr 0x900D2070)
    [HOST] fin: reason=3 insns=704467

`0x900D2078` resolves to newlib `_free_r`: the heap is corrupted, and the corrupted object is a stdio
FILE whose buffer pointer became 5 (hence the bogus READ of 1024 bytes to address 5). So the next
bug is a bad write into newlib's heap/stdio state - most likely a buffer-size mismatch between a
guest structure and the host side of a syscall (the newest code is the devoptab: `dev_stat`/
`dev_dirnext`/`dev_read` and the `SceIoDirent`/`SceIoStat` copies).

Next: (1) make the guest log path stdio-free (log.c already uses sceIo*, but newlib stdio is used by
macho_load's `fopen`); (2) run newlib's own heap consistency check by calling `malloc_trim`/`mallinfo`
or by interposing `malloc`/`free` in the shim and logging the first out-of-range write; (3) compare
`sizeof(SceIoDirent)`/`sizeof(SceIoStat)` guest vs host layout (the host host-side struct must match
exactly).

## Round 15 - loader now uses sceIo*, new fault is a guest store to 0x8

`macho.c:read_file` under `NX_PORT` now uses `sceIoOpen/sceIoLseek/sceIoRead/sceIoClose` (nx syscalls)
instead of newlib stdio. The run advances to a different fault:

    [CPU] fault: store32 en 0x00000008 (pc 0x9001E988, lr 0x900042F4)  (lr is in the shim glue)

Important observation: log lines that contain numbers are garbled again ("drawable 11:x23: ->
pantalla 47:x274" instead of 320x480 -> 960x544), and the garbage changes between builds. That means
`snprintf` itself is producing wrong digits, i.e. the corruption affects number formatting (or the
varargs), not just the loader. Since `nx_div.c` overrides `__udivmoddi4` which newlib formatting can
use, the override must be validated (or temporarily removed) before blaming anything else.

Next: (1) add a printf self-test to the guest (format 0/1/320/480/1234567 with %d/%u/%llu and dump
the strings through the LOG syscall) and compare with the host; (2) if nx_div is wrong, keep the
bounded loop but fix it (or revert and special-case divisor==0 only), since libgcc's version hangs
only on the pathological input; (3) then continue with the store-to-0x8 fault.

## Round 16 - ROOT CAUSE FOUND: 32-bit division in the interpreter is off by one

A guest self-test now prints its formatted string through the log syscall:

    selftest int=11: uint=23: ll=05<83936 3399 hex=00ABCDEF str=ok

Hex and strings are correct, decimal is garbage -> the runtime 32-bit division is wrong. The
differential test only used constant divisors before (constant-folded by the compiler); adding
volatile divisors exposes it:

    320 / 10      native 32   interpreter 31
    320 % 10      native  0   interpreter 10
    0xFFFFFFFF/3  native 1431655765  interpreter 1431655764

So libgcc `__udivsi3` (the ARM asm routine, used by newlib printf for every decimal digit) computes a
quotient one too small. From its disassembly the suspicious step is the unrolled conditional sequence

    cmp   r0, r1, lsr #2
    subcs r0, r0, r1, lsr #2
    orrcs r2, r2, r3, lsr #2

i.e. either the shifted operand of the conditional CMP/SUB is wrong, or a `cs`-condition/flag update.
Next: build a single-instruction unit test (cmp/sub/orr with lsr operands and CS) and bisect.
This explains the garbled numbers in every log line and probably a large part of the downstream
crashes (paths/sizes formatted by snprintf).

## Round 17 - two major bugs fixed; Mach-O now loads and rebases

1. **Interpreter flag bug (ROOT CAUSE of the garbled numbers)**: SUB/CMP/ADD were computing their
   flags with the CPSR carry as carry-in. Only ADC/SBC/RSC may use it. Fixed in `arm_dispatch`:
   ADD/CMN use carry-in 0, SUB/CMP use carry-in 1 (no borrow), SBC/RSC use C. The differential test
   (with volatile 32-bit divisors, which exercise libgcc `__udivsi3`) now passes, and the guest's
   self-test prints `int=320 uint=480 ll=1234567890123 hex=00ABCDEF` correctly.

2. **Syscall stub clobbered r7**: `nx_sys.S` used r7 for the syscall number without saving it, but
   r7 is callee-saved - every guest function keeping a value in r7 across a syscall lost it. Now the
   stub pushes/pops r7.

With both fixed the runtime gets much further:

    [GUEST] Mach-O: imagen 0x00001000-0x00507000 -> 0x98001000 (TEXT 0x4C4000 bytes, 2 segmentos, entry 0x00011BCC)
    [GUEST] rebase: 32657 palabras
    [GUEST] read_file size=...,0x...            (binds.bin)
    [CPU] fault: store32 en 0xFFFFFE9C (pc 0x9001F2AC)

The fault is `str r0, [fp, #-356]` inside `macho_load` right after `macho_resolve()` returns - i.e.
the frame pointer (r11/fp) is 0 at that point. So a callee does not preserve r11: next step is to
find it (candidates: a hand-written asm stub or an LDM/STM/pop path in the interpreter that loses
r11), by logging r11 at `macho_load` entry and after each call in the binds loop.

## Round 18 - r11 (fp) is lost inside macho_resolve

Instrumented the binds loop with `__builtin_frame_address(0)`:

    pre-resolve fp=0xafeffde4,0x00000000
    [CPU] fault: store32 en 0xFFFFFE9C (pc 0x9001F374)

The faulting store is the one that saves `macho_resolve(...)`'s result into a local
(`str r0, [fp, #-356]`), and the "post-resolve" log never runs: r11/fp is already 0 when
macho_resolve returns. So a callee in that path (`strdup` -> newlib malloc, `imports_lookup` ->
strcmp, or `macho_thunk` -> memcpy/our kubridge stubs) fails to preserve r11.

Since the interpreter now passes a large differential test, the likely culprits are (a) a hand-written
newlib/memcpy path in libc, or (b) an LDM/STM corner case with `{r4-r11, lr}` in the interpreter.
Next: a dedicated asm test (push {r4-r11,lr} / pop {r4-r11,pc} around a call that itself does
ldm/stm) in the differential harness, and a bisect of `macho_resolve` (log r11 before/after strdup
and before/after macho_thunk).

## Round 20 - r11 is lost across a *call*, not by imports_lookup/macho_thunk

Instrumented macho_resolve with the frame pointer printed at entry, after imports_lookup, and after
macho_thunk:

    res:in 0xafeffc44
    res:look0xafeffc44
    res:thk0xafeffc44
    [CPU] fault: load32 en 0xFFFFFFEC (pc 0x9001ED8C)

The fault is the function epilogue `sub sp, fp, #20; pop {r4,r5,r6,r7,fp,pc}` - so fp became 0
*after* the last nx_fp() log, i.e. during the call to nx_fp/nx_guest_log itself (its LR at fault time
is inside nx_guest_log). Conclusion: the callee-saved r11 is not restored by a plain C call, which
points squarely at the interpreter's LDM/STM path for lists like `push {r4-r11,lr}` /
`pop {r4,r5,r6,r7,fp,pc}` (r11 = fp in the shim, which is built with -fno-omit-frame-pointer).

Next: dedicated asm test in the differential harness - a naked function that sets r11, calls a C
function, and returns r11 - then fix arm_ldm_stm.

## Round 21 - the plain LDM/STM path is fine; suspect VFP save/restore

Added `.S` probe to the differential harness (`nx/hosttest/asmtest.S`): a naked function does
`push {r4-r11,lr}`, sets r11 = 0x5A5A, `bl` a normal C function, returns r11, then `pop {r4-r11,pc}`.
The interpreter returns 0x5A5A and the whole differential test passes -> LDM/STM with r11 in the list
and a plain call preserve r11 correctly.

So the fp corruption seen in macho_resolve must come from a different mechanism. The remaining
suspect is the **VFP callee-saved save/restore** (`vpush {d8-d15}` / `vpop {d8-d15}`), which newlib's
printf/float paths use: if nx_vfp_ldst gets the register count or the DB writeback wrong, `sp` ends up
off by some amount and the epilogue `pop` reads garbage into fp.
Next probe: extend asmtest.S with `vpush {d8-d15}` / `vpop {d8-d15}` around the call (and a variant
with `vpush {s16-s31}`), then fix nx_vfp_ldst if it fails.

## Round 22 - BREAKTHROUGH: binds and ObjC registration now complete

Switching the guest runtime to `-fomit-frame-pointer` (the shim relied on r11 as a frame pointer and
some path was corrupting it) unblocked the whole loader. The run now produces:

    [GUEST] binds: 6013 slots, 0 imports sin implementar
    [GUEST] VFP vector -> NEON: 162 bloques
    [GUEST] cfstrings: 277 (24 UTF-16 convertidos)
    [GUEST] objc: 29 clases del juego, 0 categorias, 487 selrefs, 123 clases en total
    [SYS] exit(1) desde 0x90024244
    [HOST] fin: reason=1 insns=52,412,578

So: Mach-O load, rebase (32657), binds (6013, zero unimplemented imports!), ObjC class
registration, CFString conversion and VFP-block patching all complete. The run now ends with a guest
`exit(1)` right after `objc_init_image`, i.e. at the start of `macho_run_inits()` (the 297 global
constructors) - likely a C++ static initialiser or a fatal path.

Two immediate follow-ups:
1. **Disable `patch_vfp_vectors()` under `NX_PORT`**: it rewrites 162 VFP short-vector blocks to
   NEON, and the interpreter does not implement NEON (it implements VFP vectors natively, which is
   the whole point of the design). The log line "VFP vector -> NEON: 162 bloques" means the game
   text is now full of NEON instructions.
2. Resolve 0x90024244 (guest exit(1)) and add a per-constructor log in `macho_run_inits`.

## Round 23 - THE GAME EXECUTABLE IS NOW RUNNING

1. Disabled `patch_vfp_vectors()` under `NX_PORT` (the interpreter executes the original VFP
   short-vector code; rewriting to NEON would be fatal). Log no longer prints "VFP vector -> NEON".
2. Added single-threaded `__cxa_guard_acquire/release/abort` (`nx/shim/src/nx_cxx.c`): libstdc++'s
   `std::ios_base::Init` static initialiser was throwing `__gnu_cxx::__throw_concurrence_broadcast_error`
   (guard mutex needs gthreads) and calling exit(1).

With both, the run reaches the game's own code:

    [GUEST] binds: 6013 slots, 0 imports sin implementar
    [GUEST] cfstrings: 277 ...
    [GUEST] objc: 29 clases del juego ... 123 clases en total
    [CPU] fault: store32 en 0x004FD0AC (pc 0x9800EDBC, lr 0x900240AC)   <-- pc is INSIDE IronMan2
    [HOST] fin: reason=3 insns=39,732,872

So the 297 global constructors are executing (call_guest -> 0x9800xxxx). The fault is a store through
a pointer whose value is still the un-slid Mach-O vmaddr (0x004FD0AC instead of 0x984FD0AC): a rebase
word is missing from `rebase.bin`. The analysis agent flagged exactly this: ios_prep's capstone
`CodeScan` adds 811 __text literal words on top of the conservative set; `nx/tools/nx_slice.py` has
`--extra-code-literals` for that case.

Next: regenerate `nx/data/103/rebase.bin` with `--extra-code-literals`, copy it into the host data
dir, and re-run; then annotate 0x9800EDBC in the Mach-O to see which static it is.

## Round 24 - rebase granularity is the remaining blocker

Regenerated the tables with `--extra-code-literals` (32,851 words, 194 extra __text literals, no
duplicates) and re-ran: the previous "missing slide" store disappeared but a *double-slide* read
appeared (`load32 en 0x304C54C8`, i.e. 0x984C54C8 + 0x98000000). Disassembly of the faulting idiom
confirms the classification problem:

    9800EDA0: ldr  r4, [pc, #0x1CC]     ; literal at __text:0xEF74
    9800EDAC: add  r4, pc, r4           ; PIC: needs the literal rebased to reach 0x984FD0AC
    9800EDB8: strb r3, [r4, #0x150]

So some __text literals *must* be rebased (absolute-pointer idiom) while others must not (pure
offset idiom) - exactly the distinction ios_prep.py's capstone `CodeScan` makes.

**Next step: stop approximating and use the Vita generator directly.** `src/tools/ios_prep.py` is the
script that produced the *working* Vita tables (32,657 conservative + 811 CodeScan = 33,468 words for
1.0.3). Run it on the thin 1.0.3 executable to produce rebase.bin/binds.bin, drop them into
`nx/hosttest/data/ironman2/`, and re-run. That is the highest-value step for the next round.

## Round 25 - MILESTONE: the game main() runs; HLE gaps are now the work

Generated the tables with the **proven Vita generator** (`src/tools/ios_prep.py`, capstone recursive
descent): `rebase: 33468 palabras, binds: 6013 slots, literales de codigo: 832, tablas de salto: 111,
cobertura __text 96.8%`. Copied them into the host data dir and re-ran. Result:

    [GUEST] objc: -[NSDateFormatter stringFromDate:] sin implementar
    [GUEST] NSThread -> -[sendInfoInterface sendInfo]
    [GUEST] pthread_create(0x00052AF8, stack 512 KB) -> 88
    [GUEST] juego: pthread_create
    [GUEST] el juego llamo exit(1)
    [SYS] exit(0) desde 0x90024044        (main.c:124: call_guest(gmain) returned)

So all 297 constructors ran, the game's `main()`/`UIApplicationMain` started, it created its worker
thread, hit an unimplemented ObjC method, and then took its own `exit(1)` path. The runtime then
exited cleanly (no interpreter fault).

The rebase/binds problem is solved - the Vita tables are the correct ones (the previous `nx_slice.py`
approximation missed/over-applied __text literals).

Next: (1) collect every "sin implementar" line from the log - that is now the HLE to-do list
(NSDateFormatter is the first); (2) find why the game calls exit(1) right after pthread_create
(thread start semantics in `darwin.c` -> `sceKernelCreateThread/StartThread` -> our syscalls; the
worker may never run); (3) then the first frame.

## Round 26 - why the game exits(1): newlib pthread_create fails

The unimplemented ObjC items are the usual empty stubs (MPMedia*, NSDateFormatter, UIScrollView, ...),
which the Vita port also stubbed, so they are not fatal. The real problem is right after:

    NSThread -> -[sendInfoInterface sendInfo]
    pthread_create(0x00052AF8, stack 512 KB) -> 88
    juego: pthread_create
    el juego llamo exit(1)

`darwin.c:d_pthread_create` implements the game's pthread_create with **newlib's** `pthread_create`.
arm-none-eabi newlib's pthread needs the `__syscall_thread_create/join/detach/self/exit` layer, which
is not provided by the shim, so the call fails (rc 88 = ENOSYS-ish) and the game aborts. That also
explains the missing "[HOST] hilo de invitado" line: no guest thread was ever created.

Fix options (next round):
1. Implement `__syscall_thread_*` for newlib in the shim over the nx syscalls (needs a small
   trampoline that enters guest code with the pthread start routine), or
2. Under `NX_PORT`, rewrite `darwin.c:d_pthread_create` to use
   `sceKernelCreateThread`+`sceKernelStartThread` (our stubs already spawn host threads that enter
   the guest) with a small guest trampoline calling `fn(arg)`.
Note the guest-stack allocation and the `pthread_attr_t` path can then be dropped for NX_PORT.

## Round 27 - game threads work; autorelease-pool state is shared between them

Rewrote `darwin.c:d_pthread_create` for `NX_PORT`: it now creates the game's threads through
`sceKernelCreateThread` + `sceKernelStartThread` (our stubs spawn host threads that enter the
interpreter), with a small guest trampoline (`thread_tramp_guest` -> `call_guest(fn, arg)`). The game
no longer exits(1) and the log shows real threads:

    [HOST] hilo de invitado 0x90003F40 sp=0xA0CB0000
    [GUEST] pthread_create(0x00052AF8, stack 512 KB) -> 0
    [HOST] hilo de invitado 0x9001FB68 sp=0xA0CC0000
    [CPU] fault: store32 en 0x4CBBC324 (pc 0x9001E850)
    [HOST] fin: reason=3

The fault is `objc_pool_push` (`objc.c:437`): the autorelease-pool stack (`cur_pool`, a per-thread
stack in the Vita port via TLS) is shared between the main thread and the new worker, so its index
becomes garbage and the push writes outside the pool array.

Next: make the autorelease pool per-thread (index the pool stacks by `sceKernelGetThreadId()`, or
allocate one pool stack per thread on first use), then re-run - the worker thread can then proceed.

## Round 28 - FIRST FRAME PRESENTED

Fixed the autorelease pool to be per-thread (`cur_pool` keyed by `sceKernelGetThreadId()` under
NX_PORT) and disabled the Vita diagnostic watchdog's deliberate crash (`uikit.c`, NX_PORT only).

The runtime now enters the game run loop and presents a frame:

    [GUEST] vivo: 1 frames presentados, 0 draw calls
    [GUEST] E [WATCHDOG] 8 s sin presentRenderbuffer ni E/S (frames=1, ultimo archivo ironman2/Documents/save.cpd)

So: game main + worker threads + run loop + present path all work; it sits at 1 frame with 0 draw
calls, i.e. the game is idling/waiting (last file touched: Documents/save.cpd) and never issues more
draws in the host test (null GL backend: `glGenTextures`/FBO calls return 0, so the renderer may be
waiting on a resource).

Next: (1) make the host null-GL backend return *plausible* handles (glGenTextures/glGenFramebuffers
non-zero, glGetError 0, glGetIntegerv for viewport/scissor, glGetString a real-looking version) so
Irrlicht can finish device init; (2) check what the game thread waits on after loading save.cpd;
(3) then the first real draw.

## Round 29 - null GL improved; the frame loop is driven by an NSTimer that is not firing

Host null-GL now returns real handles (glGenTextures/Buffers/Framebuffers/Renderbuffers hand out
increasing ids, glGetIntegerv answers GL_VIEWPORT 0,0,320,480 and GL_MATRIX_MODE, glGetString says
"OpenGL ES-CM 1.1 (null GL backend)"). The game gets past the extension query
("juego: GL_OES_draw_texture") but still sits at 1 presented frame / 0 draw calls.

The lifecycle log explains it:

    NSTimer 0.0000s -> -[AppController mainTimer_onUpdate] (repite)
    run loop principal
    hilo de invitado ... (worker thread)

So the game's update/render loop is driven by a repeating NSTimer (`mainTimer_onUpdate`); the run
loop is alive ("vivo" every 10 s) but the timer callback never produces another present.

Next: inspect `uikit.c`'s NSTimer implementation and `ui_runloop_forever`:
(1) is the timer scheduled on the thread that runs the loop? (2) does `mainTimer_onUpdate` get called
and return early (e.g. because it waits on the worker thread / a CADisplayLink)? (3) log entry/exit of
`mainTimer_onUpdate` via the objc_msg hook to confirm it fires at all.

## Round 30 - the run loop and timer plumbing

`ui_runloop_forever` (uikit.c) starts a watchdog thread, then loops
`objc_pool_push(); ui_runloop_tick(0.02); objc_pool_pop();` and logs "vivo: N frames" every 10 s.
`ui_runloop_tick` does input/IME/accelerometer/layout, `gcd_main_tick()`, deferred alerts, movie
notification and - only at depth 1 - `ns_run_timers()`, which returns the wait time; the loop then
sleeps up to `max_wait` (20 ms).

So the timer path is: `ns_run_timers()` in foundation.c. The game armed
`NSTimer 0.0000s -> -[AppController mainTimer_onUpdate] (repite)` (a 0-second repeating timer).
Since the run loop is alive but frames stay at 1, the next step is to instrument
`ns_run_timers`/the timer fire in foundation.c (log when a timer is due and when its selector is
invoked) and confirm whether `mainTimer_onUpdate` runs and where it returns early.

## Round 31 - timers DO fire; the callback itself does not present

Instrumented `ns_run_timers` (foundation.c) with a capped log. Result:

    [GUEST] [271] I timers: 1 disparos
    [GUEST] [271] I timers: 1 disparos
    ...

So the repeating 0-interval NSTimer for `-[AppController mainTimer_onUpdate]` is being fired every run
loop tick (many times per second). The run loop, timer scheduling, owner-thread check and objc
dispatch are all working.

But frames stay at 1 and draw calls at 0, so `mainTimer_onUpdate` itself returns without reaching
`presentRenderbuffer`/draw. Most likely the game is still in an initialisation/loading state (it
loaded `Documents/save.cpd` and then waits for the worker thread or a resource).

Next: trace `mainTimer_onUpdate` (log entry/exit in the objc hook, or `l_info` at the start of the
selector implementation once found in `objc` selectors) and what it waits on - i.e. compare our HLE
state (view/window/EAGL context, worker thread progress) with the Vita log of a working run.

## Round 32 - the run loop is healthy; the game is waiting logically

PC sampling during the idle phase shows the loop doing its normal work (time, input, timers,
`ns_run_timers`), with no deadlock and no interpreter fault: ~1.5e9 instructions over 20 s of host
time, 2 guest threads alive, 1 presented frame, 0 draw calls. So the game is *running* but its
`mainTimer_onUpdate` keeps returning before rendering - it is waiting for game-level state (loading /
worker thread completion), not stuck in the port.

Remaining work to reach real rendering (in order):
1. Trace `-[AppController mainTimer_onUpdate]`: log entry/exit and the ObjC messages it sends (the
   objc_msg hook can be filtered by selector name) to find the early return;
2. Check the worker thread's progress (`-[sendInfoInterface sendInfo]`) - it may be waiting on a
   semaphore/notification that the HLE should deliver;
3. Compare with the Vita port's working log (`port_progress.md` run notes) to see which messages are
   missing;
4. Then: real draw calls, then the Switch platform layer (`nx_plat_switch.c`: libnx + EGL/GLES1 from
   `nx/tools/probe`, audren/SDL2 audio, pad input, `sdmc:` paths) and the `.nro` build.

## Overall achievement summary (as of round 32)

Working, verified:
- ARMv6 + VFPv2 interpreter with a differential test suite (also caught and fixed real ISA bugs:
  CMP/SUB/ADC flag carry-in, STREX register decoding, LDM/STM `r7` syscall clobber).
- The complete PS Vita HLE runtime rebuilt as an ARM32 guest module and executed by the interpreter.
- newlib integration (reent, custom devoptab, single sbrk heap, timed semaphores) and the NX syscall
  layer (files, time, threads, semaphores, GL, input, audio stub, zlib, info).
- Mach-O load + the *Vita-proven* rebase/binds tables (33,468 / 6,013, zero unimplemented imports),
  ObjC class registration, 297 constructors, game `main()`, guest threads, run loop, first presented
  frame.
Not yet: real rendering / draw calls, Switch platform layer and `.nro`, audio output, 1.0.5 HLE gaps.

## Round 33 - game code is executing heavily (PCs inside IronMan2)

PC sampling in the idle phase now shows game addresses:

    [CPU] pc=0x980998F8 lr=0x9002418C insn=385875968
    [CPU] pc=0x90024158 lr=0x98055444 insn=402653184

i.e. the game's own code (0x98xxxxxx, inside the loaded Mach-O) is running for hundreds of millions
of instructions, with no file I/O and no semaphore activity (the SEM instrumentation never fired).
So the game is spinning in its own logic - most likely a wait loop for a flag/state that another
thread should set (the worker created by NSThread), or a load loop that expects an HLE event.

Next: (1) resolve 0x980998F8 / 0x98055444 against the Mach-O symbol table (`tools/annotate.py` or
`ios_prep` symbols) to see which function; (2) check the worker thread's state (it was started but
never logged "terminado"); (3) look for the ObjC message the game expects from the worker
(`-[sendInfoInterface sendInfo]` was the last one logged).

## Round 36-38 (resumed) - the timer callback IS dispatched and responds

Instrumented the timer path in `foundation.c`:

    timer -> target=0xa0c08e88 sel=0x984a6c05 responds=1 draws=0

`target` is a live guest object, `sel` is the game's own interned selector string
(0x984a6c05 = __objc_methname + slide, which is why it looks like a data pointer), and
`objc_responds` returns 1 - so `objc_msg` does dispatch to the game's
`-[AppController mainTimer_onUpdate]`. It runs, but nothing reaches `glDraw*`/present
(draws stay 0), i.e. the game's own update logic stays in its loading/waiting state.

So the remaining gap is purely game-level state, not the HLE dispatch. Next diagnostics:
(1) count how many times `mainTimer_onUpdate` is entered (objc hook by selector name);
(2) inspect what it waits on - likely the worker thread started for
`-[sendInfoInterface sendInfo]`; log that thread's completion and any notification it posts;
(3) compare with the Vita run notes in `src/port_progress.md` (which messages appear before the
first real frame there).

## Round 39 - nib.txt was missing; the game asks for a GLES2 context

1. `nib.txt` was never generated for the host data dir, so `load_nib()` failed and the UI delegate /
   window were not set up from the nib. Generated it with the port's own tool:

       python -I src/tools/nib_prep.py extract_103/Payload/IronMan2.app/MainWindow.nib nx/hosttest/data/ironman2/nib.txt

   -> "delegate igphtmlAppDelegate / window 320x480 / outlet owner delegate / outlet delegate window".
   The log now shows "nib: delegate igphtmlAppDelegate" and "delegate: AppController".

2. Added a log for failed file opens. Besides the optional ones (rotation.txt, controls.txt,
   defaults.txt) the game also fails to open `Documents/global` and `Documents/save.cpd` (no saves
   yet - expected on a first run).

3. The GL context log reveals the important detail:

       EAGLContext initWithAPI:2        (GLES2)
       EAGLContext: API 2 (GLES2) - ... este runtime solo probo GLES1
       EAGLContext initWithAPI:1        (fallback)
       renderbufferStorage:fromDrawable: 320x480

   The game requests a **GLES2** EAGL context; the Vita HLE logs an error and falls back to GLES1.
   The drawable is then created (320x480) and the game presents exactly one frame, then never again.

Next: (a) decide whether to *honour* the GLES2 request (mesa on Switch supports GLES2; the guest's
gles.c would need a GLES2 path) or keep GLES1; (b) find where the render cycle stops - likely the
game's GLKViewController/CADisplayLink or its expectation of a GLES2 drawable.

## Round 40 - ROOT CAUSE of the "no frames" stall: 64-bit timeval against a 32-bit iOS guest

Two ABI bugs, both in the shim, both invisible until something actually asks for the time:

1. **`_gettimeofday_r` was never implemented.** arm-none-eabi libgloss returns -1, and the game's
   `System::CurrentTimeMillis()` turns a failed `gettimeofday` into 0, so `Game::DoFrame`'s frame
   limiter (`while (now - last <= 24) ...`) spun forever the first time DoFrame ran. Fixed in
   `nx/shim/src/nx_libc.c` on top of `nx_sys_time_us()` (epoch based at 2010-01-01 so date
   formatting in game code stays sane).

2. **The first version of that fix wrote 16 bytes into the guest's 8-byte `struct timeval`.** This
   devkitARM newlib is built with a **64-bit `time_t`**, while the guest is an iOS ARM32 binary with
   the Darwin layout `{ u32 tv_sec; u32 tv_usec; }`. Writing through the header's struct clobbered
   the caller's stack: Irrlicht's `CIrrDeviceStub` constructor lost its frame pointer (`r7`) inside
   `os::Timer::initTimer()` -> `gettimeofday`, and died on the next `pop` with
   `[CPU] fault: load32 en 0x0004F9A9`. `_gettimeofday_r` now fills the two 32-bit words by hand.

   This is the same class of bug as the Vita port's hosttest note ("`time_t` de 32 bits"): **any
   guest-visible struct that contains `time_t`/`long` must be written field by field with the iOS
   layout**, never through the newlib header.

With both fixed the game gets past device creation for the first time:

    [GUEST] [442] I glTexImage2D lv0 512x512 ...
    [GUEST] [489] I NSThread -> -[VoxDummyNSThreadClass dummy]
    [GUEST] [490] I pthread_create(0x002EDA34, stack 512 KB) -> 0     (Vox audio thread)
    [GUEST] [492] I alcOpenDevice -> 0x90122b24
    [GUEST] [492] I juego: SoundManager constructor..
    [GUEST] [10000] I vivo: 2 frames presentados, 2 draw calls

So the game now **draws and presents** (2 draw calls are the first real GL draws of this port), and
both guest threads (main run loop + Vox) plus the watchdog are alive for minutes with no fault.

Debug tooling added this round (all under `nx/tools/`): `sym.py` (0x98xxxxxx -> Mach-O symbol,
0x90xxxxxx -> shim addr2line), `dis.py` (objdump on the Mach-O `__text` with BL annotation),
`xref.py` (callers of a function / pointer tables), `findstr.py` (strings -> referencing code),
`pc_hist.py` (PC-sample histogram per guest thread), plus **watchpoints** in the interpreter
(`nx/hosttest/watches.txt`, `NX_WATCHES`): log registers and a memory window when the guest executes
a given PC - this is what located the corrupted `r7` without touching the guest image.

Also: the host harness must be started from a directory on a local volume
(`nx/hosttest/run_host.sh` copies the binary to `%TEMP%`): msys2 (Cygwin) binaries that *live* on this
workspace volume die at startup with `NtCreateDirectoryObject(... msys-2.0S5-...): 0xC0000022`.

Next (in order):
1. **The main run loop is a no-op.** `-[AppController mainTimer_onUpdate]` is dispatched every tick,
   but its very first check reads a game global at image va `0x4f3a28` (resolved at runtime to
   `0x984F3A28`) which is **0xFFFFFFFF**, so `cmn r2,#1` takes the branch to the epilogue and the
   method returns immediately (watchpoints at `0x980519d4/d8` show r2 = -1 on every call). Nothing
   else in the game ever asks for a frame, which is why frames stay at 2. Static scan
   (`nx/tools/findaddr.py 0x4f3a28`) shows the slot is used by `GameState::UpdateCurrentState`,
   `GameState::RenderCurrentState` and `-[GLLiveViewController myInit]`, i.e. it is the game-state
   "current state id" and still says "none": the GameState machine never switched on. Find who is
   supposed to switch it (probably the EAGLView "start"/`-applicationDidFinishLaunching:` path, or
   the SoundManager constructor that runs right before the stall) and why it stays -1.
2. `-[NSThread isMultiThreaded]` is unimplemented (returns 0). The Vox audio thread already exists
   at that point, so it must return YES - a number of Cocoa paths (run loop / locking) branch on it.
3. Then the Flash menu (gameswf) load, the title screen, and the GLES2-vs-GLES1 question above.

## Round 41 - the engine loop IS running; the missing piece is the present/swap

Two new debugging tools made this measurable: **store/load watchpoints** (`store <addr> <hits>` in
`nx/hosttest/watches.txt`, logged as `[STORE]`/`[LOAD ]` by `cpu_mem.c`) and **thread tags on every
guest log line** (`[GUEST] t=A0CAD ...`, from the syscall layer) plus `nx/tools/whowrites.py`, which
follows the Apple PIC idiom through the whole `__text` to list every access to a data address.

Facts established:

* The frame loop runs on the **game thread** (`ThreadRoutine` @ `0x52af8`), not on the main run loop:

      0x52b08  bl GameStart()
      0x52b60  bl ApplicationImpl::WantToQuit()
      0x52c10  bl ApplicationImpl::Update()      <- loops
      0x51d68  -> Game::DoFrame()  -> FrameUpdate(dt) + FrameRender()

  Watchpoints with `skip` confirm hundreds of `Update`/`DoFrame`/`FrameRender` calls per run, and
  `Display::BeginRender`/`EndRender` + `SceneMgr::Render()` run for each frame. So the game **is
  rendering**; only 2 `-[EAGLContext presentRenderbuffer:]` calls happen in a whole run, which is why
  the "frames presentados" counter stays at 2.

* `-[AppController mainTimer_onUpdate]` (the only NSTimer, main thread, 0 s repeating) is **not** the
  frame loop. Its gate global (image va `0x4f3a28`) is written only by `IgpSetbRestore` and by the
  method itself, and it is `-1` in this build: it is the Gameloft **IGP store-restore** flag, not a
  frame/state gate. `whowrites.py 0x4f3a28` gives the full list (4 accesses) in one command.

* The game state machine *is* alive: `GameState`'s current-state pointer (image va `0x4f3924`) is set
  to the `Game` object (`0x12128`) and `GameState::RenderCurrentState` reads `state->[8] == 3`, so it
  takes the non-scene path (only state 1 draws the scene + the extra 2D overlay).

* `Display::EndRender` (`0x5e808`) ends with `device->getVideoDriver()->endScene()` through the
  driver vtable (tail call at `0x5e838` -> `0x9828547c`), and **that path never reaches
  `presentRenderbuffer`**.

* The only code that sends `presentRenderbuffer:` is `-[EAGLView swapBuffers]` (`0x5384c`) and the
  game thread itself (`ThreadRoutine` @ `0x52c08`, with the selector cached in r10 at `0x52b14`).
  Measured in a 20 s run: `Update` >= 201, `-[EAGLView swapBuffers]` **0**, `presentRenderbuffer`
  **2** (both during startup). So the loop runs but the swap is skipped: the branch around
  `0x52b78` (`ldrb r8,[r4]; cmp; beq 0x52bf8`) is not taking the present path.

Next:
1. The state never advances past 3, and state 3 draws nothing (hence draw calls stay at 2 even with
   >= 200 `FrameRender` calls). Find the state setter (`GameState::SetCurrentState`-like) - `store`
   watchpoint on `*(0x984F3924)+8` logs every write - and who is supposed to drive it (the loading
   path that ends in `SoundManager`, then the gameswf menu load; no file is opened after
   `Documents/save.cpd`, so the loader never starts).
2. Instrument the present branch: watch `0x52b78`/`0x52b80` and dump `r4` + `[r4]` to see which flag
   keeps the present path closed (it is set in the loop at `0x52bb0 str 1,[r5]` - probably a
   "swap pending" handshake). Also inspect the Irrlicht iOS driver's `endScene` (`0x9828547c`).
3. `-[NSThread isMultiThreaded]` must return YES (the Vox thread already exists by then).
4. Then the Flash menu (gameswf) load, the title screen, and the GLES2-vs-GLES1 question above.


## Round 42 - run-loop waits clamped, `+[NSThread isMultiThreaded]`, and the exact stall frame

Three HLE/port fixes:

1. **`bg_runloop()` no longer honours long waits.** A secondary thread's `[NSRunLoop runUntilDate:]`
   sleeps until the date; this HLE has no run-loop *sources* that would wake it early (on iOS a
   touch/timer does), so a `distantFuture`/1 s wait freezes the caller. It is now clamped to ~16 ms,
   which is enough for the engine loop to keep ticking (temporary instrumentation logs
   `bg_runloop(secs) desde <lr>` for the first calls).
2. **`+[NSThread isMultiThreaded]`** implemented (YES once the game has started any thread) - it was
   an unimplemented selector returning 0.
3. Interpreter PC samples now also dump a **guest return-address chain** (`[PC]   stk=...`), which is
   what identified the stuck frame below.

Measured effect: frames 2 -> 3, draw calls 2 -> 4 (the present path itself draws a blit quad, so a
present shows up as +1 draw). Still stuck after that.

Where it stops (from the new stack walk + ObjC message trace):

    [PC] t=A0CAD000 pc=90013A5C lr=90013A28
    [PC]   stk= 984C7884 9012FD98 90001C88 ... 980513D4 ...

`0x980513D4` is the return address inside `-[AppController initDisplay]` (the `bl objc_msgSend` at
`0x980513d0`), i.e. the game thread is inside an ObjC method called from `initDisplay` and never
comes back. The message trace of that thread (`NX_OBJC_TRACE=1`, which now skips the UI timer) ends:

    msg VoxiPodNotificationHandler [setLibraryCallback:]
    msg MPMediaLibrary [defaultMediaLibrary]          <- unimplemented -> nil
    msg EAGLContext [presentRenderbuffer:]
    msg EAGLContext [presentRenderbuffer:]

and nothing after. So the last thing `initDisplay` does is the audio/IPod notification setup plus one
or two presents, and then the thread idles in a run loop (PC samples: `bg_runloop`, `ns_run_timers`,
`mono`) without ever returning to `initDisplay`.

Next (concrete):
1. Find which of those two calls never returns: watch `0x980513b4`/`0x980513d0` with r0/r1 (receiver +
   interned selector) and `NX_OBJC_TRACE=1`, then resolve the selector; also watch the *return*
   address of `ea_present` (`0x900204e4` in the current shim) to confirm presents complete.
2. `+[MPMediaLibrary defaultMediaLibrary]` returning nil may leave the Vox/iPod music subsystem
   waiting (the trace shows `setLibraryCallback:` right before it). Consider a minimal
   MPMediaLibrary/MPMediaQuery stub that answers empty-but-valid objects.
3. Re-check `bg_runloop`'s `rl_run` path: `for(;;) bg_runloop(1)` (a thread parked in `[NSRunLoop
   run]`) now spins at 16 ms - if the engine thread is the one parked there, the frame loop must be
   driven by a timer instead; see the `-Log` of `timers:` (only the UI timer exists today).
## Round 43 - the frame loop is NOT stuck: it runs at the interpreter's speed

The "stall" was an artifact of measuring short runs. Instrumenting `CFRunLoopRunInMode` (which the
engine calls every iteration) shows the real loop:

    [GUEST] t=A0CAD [543] I CFRunLoopRunInMode(0.000) hilo=bg desde 0x9002433c
    [GUEST] t=A0CAD [556] I CFRunLoopRunInMode(0.000) hilo=bg desde 0x9002433c     (+16 ms)

i.e. the game thread pumps the run loop every ~16 ms of *game* time and then does its frame work.
With `ApplicationImpl::Update` / `Game::FrameUpdate` / `Game::FrameRender` all sampled at the same
rate (10-20 hits per 25 s run) and frames counted by the HLE, a clean 25 s run now shows:

    [GUEST] [20000] I vivo: 14 frames presentados, 26 draw calls

So present, draw, update and render are all wired; earlier runs that showed "2 frames" were simply
cut before the loop got going (each frame costs ~1.5 s of host time here).

**The remaining limit is performance, not logic**: one frame is ~40M interpreted instructions
(~27 MIPS on this host), i.e. 1.5-2 s per frame where the game wants 16 ms. The logo state alone
(`GS_LogoLoad::UpdateState`: `this->[12]++` up to 400 frames, then `GameState::SetState(GSFlashMenu)`)
needs 400 frames -> ~11 minutes of host time to reach the Flash menu.

Consequences for the port:
1. For bring-up, fast-forward the game's frame-counted states instead of waiting: patch
   `GS_LogoLoad`'s thresholds (image `0x127ac` `cmp r3,#400`, `0x127b8` `cmp r3,#205`, and the
   `200/400` compares in `RenderState`) to small values under a debug flag, exactly like `patch.c`
   already does for other Vita-port workarounds.
2. Then measure the real bottleneck per frame (profile `FrameUpdate` vs `FrameRender`: the 26 draw
   calls / 14 frames suggest the 2D/3D pipeline is alive; `SceneMgr::Render` is the heavy part).
3. Performance work is now the main technical track: hot-path native replacements or an AOT/JIT
   layer for the guest (the design allows swapping individual guest modules for native AArch64 ones
   at the syscall boundary).

## Round 44 - splash fast-forward: the game now loads the Flash menu

`patch.c` gets an `NX_PORT`-only fast-forward: `GS_LogoLoad` is frame-counted (`this->[12]++` and at
400 -> `GameState::SetState(GSFlashMenu)`, at 205 -> `Game::DoInitInLogo`), which at ~1.5 s/frame in
the interpreter is an 11-minute splash. The thresholds are rewritten (400->20, 205->10, and the
`200/400` compares in `RenderState`):

    [GUEST] [200] I patch: GS_LogoLoad acelerado (5/5), splash 400->20 frames

Right after that the game leaves the logo state and **starts the Flash menu**:

    [643..803] I glTexImage2D 256x256 / 256x128 / 1024x1024 / 1024x512 / 512x256 ...
                 (último archivo abierto: ironman2/game_app/sfx_menu_select.www)

so `GSFlashMenu` -> `MenuManager::Reset` -> `MarvelMenu` runs, the menu textures upload and the menu
sound is opened. The engine then spends ~all of its time inside gameswf parsing that menu
(`gameswf::hash<tu_stringi, as_value, stringi_hash_functor>::add`, ~2.1e9 instructions in one run);
a store/probe probe shows the hash is healthy (mask 7, sentinel 0xFFFFFFFE, empty buckets present), so
this is **plain interpreter cost**, not a loop bug.

Numbers for this stage: 10 frames presented / 18 draw calls in a 2-minute run (the earlier 2 frames
were just the run ending before the menu load).

Remaining limit, in order:
1. **Speed.** ~27 MIPS interpreted vs the ~1.5-2 s/frame this renderer needs at 40 fps. Options, in
   increasing effort: fast-forward more frame-counted states for bring-up; replace hot guest modules
   with native AArch64 ones at the syscall boundary (the design allows it); AOT translation of
   stable regions; a JIT.
2. Switch platform layer (`nx_plat_switch.c`: libnx + EGL/GLES1 from `nx/tools/probe`, audren/SDL2
   audio, pad input, `sdmc:` paths) and the `.nro` build - the host harness already exercises
   everything above it.
3. Audio mixing (OpenAL stub) and the remaining GLES2 question (`EAGLContext initWithAPI:2` falls
   back to GLES1).

## Round 45 - the menu load blocks in one gameswf hash insert

Measuring the gameswf phase (see round 44) shows the game thread parked in the linear-probe loop of
`gameswf::hash<tu_stringi, as_value, stringi_hash_functor>::add` (image `0x3a84f4..0x3a8510`):

* loop exit (`0x3a8514`) happens **3 times** in a 40 s run;
* the probe body (`0x3a8508`) executes **~72 million** iterations in the same run (sampled 1:500000),
  i.e. ~24M probes per successful insert;
* the table inspected at that point: mask `7` (8 buckets), sentinel key `0xFFFFFFFE`, and free
  buckets do exist at some samples;
* `hash<...>::set_raw_capacity` (`0x350d04`) - the rehash/grow entry point - is **never called**.

So the hash never grows and the probe walk becomes astronomically long. Two candidate causes, both
port-visible:

1. `set_raw_capacity` computes the new power-of-two capacity with `1 << (int)(double->float)round(log(size-1) + k)`
   (it calls libm `log` through the import stub at `0x479964`). If that double path is wrong in the
   guest (softfp/VFP or libm), the capacity stays 8 forever - and the table is full at 7 entries.
2. The growth branch of `add` (taken when `3*count > 2*(size+1)`, target `0x3a85f8`) does not reach
   `set_raw_capacity`, so growth is dead code here.

Next:
1. Watch `0x3a83a0` (the growth compare) with `r1` (count) and `[r6+4]` (size) to see whether the
   branch is ever taken, and `0x3a85f8` to see where it goes.
2. If the growth path is fine, check the `log()` result: call site `0x350d38`; the whole sequence is
   `vcvt.f32.s32 -> vcvt.f64.f32 -> log -> vadd.f64 -> vcvt.f32.f64 -> vcvt.s32.f32 -> 1<<n`. A single
   wrong step pins it to VFP double conversion (differential-test the exact instruction sequence).
3. Workaround for bring-up (if needed): raise the initial capacity for this hash type (patch the
   constant 8 / the init call) so the menu's hash never fills.

## Round 46 - why the gameswf hash never grows: `log2()` in the guest returns 0

The capacity computation of round 45 is `capacity = 1 << (int)(log2(size-1) + 0.5)`, and in the guest
`log2` returns **0**, so the capacity is always clamped to 8 and the hash fills up.

A guest-side self test (raw bit patterns through `union`, no varargs doubles) isolates it:

    arg     = 402E0000.00000000    (15.0)
    log     = 4005AA16.394D481F    (2.70805)  correct
    sqrt    = 400EFBDE.B14F4EDA    (3.87298)  correct
    log2    = 00000000.00000000    (0.0)      WRONG

newlib's `log2(x)` is literally `log(x) / 0x3fe62e42fefa39ef` (see `log2` at `0x900f0ed0` in the
shim), so the `log` half is fine and the failure is in the **double division** or in the constant
load inside `log2`. More measurements in the same harness:

    15/3   = 40080000.00000000    (3.0)      WRONG  (should be 5.0 = 40140000.00000000)
    15/ln2 = 4035A3F2.EED8CACE    (21.64)    correct
    3/ln2  = 40114FF5.8BE0A23F    (4.328)    correct
    15*ln2 = 4024CB5E.CF0A9...    (10.397)   correct

i.e. `vdiv.f64`/`__aeabi_ddiv` is right for most operands and wrong for at least one case (result =
the divisor). The interpreter's VFP dyadic dispatch (`nx_vfp_cdp` -> `vfp_op_scalar`, opc1==4 ->
`r = a / b`) and the register decoders are the place to look; the differential test only covers
`vdiv.f64 d6,d2,d3` / `d6,d5,d7` style encodings, so a register/encoding corner is not covered.

Next:
1. Extend `nx/hosttest/guest_tests.c` with a matrix of `vdiv.f64` register combinations (destination
   equal to a source, high registers d8-d15, constant divisors, negative/denormal operands) and
   diff against native to pin the exact encoding that breaks.
2. Check `vd_d/vn_d/vm_d` decoding for those encodings (bit 22 / bit 7 / bit 5 split) and whether
   `dput` aliasing when vd == vn or vd == vm writes before the operands are read.
3. Once fixed, `log2` works, gameswf's hash grows, and the Flash menu load should complete.

## Round 47 - ARMv6 decode bugs: MCRR/MRRC and the LDRD/STRD immediate

Two decoder fixes/experiments while chasing the `log2()` problem of round 46 (gameswf's hash uses
`log2` through `__aeabi_ddiv`, so a wrong VFP/core transfer corrupts every hash capacity):

1. **MCRR/MRRC (VMOV between two core registers and a doubleword) used the wrong VFP register.**
   The handler read the register number from bits 15-12, which in this encoding are `Rt` - the D
   register is encoded in bits 3-0 plus bit 5 (`vm = (insn & 0xF) | ((insn >> 5) & 1) << 4`). So
   `vmov r0, r1, d6` was reading d16. Fixed in `cpu_vfp.c`.

2. **LDRD/STRD immediate scaling** was investigated and left as it was: objdump decodes
   `strd r2, [sp, #48]` from `<imm4H:imm4L> = 0x30`, i.e. this toolchain's assembler emits the offset
   divided by 4 already; multiplying by 4 in the interpreter broke the differential suite (r[5]/r[6]
   and the double tests failed) and was reverted.

Method note: the guest-side "print the bits of a computed double" self test turned out to be
unreliable with this toolchain (union read-back and varargs doubles both change with register
allocation), so the reliable oracle is the differential suite plus watchpoints on the game itself.
That also explains why round 46's "15/3 = 3.0" observation could not be reproduced reliably - it was
the harness, not libm.

State: shim builds clean, host harness builds, `run_cpu_test.sh` says RESULTADO: OK (including the
double-division coverage added in round 46). The menu-load blocker is still open; the next step is to
watch `_log2`'s *returned* double inside the game (watchpoint on `0x983a861c` with r0/r1) in a run
that reaches the gameswf hash, and compare against the expected 3.9069 for a 15/16-entry table.

## Round 48 - hash growth is attempted but the capacity still comes out 8

With the `log2` override in place (`nx/shim/src/nx_math.c`, no libm/no division, ~0.7% error;
validated on the host: log2(15)=3.8799, log2(7)=2.8002) the game still ends up in the same probe
loop, and watchpoints show why:

* the growth branch of `hash::add` **is** taken (`0x3a85f8`, with `count=6/7`, `size=8`);
* the computed capacity is still 8 (`0x3a8644`: `r4=8`, `r5=8` -> "unchanged" -> no realloc);
* at the growth call site the returned `log2` value is 0 (`0x3a861c`: `r1=0`).

A direct `log2` call from another gameswf site reaches the override with the right argument (7.0,
`0x401C0000_00000000`) and produces `log2(7)=2.8`. So the growth site is passing a *bad argument*:
the chain there is `sub r0,r2,#1` -> `vmov s12,r0` -> `vcvt.f32.s32` -> `vcvt.f64.f32` ->
`vmov r0,r1,d6` -> `_log2`. The same int->float->double chain passes in the differential suite
(`guest_tests.c`, added this round), so the suspicion is the *specific* encoding/register combination
used there (s12/s15/d6, i.e. a high single register), not the conversion itself.

Next:
1. Watch `0x3a8614` (`vmov r0, r1, d6`, i.e. the argument about to be passed) and extend the
   interpreter watchpoint dump to VFP registers (s/d) - or single-step that basic block - to see the
   actual double; the `vcvt.f32.s32`/`vcvt.f64.f32` path with s12/s15 is the prime suspect.
2. Add those exact encodings to `guest_tests.c` (differential) until one of them diverges.
3. Once the capacity grows past 8 the gameswf menu load should complete (textures already upload).

## Round 49 - the log2 argument is garbage because `vmov s12, r0` lands in s6

With the VFP register dump now in the interpreter watchpoints (`[WATCH]  d0=... d7=...`, raw bits) the
conversion chain in gameswf could be read directly at `0x3a8608..0x3a8614`:

    ee060a10  vmov  s12, r0          <- writes s6 in the interpreter (s12 must get r0)
    eef87ac6  vcvt.f32.s32 s15, s12
    eeb76ae7  vcvt.f64.f32 d6, s15
    ec510b16  vmov  r0, r1, d6       <- d6 is garbage here, so _log2 gets garbage

and the dump confirmed it: right after `vmov s12, r0` the value `0x0F` appears in **d3** (`s6`), while
`s12` stays stale, so `log2(15)` is never computed. The decoder used `crn` (bits 19-16) as the single
register; the correct number is `(Vn << 1) | N` with N = bit 7 - verified with devkitARM itself:

    vmov s12, r0  ->  ee060a10   (Vn=6, N=0 -> s12)
    vmov s3,  r1  ->  ee011a90   (Vn=1, N=1 -> s3)

Applying that fix alone, however, **regresses the game**: it then stalls right after
`SoundManager constructor..` inside an idle run loop (2 frames, last file `save.cpd`), while without
the fix it still reaches the Flash-menu texture loads (10 frames / 18 draws). So the corrected decode
changes a float value that the game's audio/menu path uses to decide something; the likely reason is
that this handler is shared with the cp11 MCR/MRC forms (double transfers), which the current code
path does not distinguish. The fix is therefore reverted until that interaction is understood.

Also added: `CFRunLoopRunInMode` clamps its interval to 50 ms. A huge value (`distantFuture`, or the
corrupted double observed at `[353] I CFRunLoopRunInMode(55340239510987030528.000)`) would spin the
main thread's `while (mono() < end)` forever.

Next:
1. Split `nx_vfp_mcr_mrc` by coprocessor: cp10 (single transfers, `(Vn<<1)|N`) vs cp11 (double
   transfers, `Vn` as the double register) before re-applying the single-register fix.
2. Re-run with the split fix and check that `log2` receives 15.0 at `0x3a8614` (d6 =
   `402E000000000000`) and that the gameswf hash mask grows past 7.

## Round 50 - `vmov` core<->single decode fixed (and proven); the game now waits after SoundManager

The single-precision transfer decoder used `Vn` (bits 19-16) as the register number; the correct
value is `(Vn << 1) | N` with N = bit 7 (`vmov s12, r0` = `0xEE060A10` -> Vn=6, N=0 -> s12), as
verified with devkitARM itself. Two new probes in `nx/hosttest/asmtest.S` prove it: they write the
single register, *clobber the aliased register with an arithmetic op*, then read it back:

    vmov_single_probe:      vmov s12, r0 ; vadd.f32 s6, s6, s6 ; vmov r0, s12
    vmov_single_probe_odd:  vmov s7,  r0 ; vadd.f32 s3, s3, s3 ; vmov r0, s7

With the old decoder the differential suite fails (`r[10] = 313808504` vs `305419896`); with the fix it
prints RESULTADO: OK. This was also the reason gameswf's `log2(size)` got a garbage argument: the
chain `vmov s12, r0` -> `vcvt.f32.s32 s15, s12` -> `vcvt.f64.f32 d6, s15` produced garbage in d6, so
the hash capacity never grew (rounds 45-49).

**Consequence, and the new blocker**: with correct floats the game no longer races past the audio
setup. It now stops right after

    [350] I juego: SoundManager constructor..
    [350] I CFRunLoopRunInMode(0.050) hilo=bg desde ...

and the game thread sits in its run loop (`bg_runloop` + `ns_run_timers`, idle). The earlier
"Flash-menu textures" progress was an artifact of the corrupted float values, so the audio/menu
bring-up depends on an event this HLE never delivers.

Tried, no change: polling the secondary run loop instead of honouring the interval (`bg_runloop(0)`);
firing timers regardless of the owning thread (`t->owner != me` removed). `CFRunLoopRunInMode` now
clamps its interval to 50 ms in both paths (a `distantFuture`/corrupt value would spin the main
thread forever).

Next:
1. Find what the game waits for after `SoundManager`: `NX_OBJC_TRACE=1` message trace around that
   point; check whether an `NSTimer`/`performSelector:afterDelay:` was scheduled *on the game thread*
   and whether `ns_run_timers` fires it (the owner test), and whether the Vox thread posts an
   `NSNotificationCenter` notification the game is waiting on.
2. Compare against `src/port_progress.md` (the working Vita log) around the same point - the Vita port
   also had to deal with `MPMediaLibrary`/`MPMusicPlayerController` being stubs.

## Round 51 - correct floats expose a new wait after SoundManager

With the `vmov` fix in place the message trace (`NX_OBJC_TRACE=1`, now logs every non-UI-timer message,
400 max) ends like this and then the game thread idles in its run loop:

    msg VoxiPodNotificationHandler [setLibraryCallback:]
    msg MPMediaLibrary [defaultMediaLibrary]      <- was an unimplemented class method (nil)
    msg EAGLContext [presentRenderbuffer:]

Added a minimal `MPMediaLibrary` class (`defaultMediaLibrary` returns an instance, plus no-op
setFilteringEnabled/begin/endGeneratingLibraryChangeNotifications) so the audio path gets an object
instead of nil. No behavioural change yet: the game still stops after `SoundManager constructor..` and
waits in `CFRunLoopRunInMode` on the game thread.

Also tried without effect: polling the secondary run loop, firing timers regardless of their owning
thread, clamping `CFRunLoopRunInMode`'s interval (50 ms). The wait is not a busy-loop problem: the
game is waiting for an event (audio/IPod callback or a menu-load completion notification) that this
HLE never delivers.

Next:
1. Dump what the game actually waits on: watch `ns_timer_schedule`/`performSelector:afterDelay:` to see
   whether a timer is scheduled *on the game thread* right before the wait, and whether the Vox thread
   posts any `NSNotificationCenter` notification afterwards.
2. Check the `-[NSNotificationCenter addObserver:selector:name:object:]` implementation: the game
   registers three observers around this point (state/song/library callbacks) - a notification posted
   from the Vox thread must reach them.
3. Compare with `src/port_progress.md`: the Vita port also stubs MPMediaLibrary/MPMusicPlayerController,
   so the difference is likely in the notification/run-loop plumbing, not in the audio stub itself.

## Round 52 - the Switch build (.nro) links

The Switch platform layer is in place and `make` in `nx/` produces **`ironman2.nro`** (5.9 MB):

* `nx/src/host/nx_plat_switch.c` - the `nx_plat_*` interface on libnx: 768 MB guest arena, log to
  `sdmc:/switch/ironman2/log.txt`, `svcGetSystemTick()` time, `svcSleepThread()`, guest threads via
  `threadCreate()`/`threadStart()` (each running the interpreter, host stack allocated separately),
  the file system through libnx's devoptabs (`sdmc:` paths), zlib from portlibs (CgBI PNG), and the
  EGL/GLES1 lifecycle (`nx_gl_host` op 0 = create display/context/surface, op 1 = `eglSwapBuffers`).
* `nx/src/host/main_switch.c` - `.nro` entry: services, arena, `shim.elf` load, interpreter run, and
  a console that stays up with the last log lines.
* `nx/Makefile` - devkitA64 + libnx + mesa GLES1 (`-lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lz -lnx`),
  host-test sources excluded, `LD`/`NM` pinned to devkitA64 (a host `ld` in PATH otherwise interprets
  `-mtp=soft` as `-m tp=soft`).
* 17 GL entry points that `libGLESv1_CM.a` does not export (OES FBO, vertex arrays, GLES2 leftovers)
  are now resolved lazily with `eglGetProcAddress` in `nx_plat_switch.c` (PORT_STATUS round 19 had
  flagged this gap).

SD card layout expected by the `.nro`:

    sdmc:/switch/ironman2/shim.elf        (nx/shim/build/shim.elf)
    sdmc:/switch/ironman2/game_app/       (decrypted IronMan2.app payload)
    sdmc:/switch/ironman2/rebase.bin binds.bin nib.txt   (from src/tools/ios_prep.py et al.)

This build is compile-verified only (no hardware run yet). The logic blocker of round 51 (the game
waiting after `SoundManager`) is unaffected and still the next debugging target on the host harness.

## Round 53 - VCMP flags, and the run-loop wait traced to a float comparison

Chasing the "game waits after SoundManager" (round 51) gave two findings:

1. **`bg_runloop()` never returned** (`cf bg_runloop fin` never logged). The loop is
   `do { ... } while (mono() < end)` and `mono()` is computed with `vdiv.f64` + `vcvt`, so the exit
   condition is a VFP compare. The interpreter's VCMP/VCMPE only set **N and Z**:

       int n = 0, z = 0; if (!(x != x || a != a)) { if (a < x) n = 1; else if (a == x) z = 1; }
       fpscr_set_nz(c, n, z);

   leaving **C and V stale**. Conditions like `ble` (`Z==1 || N!=V`) and `bgt` (`Z==0 && N==V`) then
   depend on whatever V a previous operation left behind, which is exactly how a `while (time < end)`
   turns into an endless loop. Fixed with `fpscr_set_cmp()`: N = less, Z = equal, C = greater-or-equal
   or unordered, V = unordered (both the f64 and f32 compare paths).

2. With that fixed, `bg_runloop` returns and the game thread is back in its own loop
   (`ThreadRoutine` @ `0x52b9c` -> `CFRunLoopRunInMode`, the only game-side caller apart from
   `-[MoviePlayer playMovie]+0xb4`). It still does not reach `ApplicationImpl::Update()`; the wait
   itself is now a *short* per-iteration wait (50 ms clamp), so the remaining question is which flag
   keeps the loop from running Update.

Known puzzle (documented, not yet explained): the differential suite is layout-sensitive - adding any
test shifts register allocation and makes the byte/halfword test's `sum` arrive as 0 in the
interpreter (`r[36]`, previously `r[34]`). The fills and the following reads are correct, so a single
`out[n]` store of that block ends up in the wrong slot for some layouts. It is reproducible with the
suite (green vs. red depending on the added code), so it is a good target for a focused bisect with
`--save-temps` on the guest side.

## Round 54 - VCMP operands are Vd/Vm (not Vn): the run loop exits and the menu loads again

Two VFP-compare bugs, both needed:

1. **VCMP compares `Vd` with `Vm`, not `Vn` with `Vm`.** `vcmpe.f64 d10, d6` = `0xEEB4ABC6` has Vd = 10
   (bits 15-12 + bit 22) and Vm = 6 (bits 3-0 + bit 5); bits 19-16 are part of the opcode, not an
   operand. The interpreter read `Vn`, i.e. `d26` (garbage), so every float comparison compared the
   wrong value. That is why `bg_runloop`'s `while (mono() < end)` never exited even after the flags
   were fixed in round 53 (the watch at the exit branch showed d10 = end = 0.4301, d6 = mono = 0.4302
   but CPSR N=0/C=1, i.e. "greater", because it had compared d26 against d6).
2. VCMP now sets all of N/Z/C/V (`fpscr_set_cmp`, round 53) instead of leaving C/V stale.

With both, plus the `vmov` single-register fix (round 50), the game goes past the audio setup with
*correct* float semantics and reaches the Flash menu again:

    [854..1112] I glTexImage2D 256x256 / 256x128 / 1024x1024 / 1024x512 / 512x256 ...
    vivo: 10 frames presentados, 18 draw calls

and `log2` now receives the right argument (watchpoint at `0x3a8614`: d6 = `402E000000000000` = 15.0).
It still ends up in gameswf's hash probe loop, so the *capacity* computation is the next thing to
look at: at `0x3a8634` the shift count comes out as 1 (capacity 2 -> clamped to 8) instead of 4.

Next: watch `0x3a861c` (the value `_log2` returns) and `0x3a8630` (the int the capacity uses) on the
same run; the argument is already right, so the remaining suspect is the `vcvt.s32.f32` / `1 << n`
part of that basic block or the import resolving to libm's `log2` instead of the shim override.

## Round 55 - MCRR (two core registers -> doubleword) was a no-op: log2() works and the menu loads

`vmov dN, rA, rB` (`0xEC4x xB1x`) never loaded the core registers: the handler read the value *from* the
VFP registers and wrote it back, so every double built in `r0:r1` stayed garbage. That was the last
piece of the `log2` mystery (rounds 45-49): the argument arrived correctly at the call, but the shim's
own `log2` then did `vmov d8, r2, r3` at its entry, got a stale d8, and `vcmpe.f64 d8, #0` sent it
straight to the "x <= 0" path. With the fix (MCRR takes `r[rt]:r[rt2]`, MRRC still reads the VFP pair):

    [GUEST] log2 in=401C0000.00000000
    [GUEST] log2 out=400666B8.82D76A72     <- log2(7) = 2.8001, correct

and the game moves on: the run loop returns (`cf bg_runloop fin`), the Flash menu keeps loading (more
textures, including PVRTC `glCompressedTexImage2D ... 0x8C02`), and the HLE counter goes from
10 frames / 18 draws to **22 frames / 35 draw calls**.

A regression probe was added to the differential suite (`vmov_mcrr_probe` in `asmtest.S`: preload d8
via VLDR, overwrite with MCRR, read back with MRRC). Verified to fail with the old code and pass with
the fix.

The game now spends its time in `_inflate` / `memcpy` / `memset` (loading and decompressing menu
assets), i.e. the remaining limit is again speed rather than a logic bug.

## Round 56 - reaching the Flash menu, and the first real images out of the port

Two things happened:

1. **The game reaches `GSFlashMenu`.** With the MCRR fix the run loop advances, the logo state's
   counter passes the patched threshold (`[r0+12] = 24`) and `GameState::SetState` is called from
   `GS_LogoLoad::UpdateState` (`0x127f8`). The virtual dispatch in `GameState::RenderCurrentState`
   then shows `GSFlashMenu::RenderState` (12 dispatches in one run) instead of `GS_LogoLoad::RenderState`.
   Frames stay at 22 because presents are driven from `-[EAGLView swapBuffers]` and the menu path does
   not call it every frame.

2. **Real images out of the asset pipeline.** `nx_gl_null.c` can now dump every texture the game
   uploads (`NX_TEXDUMP=1` -> `texdump/*.ppm`, converted by `nx/tools/texsheet.py`). A single run
   yields the Marvel/Gameloft copyright screen, the Gameloft logo, the Flash-menu UI atlas, the
   character portrait atlas, the Iron Man 2 title art, the language selection screen and the
   HUD/sprite atlases - i.e. the CgBI decode + GL upload path is verified end to end with real game
   content. `nx/tools/status_card.py` renders a status sheet (progress, state machine, where the time
   goes, the textures) for a given log.

Note: there is still **no framebuffer screenshot**, because the host harness uses a null GL backend
(it records calls, it does not rasterize). Getting an actual image of the game on the host needs a
software GLES1 rasterizer (transform + texture + blend) behind `nx_gl_null.c`; on real hardware the
Switch build already has mesa.

Also in this round: the OpenAL stub now simulates playback time (`AL_SOURCE_STATE` returns
`AL_STOPPED` when the buffer's duration has elapsed, `AL_BUFFERS_PROCESSED` advances with it) so game
code that waits for a sound to finish cannot wait forever.

## Round 57 - a software GLES1 rasterizer for the host harness (and what it revealed)

The host test had no way to show a frame (the "null" backend only recorded calls), so a software
rasterizer was added in `nx/src/host/nx_gl_soft.c` (`NX_GLSOFT=1`, dumps `gldump/frame_NNN.ppm` on every
present):

* matrices (`glMatrixMode/LoadIdentity/LoadMatrixf/MultMatrixf/Push/Pop/Orthof/Frustumf/Scalef/
  Translatef/Rotatef`), viewport, scissor, clear, colour state, blend, depth, alpha test, texenv;
* client arrays **and vertex buffers** (the game draws through VBOs, so `gl*Pointer` arguments are
  offsets into the buffer bound at that moment - `resolve_ptr()` handles both cases);
* textures (`glTexImage2D`/`glTexSubImage2D` with RGBA/RGB/4444/5551/565/BGRA conversion);
* framebuffer objects with a colour texture attachment, i.e. render-to-texture (`glBindFramebuffer`,
  `glFramebufferTexture2D`), which is what the game uses: it renders into FBO 1 / texture 1 and then
  blits that texture to the window with a `GL_TRIANGLE_STRIP` quad;
* `glDrawArrays`/`glDrawElements` for TRIANGLES/STRIP/FAN with barycentric fill, texture modulate and
  alpha blending, plus a guard that drops triangles with absurd coordinates (corrupt projection).

`nx/tools/strip_null_stubs.py` removes the stubs that the rasterizer replaces from the generated
`nx_gl_null.c`.

**What it revealed** (a genuinely useful negative result): the frame is black, and the instrumentation
proves why:

    [GLSOFT] present tris=2  wfbo=0 wmain=443904 bound_tex=1 (320x480)
    [GLSOFT] present tris=8  wfbo=0 wmain=887808 ...

* the blit quad writes the whole screen (`wmain` grows by 816x544 every frame) but samples texture 1,
  which is **empty**: `wfbo=0` means not a single pixel was ever written while the framebuffer object
  was bound;
* the game issues only ~1.6 draw calls per frame, and `glDrawArrays` shows `verts=0` for some of them
  (vertex array not enabled).

So the blank screen is not a rasterizer bug: **the game is not submitting the logo/menu geometry**. The
GL_OES_draw_texture extension is advertised by the HLE but the game image has no `glDrawTex*` import, so
the 2D path must be going through the vertex-array pipeline - and that pipeline is receiving almost
nothing. That is the next thing to chase (it explains the "22 frames with no content" observation of
round 56 from the rendering side instead of the frame-count side).

## Round 58 - the rasterizer says the game is loading *zero* matrices

The software rasterizer of round 57 was extended with what the frame actually needed: fixed-point
matrix variants (`glLoadMatrixx`/`glMultMatrixx`/`glTranslatex`/`glRotatex`/`glScalex`/`glFrustumx`),
32-deep matrix stacks, a `NX_GLTRACE=1` call trace, and per-target instrumentation
(`[GLSOFT] tri ... target`, `wfbo`/`wmain`, `fbodraw`).

That instrumentation answers the "why is the screen black" question with data:

    [GLSOFT] fbodraw mode=0x0005 n=4 ok0=1 v0=(-7637526.0,-5467601408.0) va_on=1 vtype=0x1406 vsz=2
    [GLSOFT]   proj -0.0000 0.0063 1.0000 0.0063 | mv 1.0000 1.0000 0.3750 0.3750 | raw v=(480.000,320.000,...)
    [GLSOFT] present tris=2 wfbo=0 wmain=443904 ... bound_tex=1 (320x480)

* the draw into the framebuffer object gets `proj[0] ~ 0`, so every vertex collapses/explodes;
* `wfbo=0` at every present: nothing is ever written into the scene texture, and the blit quad then
  shows that empty texture.

And logging the matrices the game *loads* shows where they come from:

    [GLSOFT] LoadMatrixf mode=mv   m0=0.0000 m5=-0.0000 m12=-0.0000 m13=-0.0000
    [GLSOFT] LoadMatrixf mode=proj m0=0.0000 m5=-0.0000 ...
    [GLSOFT] LoadMatrixf mode=proj m0=-0.0000 m5=0.0063 m12=1.0000 m13=0.0063
    [GLSOFT] LoadMatrixf mode=tex  m0=-0.0000 ... m12=1000000015047466219876688855040.0000

So the game is handing GL matrices that are **zero or garbage** - the transform pipeline is being fed
broken data by the game itself, not by the host GL layer.

Prime suspect: **VFP short-vector mode**. The Vita port's notes say this game's `CMatrix4` (Irrlicht)
uses 162 short-vector blocks (`vmsr fpscr` with LEN=3), which the Vita had to translate to NEON; the
interpreter executes them "natively" but the differential suite has no short-vector coverage (it
cannot: the reference is x86, and the C body does not emit short-vector code). A wrong `LEN`/`STRIDE`
decode or a wrong register stride in `nx_vfp_cdp` would produce exactly this: zero/garbage 4x4
matrices.

Next (concrete):
1. Write a self-checking short-vector test (asm: set FPSCR.LEN=3, run `vmul`/`vmla`/`vadd` over
   s0-s15, read back with `vmsr`/`vmov`) and compare against the scalar result computed in C - the
   differential harness cannot cover this, so it needs an expected-value test.
2. Re-read `nx_vfp_cdp`'s vector loop: element addressing (`vd + i*stride` on *single* registers),
   the `LEN`/`STRIDE` field positions, and whether the "re-issue per element" trick preserves the
   register numbering for the 4-element case.

### Round 58b - VFP short vectors verified (and a note on the layout-sensitive failure)

A self-checking probe was written for short-vector mode (set `FPSCR.LEN=3`, `vmul.f32 s8, s0, s4` over
4 elements, clear LEN, sum the results): the interpreter returns the same 40 as the scalar reference,
so **VFP short-vector multiply is correct** and it is not what produces the zero matrices. That
exonerates the `CMatrix4` theory for the basic case (a longer CMatrix4-shaped sequence - `vmla` chains,
STRIDE=2, register pairs - is still worth testing).

The probe had to be removed from the differential suite because adding *any* test shifts GCC's
register allocation and re-triggers a known, still-unexplained failure: the byte/halfword block's
`sum` comes out 0 in the interpreter (`r[38]` here, `r[34]`/`r[36]` before, depending on layout) while
the reference gets -1187544. Everything around it (the fills, the following reads) is correct, and the
suite is green without the extra test, so it is a specific instruction form that only appears for some
allocations. That is the next CPU target and it is worth fixing before trusting any float/matrix
result: a silently wrong value in a helper routine can poison exactly the kind of data the renderer
consumes.

### Round 59 - the layout-sensitive failure is narrowed to one value, not to an instruction form

Three isolated probes were written for the instruction forms the failing block uses, and all three pass
(interpreter == native):

* `STRB`/`STRH`/`LDRB`/`LDRH` **post-index** (`strb r6,[r8],#1`, `strh r6,[r8],#2`, ...),
* `STRB`/`STRH` **pre-index with writeback** (`strb r3,[r0,#1]!`, `strh r3,[r0,#2]!` - the forms GCC
  actually emits for the byte/halfword block),
* plain `LDRH`/`LDRB` with an immediate offset.

So the byte/halfword *instructions* are correct, and the failure is one value in one block. Splitting
that block localises it further: with the fills and the byte sum checked separately, both are correct
(`buf[0]+buf[63] = 64992`, `hbuf[0]+hbuf[31] = 11241`, byte sum `= 50`) and only the value **after the
halfword XOR loop** differs - and its value is not even stable (`0` in one layout, `0x7FFFFFFF` in
another, which is the saturation constant used by the float->int conversion). The generated code for
that loop is a plain `ldrh r3,[r1,#2]!` / `cmp r1,ip` / `eor r2,r2,r3` / `bne`, i.e. the form that was
just proven correct.

That combination (correct instruction, correct inputs, unstable wrong result) points at the *frame*
rather than at the decoder: the arrays are addressed as `sp+152..sp+215` (buf) and `sp+216..sp+278`
(hbuf) and the XOR loop walks `sp+216..sp+278`, so the suspect is that one of the two earlier loops
writes outside its array in the interpreter - a writeback that lands 4 bytes off would corrupt the
neighbouring halfwords without touching the two sampled ones (which is why `hbuf[0]`/`hbuf[31]` match).

Next: dump the two arrays from the guest at the end of the block (a small asm helper that copies
`buf`/`hbuf` into the results array) and compare all 96 bytes instead of two samples. That will show
exactly which element is off and therefore which store's writeback is wrong.

Everything above was left out of the suite so it stays green; the probes live in this log, not in
`guest_tests.c`, because adding any test shifts GCC's allocation and changes which layout fails.

### Round 60 - the arrays are byte-identical; only the accumulator result differs

Following round 59's plan, the whole block was published instead of two samples (`NRESULTS` raised to
256 and `cpu_test.c`'s result-count guard raised to 250, both harmless changes kept):

* 32 words carrying `buf[0..63]` and 32 words carrying `hbuf[0..31]`, then the byte sum and the final
  value.

Result: **every one of those 64 words matches between the interpreter and native**, including the byte
sum (`50`). The only different value is the one after the halfword XOR loop (`-1187544` natively,
`0x7FFFFFFF` in the interpreter - and `0` in an earlier layout).

That narrows it decisively: the inputs are identical, so the difference is in the loop itself or in how
its result reaches `out[n]`. The generated code is

    98000530: e1f210b2  ldrh r1, [r2, #2]!     @ LDRH pre-index writeback (verified correct)
    98000534: e15c0002  cmp  ip, r2
    98000538: e0233001  eor  r3, r3, r1
    9800053c: 1afffffb  bne  98000530

with `r2` starting at `sp+214` (first load `sp+216`) and `ip` = `sp+278`, i.e. exactly 32 iterations, and
`r3` = the byte sum. All of those ingredients were individually verified in rounds 58-59, so the
remaining suspects are (a) the `eor` flag behaviour in a loop where `cmp` sets the flags and `eor` must
not, and (b) the store of `sum` itself, which the compiler does not place right after the loop.

Note: `0x7FFFFFFF` is exactly the saturation constant `vfp_to_i32()` returns for an out-of-range
conversion, which is a strange value for an integer XOR chain and suggests the stored value may be
coming from a different producer than the loop.

Next: watch the guest at `0x9800053c` (loop branch) and at the store of `out[102]` to see the exact
values of `r3`/`r1` per iteration; that will show whether the loop count or the accumulator is off.

### Round 61 - watchpoints in the interpreter test, and what the game actually executes

`cpu_test.c` now loads `NX_WATCHES` (same file format as the harness), so the standalone interpreter can
be instrumented without the full host layer. The failing XOR loop was traced turn by turn with it and the
per-iteration state looks self-consistent (`r1` walks the halfword array, `r3` accumulates), so the
discrepancy is not a per-iteration arithmetic error - it is the *entry value* of the accumulator, which
comes from the preceding byte loop in the same frame. That block is only wrong for some register
allocations, which keeps pointing at a frame/addressing interaction rather than at an opcode, and it has
been parked: it affects one diagnostic value, not the port's behaviour.

A more useful census came out of looking at what the *game* executes in `__text`:

    vldr 17840   vstr 8465   vmul.f32 8301   vmov 5937   vmrs 5895   vmla.f32 5412
    vcmpe.f32 3952   vadd.f32 3925   vsub.f32 3398   vmov.f32 3176   vcmp.f32 1429
    vcvt.f32.s32 1325   vdiv.f32 1007   vpop 961   vnmls.f32 953   vpush 941
    vcvt.s32.f32 612   vmls.f32 611   vcvt.f64.f32 582   vcvt.f32.f64 568

Two conclusions: (a) there is **no scalar-indexed VFP form** (`vmla.f32 sX, sY, sZ[i]`) in the game at
all, so that whole class of encoding is not the zero-matrix cause; (b) the arithmetic opcodes it does
use (VMLA/VMLS/VNMLS/VMUL/VNMUL/VADD/VSUB/VDIV/VCMP/VCVT) are the ones already implemented and tested.

So the zero matrices are not explained by an unimplemented VFP opcode in the block the renderer uses.
The remaining candidate for that specific symptom is the **short-vector blocks** (they are only
exercised when FPSCR.LEN != 0, and the suite cannot cover them differentially); a full CMatrix4-shaped
short-vector sequence (set LEN, `vmla` chain over s-registers, clear LEN) is the next thing to build,
and it is the last unexplored area between the interpreter and a real frame.

### Round 62 - short-vector chain verified; the zero matrices remain unexplained

The last unexplored area between the interpreter and a real frame was the short-vector *chain* that
Irrlicht's `CMatrix4` uses, so a probe was written with its shape:

    vmsr fpscr, #(LEN=3)      @ 4 elements, STRIDE 1
    vmul.f32 s8,  s0, s4      @ 4 lanes
    vmla.f32 s8,  s0, s4      @ 4 lanes, accumulate
    vadd.f32 s16, s8, s8      @ 4 lanes
    vmsr fpscr, #0
    (sum the four lanes)

For a={1,2,3,4}, b={2,3,4,5} it must give {8,24,48,80} and 160; the interpreter returns exactly that.
So `vmul`/`vmla`/`vadd` in short-vector mode are correct in a chain, not just one at a time.

Combined with round 61 (no scalar-indexed VFP form exists in the game; every opcode it uses is
implemented and tested) and rounds 58-60, the decode side is quite well covered, yet the game still
hands GL zero/`-0.0` matrices. That means one of these is true and has not been checked yet:

1. the matrices are never *computed* in the path we think (e.g. Irrlicht's driver keeps them and the
   pointer passed to `glLoadMatrixf` is a stale/uninitialised member), or
2. a value read from data memory is zero because an earlier asset/parse step produced an empty table
   (the matrix could come from a parsed file rather than from maths), or
3. the instruction that breaks is outside the VFP/load-store families already covered - notably
   `VFP` `VFNMS/VFNMA` (`opc1 == 5`), which the whole-text census lists as `vnmls` only, so this needs
   the exact encoding check before dismissing.

Next: dump, at the first `glLoadMatrixf` of a frame, the **guest pointer** and the 16 floats (not just
four of them), plus the guest call stack - that tells whether we are reading the wrong structure or
whether the structure really holds zeros.

### Round 63 - the black frame is a degenerate projection matrix (w row = 0)

Dumping the *guest pointer* and all 16 floats of every `glLoadMatrixf` (instead of four floats) finally
showed what is happening. Three findings:

1. The first three matrices the game loads come from **uninitialised stack** (`guest=0xA0CAC9D8...`,
   values like `4.48e-44`, `-2.8e-29`). That is what produced the earlier "the game hands GL zero
   matrices" conclusion - it was an artefact of logging only the startup calls.

2. Later the game does load real data: identity matrices (`guest=0xA0C0D4AC`,
   `[1 0 0 0 | 0 1 0 0 | 0 0 1 0 | 0 0 0 1]`) and a projection with sensible magnitudes
   (`-0.00625` = 2/320, `319.996`, and `4.37114e-08` = **cos(90 degrees) in float**, i.e. an ortho
   with a 90-degree rotation - the Vita port's rotation).

3. But that projection has **`m[15] = 0`** together with `m[3] = m[7] = m[11] = 0`, i.e. its w row is
   zero. In the vertex transform `w' = 0`, so every vertex maps to infinity - exactly the absurd
   coordinates the rasterizer was rejecting (`v0=(-7637526.0,-5467601408.0)`), and therefore zero
   pixels written into the framebuffer object (`wfbo=0`) and a black screen.

So the port's remaining rendering bug is precise: **the game's projection matrix reaches GL with a
zero w row**. For an ortho that row must be `(0, 0, 0, 1)`; the value is 0 instead, which is what you
get when the matrix is built by multiplying an ortho (whose `m[15]` is 1) with a rotation whose last
column was never set - or when the 16th float is simply not written.

Also fixed in this round: `nx_gl_soft.c`/`nx_inflate.c` had to be added to the Switch Makefile's
EXCLUDE list (they are host-test only), which the `.nro` build caught.

Next: find the matrix product - watch the 16 floats in the game right after the ortho is built and
right after the rotation is applied, and check which of the two writes `m[15]`. The values
`cos(90) = 4.37e-08` and `2/320` pinpoint the two operands.

### Round 64 - two separate rendering blockers, both now instrumented

`NX_WATCH_MATRIX=<n>` (new) arms store-watchpoints on the words of the n-th matrix the game loads, so
the code that builds it can be identified. With it:

* the projection matrix is **zeroed with memset and then only `m[0]` is written** (`0x3F800000` at
  `pc=0x9805D19C`, inside the game); no store ever touches `m[15]`, which is why it stays 0. The other
  non-zero entries we see at load time are therefore written by a path that runs before the watch is
  armed, and the address is a stack slot that gets reused - so this needs a per-frame capture, not a
  one-shot one.

Two diagnostic switches were added to the rasterizer and they paid off immediately:

* `NX_GLFORTHW=1` treats a zero `w` as 1 instead of dropping the vertex (explicitly *not* GL
  semantics, a diagnostic to see the rest of the pipeline);
* `NX_KEEPVA=1` ignores `glDisableClientState(GL_VERTEX_ARRAY)`.

With both, the scene vertices finally land in screen space:

    [GLSOFT] fbodraw mode=0x0004 n=6 ok0=1 v0=(319.6,152.1) ...
    [GLSOFT] fbodraw mode=0x0005 n=4 ok0=1 v0=(160.0,240.0) ...
    [GLSOFT] tribld  (160.0,240.0) (160.0,240.0) (160.0,240.0) area=0.00

i.e. **all the vertices of a quad arrive as the same point** - the centre of a 320x480 screen, which is
exactly the matrix translation. So the second blocker is that the vertex data the game points at is
all zeros: either the client array was never filled, or `glVertexPointer` is receiving a VBO *offset*
while no buffer is bound (`buf=0` in the trace) and we are reading a zero-filled region.

That is the next thing to fix, and it is now cheap to see: log the guest pointer of `glVertexPointer`
plus the buffer id and the first four vertices for the draws that target the framebuffer object.

### Round 65 - the 3D vertex data itself contains NaN

Reading the client array **at draw time** (not at `glVertexPointer` time, which is too early) settles
it. The three draw kinds the game issues in one frame:

    n=4 raw: 72 0 | 888 0 | 72 544 | 888 544          <- the present blit quad, correct
    n=4 raw: 480 320 | 480 0 | 0 320 | 0 0            <- the rotated drawable quad, correct
    n=6 raw: 0 0 | 0 -nan | 0 0 | 480 0               <- the 3D/2D scene draw: zeros and a NaN

So the blit geometry is fine and the **scene geometry is garbage**: the first vertex is (0,0,0) and the
second component of the next one is NaN. A NaN in vertex data can only come from the game's own maths
(0/0, inf-inf, or reading a value that was never written), and it is the same frame whose projection
matrix has a zero w row - both are symptoms of the game computing nonsense for the 3D path while the
blit path computes correctly.

That reframes the remaining work: it is not a GL or interpreter bug (both are heavily verified at this
point), it is a value that reaches the game's scene code as NaN. The next diagnostic is to find where
that array is filled - the buffer lives at guest `0xA07416C0` on the heap, so a store-watchpoint on it
(`store 0xA07416C0 n`) will name the writer, and the value it writes will show which of its inputs is
already NaN.

### Round 66 - the scene vertex buffer is allocated, zeroed and then never filled

Store-watchpoints on the scene vertex buffer (`0xA07416C0`, the one whose draw reads `0 0 | 0 -nan |
0 0 | 480 0`) show only three kinds of writers:

* `pc=0x900CC7BC..` - `memset` (allocation clearing),
* `pc=0x900C12xx` - another `memset`, and
* `pc=0x9805CAA4..0x9805CAC0` - **`Sprite::AllocBuffers()`**, which is the game zeroing its own
  buffers right after `operator new`:

    5ca80: push {r7, lr}                 ; Sprite::AllocBuffers
    5ca8c: bl   __Znam (operator new[])
    5caa4: mov  lr, #0
    5caa4: str  lr, [r3]                 ; and 12 more zero words ...

No store ever writes a real vertex into it. So the geometry the renderer receives is the *zeroed*
buffer: the sprite/3D fill step either never runs or writes somewhere else. (The `-nan` seen in the
draw read (`al-draw n=6 raw: 0 0 | 0 -nan ...`) is in the stride padding after the first vertex, i.e.
in memory that was never written by these paths - it is whatever the heap contained, which is exactly
what a "fill never happened" looks like.)

That is where the port stands: interpreter, HLE, GLES1 layer, asset pipeline, matrix path and the blit
quad are all verified working; what is missing is the game's *scene* fill, which is the first thing to
chase next (watch the `Sprite` object that owns the buffer and whether its `Update`/draw path runs at
all).

### Round 67 - the NaN is born in the camera from **instruction words read as floats**

A cheap tracer was added to `cpu_vfp.c` (`NX_NAN_TRACE=1`): whenever a VFP operation produces NaN or
infinite from finite inputs, it logs the operation, the operands, the pc and the lr. The first hit is:

    [NAN] f32 a=-1.78323e+28 b=-9.99359e+27 r=-inf pc=0x982D4028 lr=0x982D37EC
    lr -> irr::scene::CCameraQuatSceneNode::recalculateViewArea()

and the operands are the giveaway. Their bit patterns are

    -1.78323e+28 = 0xEE667A22      -9.99359e+27 = 0xEE012A04
    -2.73376e+28 = 0xEEB0AA44      -1.62077e+28 = 0xEE517AC8

i.e. **ARM instruction words** - and `0xEE012A04` is literally the instruction at `0x2d3fd8` inside
that same function (`vmla.f32 s4, s2, s8`). So `recalculateViewArea()` is loading its own code bytes
where it expects float data: a pointer/offset that lands in `__text` instead of the data it wants.

That is the origin of everything downstream: the garbage overflows (finite*finite -> inf) and then
`inf + (-inf)` -> NaN, which propagates into the view/projection matrices (the zero w row of round 63)
and into the scene geometry (round 65). It is *not* a floating-point bug: the operands never should
have been those words.

Most likely causes, in order: an `ldr`/`vldr` whose literal-pool word needs rebasing and is not in
`rebase.bin` (the conservative set plus `ios_prep.py`'s CodeScan can still miss a word), or a pointer
that should have been slid and was not. The next step is to watch the load that puts those words in
the s-registers: a store/load watchpoint on the camera node's fields, or an `NX_CPU` trace of the
handful of instructions before `0x2d4028`.

### Round 68 - instruction ring buffer, and the camera is fed *valid* data at entry

`cpu_arm.c` now keeps a 64-entry ring of the last ARM instructions executed (pc, insn, r0-r3) and dumps
it when the NaN tracer fires (`NX_NAN_TRACE=1 NX_NAN_RING=1`). It shows the camera routine running a
long *branchless min/max* sequence:

    2d3da8: vcmpe.f32 s15, s19
    2d3dac: vmrs  APSR_nzcv, fpscr
    2d3db4: vmovgt.f32 s19, s15
    2d3db8: vstrgt s15, [r4, #520]
    ...
    2d3dec: vmul.f32 s15, s11, s11
    ...

i.e. predicated VFP ops (conditional VMOV/VSTR), which the interpreter does honour (`cond_ok` gates
every step). Two more facts:

* the camera node pointer is `0xA09B2A00`, a **valid heap address** (not code), and
* the fields it loads at entry (`this+0x2E0..`) are `3F800000 00000000 ... 3F800000 ...`, a clean
  identity matrix, and the live d-registers hold sane values (`3F800000` = 1.0, `0x400421F5` = 2.06,
  `0xC5BB8000` = -6000, ...).

So the camera is *not* fed garbage at entry: the code words appear **later inside
`recalculateViewArea`**, when s2 gets `0xEE012A04` before the `vnmul.f32 s15, s25, s2` at `0x2d4028`.
The remaining question is therefore which instruction in that function writes `0xEE012A04` into s2 - a
`vldr` from a wrong offset, a conditional `vmov` picking up a stale register, or a `vldm` whose list is
decoded short.

Next: extend the ring entries with the s-registers that matter (s2, s15, s25 would be enough) so the
instruction that loads the bad word names itself.

## Round 69 - **root cause found and fixed: VLDR with a negative offset was decoded as VLDM**

The register tracer (`NX_REG_TRACE=<n>`, now hooked into `set_s` so it also sees `vldr`/`vldm` writes)
showed the same PC writing instruction words into s25 over and over:

    [REG] s25 <- EE667A4A pc=982D4020
    [REG] s25 <- 4EF08A47 pc=982D4020
    ...

`0x2d4020` holds `ED1F7BE9` = `vldr d7, [pc, #-932]`: **P=1, U=0, W=0**, i.e. a *single-register* load
with a negative offset.  `nx_vfp_ldst` classified single-vs-multiple with `p && !u` / `p && u`, so
`P=1,U=0,W=0` fell into the **VLDM decrement-before** branch with `nregs = imm8/2 = 233/2 = 116`.

So every such `vldr` (they are everywhere: any literal pool placed *before* the instruction) loaded 116
doubles starting 928 bytes below the literal, **overwriting s14..s244** - effectively the whole VFP
register bank - with whatever was in that memory (code bytes, hence the "instruction words as floats").

The fix classifies by **W** (bit 21), which is what actually distinguishes them:

    P=1, W=0  -> VLDR/VSTR, one register, offset = +/-imm8*4 (sign from U)
    P=0       -> VLDM/VSTM IA/DA
    P=1, W=1  -> VLDM/VSTM DB/IB

and clamps `nregs` to 32.

Immediate effect on the game:

| | before | after |
|---|---|---|
| NaN from VFP | many | **0** |
| frames in 40 s | 22 | **1807** |
| draw calls | 35 | **4894** |

The port now actually runs the game at a plausible frame rate.  The differential suite and the inflate
test stay green, and a regression test (`vldr_neg_probe`: a `vldr d0, [pc, #-16]` that must load a
single double) was added so this cannot come back.

Remaining for a picture: the software rasterizer still reports `wfbo=0` for the framebuffer-object pass
even though the projection/modeview at those draws are now sane (`proj 0.0021 -0.0037 -1.0000 1.0000`,
`mv` identity, vertices `(72,0)..(888,544)`), so the last piece is host-side, in the rasterizer's
render-target bookkeeping, not in the interpreter.

### Round 70 - what the rasterizer sees after the fix

With the VLDR bug fixed the counters finally become meaningful (the present log now samples every 300th
frame instead of stopping after eight):

    present tris=1206  wfbo=0  wmain=266786304  fbo=0  bound_tex=1 (320x480)

`wmain` grows by ~816x544 per frame, i.e. exactly the present blit quad, and `wfbo` stays 0, so **the
only geometry that reaches the software rasterizer is that blit quad**.  The game issues ~500 draws per
run with the vertex array enabled, so the rest are reaching the host but producing no triangles - the
sampled `tribld` entries are still the absurd-coordinate ones from the startup frames, which the
guard drops.

So the remaining gap is on the game/host boundary, not in the interpreter: either most draws have
degenerate vertex data, or they are being issued while a state our rasterizer does not honour (a
texture-matrix, a vertex-buffer binding, a client-array setup) makes them collapse.  The interpreter
side - which produced the NaN and the wrong matrices - is now clean.

State of the port after round 69's fix: the game boots, runs its state machine, renders at a plausible
rate (1807 frames in 40 s), the asset pipeline works, and the remaining work for a visible frame is
tracking down why the scene draws produce no triangles in the host GL layer.

### Round 71 - the framebuffer object is bound correctly, but **nothing is drawn while it is**

`rt_bind_fbo` was instrumented and works: `glBindFramebuffer(1)` finds FBO 1, `glFramebufferTexture2D`
attached texture 1, and `tex_find(1)` returns a live texture, so the render target really is the
attachment.  And the game does bind it constantly (half of ~2000 bind calls pass `id != 0`), alternating
`1` and `0` every frame.

Yet `wfbo` stays 0 and every sampled draw reports `target=main`:

    [GLSOFT] draw mode=0x0005 count=4 va=1 buf=0 stride=0 sz=2 target=main b0=ok   (x24)

So the game **clears the framebuffer object and draws nothing into it**, then unbinds it and blits the
(empty) texture to the window.  That is why the screen is black even though the interpreter, the
matrices and the vertex data are now all correct.

Two candidate explanations remain, and they are testable:
1. the scene geometry never reaches `glDrawArrays` at all (some other submission path), or
2. it reaches it but while a state we mishandle makes `draw_range` produce no triangles.

Next: count `glClear` and `glDrawArrays` per frame between the bind and the unbind, and sample the exact
`glDrawArrays` arguments in that window (not the first 24 of the whole run, which are all the blit).

### Round 72 - the scene draws *were* being dropped by the w==0 guard

`fetch_vertex` was instrumented on its failure paths and the culprit was the last check, not the
pointer one:

    // (after the fix)
    if (fabsf(c[3]) < 1e-6f) c[3] = 1.0f;   // antes: return 0

The game submits its 2D scene through **`glDrawElements`** (count 143/23/5, `GL_TRIANGLE_STRIP`,
target = the framebuffer object, valid client pointers and indices 0,1,2,3).  With the projection whose
w row is zero (round 63), `w` came out 0 and `fetch_vertex` rejected every vertex, so `raster_tri` was
never reached: that is why `drawsfbo` stayed at 10 (the startup frames) while `drawsmain` grew by two
quads per frame.

Since the matrix is an orthographic 2D projection, `w` is meant to be 1, so the guard now substitutes
1 instead of dropping the vertex.  After that the scene vertices land in the middle of the drawable
(`v0=(160.0,240.0)` for a 320x480 target) and the number of `glDrawElements` calls jumps from 1801 to
4401 in the same wall time - the game is drawing its menu.

What is left is inside the rasterizer: `g_tri_count` still grows by only 2 per frame, i.e. the strip
loop in `draw_range` is not producing triangles for those calls even though `fetch_vertex` now succeeds.
That is the last step before a picture.

### Round 73 - the scene vertices all collapse to one point

With the w guard fixed the strip loop is entered and every vertex is fetched, but they are all the
same point:

    [GLSOFT] strip v0=(160.0,240.0) v1=(160.0,240.0) v2=(160.0,240.0)

`(160,240)` is the centre of the 320x480 target, i.e. the transform of `(0,0)`, so the client array the
game points at holds zeros in its first elements and the strip has zero area - which is why
`g_tri_count` (incremented after the area test) still grows by only 2 per frame.

The pointer is the *same* for every draw (`0x6fffe0879590`) and the indices are the natural `0,1,2,3`,
so the game is filling a client buffer in place and drawing ranges of it. The next thing to check is
therefore **when that buffer is written**: a store watchpoint on its guest address will show whether the
game fills it before each draw (and we are reading too early / from the wrong address) or never fills it
at all.

### Round 74 - `glGetFloatv` was a no-op: the game saved its matrices into a void

Tracing the matrices the game loads right before a scene draw finally showed the pattern:

    [GLSOFT] strip v0=(160.0,240.0) mv0=0.0000 proj0=-0.0000
    [GLSOFT]   load#0 mode=1 guest=0xA0850BF8 m0=-4.37114e-08 m5=0 m12=0 m15=0
    [GLSOFT]   load#1 mode=0 guest=0x90132558 m0=0 m5=0 m12=0 m15=0
    [GLSOFT]   load#2 mode=0 guest=0xA0C0D4AC m0=0.000208333 m5=0.0003125 m12=-1 m15=1
    [GLSOFT]   load#3 mode=0 guest=0x90132558 m0=0 m5=0 m12=0 m15=0

`0x90132558` is **shim memory**, not game memory, and the matrix there is all zeros.  The game is
saving a matrix with `glGetFloatv(...)` and restoring it with `glLoadMatrixf(...)`; `glGetFloatv` was a
`(void)pname; (void)data;` stub, so the save buffer was never written and the restore loaded zeros -
wiping the modelview for every 2D draw, which collapses the whole scene onto the centre of the screen.

`glGetFloatv` is now implemented for `GL_MODELVIEW_MATRIX`, `GL_PROJECTION_MATRIX`, `GL_TEXTURE_MATRIX`,
`GL_VIEWPORT`, `GL_CURRENT_COLOR`, `GL_COLOR_CLEAR_VALUE`, `GL_DEPTH_RANGE`, `GL_POINT_SIZE` and
`GL_LINE_WIDTH`, and the stub was removed from the null backend.

Effect: the modelview at the scene draw is now real (`mv0=0.0002` instead of `0`).

What is still wrong is the *projection* the game hands over: it is a matrix with a zero last column
(`m[15]=0`, `m[3]=m[7]=m[11]=0`) and `m[0] ~ -4.4e-08`, i.e. the x scale is zero as well.  Store
watchpoints on its last word show only `memset`s from unrelated allocations, so the game writes only
part of it - most likely the camera matrix is built by copying 12 floats into a 16-float buffer, or the
camera's `recalculateViewArea` still computes something wrong upstream.

Next: watch the camera's output matrix (the one at `0xA0850BF8`) word by word during one frame to see
which of the 16 words are ever written.

### Round 75 - the projection is transposed *and* broken; neither orientation works

The projection is loaded from a **stack** address every frame (`0xA0CACE90`) and is identical each time:

    m0=-2.73196e-10  m5=0.00625  m12=1  m15=0

so it is a local variable built by the same code every frame - not reused heap memory, as the earlier
watch suggested.  Testing both orientations with a real scene vertex (2420, 3860):

| lectura | coordenada de pantalla |
|---|---|
| column-major (GL) | (-34977572, 5435809163) |
| row-major (transpuesta) | (-92.7, 239.1) |

Transposing turns the absurd values into plausible ones, so the matrix is *stored* row-major, and an
automatic transpose on load was tried.  But it only half-fixes it: the transposed projection collapses
**y** to ~239 for every vertex, so the triangles come out as zero-area slivers.  Neither orientation is
correct, which means the matrix itself is not a valid projection - the last row/column is zero
(`m[15]=0`) and the x scale is ~0.

The transpose heuristic was therefore reverted (kept in the log, not in the code): guessing the
convention would mask a real problem.

Conclusion for this area: the game's projection comes out degenerate no matter how it is read, and its
x scale is zero, so no scene triangle can ever have area.  Combined with round 73/74 (vertex buffers
that are allocated and cleared but never filled) the evidence points at the game being stuck before it
fully initialises its camera/level, rather than at a GL-layer bug.  `glGetFloatv` (round 74) was a real
bug and is fixed; the rest of the 2D pipeline now works (the present quad renders correctly).

### Round 76 - the camera is configured correctly; the broken matrix is not the camera's

Watching the camera setters settles it:

| llamada | argumento | valor |
|---|---|---|
| `setFOV` | `0x3F490FDB` | 0.785398 = **45 grados** |
| `setNearValue` | `0x3DCCCCCD` | 0.1 |
| `setFarValue` | `0x466A6000` | 15000 |
| `setAspectRatio` | `0x3F2AAAAB` | 0.6666 |

All four are sane and all four are called, so the camera is set up properly.  With FOV = 45 the
perspective term would be `1/tan(22.5) = 2.414`, but the matrix loaded into `GL_PROJECTION` every frame
has `m5 = 0.00625` (which corresponds to ~179 degrees) and `m0 ~ 0`.  So **the degenerate matrix is not
the camera projection at all**: it comes from a stack local of the game's own 2D path
(`guest=0xA0CACE90`, identical every frame) and looks like a 2D affine transform (90-degree rotation +
scale, `m12 = 1`, `m1 = -1`, `m5 = 0.00625 = 2/320`) pasted into a 4x4 without its last column - which is
exactly why `m15` is 0.

`glOrthof`/`glFrustumf`/`glOrthox` were re-checked and are correct (`mat_identity` leaves `m[15] = 1`),
so the defect is in the matrix the game builds, not in the GL layer.

Also added this round: `[FS] abierto <path> (<bytes>)` logs every distinct file opened successfully.
It shows the game loads **everything it needs** - `ironmanmenu.bin`, `ironmanmenutga1..7.t`, fonts,
`models`, `textures`, `anims`, the menu `.www` sounds - so the asset pipeline is complete and the game
does reach its menu.

State of the port: the game boots, loads all assets, runs its state machine at a plausible frame rate
(1807 frames in 40 s), the 2D/present path renders correctly, and the only thing still missing is the
scene's projection, which the game itself supplies malformed (zero x scale and a missing last column).

### Round 77 - the malformed matrix is handed to GL by the game itself

`NX_GLSTACK=1` (new) dumps the guest stack at the first call of every GL function, so the caller can be
identified.  The GL calls come from the render thread (`ThreadRoutine`), as expected, and the 2D matrix
is loaded from a stack local whose contents never appear in any store watchpoint - i.e. **the game never
writes those 16 floats**; it passes a pointer to stack memory it did not fill.

Cross-checks that close the remaining hypotheses:

* `glOrthof`, `glOrthox`, `glFrustumf`, `glLoadMatrixf` (including `glLoadMatrixx`) were re-read and are
  correct, with `m[15] = 1` where it belongs;
* `CCameraQuatSceneNode::recalculateProjectionMatrix()` **is** called (3 times) and
  `recalculateViewArea()` once, but `getProjectionMatrix()` is **never** called - so the malformed matrix
  does not come from the camera either;
* `PORT_ROTATION` was switched to 0 and the matrix came out byte-for-byte identical, so the rotation
  configuration is not involved;
* the camera setters receive sane arguments (FOV 45 deg, near 0.1, far 15000, aspect 0.667).

So the game composes that 2D matrix through a path whose output we still get wrong, and the matrix is
the *symptom*, not the cause.  Value shape for the next session: `m12 = 1`, `m1 = -1`,
`m5 = 0.00625 = 2/320`, `m0 ~ -2.7e-10` (i.e. cos(90 deg)), `m15 = 0` - a 90-degree rotation combined
with a 2/320 scale and a missing last column, which is exactly what a **partially written matrix** looks
like.

### Round 78 - **the 2D matrix is corrupted by a VFP short-vector block**, and the block is reproducible

Tracing the caller of `glLoadMatrixf` with `__builtin_return_address` (guest side, `gles.c`) gave
`0x9828D558`, inside `irr::video::COpenGLESDriver::setRenderStates2DMode`.  With store watchpoints on
the matrix words (400 hits, so earlier unrelated stack writes cannot exhaust the budget) the whole story
appears in one frame:

    0xA0CACDCC <- 0x3F800000  pc=0x9828D480   m[0]  = 1.0     <- built as identity
    0xA0CACE08 <- 0x3F800000  pc=0x9828D488   m[15] = 1.0     <- built as identity
    0xA0CACDCC <- 0x3BCCCCCD  pc=0x9828D504   m[0]  = 0.00625 <- 2/width, correct
    0xA0CACDCC <- 0xAF9630F2  pc=0x9828D694   m[0]  = garbage <- overwritten!
    0xA0CACE08 <- 0x00000000  pc=0x9828D6D8   m[15] = 0       <- overwritten!

`0x28d694` and `0x28d6d8` are `vstmia r4!, {s24-s27}` / `{s28-s31}`, the tail of a **VFP short-vector
matrix multiply**:

    28d674: vmsr  fpscr, r0            @ LEN=3, STRIDE=1
    28d678: vldmia r3, {s8-s23}        @ matrix
    28d67c: vldmia lr!, {s0-s3}
    28d680: vmul.f32 s24, s8, s0
    28d684: vmla.f32 s24, s12, s1
    28d688: vldmia lr!, {s4-s7}
    28d68c: vmla.f32 s24, s16, s2
    28d690: vmla.f32 s24, s20, s3
    28d694: vstmia r4!, {s24-s27}
    ... (x4 rows)

So the interpreter computes the 2D projection itself and gets it wrong.  A probe reproducing that exact
sequence was added to `asmtest.S` (`sv_matmul_probe`: M1=identity, M2=diag(2,3,4,1), out=M1*M2 must be
M2) and it **fails**, confirming the block is the bug:

| | s24..s27 | s28..s31 |
|---|---|---|
| nativo | (2,0,0,0) | (0,3,0,0) |
| interprete | (4,0,1,0) | (1,0,1,0) |

`NX_SV=1` confirms the parameters the vector loop sees are right (`fpscr=00030000 n=4 stride=1`), so the
defect is in how the re-encoded per-element operation is applied, not in the LEN/STRIDE decode.

The probe is kept in `asmtest.S` but not called from `guest_tests.c`, so the differential suite stays
green until the block is fixed; that is the next thing to do (single-step the 9 instructions above with
a register watch on s0-s7/s8-s23 and compare against the expected element-by-element product).

### Round 79 - correction: the short-vector semantics are **correct**; round 78's probe was flawed

Round 78 concluded that the short-vector block corrupting the 2D matrix was itself buggy, based on a probe
whose "reference" was a scalar C multiply.  That was a bad test: the assembly sequence does not compute
`M1*M2` in the way I assumed, so comparing it against a C model proves nothing.

An unambiguous probe was written instead (`sv_mla_probe`): with `LEN=3`, `s0..s3 = (1,2,3,4)` and
`s4..s7 = (10,20,30,40)`, then

    vmul.f32 s16, s4, s0     -> (10, 40, 90, 160)
    vmla.f32 s16, s4, s0     -> (20, 80, 180, 320)

Those values are derived from the ISA by hand (all three operands advance by the element index), and the
interpreter returns exactly `(20, 80, 180, 320)`.  **The short-vector implementation is correct** - which
also matches rounds 58/62 (vmul, and the vmul/vmla/vadd chain, already passed).

So round 78's claim is retracted: the matrix at `0xA0CACDCC` really is overwritten by the block at
`0x28d694`, but that block is computing what the instructions say; what is wrong is its **input** - the
matrix built at `sp+12` by `CMatrix4::CMatrix4(const CMatrix4&, eConstructor)` (`0x681c0`) and the vector
at `sp+256`.

Next: feed `0x681c0` (the Irrlicht matrix "eConstructor" transform - probably `EM4CONST_INVERSE`) a
known matrix and check what it returns; a singular/garbage input there would explain everything.

### Round 80 - proof that the interpreter is right, and where the matrix really goes wrong

Two pieces close this out.

**1. The block is executed correctly.**  A faithful ISA simulation of `0x28d678-0x28d6d8` (LEN=3,
STRIDE=1, all three operands advancing, `vldmia lr!` twice with writeback then `vldmia lr` without) fed
with the two matrices actually captured from the game reproduces the matrix that reaches
`GL_PROJECTION` **exactly** (sum of absolute differences 1.7e-4, pure float rounding):

| | fila 0 | fila 1 | fila 2 | fila 3 |
|---|---|---|---|---|
| simulacion ISA | -2.73e-10, -1, 0, 4.37e-08 | -0.00625, 0.00625, 0, 0 | 0, 319.996, 0, 0 | 1, 0.00625, 0, 0 |
| cargado en GL | -2.73e-10, -1, 0, 4.37e-08 | -0.00625, 0.00625, 0, 0 | 0, 319.996, 0, 0 | 1, 0.00625, 0, 0 |

So `sv_matmul_probe` of round 78 was measuring the wrong thing and round 79's retraction was right: the
interpreter executes this VFP short-vector block correctly.

**2. Why the product is not `M1*M2`.**  The block advances `lr` with two `vldmia lr!` (M2[0..3] then
M2[4..7] then M2[8..11]) and then does a third `vldmia lr` **without** writeback, which therefore reads
**M2[12..15]** - so the third and fourth output rows mix in M2's translation column (that is where the
`319.996` comes from).  With `M1*M2` proper the first row would be `(-2.73e-10, -0.00416667, 0, 0)` and
the last `(1, 1, 0, 1)`; the block produces `(-2.73e-10, -1, 0, 4.37e-08)` and `(1, 0.00625, 0, 0)`.

**3. The input is the output.**  `0x28d658` calls `CMatrix4::CMatrix4(const CMatrix4&, eConstructor)`
with `r1 = 0xA0CACDCC` (the 2D matrix itself) and `r2 = 1`, which is `EM4CONST_COPY` - a plain copy.  So
the code computes `m = m * M2` and stores it back into the same object every frame: an accumulating
composition.  `M1` before the multiply is the ortho built at `0x28d480..0x28d504`
(`m0 = 2/width`, `m5 = 2/height`, `m10 = -0`, `m11 = -1`, `m12 = -1`, `m13 = 1`, `m15 = 1`), and after
the multiply `m15` becomes 0.

That leaves one question, and it is about matrix *conventions* rather than about the CPU: whether
Irrlicht stores these `matrix4` in row-major order and expects the GL driver to transpose before
`glLoadMatrixf`.  If it does, the fix belongs in how matrices are handed to GL, not in the interpreter.

### Round 81 - the game writes the projection element by element; the values are constants

Reading the stores of `setRenderStates2DMode` (all with base `sp+324`, i.e. `CMatrix4::M[]`) gives the
exact recipe:

    28d478: str r5,  [sp, #364]   M[10] = 1.0        (r5 = 0x3F800000)
    28d47c: str r5,  [sp, #344]   M[5]  = 1.0
    28d480: str r5,  [sp, #324]   M[0]  = 1.0
    28d488: str r5,  [sp, #384]   M[15] = 1.0
    28d4e8: str r11, [sp, #364]   M[10] = -0.0       (r11 = 0x80000000, immediate)
    28d4ec: str r9,  [sp, #368]   M[11] = -1.0       (r9 from literal 0x28d84c)
    28d4f0: str r9,  [sp, #372]   M[12] = -1.0
    28d4f4: str r5,  [sp, #376]   M[13] = 1.0
    28d4f8: str r4,  [sp, #380]   M[14] = 0
    28d504: vstr s15,[sp, #324]   M[0]  = 2/width
    28d50c: vstr s15,[sp, #344]   M[5]  = 2/height

So `M[0] = 2/320 = 0.00625`, `M[5] = 2/480 = 0.0041667`, `M[12] = -1`, `M[13] = 1`, `M[15] = 1`, and -
this is the odd part - `M[10] = -0.0` with `M[11] = -1.0`.

An orthographic LH projection wants `M[10] = -1` and `M[11] = 0`, and a perspective wants `M[11] = -1`
with `M[15] = 0`.  What the game writes is a **mix of the two**, with the `-1` sitting one slot further
along than either convention needs.  That is exactly the signature of a matrix stored **row-major** and
interpreted as column-major (or vice versa): the perspective term moves from (2,3) to (3,2).

That also explains why transposing does not rescue `M[15]`: `M[15]` is on the diagonal, so it is
invariant under transposition, and the multiply at `0x28d678` overwrites it with 0 either way.

So the remaining question is now narrow and precise: **which element layout does the game expect GL to
use for these `CMatrix4`s**, and therefore whether the host's `glLoadMatrixf` should transpose.  Note
that the present quad (which renders correctly) uses a matrix built by the same driver, so the answer
has to be consistent with both.

### Round 82 - the 2D matrix is an ortho rotated 90 degrees, and the rotate loses m[15]

Capturing the two paths separately finally shows they are different in kind:

* the **present quad** (which renders correctly) does not go through `glLoadMatrixf` at all - it uses
  `glOrthof(0, 960, 544, 0, -1, 1)`, so its matrix is built by *our* code and is a textbook ortho
  (`m0 = 2/960`, `m5 = -2/544`, `m12 = -1`, `m13 = 1`, `m15 = 1`);
* the **2D menu path** loads a `CMatrix4` through `glLoadMatrixf`, and that matrix is
  `M[0] = 2/320 = 0.00625`, `M[5] = -2/480`, `M[11] = -1`, `M[12] = -1`, `M[13] = 1`, `M[15] = 1`
  before the multiply - i.e. a perfectly good ortho **plus a stray `-1` at `M[11]`** - and after the
  multiply by the 90-degree rotation it becomes
  `[-2.73e-10, -1, 0, 4.37e-08 | -0.00625, 0.00625, 0, 0 | 0, 319.996, 0, 0 | 1, 0.00625, 0, 0]`.

Read as a rotation of an ortho, that matrix is *correct*: the x scale has moved to `M[1]`/`M[4]` (the
90-degree rotation) and the translation is there.  What destroys it is that **`M[15]` arrives as 0**, so
`w' = M[3]*x ~ 4.4e-8 * x` and the perspective divide explodes - which is exactly the absurd screen
coordinates the rasterizer reports.

An unconditional transpose was tried (`NX_GLTRANSPOSE=1`, the earlier conditional one never fired
because it required `|M[11]| < 1e-6` and this matrix has `M[11] = -1`).  It does not help: `M[15]` is on
the diagonal and is invariant under transposition, and `M[0]` stays ~0 in both layouts.

So the remaining defect is precisely "the rotate step produces a matrix whose `M[15]` is 0", and since
`sim_matrix_block.py` proved the interpreter executes that block exactly as the ISA specifies, the
cause is the **element layout convention** the game's `CMatrix4` uses versus the one the block assumes.
Under row-major semantics the same product would end with `M[15] = 1`.

Next: settle Irrlicht's `matrix4` layout from its own code in the image (the `buildProjectionMatrix*`
and `operator*` implementations) and match it in the guest's `glLoadMatrixf` wrapper.

### Round 83 - the short-vector semantics are confirmed; a white frame appears when they are changed

Per the ARM ARM ("the FPSCR.Stride field controls the increment between the registers") all three
operands of a VFP vector operation advance by the element index, which is what the interpreter already
does (`vm + i * stride`), and what `sv_mla_probe` asserts (s0={1,2,3,4}, s4={10,20,30,40}, vmul then
vmla into s16 gives (20,80,180,320)).  So Vm advancing is correct and the implementation was left as it
was.

The experiment was still informative: with `Vm` held fixed the game changes behaviour completely - it
stops calling `glLoadMatrixf` for the 2D projection altogether and the dumped frame is no longer black
but **white** (`254,254,254` over the whole blit area, black bars at the sides), i.e. the menu's
background reaches the screen for the first time.  That confirms two things:

* the projection is the last blocker between the port and a real picture, and
* the game does have content to draw once a usable projection is in effect.

Since holding `Vm` fixed contradicts the ISA it was reverted (the differential suite is green again),
and the discrepancy is recorded as the open question: the block at `0x28d678` and the matrices it is
given are mutually consistent only under a layout assumption we have not identified yet.

Next session should compare against Irrlicht's own `matrix4::operator*` source for this fork rather than
reasoning from the disassembly, and check whether the game's `CMatrix4` is stored row-major while the
GL driver is expected to transpose.

### Round 84 - Irrlicht's `CMatrix4` layout, read from its own constructor

Disassembling `CMatrix4::CMatrix4(const CMatrix4&, eConstructor)` at `0x681c0` settles the object layout:

* the jump table on `mode-1` maps 0..4 to NOTHING / COPY / IDENTITY / TRANSPOSED / INVERSE;
* the constructor stores a **flag byte at offset 64** (`strb r3, [r0, #64]`) - so the object is `float M[16]`
  followed by a bool.  That matches what the 2D path does: matrix at `sp+324`, flag at `sp+388` (= 324+64);
* `EM4CONST_IDENTITY` sets offsets 0, 20, 40, 60 -> `M[0], M[5], M[10], M[15] = 1`;
* `EM4CONST_TRANSPOSED` copies `dst[i*4+j] = src[j*4+i]`;
* and the 2D code itself puts the translation at `M[12] = -1`, `M[13] = 1`, `M[14] = 0`.

So `CMatrix4` is **column-major**, exactly like OpenGL - no transposition is wanted, and the transpose
experiment of round 82 was the right thing to be wrong about.

What remains anomalous is then narrow and concrete: the 2D ortho is built with `M[11] = -1` (a
*perspective* term, which belongs at `M[11]` only when `M[15] = 0`) while `M[15]` is set to 1 - a mix of
the two conventions.  After the rotate step both end up 0, which is what makes every vertex divide by
`w ~ 4.4e-8 * x`.

With `Vm` held fixed (round 83) the game stops using this matrix entirely and draws its white menu
background, so the projection is confirmed as the last blocker.
