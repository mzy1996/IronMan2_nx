# Iron Man 2 (iOS) → Nintendo Switch

Port of the 2010 iOS game **Iron Man 2** (Gameloft, Irrlicht 1.4.2 + gameswf Flash menus, ARMv6
Mach-O) to Nintendo Switch homebrew.

The interesting part: Horizon has no 32-bit EL0, so the game's ARMv6 code **cannot execute** on a
Switch, no matter which renderer sits behind it. This port therefore embeds an **ARMv6 + VFPv2
interpreter** and runs the *original PS Vita HLE runtime* (the proven `src/` port: Mach-O loader,
ObjC runtime, UIKit/Foundation/OpenAL/GLES shims) compiled for ARM32 as a guest module on top of it,
with the Vita SDK replaced by `svc #0` syscalls into a small host layer.

```
src/                  upstream PS Vita port (reference; the HLE that runs as the guest)
nx/src/cpu/           ARMv6 + VFPv2 interpreter (ARM + Thumb, VFP incl. short vectors)
nx/src/host/          "the OS": guest arena, ELF loader, nx syscalls, GL dispatch, host harness
nx/shim/              that HLE rebuilt for ARM32 (devkitARM) with the Vita SDK replaced by nx calls
nx/tools/             IPA staging (nx_slice.py), GL stub generators, Switch EGL/GLES probe, and
                      the debugging tools used to bring the game up (sym/dis/xref/findstr/pc_hist)
nx/docs/              PLATFORM.md, ANALYSIS.md, PORT_STATUS.md  <- start here
nx/data/              generated from the IPA by nx_slice.py (not committed: IPA-derived)
```

## Status (short)

The interpreter, the ARM32 guest runtime, the syscall layer, the Mach-O loader (Vita-proven
rebase/binds tables), ObjC registration, 297 constructors, the game's `main()`, threads, the UI run
loop and **the game's own frame loop** all run: `ApplicationImpl::Update` -> `Game::DoFrame` ->
`FrameUpdate` + `FrameRender` execute hundreds of times per run. Current blocker: the game state stays
in id 3 (which draws nothing) and the EAGL present is only issued twice at startup, so frames/draws do
not advance (see [`nx/docs/PORT_STATUS.md`](nx/docs/PORT_STATUS.md), rounds 40-41).

Still missing: the game-side blocker of [`nx/docs/PORT_STATUS.md`](nx/docs/PORT_STATUS.md) round 51
(the game waits in its run loop after the audio setup), real audio mixing, pad input mapping, and
performance work (a plain interpreter is several times slower than the game needs). The Switch build
itself (`ironman2.nro`) already links: `nx_plat_switch.c` (libnx, EGL/GLES1, `sdmc:` paths, zlib) plus
the `.nro` entry point.

## Quick checks

```bash
# interpreter correctness (differential test against native x86)
cd nx/hosttest && bash run_cpu_test.sh

# guest runtime (the whole Vita HLE layer, ARM32)
export DEVKITPRO=/opt/devkitpro
cd nx/shim && make

# host harness: runs the guest runtime on the interpreter with a null GL backend
cd ../hosttest && bash build_host.sh && bash run_host.sh
```

Switch build (devkitPro with devkitA64 + libnx + mesa GLES1, the same stack as `nx/tools/probe`):

```bash
export DEVKITPRO=/opt/devkitpro
cd nx && make            # -> ironman2.nro
```

`run_host.sh` copies the harness to a local temp directory before running it: msys2/Cygwin binaries
started from this workspace volume die with `NtCreateDirectoryObject ... 0xC0000022`.

## Legal

No game code or assets are in this repository. You need your own legally obtained, decrypted
`Iron Man 2` IPA (1.0.3 or 1.0.5); `nx/data/` is generated locally by `nx/tools/nx_slice.py`.
