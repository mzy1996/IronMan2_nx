# Iron Man 2 → Nintendo Switch

Port of the PS Vita iOS-Mach-O port (`src/`) to Nintendo Switch homebrew.

**Read [`docs/PORT_STATUS.md`](docs/PORT_STATUS.md) first.** Short version: Switch is AArch64-only,
the game is 32-bit ARMv6, so the port embeds an **ARMv6+VFP interpreter** and runs the original
Vita runtime compiled for ARM32 as a guest module (`nx/shim`), with the Vita SDK replaced by
`svc #0` syscalls into a small host layer.

```
src/                  upstream PS Vita port (reference; only trivial #ifdef NX_PORT edits)
nx/src/cpu/           ARMv6 + VFPv2 interpreter
nx/src/host/          guest arena, ELF loader, syscalls, GL dispatch, host-test main
nx/shim/              the Vita runtime rebuilt for ARM32 (devkitARM) + Vita SDK shims
nx/tools/probe/       Switch EGL/GLES1 .nro proof of the toolchain
nx/tools/nx_slice.py  IPA → thin armv6 executable + rebase.bin + binds.bin (1.0.3 & 1.0.5)
nx/docs/              ANALYSIS.md, PLATFORM.md, PORT_STATUS.md
nx/data/              generated per-version data (not committed: IPA-derived)
```

## Quick checks

```bash
# interpreter correctness (differential test against native x86)
cd nx/hosttest && bash run_cpu_test.sh

# guest runtime (the whole Vita HLE layer, ARM32)
export DEVKITPRO=/opt/devkitpro
cd nx/shim && make

# host harness (runs the guest runtime on the interpreter, null GL)
cd ../hosttest && bash build_host.sh && ./build/ironman2_host.exe ../shim/build/shim.elf
```

## Switch probe

```powershell
C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro; cd /j/.../nx/tools/probe && make"
```

Produces `ironman2_probe.nro`, which logs (to `sdmc:/switch/ironman2/probe.log`) whether mesa
returns an `EGL_OPENGL_ES_BIT` config, the GL strings, and the `svcMapMemory` results — the facts
this port needs from real hardware. See `docs/PLATFORM.md`.

## Legal

No game code or assets are in this repository. You need your own legally obtained, decrypted
`Iron Man 2` IPA (1.0.3 or 1.0.5). `nx/data/` is generated locally by `nx/tools/nx_slice.py` and is
git-ignored.
