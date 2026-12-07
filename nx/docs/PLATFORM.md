# PLATFORM.md — Nintendo Switch platform recipe for the Iron Man 2 port

Status: **compile/link verified only.** No Switch hardware is available in this
environment, so nothing in this document was executed on a console. Every claim
below is labelled either **VERIFIED** (a command was run here and its output is
reproducible) or **UNKNOWN** (must be confirmed on hardware with
`nx/tools/probe`).

Everything here was produced against the locally installed devkitPro tree:

| Component | Version / path | Verified from |
|---|---|---|
| devkitA64 GCC | 15.1.0, `C:\devkitPro\devkitA64\bin\aarch64-none-elf-*` | compiler banner |
| libnx | 4.9.0, `C:\devkitPro\libnx` | link error path `libnx-4.9.0` |
| mesa (EGL/GLES) | 20.1.0-rc3, `C:\devkitPro\portlibs\switch` | `lib/pkgconfig/egl.pc`, `glesv1_cm.pc` |
| SDL2 | 2.28.5, `C:\devkitPro\portlibs\switch` | `SDL2/SDL_version.h` |
| CMake | 4.0.2, `C:\devkitPro\msys2\usr\bin\cmake.exe` | `cmake --version` |
| elf2nro/nacptool | `C:\devkitPro\tools\bin` | Makefile dry run |

Two facts that shape everything else:

* **`glad` is not installed** (no `libglad.a`, no `include/glad/`). The shipped
  devkitPro example `examples/switch/graphics/opengl/simple_triangle` therefore
  does **not** build in this environment. Its EGL init pattern is still the
  reference; only the GL loading part is replaced (see §5).
* The GLES1 entry points are **real functions** in `libGLESv1_CM.a`, so no
  function-pointer loader is needed for the core API.

---

## 1. Project layout (what was added)

```
nx/
├── .gitignore                         # ignores the probe build outputs
├── docs/
│   └── PLATFORM.md                    # this file
└── tools/probe/
    ├── Makefile                       # devkitPro template, TARGET=ironman2_probe
    ├── CMakeLists.txt                 # verified CMake recipe (nx_create_nro)
    ├── source/
    │   ├── probe.h                    # log API + probeMemory() declaration
    │   ├── main.c                     # log file, EGL/GLES1 context, fixed-function quad
    │   └── memprobe.c                 # fixed-address mapping + address-space probe
    └── sdl_audio_probe/               # SDL2-audio-only compile/link probe
        ├── Makefile
        └── source/main.c
```

`build/`, `build-cmake/`, `*.elf`, `*.nro`, `*.nacp` are git-ignored via
`nx/.gitignore`.

---

## 2. Toolchain invocation

### 2.1 The command that works from PowerShell

```powershell
C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro; export DEVKITA64=/opt/devkitpro/devkitA64; cd /j/6209e33a1e2f044f985e059d72c07f8d/IronMan2_nx/nx/tools/probe && make"
```

Notes:

