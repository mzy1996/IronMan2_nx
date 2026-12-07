<h1 align="center">
  <img src="extras/livearea/pic0.png" alt="Iron Man 2 PS Vita Banner" width="700"><br>
  Iron Man 2 · PS Vita Port
</h1>

<p align="center">
  <b>Native port of Iron Man 2 (Gameloft, iPhone 2010) for PlayStation Vita and PlayStation TV.</b>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-PS%20Vita%20%7C%20PS%20TV-003791.svg?style=flat-square&logo=playstation" alt="Platform" />
  <img src="https://img.shields.io/badge/Origin-iOS-000000.svg?style=flat-square&logo=apple" alt="Origin" />
  <img src="https://img.shields.io/badge/Title%20ID-IRONMAN02-ff69b4.svg?style=flat-square" alt="Title ID" />
  <img src="https://img.shields.io/badge/Engine-Irrlicht%201.4.2-brightgreen.svg?style=flat-square" alt="Engine" />
  <img src="https://img.shields.io/badge/Renderer-vitaGL%20%28GLES%201.x%29-orange.svg?style=flat-square" alt="Renderer" />
  <img src="https://img.shields.io/badge/Status-Playable%20%28beta%29-yellowgreen.svg?style=flat-square" alt="Status" />
</p>

<p align="center">
  <a href="#-description">Description</a> •
  <a href="#-features">Features</a> •
  <a href="#-controls">Controls</a> •
  <a href="#-installation">Installation</a> •
  <a href="#-known-issues">Known Issues</a> •
  <a href="#-building-from-source">Build</a> •
  <a href="#-credits">Credits</a>
</p>

---

## 📖 Description

An unofficial, native **iOS-to-PS Vita wrapper port** of *Iron Man 2* (iPhone version by **Gameloft**, 2010). There is no `.so` here: this port ships its own **Mach-O loader** that maps the official armv6 iOS executable (`IronMan2`, from the 1.0.3 IPA) into PS Vita RAM and replaces the Apple frameworks it uses (Foundation, UIKit, CoreFoundation, QuartzCore, AudioToolbox, OpenAL, OpenGL ES, MediaPlayer) with native implementations on top of **vitaGL**, **openal-soft** and the Vita system libraries.

The engine is **Irrlicht 1.4.2** (GLES 1.x), with **gameswf** driving the Flash menus (`ironmanmenu.bin`) and PVR `.t` textures. Music is IMA ADPCM (`.www`, WAV) decoded by the game.