* `DEVKITPRO`/`DEVKITA64` **must** be exported: `switch_rules` aborts otherwise.
* The `J:\...` workspace is `/j/...` inside msys2 (drive letter lower-cased, `\`
  becomes `/`). The exact prefix is
  `/j/6209e33a1e2f044f985e059d72c07f8d/IronMan2_nx`.
* Do **not** call `make` from a plain `cmd`/PowerShell without going through
  msys2 bash: the devkitPro Makefiles need the msys2 shell utilities
  (`mkdir`, `rm`, `nacptool`, `elf2nro` on `PATH`).
* Cleaning: same command with `make clean` (works, removes `build/`, `.elf`,
  `.nro`, `.nacp`).

**VERIFIED:** this exact command produces

```
linking ironman2_probe.elf
built ... ironman2_probe.nacp
built ... ironman2_probe.nro
```

with **0 compiler warnings** (`-Wall`), and
`ironman2_probe.nro` = 5,810,373 bytes with the correct `HOMEBREW`/`NRO0`
headers at offsets 0x08/0x10.

### 2.2 CMake recipe (recommended for the real project)

devkitPro installs a CMake platform at `C:\devkitPro\cmake` (`Switch.cmake`,
`Platform/NintendoSwitch.cmake`, providing `nx_create_nro()` /
`nx_generate_nacp()`). The recipe below was used to build the probe and is
**VERIFIED**:

```powershell
C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro; export DEVKITA64=/opt/devkitpro/devkitA64; cd /j/6209e33a1e2f044f985e059d72c07f8d/IronMan2_nx/nx/tools/probe && cmake -S . -B build-cmake -G 'Unix Makefiles' -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release && cmake --build build-cmake -j4"
```

Result: `build-cmake/ironman2_probe.elf` + `build-cmake/ironman2_probe.nro`
(target `ironman2_probe_nro`), 0 warnings.

Minimal `CMakeLists.txt` (this is what the real port should start from):

```cmake
cmake_minimum_required(VERSION 3.13)
project(ironman2 C CXX)

add_executable(ironman2
    src/main.c
    # ... game/loader sources
)

# portlibs/switch/include is NOT added automatically (only libnx/include is);
# EGL/, GLES/, SDL2/ live there.
target_include_directories(ironman2 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${DEVKITPRO}/portlibs/switch/include
)

target_link_libraries(ironman2 PRIVATE
    GLESv1_CM
    EGL
    glapi
    drm_nouveau
    stdc++          # libEGL.a embeds mesa's C++ nv50 codegen
)

nx_create_nro(ironman2)
```

The devkitPro platform already appends `-lnx -lm` as standard libraries and adds
`-specs=${DEVKITPRO}/libnx/switch.specs`, `-fPIE`, `-L${DEVKITPRO}/portlibs/switch/lib`
and `-D__SWITCH__`. Do **not** add those manually.

CMake link line produced by the probe (**VERIFIED**):

```
aarch64-none-elf-gcc.exe -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft \
  -ftls-model=local-exec -ffunction-sections -fdata-sections -D__SWITCH__ -g -O2 -DNDEBUG \
  -L/opt/devkitpro/libnx/lib -L/opt/devkitpro/portlibs/switch/lib -fPIE \
  -specs=/opt/devkitpro/libnx/switch.specs main.o memprobe.o -o ironman2_probe.elf \
  -lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lstdc++ -lnx -lm
```

### 2.3 Makefile template details (probe build)

The probe uses the devkitPro Switch template (copied from `simple_triangle`,
`TARGET := ironman2_probe`) with only `TARGET`, metadata and `LIBS` changed.
Relevant flags:

```make
ARCH    := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS  := -g -Wall -O2 -ffunction-sections $(ARCH) $(DEFINES)
CFLAGS  += $(INCLUDE) -D__SWITCH__
LDFLAGS  = -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS    := -lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm
```

Include path = `$(PORTLIBS)/include` + `$(LIBNX)/include`
(`-I/opt/devkitpro/portlibs/switch/include -I/opt/devkitpro/libnx/include`),
library path = `-L/opt/devkitpro/portlibs/switch/lib -L/opt/devkitpro/libnx/lib`.

Final commands issued by the Makefile build (**VERIFIED** via `make -Bn`):

```
aarch64-none-elf-gcc -specs=/opt/devkitpro/libnx/switch.specs -g \
  -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -Wl,-Map,ironman2_probe.map \
  main.o memprobe.o -L/opt/devkitpro/portlibs/switch/lib -L/opt/devkitpro/libnx/lib \
  -lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm -o ironman2_probe.elf

nacptool --create "Iron Man 2 Platform Probe" "IronMan2_nx port" "0.1.0" ironman2_probe.nacp
elf2nro ironman2_probe.elf ironman2_probe.nro \
  --icon=/opt/devkitpro/libnx/default_icon.jpg --nacp=ironman2_probe.nacp
```

(`switch_rules` fills `--icon=` with `libnx/default_icon.jpg` when no project
icon exists — no `NO_ICON` needed.)

---

## 3. Include paths and headers

| Need | Header | Verified |
|---|---|---|
| libnx (svc, nwindow, applet, pad) | `<switch.h>` | yes |
| EGL 1.5 + KHR tokens | `<EGL/egl.h>`, `<EGL/eglext.h>` | yes |
| OpenGL ES 1.1 | `<GLES/gl.h>` | yes |
| GLES1 extension enums/prototypes | `<GLES/glext.h>` (define `GL_GLEXT_PROTOTYPES` for prototypes) | yes |
| SDL2 | `<SDL2/SDL.h>` | yes (audio probe) |
| KHR platform types | `<KHR/khrplatform.h>` (pulled by the GLES/EGL headers) | yes |

There is **no `glad`** (`glad/glad.h` and `libglad.a` are absent). The mesa
`<GL/gl.h>` / `<GL/glext.h>` headers exist but are for the desktop GL path; the
port must use `<GLES/gl.h>` + `<GLES/glext.h>`.

`EGLNativeWindowType` is `void *` on Switch (`EGL/eglplatform.h`, `#elif
defined(__SWITCH__)`), so a `NWindow*` can be passed with a cast in C.

---

## 4. Link recipe

### 4.1 Final order (use this)

```
-lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm
```

(EGL and GLESv1_CM may be swapped; `-lglapi` must come **after both**.
`-lstdc++` and `-lm` must come after `libEGL.a`; they are last on purpose.)

With SDL2 (audio only) prepend it:

```
-lSDL2 -lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm
```

### 4.2 Why, with link-test evidence

All results below were produced by rebuilding the probe with
`make LIBS="..."` after deleting the `.elf`/`.nro` (command-line `LIBS` overrides
the Makefile value, which is how the order was bisected).

| Link line variant | Result |
|---|---|
| `-lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm` | **OK** (canonical) |
| `-lEGL -lGLESv1_CM -lglapi -ldrm_nouveau -lnx -lstdc++ -lm` | **OK** |
| `-lglapi -lGLESv1_CM -lEGL ...` (glapi first) | **FAIL**: `undefined reference to '_glapi_tls_Dispatch'` (from `entry.c`, i.e. `libGLESv1_CM.a`) |
| `-lGLESv1_CM -lglapi -lEGL ...` (glapi between) | **FAIL**: `undefined reference to '_glapi_get_proc_address'`, `'_glapi_get_dispatch_table_size'` (from `libEGL.a`) |
| omit `-lglapi` | **FAIL**: `_glapi_tls_Dispatch` |
| omit `-lEGL` | **FAIL**: `eglGetConfigAttrib`, `eglMakeCurrent`, `eglDestroyContext`, ... |
| omit `-ldrm_nouveau` | **FAIL**: `nouveau_drm_new`, `nouveau_device_new`, `nouveau_device_del` (from `libEGL.a`'s `nouveau_switch_winsys.c`) |
| omit `-lstdc++` | **FAIL**: `operator new/delete`, `__cxa_guard_acquire`, `std::__detail::_List_node_base::_M_hook`, ... (mesa C++ nv50 codegen inside `libEGL.a`) |
| omit `-lm` | **FAIL**: `powf`, `cosf`, `sinf`, `log2f`, `exp2f`, `atan2f` (mesa fixed-function light/matrix + nv50_ir constant folding) |

### 4.3 Archive dependency facts (**VERIFIED** with `aarch64-none-elf-nm`)

* `libGLESv1_CM.a` is a **single object** (`.._entry.c.o`) of 145 thin dispatch
  stubs (144 core ES1 entry points + `glPointSizePointerOES`; `glColor4f`,
  `glMatrixMode`, `glVertexPointer`, `glDrawArrays`, ...).
  Its only undefined symbols are:
  ```
  U __aarch64_read_tp
  U _glapi_tls_Dispatch
  ```
  → it needs `libglapi.a`, **not** `libEGL.a` (a GLES1-only program links with
  `-lGLESv1_CM -lglapi -lnx -lm`, verified).
* `libglapi.a` **defines** `_glapi_tls_Dispatch` (TLS variable) and
  `_glapi_tls_Context`.
* `libEGL.a` does not define any `_glapi_*` symbol; it needs `libglapi.a`,
  `libdrm_nouveau.a` (nouveau winsys) and the C/C++ runtimes.
* `-lglad` is not needed and not installed.
* **No `nvInitialize`/`nvMapMem` call is required before EGL**: neither the
  devkitPro EGL examples nor the probe call it. `libEGL.a` contains
  `nouveau_switch_screen_create`, which goes through `libdrm_nouveau.a`
  (`nouveau_drm_new`/`nouveau_device_new`) — that is where the nv/drm setup
  happens. Dropping `-ldrm_nouveau` breaks the link with exactly those symbols.

---

## 5. GLES1 API recipe

* Include **`<GLES/gl.h>`**. **Do not define `GL_GLEXT_PROTOTYPES` for the core
  API** — the Khronos GLES1 header declares the core prototypes
  unconditionally (`GL_API void GL_APIENTRY glColor4f(...)` etc.), and the probe
  compiles/links without the macro.
* `GL_GLEXT_PROTOTYPES` is only relevant to **extensions** in
  `<GLES/glext.h>`: without it, e.g. `glGenFramebuffersOES` is an implicit
  declaration (an *error* with GCC 15), with it the prototype is visible.
* But extension entry points are **not linkable** from the installed archives:
  * `libGLESv1_CM.a` exports the core ES1 entry points (144 core +
    `glPointSizePointerOES` = 145) — no FBO/renderbuffer OES symbols.
  * `libEGL.a` contains 261 internal "framebuffer" symbols but no
    `glGenFramebuffersOES`/`glBindFramebufferOES` entry points.
  * Linking a program that calls them fails with
    `undefined reference to 'glGenFramebuffersOES'` (**VERIFIED**).
  → Resolve GLES1 extensions at runtime with `eglGetProcAddress()` and call
  through function pointers. The existing loader layer already does this:
  `src/source/gles.c` has an import table (`F(glGenFramebuffersOES,
  g_glGenFramebuffersOES)`, ...) and `src/hosttest/vitagl_fake.c` shows the
  `eglGetProcAddress` pattern. Keep that approach; do not add direct calls to
  OES entry points.
* `GL_FIXED` is defined (0x140C) and `glVertexPointer(GL_FIXED)` is declared
  and links; the probe draws its quad with 16.16 fixed-point vertices
  (1.0 = 65536). `GL_FLOAT` vertex pointers are also verified.
* There is **no plain `glTexEnv()`**: the GLES1 function family is
  `glTexEnvi/glTexEnvf/glTexEnvx/glTexEnviv/glTexEnvfv/glTexEnvxv`. The probe
  calls `glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE)`.
* Fixed-function calls proven to compile **and link** by the probe:
  `glShadeModel`, `glAlphaFunc`, `glColor4f`, `glMatrixMode`, `glLoadIdentity`,
  `glVertexPointer`, `glTexCoordPointer`, `glEnableClientState`,
  `glEnable/glDisable`, `glGenTextures`, `glBindTexture`, `glTexImage2D`,
  `glTexParameteri`, `glPixelStorei`, `glClearColor`, `glClear`, `glViewport`,
  `glDrawArrays`, `glFinish`, `glGetError`, `glGetString`, `glDeleteTextures`.

---

## 6. EGL + GLES1 context creation recipe

This is the exact sequence in `nx/tools/probe/source/main.c`
(**compiles/links; behaviour on hardware UNKNOWN**):

```c
#include <switch.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES/gl.h>