This repository is a **fork** of [Gh0sTRX's `iron-man-2-mach-o`](https://github.com/Gh0sTRX/iron-man-2-mach-o).

---

## 🎮 Status & Playability

**Status: Playable (beta) (v01.00)**

The game has been run on physical PS Vita hardware: it reaches the title screen, the mission and suit selection, and in-game play at 35–40 fps. The first complete mission was played on console during QA of PR #1. Audio, saves and the options menu are not yet confirmed on console. See [`port_progress.md`](port_progress.md) for the console run log.

- [x] **Mach-O loader**: loads the armv6 executable at a fixed base (`MACHO_SLIDE = 0x98000000`), applies **33,468** rebase words, resolves **6,013** import slots (0 unimplemented imports), runs the **297** global constructors and enters `UIApplicationMain`. *Verified on console.*
- [x] **VFP vector code**: the 162 ARMv6 VFP short-vector blocks (Irrlicht `CMatrix4` math, unsupported on the Vita's Cortex-A9) are rewritten to NEON at load time. *Verified on console.*
- [x] **Graphics**: GLES 1.x (Irrlicht 1.4.2 + gameswf) → **vitaGL** (`SOFTFP_ABI=1`). The game runs as a 480×320 landscape iPhone and is shown at **816×544 with side bars** (aspect kept), or stretched to 960×544 with the `STRETCH 1` option. *Verified on console.*
- [x] **Menus & missions**: the Gameloft logo is skipped, menus and mission selection are reached on console. *Verified on console.*
- [x] **In-game**: the first complete mission was played on console (QA of PR #1). *Verified on console.*
- [x] **Touch & Controls**: the left stick (`STICK`), the camera swipe (`CAMERA`), attack and pause are mapped through `controls.txt` and were tested on console. *Verified on console.*
- [ ] **Audio**: OpenAL (sound effects and the IMA ADPCM `.www` music decoded by the game). Not yet confirmed on console.
- [ ] **Saves**: iOS `Documents/` is redirected to `ux0:data/ironman2/Documents/`. Not yet confirmed on console.
- [ ] **Options menu (SELECT + START)**: not yet tested on console.
- [ ] **Missiles / unibeam and flight**: their HUD positions are not mapped yet; flight is enabled by the level script (`SetMCFlyEnabled`), not by a fixed button.
- [ ] **Trophies**: not implemented.

### Known console-run notes

- **Run #3 (in-game, level 1 Expo)**: stable 35–40 fps; game time (`resto (juego)`, ~22 ms per frame) dominates, not GL. Sound effects were kept in RAM to avoid stutter when firing (16 MB in total). Loading to 20% took ~67 s before the file-open fixes.
- **Run #6**: `Game::DoFrame` busy-waited up to 25 ms per frame; a frame-time limit (`PORT_MIN_FRAME_MS`, 16) is patched in `patch.c`. Real fps after this patch has not been recorded in the notes yet.

---

## ✨ Features

| Feature | Status | Notes |
| :--- | :---: | :--- |
| Boots to gameplay | ✅ | Reaches the title screen, mission selection and in-game play on hardware |
| Graphics / renderer | ✅ | Irrlicht 1.4.2 GLES 1.x → vitaGL; 816×544 with bars or 960×544 stretch |
| Audio & music | 🧪 | OpenAL + IMA ADPCM music implemented; not yet confirmed on console |
| Video / cutscenes | ❔ <!-- TODO: verify --> | Not documented in this repo |
| Physical buttons | ✅ | Mapped to touches through `controls.txt` (see [Controls](#-controls)) |
| Analog sticks / camera | ✅ | Left stick (`STICK`) and right-stick camera swipe (`CAMERA`) |
| Touch screen | ✅ | Front touch delivered to the game view and menus |
| Button remapping / port menu | 🧪 | SELECT + START options menu implemented; not yet tested on console |
| Save data | 🧪 | `Documents/` redirected; not yet confirmed on console |
| Native trophies | ❌ | Not implemented |
| Languages | ❔ <!-- TODO: verify --> | Not documented in this repo |
| Performance | 🟡 | 35–40 fps in-game measured in run #3; frame-time limit patched afterwards, not re-measured in the notes |
| Online / IAP / ads | ➖ | Gameloft online services, IGP ("more games") and the in-app store are not available |
| PS TV | 🧪 | Same target as Vita per the description; not separately verified |

Legend: `✅ Working (verified on console) · 🧪 Implemented, not yet verified on console · 🟡 Partial · ❌ Not working · ➖ Not applicable · ❔ Not documented yet`

---

## 🎯 Controls

Physical buttons are translated into touches at fixed points of the screen. The points are set in `ux0:data/ironman2/controls.txt` (coordinates on the 480×320 game screen, editable without recompiling). A `STICK x y r` line turns the left stick into a finger dragged around `(x, y)` (on-screen joystick). A `CAMERA x y r` line sets the right-stick camera swipe.

| Input | Action | Status |
| :---: | :--- | :---: |
| **Front Touchscreen** | iPhone touch screen (menus, HUD) | ✅ Working |
| **Buttons / Left Stick** | Touches defined in `controls.txt` | ✅ Working |
| **Right Stick** | Camera swipe (`CAMERA`) | ✅ Working |
| **SELECT + START** | Options menu (see below) | ⚠️ Not yet tested on console |
| **L + R** | Show/hide the game's on-screen touch controls | ⚠️ Not yet tested on console |

> [!TIP]
> The mapping file format is described in [`tools/controls.example.txt`](tools/controls.example.txt). Each line is `BUTTON X Y`. Up to 12 buttons are supported. The fork's QA notes record the stick centre and the attack / pause positions used on the console.

### Options Menu (SELECT + START)

Press **SELECT + START** to open the options menu. The game pauses behind a translucent panel; **UP/DOWN** move, **LEFT/RIGHT** or **CROSS** change a value, **CIRCLE** saves and closes. Settings are saved to `ux0:data/ironman2/options.txt` (button changes go to `controls.txt`). *Not yet tested on console.*

| Option | Values | Notes |
| :--- | :--- | :--- |
| **Button rows** (one per `controls.txt` line) | any Vita button, or none | **CROSS**, then press the new button; **TRIANGLE** clears it. A button already in use is swapped. |
| **On-screen controls (L+R)** | Shown / Hidden | Hides the game's touch buttons at the mapped points (they keep working). **L+R** in game toggles it. |
| **Screen size** | Original aspect / Full screen | Full screen stretches to 960×544. |
| **Screen filter** | Bilinear / Sharp bilinear | Sharp bilinear is the default. |
| **Anti-aliasing (MSAA)** | Off / 2x / 4x | Applied after restarting the game. |
| **FPS counter** | On / Off | Top-left corner. |
| **FPS limit** | Off (game) / 30 FPS | |
| **Rotation** | None / Landscape right / Landscape left | Replaces the old SELECT + START (hold 2 s) shortcut and `rotation.txt`. |

---

## 📋 Prerequisites

1. **CFW & Plugins**: PS Vita on Custom Firmware (**Enso 3.60 / 3.65** recommended) with `kubridge` under `*KERNEL` in `ur0:tai/config.txt`:
   ```ini
   *KERNEL
   ur0:tai/kubridge.skprx
   ```
2. **Shader Compiler**: `libshacccg.suprx` must be in `ur0:data/` (extract it with **ShaRKBR33D**).
3. **Game Files**: a decrypted **Iron Man 2 1.0.3** iOS `.ipa` (FairPlay `cryptid 0`, `CFBundleVersion 1.0.3`, thin armv6). Open it as a ZIP and extract `Payload/IronMan2.app/`. No other version works with the generated `rebase.bin` / `binds.bin`.

---

## 📦 Installation

1. Install `ironman2.vpk` with **VitaShell**.
2. Copy the game files to `ux0:data/ironman2/` (about 1 GB):
   ```
   ux0:data/ironman2/
     game_app/      the contents of IronMan2.app from the IPA, untouched (renamed to game_app)
     rebase.bin     generated with tools/stage_data.sh
     binds.bin      generated with tools/stage_data.sh
     nib.txt        generated with tools/stage_data.sh (MainWindow.nib, precompiled)
     nibs/          generated with tools/stage_data.sh (other .nib files)
     controls.txt   optional — button → touch mapping (see Controls)
     Documents/     created automatically — your saves
     logs/          created automatically — ironman2_001.log … one per run
   ```

---

## 🐛 Known Issues

- **Early beta**: the port has been run on console for a few sessions; expect rough edges and crashes on untested paths (see the run notes above).
- **Missile / unibeam controls**: the HUD positions are not mapped yet.
- **Side bars**: by default the picture is not stretched to 16:9 (`STRETCH 1` or the options menu stretches it).
- **Online features disabled**: Gameloft online services, IGP ("more games") and the in-app store are not available.
- **Crash dumps** are written by the system to `ux0:data/` (not to the game folder).

---

## 🔨 Building from Source

### Prerequisites

- [VitaSDK](https://vitasdk.org/) (`$VITASDK`, softfp) with `vitaGL` (vendored), `vitashark`, `openal-soft`, `libvorbis`/`libogg`, `freetype`, `libpng`, `zlib`, `bzip2` and `mathneon`.
- CMake 3.14+, Python 3 with `capstone` (for the tools).
- The decrypted `IronMan2.app` folder, linked as `game_app` in the repo root (never committed).

### Compilation Commands

```bash
git clone https://github.com/MetalSyntax/iron-man-2-mach-o.git
cd iron-man-2-mach-o
ln -s /path/to/Payload/IronMan2.app game_app

# Stage the console data (copies the .app, generates rebase.bin / binds.bin / nib.txt)
tools/stage_data.sh

# Build eboot.bin / ironman2.vpk
cmake -S . -B build
cmake --build build
```

### Deploy & Debug (over VitaShell FTP)

```bash
python3 -I tools/deploy_data.py          # upload ux0_data/ironman2/
python3 -I tools/deploy_data.py --logs   # fetch logs and crash dumps into ./logs/
```

### Host test (development aid, not a console check)

```bash
hosttest/run.sh build                     # Docker, Linux ARM32 softfp
HOSTTEST_FRAME_S=15 hosttest/run.sh run 420
# logs: build/hosttest-data/ironman2/logs/   screenshots: build/hosttest-data/frames/
```

The host test runs the same loader and runtime under Docker (Linux ARM32). It is useful for catching early crashes, but it does not replace a run on a real console.

A crash PC in `0x98xxxxxx` minus `0x98000000` is the address in the Mach-O: look it up with `python3 -I tools/annotate.py`. A data address below `0x02000000` (or a pointer rebased twice, `0x30xxxxxx`) means a wrong rebase (see `report.txt`). Architecture and progress notes: [`PORTING_PLAN.md`](PORTING_PLAN.md) and [`port_progress.md`](port_progress.md).

## 📁 Project Structure

- `source/`: loader and runtime (Mach-O loader, VFP→NEON rewrite, GLES → vitaGL, OpenAL, input, saves).
- `source/port_config.h` and `source/patch.c`: per-game settings and hooks.
- `tools/`: `stage_data.sh`, `deploy_data.py` (FTP), `annotate.py`, `controls.example.txt`.
- `hosttest/`: Docker ARM32 host test harness.
- `vendor/`: vendored vitaGL built with `SOFTFP_ABI=1`.
- `docs/macho_report.txt`: Mach-O analysis report.
- `game_app`: local symlink to the decrypted `IronMan2.app` (not committed).
- `extras/livearea/`: LiveArea assets (`icon0.png`, `bg0.png`, `pic0.png`, `startup.png`, `template.xml`).
- `PORTING_PLAN.md`: architecture and porting plan. `port_progress.md`: console run log and bug-by-bug progress.

---

## 📜 Disclaimer

**Iron Man** and all related characters are trademarks of **Marvel**. The iPhone game *Iron Man 2* was developed and published by **Gameloft**. The work presented in this repository is unofficial and is not produced, endorsed, or sanctioned by Marvel, Gameloft or any affiliated entities.

This software does NOT contain original game code, binaries, copyrighted graphics, or game assets. The authors do not promote or condone piracy in any way. To play, you must provide your own legally obtained, **decrypted** copy of the iOS `.ipa`.

---

## ☕ Support My Work

This project is **free** and will stay free. If you enjoy it, a tip from **$1** helps me keep porting games to the PS Vita:

<p align="center">
  <a href="https://ko-fi.com/metalsyntax"><img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="Support me on Ko-fi"></a>
</p>

- **Ko-fi:** [ko-fi.com/metalsyntax](https://ko-fi.com/metalsyntax)
- **PayPal:** [paypal.me/MetalSyntax](https://paypal.me/MetalSyntax)
- **Bitcoin (BTC):** `133HdCsaWxdjTfmwpgGVykByhNBV338uRc`

**Ko-fi supporters get:**
- **Early access** to new ports before their public release (test builds of upcoming projects).
- **Data preparation scripts and step-by-step guides** to set up your own game files for each new port.
- A say in which games I port next.

> Game files are never distributed. You always need your own legally obtained copy of the game.

---

## 👥 Credits

- **Iron Man 2** is intellectual property of **Marvel**; the iPhone version was developed by **Gameloft** on top of the Irrlicht engine and gameswf.
- **Gh0sTRX**: original project [`iron-man-2-mach-o`](https://github.com/Gh0sTRX/iron-man-2-mach-o) this repository is a fork of, and QA of PR #1 on console.
- **vitaGL** graphics library by [Rinnegatamante](https://github.com/Rinnegatamante/vitaGL).
- **kubridge** plugin by [Bythos](https://github.com/bythos14/kubridge).
- **openal-soft**, **FreeType**, **libpng** and **zlib** projects.
- The **iOS Mach-O loader** and shared runtime come from [MetalSyntax](https://github.com/MetalSyntax)'s iOS ports: [`ios-loader-boilerplate`](https://github.com/MetalSyntax/ios-loader-boilerplate), [`Inotia2-vita`](https://github.com/MetalSyntax/Inotia2-vita) and [`Ferrari-GT-Evolution-vita`](https://github.com/MetalSyntax/Ferrari-GT-Evolution-vita).
- Special thanks to the PS Vita homebrew and porting community.

---

## 📄 License

No `LICENSE` file is present in this repository. <!-- TODO: add a LICENSE file and state the loader license, and confirm the license of the upstream fork. -->