NWindow *win = nwindowGetDefault();
nwindowSetDimensions(win, 1920, 1080);          /* docked; handheld = 1280x720 */

EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
eglInitialize(display, &major, &minor);
eglBindAPI(EGL_OPENGL_ES_API);                  /* NOT EGL_OPENGL_API */

static const EGLint cfg[] = {
    EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT,     /* ES1 */
    EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,        /* NOT "EGL_WINDOW_SURFACE" */
    EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
    EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
    EGL_NONE
};
EGLConfig config; EGLint num = 0;
eglChooseConfig(display, cfg, &config, 1, &num);

EGLSurface surface = eglCreateWindowSurface(display, config,
                                            (EGLNativeWindowType)win, NULL);

static const EGLint ctx[] = {
    EGL_CONTEXT_CLIENT_VERSION, 1,              /* OpenGL ES 1.x */
    EGL_NONE
};
EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx);

eglMakeCurrent(display, surface, surface, context);
```

Token availability in the installed headers (**VERIFIED**):

* `EGL_OPENGL_ES_BIT` = 0x0001, `EGL_OPENGL_ES_API` = 0x30A0,
  `EGL_CONTEXT_CLIENT_VERSION` = 0x3098, `EGL_OPENGL_ES2_BIT` = 0x0004 —
  all present in `EGL/egl.h`.
* There is **no `EGL_WINDOW_SURFACE`** token. The config attribute is
  `EGL_SURFACE_TYPE` and its value is `EGL_WINDOW_BIT` (0x0004). Using the
  non-existent name is a compile error (this was the only compile failure hit
  while building the probe).

Frame loop / presentation (as in devkitPro's examples):

```c
while (appletMainLoop()) {
    glViewport(0, 0, 1280, 720);
    /* ... draw ... */
    eglSwapBuffers(display, surface);
}
```

The probe draws 3 frames and exits so it is testable from hbmenu.

Teardown order: `eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE,
EGL_NO_CONTEXT)` → `eglDestroyContext` → `eglDestroySurface` → `eglTerminate`.

**Runtime caveat (UNKNOWN):** whether mesa 20.1's Switch build actually exposes
an `EGL_OPENGL_ES_BIT` config and accepts `EGL_CONTEXT_CLIENT_VERSION = 1`.
`libGLESv1_CM.a` exists and exposes a complete ES1 core dispatch, so the state
tracker is built, but this cannot be proven without a console. The probe logs
`num_configs`, every config attribute, and every EGL error, and falls back to a
config query without `EGL_RENDERABLE_TYPE` for diagnostics only.

---

## 7. Display / applet integration

Required libnx calls (all compile-verified; `nwindow*`/`applet*` symbols present
in `libnx.a`):

```c
NWindow *win = nwindowGetDefault();              /* Result nwindowSetDimensions(...) */
nwindowSetDimensions(win, 1920, 1080);

AppletOperationMode mode = appletGetOperationMode();   /* 0 handheld, 1 console */
u32 sysinfo; Result rc = appletGetOperationModeSystemInfo(&sysinfo);
```

* Render resolution policy (from `dynamic_resolution`): handheld 1280x720,
  docked 1920x1080; `nwindowSetCrop()` + `glViewport(0, 1080-h, w, h)` if you
  render below the framebuffer size. The probe just uses 1280x720 + full
  viewport.
* `appletMainLoop()` must be called every frame; it pumps applet messages and
  returns `false` when the app must exit (hbmenu "close", sleep, etc.).
* `userAppInit()` / `userAppExit()` are weak hooks in `libnx.a` (`w userAppInit`,
  `w userAppExit` **VERIFIED** with `nm`). Defining them in a C file works and
  they are called by libnx around `main()`; the probe uses them to open/close
  the log. In the resulting ELF they are strong `T` symbols.
* Input: `padConfigureInput(1, HidNpadStyleSet_NpadStandard)` +
  `padInitializeDefault(&pad)` + `padUpdate/padGetButtonsDown` (not needed by the
  probe, but link-safe; used by the examples).

---

## 8. Log-to-file pattern (no libnx console with the GPU)

`consoleInit()` renders through the framebuffer and must **not** be used once
the GPU/EGL surface is active. Use an SD-card log instead:

```c
mkdir("sdmc:/switch", 0777);                 /* EEXIST is fine */
mkdir("sdmc:/switch/ironman2", 0777);

FILE *log = fopen("sdmc:/switch/ironman2/probe.log", "w");
setvbuf(log, NULL, _IOLBF, 0);               /* line buffered: survives crashes */

/* Redirect stdout/stderr into the same file so printf() is durable too. */
fflush(stdout); fflush(stderr);
int fd = fileno(log);
dup2(fd, STDOUT_FILENO);
dup2(fd, STDERR_FILENO);
```

**VERIFIED facts:**

* libnx mounts the SD card as the default device during startup (devkitPro
  `examples/switch/fs/sdmc` says so explicitly), so `sdmc:/...` paths work with
  plain `mkdir`/`fopen` from C.
* `mkdir`, `dup2`, `fopen`, `fileno` all link into the `.nro` (they come from
  newlib + the devkitA64 sysbase; no extra `-l` needed).
* The probe also retries after `fsdevMountSdmc()` (declared in
  `<switch/runtime/devices/fs_dev.h>`, pulled in by `<switch.h>`) and falls back
  to `sdmc:/ironman2_probe.log`, then gives up.

**UNKNOWN:** actual SD write behaviour, whether the directory creation and
`dup2` redirection behave as expected under hbmenu/applet mode, and whether the
`mkdir` EEXIST path is reported cleanly. The probe logs the return codes and
`errno` for both `mkdir` calls so the hardware run answers this.

`nxlink` (`socketInitializeDefault()` + `nxlinkStdio()`) is the alternative used
by the devkitPro examples; it needs a host PC with `nxlink` and network, so the
SD log is preferred for a game that will be run without a host.

---

## 9. Fixed-address guest memory plan (and its risks)

The original game is 32-bit ARM code; the port would like guest memory at a
fixed base (the Vita port used `0x98000000`) so 32-bit guest pointers map with a
constant offset. `nx/tools/probe/source/memprobe.c` compile-proves the calls and
collects the hardware facts needed to decide. **All of it is compile-verified
only; the runtime results are UNKNOWN.**

### 9.1 What the probe does (in order, after the log works)

1. Logs `sizeof(void*)`/`sizeof(uintptr_t)`/`sizeof(size_t)`.
2. Logs the address of a static array and of `malloc(64)`,
   `malloc(0x10000)`, `memalign(0x10000, 0x10000)` — with a
   `fits_in_32_bits=YES/NO` flag. This is the decisive datum for a 32-bit guest.
3. Logs `svcGetInfo()` for `CUR_PROCESS_HANDLE`:
   `InfoType_IsApplication`, `AslrRegionAddress/Size`, `AliasRegionAddress/Size`,
   `HeapRegionAddress/Size`, `StackRegionAddress/Size`, `TotalMemorySize`,
   `UsedMemorySize`, `TotalNonSystemMemorySize`, `UsedNonSystemMemorySize`,
   `TransferMemoryHint` — each with `rc`, `R_MODULE`, `R_DESCRIPTION` on error.
4. `svcQueryMemory()` at `0x98000000`, `0xA0000000`, `0x80000000`, `0x40000000`
   to see whether they are `MemType_Unmapped` and free.
5. **Variant A — `svcMapMemory(dst_fixed, src_heap_page, 0x10000)`.** This is
   the "alias/guard-page" syscall: the source range stays the same physical
   memory but becomes `Perm_None` (inaccessible) at its old address and appears
   at `dst_fixed` (`MemType_MappedMemory`). It is the closest thing Horizon has
   to `mmap(MAP_FIXED)` for memory you already own. On success the probe does a
   write/read-back at the new address, re-queries the mapping, then
   `svcUnmapMemory()`s it.
6. **Variant B — `svcCreateTransferMemory(&h, src, 0x10000, Perm_Rw)` +
   `svcMapTransferMemory(h, dst, 0x10000, Perm_Rw)`, tried at every candidate
   base (the transfer-memory object survives a failed mapping, so the same
   handle can be re-tried at the next base).** Important:
   `svcCreateTransferMemory()` **removes the source range from the caller's
   address space** (the object owns it); it is only reachable again through the
   mapping. This is the documented Horizon semantics — the probe never touches
   the source after creation, so the test is safe either way. If the map then
   fails, the memory is stranded — hence the backing block is never `free()`d.
7. A **negative control** kept from the original task brief:
   `svcMapMemory(0x98000000, (void*)handle, size)` after
   `svcCreateTransferMemory()`. That mixes the two APIs — `svcMapMemory`'s
   second argument is a *pointer*, not a kernel handle — and is expected to fail
   with an invalid-address/invalid-handle style result. It is logged so the
   hardware run documents the failure, followed by the two correct variants.
8. `svcUnmapMemory()` / `svcUnmapTransferMemory()` cleanup and
   `svcCloseHandle()` are logged with their return codes.
9. A final diagnostic tries variant A at the midpoint of the `AliasRegion`
   reported by `svcGetInfo` — data collection to learn which range the kernel is
   willing to map, not a strategy.

The whole probe is called from `main()` only after `probeLogOpen()` succeeds; it
never runs during libnx startup.

### 9.2 Risks / open questions (must be decided from the hardware log)

* **No fixed address is guaranteed free.** All four process regions
  (Alias/Heap/Stack/ASLR) have kernel-randomized bases; `0x98000000` (2.5 GiB)
  can land in a mapped region, in the 39-bit hole, or outside the allowed
  address space. Always `svcQueryMemory()` first and iterate candidates.
* **`svcMapMemory` needs `MemState_MapAllowed` on the source** (and a free,
  page-aligned destination). Heap pages may or may not have it; the probe's
  variant A answers this. If it fails with a permission error, the alias trick
  is unavailable to app processes.
* **`svcMapTransferMemory` is documented as privileged for applications**
  (`libnx/include/switch/kernel/tmem.h`: *"Warning: This is a privileged
  operation; in normal circumstances applications cannot use this function."*).
  The probe logs the real result; if it is rejected, variant B is a dead end for
  a homebrew `.nro` and the fixed-base plan must be dropped.
* **Source-consumption trap:** after `svcCreateTransferMemory`, the backing
  range is gone; a failed `svcMapTransferMemory` leaks it. Create the transfer
  memory only after choosing the destination, and keep the object size small.
* **Alignment:** `dst_addr`, `src_addr` and `size` must be page-aligned
  (0x1000 minimum; the probe uses 0x10000). `svcMapMemory` requires the source
  range to be mapped and the destination not to overlap it.
* **32-bit pointer viability:** even if no fixed mapping is possible, the guest
  can run with a base-relative 32-bit offset model *if* the libnx heap fits in
  32 bits. The `fits_in_32_bits` log lines are the evidence; if `malloc` returns
  addresses ≥ 4 GiB, the guest needs either a dedicated low allocation (not
  possible with plain `malloc`) or a base+offset pointer representation.
* **Ordering:** `svcCreateTransferMemory` must happen after libnx/applet
  initialization (heap + services up) — i.e. in `main()`, never in a static
  constructor or before `userAppInit()`. The probe respects this.
* **No `mmap`/`MAP_FIXED`:** libnx does not provide one; the two syscalls above
  are the whole toolbox.

---

## 10. SDL2 audio plan

The renderer stays on raw EGL/GLES1; SDL2 is wanted **for audio only**
(`SDL_OpenAudioDevice`), because the game's mix output is plain PCM and the
Switch port has working `audren`/`audout` backends in SDL2.

**VERIFIED (compile+link, `nx/tools/probe/sdl_audio_probe`):**

* `SDL_OpenAudioDevice`, `SDL_CloseAudioDevice`, `SDL_PauseAudioDevice`,
  `SDL_Init(SDL_INIT_AUDIO)`, `SDL_GetCurrentAudioDriver` compile and link
  against `libSDL2.a`.
* SDL2 2.28.5 has the Switch audio backend (`SDL_AUDIO_DRIVER_SWITCH` defined in
  `SDL_config.h`; `SWITCHAUDIO_*` symbols in `libSDL2.a`).
* **No `-lSDL2main` is needed and `main()` is not hijacked**: `SDL_main.h` has no
  `__SWITCH__` branch, so `SDL_MAIN_NEEDED` is not defined on this platform.
* **Link order matters:** `libSDL2.a` references EGL/GLES even for an
  audio-only program (its `SDL_egl.c` / `SDL_switchopengles.o` objects get
  pulled in), and it references libm (`SDL_stdlib.c` calls `atan2`, `cos`,
  `sin`, `sqrt`, `pow`, ...). So SDL2 must come **before** `-lEGL`/`-lGLESv1_CM`
  and before `-lm`:

  ```
  -lSDL2 -lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lnx -lstdc++ -lm     # OK
  ```

  Link tests (**VERIFIED**):

  | Variant | Result |
  |---|---|
  | `-lSDL2 -lEGL -lGLESv1_CM -lglapi -ldrm_nouveau -lnx -lstdc++ -lm` | OK |
  | `-lEGL -lGLESv1_CM -lglapi -ldrm_nouveau -lnx -lstdc++ -lm -lSDL2` (SDL2 after `-lm`) | FAIL: `atan2`, `cos`, `sin`, `sqrt` from `SDL_stdlib.c` |
  | `-lSDL2 -lnx -lstdc++ -lm` (no EGL/GLES) | FAIL: `eglGetDisplay`, `eglInitialize`, ... from `SDL_egl.c` |

* **Conflict avoidance:** never pass `SDL_INIT_VIDEO` and never call
  `SDL_GL_*`. SDL2's Switch video driver (`SDL_VIDEO_DRIVER_SWITCH`,
  `SDL_switchvideo.o`/`SDL_switchopengles.o`) creates its own `NWindow` and EGL
  context; initializing it while the port owns the EGL display/surface would
  fight over the window. Audio-only `SDL_Init(SDL_INIT_AUDIO)` does not touch
  video: no window, no EGL, no context is created by SDL.
* Timing of `SDL_Init`: call it after libnx/applet startup begins (inside
  `main`, before creating the audio thread), and `SDL_Quit()` at shutdown.
* If a leaner build is wanted later, the SDL audio path can be replaced by
  `audout`/`audren` directly; nothing else in the port depends on SDL.

**UNKNOWN on hardware:** whether the Switch audio backend opens at 44.1 kHz
stereo S16 (the probe asks for exactly that and logs the obtained `SDL_AudioSpec`),
latency, and whether audio device switching (handheld/TV) needs handling.

---

## 11. Compile-verified vs unknown-on-hardware

### Compile/link verified here

1. `ironman2_probe.nro` links with 0 warnings from msys2 bash (Makefile) and
   from CMake (`nx_create_nro`); NRO header valid (`HOMEBREW`/`NRO0`).
2. Exact library order and every dependency: `-lGLESv1_CM -lEGL -lglapi
   -ldrm_nouveau -lnx -lstdc++ -lm`; each omitted library fails with the
   symbols listed in §4.2, and `glapi` must follow both GL and EGL archives.
3. GLES1 core prototypes exist without `GL_GLEXT_PROTOTYPES`; `GL_FIXED` and
   `glVertexPointer(GL_FIXED)` compile; `glTexEnvi` (not `glTexEnv`) is the
   correct entry point.
4. GLES1 **extension** entry points are not linkable; `GL_GLEXT_PROTOTYPES`
   only provides prototypes. Use `eglGetProcAddress` (already the pattern in
   `src/source/gles.c`).
5. EGL tokens `EGL_OPENGL_ES_BIT`, `EGL_OPENGL_ES_API`,
   `EGL_CONTEXT_CLIENT_VERSION`, `EGL_WINDOW_BIT` exist; `EGL_WINDOW_SURFACE`
   does not.
6. `eglBindAPI`/`eglChooseConfig`/`eglCreateWindowSurface`/`eglCreateContext`/
   `eglMakeCurrent`/`eglSwapBuffers`/`eglGetError`/`eglQueryString` and the
   `gl*` calls used by the probe all resolve at link time.
7. `userAppInit`/`userAppExit` are weak hooks in libnx and are called around
   `main()`; defining them links.
8. Log pattern (`mkdir`, `fopen`, `setvbuf`, `dup2`, `fsdevMountSdmc`) links.
9. `nwindowGetDefault`, `nwindowSetDimensions`, `appletMainLoop`,
   `appletGetOperationMode`, `appletGetOperationModeSystemInfo` link.
10. `svcMapMemory`, `svcUnmapMemory`, `svcCreateTransferMemory`,
    `svcMapTransferMemory`, `svcUnmapTransferMemory`, `svcQueryMemory`,
    `svcGetInfo`, `svcCloseHandle`, `InfoType_*` used by `memprobe.c` compile.
11. SDL2 audio-only program compiles and links in the required order; no
    `SDL2main`, no `main()` hijack.
12. No `nvInitialize`/`nvMapMem` is needed at the source level; `libdrm_nouveau`
    is required at link time.

### Unknown until run on hardware

1. Whether mesa 20.1 on Switch returns an `EGL_OPENGL_ES_BIT` config and accepts
   `EGL_CONTEXT_CLIENT_VERSION = 1` (ES1 context creation success/failure and
   the exact EGL error).
2. The actual `GL_VERSION`/`GL_RENDERER`/`GL_VENDOR`/`GL_EXTENSIONS` strings,
   and whether any are `NULL`.
3. Whether the 2×2 texture upload, fixed-function quad and `eglSwapBuffers`
   work; the probe logs `glGetError`/`eglGetError` per frame.
4. Whether `eglGetProcAddress` returns the OES FBO entry points
   (`glGenFramebuffersOES`, ...) at runtime — required for render-to-texture.
5. SD-card log creation and `dup2` redirection behaviour under hbmenu.
6. Actual pointer values: whether `malloc`/`memalign` results fit in 32 bits.
7. Actual `svcGetInfo` region bases/sizes (Alias/Heap/Stack/ASLR) and whether the
   candidate fixed addresses are free.
8. Whether `svcMapMemory` (variant A) and `svcMapTransferMemory` (variant B)
   succeed for an application `.nro`, and with which permission arguments.
9. Whether SDL2's audio backend opens the requested 44.1 kHz/stereo/S16 format.
10. Performance, frame pacing and whether 3 frames present correctly before the
    process exits.

---

## 12. Running the probe on hardware

1. Copy `nx/tools/probe/ironman2_probe.nro` to the SD card (e.g.
   `sdmc:/switch/ironman2_probe.nro`) and launch it from hbmenu, or push it with
   `nxlink -s ironman2_probe.nro` (stdout is already redirected to the log, so
   nxlink is not needed).
2. It creates `sdmc:/switch/ironman2/probe.log` (fallback
   `sdmc:/ironman2_probe.log`), draws 3 frames, and exits after ~50 ms of
   pacing.
3. Read the log. Sections are delimited:
   `fixed-address guest memory probe` → `applet`/`nwindow` → `EGL initialisation`
   → `GL strings` → `GLES1 fixed-function entry points` → `2x2 texture upload`
   → `frame N` → `EGL teardown`.
4. The `sdl_audio_probe` (optional) builds to
   `sdl_audio_probe/sdl_audio_probe.nro` and opens/closes a silent audio device
   in ~1 s if launched; it has no log file.

Expected normal log excerpt (values are examples; the real ones are the point):

```
[     123 ms] eglChooseConfig(ES1|WINDOW_BIT)                       = 1, num_configs = 1
[     123 ms] eglCreateContext(EGL_CONTEXT_CLIENT_VERSION = 1)      = 0x...
[     123 ms] GL_VERSION    = OpenGL ES 1.1 Mesa 20.1.0-rc3
[     200 ms] frame 0: glGetError=0x0000 eglSwapBuffers=1 eglGetError=0x0000 (EGL_SUCCESS)
```

---

## 13. Gotchas worth remembering

* **`EGL_WINDOW_SURFACE` does not exist**; use `EGL_SURFACE_TYPE, EGL_WINDOW_BIT`.
* **`-lstdc++` and `-lm` are mandatory** for a pure-C project because
  `libEGL.a` embeds mesa's C++ `nv50_ir` codegen and libm calls. The devkitPro
  Makefile template only adds the C++ runtime when the project contains `.cpp`
  files, and only devkitPro's CMake platform adds `-lm` automatically.
* **`-lglapi` placement** is the classic trap: it must come after *both*
  `libEGL.a` and `libGLESv1_CM.a`.
* **No glad** in this environment: use `<GLES/gl.h>` directly; the example
  `simple_triangle` cannot be built as-is.
* **TLS model difference:** the Makefile template uses `-mtp=soft`, the CMake
  platform uses `-ftls-model=local-exec`. Both builds link and the GL dispatch
  TLS variable (`_glapi_tls_Dispatch`, `__aarch64_read_tp`) resolves in both.
  Do not mix object files built by the two systems in one binary.
* **Do not `consoleInit()`** when EGL is in use; log to SD instead.
* **`svcMapMemory` ≠ transfer-memory mapping**: `svcMapMemory(dst, src_ptr,
  size)` aliases your own memory (guard pages); transfer memory is
  `svcMapTransferMemory(handle, dst, size, perm)`.
* **GLES1 has no `glTexEnv`**, no `glBegin/glEnd`, no matrix stacks beyond
  `glPushMatrix`/`glPopMatrix` with `GL_MAX_MODELVIEW_STACK_DEPTH` etc.
* **Extension functions are runtime-only** (`eglGetProcAddress`), never
  link-time symbols.

---

## 14. Reproduce the verification

```powershell
# 1. Makefile build (canonical)
C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro; export DEVKITA64=/opt/devkitpro/devkitA64; cd /j/6209e33a1e2f044f985e059d72c07f8d/IronMan2_nx/nx/tools/probe && make"

# 2. CMake build
C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro; export DEVKITA64=/opt/devkitpro/devkitA64; cd /j/6209e33a1e2f044f985e059d72c07f8d/IronMan2_nx/nx/tools/probe && cmake -S . -B build-cmake -G 'Unix Makefiles' -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release && cmake --build build-cmake -j4"

# 3. SDL2 audio probe
C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro; export DEVKITA64=/opt/devkitpro/devkitA64; cd /j/6209e33a1e2f044f985e059d72c07f8d/IronMan2_nx/nx/tools/probe/sdl_audio_probe && make"

# 4. Link-order bisection (example: prove -lglapi must be last of the three)
#    delete the .elf/.nro first, then override LIBS on the make command line:
#    make LIBS="-lGLESv1_CM -lglapi -lEGL -ldrm_nouveau -lnx -lstdc++ -lm"   -> fails
```
