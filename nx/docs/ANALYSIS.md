# Iron Man 2 (iOS) — binary analysis for the Switch (NX) port

Everything below was produced by running the tools in this repo on the two IPAs; no numbers are
guessed. Commands are in [Reproducing](#reproducing). Artifacts: `nx/data/103/`, `nx/data/105/`
(`IronMan2` thin armv6 executable + `rebase.bin` + `binds.bin` + `slice_info.json` +
`census.json`).

Port shape inherited from `src/`: a custom Mach-O loader maps every segment at
`vmaddr + MACHO_SLIDE`, then applies `rebase.bin` (words holding absolute addresses) and
`binds.bin` (slots holding external pointers). The Switch port runs the **armv6 slice** with an
ARMv6 + VFPv2 interpreter; the armv7 slices are not used (see [§5](#5-instruction-census-armv6-vs-armv7)).

## 1. Versions at a glance

| | 1.0.3 | 1.0.5 |
|---|---|---|
| container | thin, `MH_MAGIC 0xFEEDFACE` | FAT, `0xCAFEBABE`, `narch=2` |
| armv6 slice | offset `0x0`, size `7,548,576` (`0x732EA0`, whole file) | offset `0x1000`, size `10,135,536` (`0x9AA7F0`) |
| armv7 slice | — | offset `0x9AC000`, size `10,110,528` (`0x9A4640`) |
| cputype/cpusubtype | 12 / 6 (armv6) | 12 / 6 (armv6), 12 / 9 (armv7) |
| Mach header | `ncmds 26`, `sizeofcmds 3212`, flags `0x18085` | `ncmds 29`, `sizeofcmds 3632`, flags `0x18085` |
| flags decoded | `MH_NOUNDEFS MH_DYLDLINK MH_TWOLEVEL MH_NONLAZY MH_BINDS_TO_WEAK`, **PIE=0** | same |
| LC_ENCRYPTION_INFO | cryptoff `0x1000`, cryptsize `0x4C3000`, **cryptid 0** | cryptoff `0x1000`, cryptsize `0x564000`, **cryptid 0** |
| entry | **LC_UNIXTHREAD**, pc `0x0011BCC` (no LC_MAIN) | **LC_UNIXTHREAD**, pc `0x0002C90` (no LC_MAIN) |
| LC_VERSION_MIN_IPHONEOS | *absent* | `0x0030100` = **3.1.0**, sdk `0x0` |
| LC_UUID | `7c52bb40caaff2b47828e376aee9f016` | `d0872fdaf58c3d73bfeadc46fd8056ff` |
| dylibs | libstdc++.6, libgcc_s.1, libSystem.B, CoreFoundation, libobjc.A | same 5 |
| LC_DYLD_INFO | *absent* | present: **rebase 0 B**, bind `8732`, weak-bind `42856`, lazy-bind `9128`, export `74552` |
| dysymtab extrel | `5064` external relocations | **0** (binds live in LC_DYLD_INFO instead) |
| LC_FUNCTION_STARTS | *absent* | **present, 19,390 entries** |
| `__stub_helper` | absent | present, `0x1320` B (`dyld_stub_binder` import) |
| symbol table | 66,209 nlist, 14,279 ARM `__text` symbols | 113,257 nlist, 19,390 ARM `__text` symbols |

Note: 1.0.3's armv6 slice size is 7,548,576 bytes = the whole file. The Mach-O is also linked at
`0x1000` (non-PIE), so no rebasing is needed on iOS itself — rebasing exists only because this
loader relocates the image.

## 2. Segments (both: 4 segments, `__TEXT`→`__DATA` contiguous, gap 0)

1.0.3:

| segment | vmaddr | vmsize | fileoff | filesize | initprot | zero-fill |
|---|---|---|---|---|---|---|
| `__PAGEZERO` | `0x0` | `0x1000` | `0x0` | `0` | 0 | 0x1000 |
| `__TEXT` | `0x1000` | `0x4C4000` | `0x0` | `0x4C4000` | 5 (r-x) | 0 |
| `__DATA` | `0x4C5000` | `0x42000` | `0x4C4000` | `0x33000` | 3 (rw-) | **`0xF000`** |
| `__LINKEDIT` | `0x507000` | `0x23C000` | `0x4F7000` | `0x23BEA0` | 1 | `0x160` |

1.0.5 (armv6 slice; the armv7 slice has the same shape with `__TEXT 0x55F000`, `__DATA 0x560000`,
`__LINKEDIT 0x5A9000`):

| segment | vmaddr | vmsize | fileoff | filesize | initprot | zero-fill |
|---|---|---|---|---|---|---|
| `__PAGEZERO` | `0x0` | `0x1000` | `0x0` | `0` | 0 | 0x1000 |
| `__TEXT` | `0x1000` | `0x565000` | `0x0` | `0x565000` | 5 (r-x) | 0 |
| `__DATA` | `0x566000` | `0x49000` | `0x565000` | `0x37000` | 3 (rw-) | **`0x12000`** |
| `__LINKEDIT` | `0x5AF000` | `0x40F000` | `0x59C000` | `0x40E7F0` | 1 | `0x810` |

Mapped image (`__TEXT`+`__DATA`, what the loader allocates): 1.0.3 `0x1000–0x507000`
(`0x506000` B), 1.0.5 `0x1000–0x5AF000` (`0x5AE000` B). `__LINKEDIT` is **not** mapped by the
`src/` loader and contains no rebase/bind slots in either version (verified by the verifier in
`nx_slice.py`: every word/slot lies inside the mapped image). Both versions must zero
`vmsize - filesize` at the tail of `__DATA` (`__common` + `__bss` live there).

### Sections that matter to a loader

1.0.3 — `__TEXT` (6): `__text` `0x2ED0+0x475BF4`, `__symbol_stub4` `0x478AC4+0x1380` (type 8,
`reserved2=12`, 416 stubs), `__const` `0x479E44+0x2ABE8`, `__cstring` `0x4A4A2C+0x1DD0D`
(type 2), `__ustring` `0x4C273A+0xAB6`, `__gcc_except_tab` `0x4C31F0+0x1E10`.
`__DATA` (17): `__dyld`, `__mod_init_func` `0x4C501C` **297 entries**, `__nl_symbol_ptr`
`0x4C54C0+0xEC0` (944 slots, type 6), `__la_symbol_ptr` `0x4C6380+0x680` (416 slots, type 7),
`__const` `0x4C6A00+0x26D0C`, `__cfstring` `0x4ED70C+0x1150`, `__objc_data`,
`__objc_selrefs` (type 5), `__objc_classrefs`, `__objc_superrefs`, `__objc_const`,
`__objc_classlist` `0x4F37F8+0x74` **29 classes**, `__objc_protolist` `0x4F386C+0x40`,
`__objc_imageinfo`, `__data` `0x4F38B4+0x3A2C`, `__common` `0x4F7400+0x6468` (zerofill),
`__bss` `0x4FD868+0x87FC` (zerofill).

1.0.5 — `__TEXT` (10): `__text` `0x2C90+0x505024`, `__symbol_stub4` `0x507CB4+0x132C` (409
stubs), **`__stub_helper` `0x508FE0+0x1320`**, `__objc_methname` `0x50A300+0x4B54` (type 2,
**align 0**), `__objc_classname` `0x50EE54+0x32F` (align 0), `__objc_methtype` `0x50F183+0x143C`
(align 0), `__cstring` `0x5105C0+0x212B6`, `__const` `0x531880+0x2D8B0`, `__gcc_except_tab`
`0x55F130+0x640C`, `__ustring` `0x56553C+0xAB6`.
`__DATA` (18): `__program_vars`, `__nl_symbol_ptr` `0x566014+0xC60` (792 slots),
`__la_symbol_ptr` `0x566C74+0x664` (409 slots), `__mod_init_func` `0x5672D8` **296 entries**,
`__objc_classlist` `0x567778+0x7C` **31 classes**, `__objc_protolist`, `__objc_imageinfo`,
`__objc_const` `0x56783C+0x42A0`, `__objc_selrefs` `0x56BADC+0x908`, `__objc_classrefs`,
`__objc_superrefs`, `__objc_data`, **`__objc_ivar` `0x56CAA0+0x420`**, `__cfstring`
`0x56CEC0+0x12F0`, `__data` `0x56E1B0+0x126F0`, `__const` `0x5808A0+0x1B7F4`,
`__common` `0x59C0A0+0x9104`, `__bss` `0x5A51B0+0x9554`.

No TLS anywhere: no `LC_TLS`/`LC_THREAD` load command and no `__thread_vars`/`__thread_data`/
`__thread_bss` section in either version (only `__program_vars`, 20 B of `____dso_handle`-style
anchors). No `LC_DATA_IN_CODE`.

## 3. Relay tables produced here

| | 1.0.3 | 1.0.5 (armv6) |
|---|---|---|
| `rebase.bin` words | **32,657** | **36,935** |
| … by segment | `__DATA` 32,220 / `__TEXT` 437 | `__DATA` 36,510 / `__TEXT` 425 |
| … by section | `__DATA.__const` 27,161, `__objc_const` 2,691, `__data` 708, `__objc_selrefs` 487, `__symbol_stub4` 416, `__nl_symbol_ptr` 411, `__mod_init_func` 297, `__cfstring` 277, `__objc_data` 87, `__objc_classlist` 29, `__objc_classrefs` 26, `__objc_superrefs` 26, `__TEXT.__const` 21, `__objc_protolist` 16, `__dyld` 4 | `__DATA.__const` 20,439, `__data` 11,382, `__objc_const` 2,905, `__objc_selrefs` 578, `__symbol_stub4` 409, `__nl_symbol_ptr` 407, `__cfstring` 303, `__mod_init_func` 296, `__objc_data` 93, `__objc_classlist` 31, `__objc_classrefs` 28, `__objc_superrefs` 28, `__objc_protolist` 16, `__TEXT.__const` 11, `__gcc_except_tab` 5, `__program_vars` 4 |
| `binds.bin` slots | **6,013** | **5,255** |
| … external symbols | 520 | 515 |
| … local (weak/coalesced, empty name + absolute addend) | 1,873 | 763 |
| … lazy (`S_LAZY`) | 416 | 405 |
| bind slot sections | `__const` 4,517, `__nl_symbol_ptr` 533, `__la_symbol_ptr` 416, `__cfstring` 277, `__objc_data` 203, `__objc_classrefs` 65, `__data` 2 | `__const` 2,156, `__data` 1,721, `__la_symbol_ptr` 409, `__nl_symbol_ptr` 384, `__cfstring` 303, `__objc_data` 217, `__objc_classrefs` 65 |
| binds source | indirect table + 5,064 external relocs (`classic`) | indirect table (793 slots) **+ LC_DYLD_INFO bind/weak/lazy opcodes** (5,255 slots, 4,462 of them not in the classic table) |
| Objective-C classes | **29** | **31** |
| `__mod_init_func` | 297 | 296 |
| rebase∩binds slots | 0 | 403 (harmless: binds are applied after rebase, as `macho.c` does) |

**`__TEXT` rebases (437 / 425 words) are the `__symbol_stub4` literal words plus `__TEXT.__const`
entries** (1.0.5 adds 5 `__gcc_except_tab` words). The loader must therefore write rebase words
into `__TEXT` while it is still writable and only then map it RX (the `src/` loader does this with
`text_buf` + `kuKernelCpuUnrestrictedMemcpy`; on NX use a RW mapping + `mprotect`/code-cache flush
or an `mprotect`-free RX alias).

## 4. Imports: 1.0.3 vs 1.0.5 (armv6)

External symbols (names written to `binds.bin`): **520** vs **515**, **483 shared**.
Full lists: `nx/docs/imports_diff_103_105.txt`.

* 1.0.3-only, 37 symbols — the whole **OpenAL** surface (`_alBufferData`, `_alSourcePlay`,
  `_alcOpenDevice`, … 33 names) plus 4 `std::string` internals (`__ZNSs4_Rep*`, `_M_leak_hard`,
  `_M_mutate`, `find`). **1.0.3 audio = OpenAL** (already implemented in `src/source/openal.c`).
* 1.0.5-only, 32 symbols — **AudioToolbox/AudioUnit**: `_AudioComponentFindNext`,
  `_AudioComponentInstanceNew/Dispose`, `_AudioOutputUnitStart/Stop`, `_AudioUnitInitialize/
  SetProperty/Uninitialize`, `_AudioSessionGetProperty`; **AVFoundation/MediaPlayer
  notifications** (`_MPMoviePlayerContentPreloadDidFinishNotification`, `...LoadStateDidChange`,
  `...PlaybackStateDidChange`); `_OBJC_CLASS_$_MPMoviePlayerViewController` +
  `_OBJC_METACLASS_$_`; C++ `std::string` (`__ZNSsC1Ev/D1Ev/aSEPKc/begin/end/clear/c_str/empty`,
  `__ZSt9terminatev`, `__ZNSaIcEC1Ev/D1Ev`); fortified libc (`___memmove_chk`,
  `___memset_chk`, `___strcat_chk`); `_mach_absolute_time`, `_memset_pattern16`,
  `___fixunsdfdi`; **`dyld_stub_binder`** (because 1.0.5 has `__stub_helper`/lazy binding).
* 1.0.5 replaces OpenAL with AudioUnit → a 1.0.5 port needs new HLE audio code, while 1.0.3
  matches the existing `openal.c`.

## 5. Instruction census (armv6 vs armv7)

Method: `nx_slice.py` unpacks every 4-byte-aligned word of `__TEXT,__text` and matches fixed
instruction fields (tight masks, `cond != 1111` for VFP). **Both versions contain zero Thumb
code**: 0 of 14,279 (1.0.3) / 19,390 (1.0.5) `__text` symbols carry `N_ARM_THUMB_DEF` and none
has an odd `n_value`, so every function is ARM and **Thumb-2 32-bit encodings = 0** in both
slices. The armv6 slices act as their own control for the NEON rows: in them the
`cond=1111`, `bits27-25=001` space contains 0 words in 1.17 M/1.32 M words, so the 19,041 hits in
the armv7 slice are real NEON, not literal-pool noise.

| metric | 1.0.3 armv6 | 1.0.5 armv6 | **1.0.5 armv7** |
|---|---|---|---|
| `__text` bytes / words | 4,676,596 / 1,169,149 | 5,263,396 / 1,315,849 | 5,241,284 / 1,310,321 |
| ARM / Thumb function symbols | 14,279 / **0** | 19,390 / **0** | 19,390 / **0** |
| Thumb-2 32-bit encodings | **0** | **0** | **0** |
| VFP (cp10/cp11) total | **80,716** | **53,804** | 48,434 |
| … `vldr/vstr/vpush/vpop` | 28,548 | 21,869 | 27,461 |
| … `vadd/vmul/vmla/vmov` (cdp) | 40,714 | 23,834 | 12,962 |
| … `vmrs/vmsr` | 11,454 | 8,101 | 8,011 |
| VFP short-vector blocks (`orr #0x30000`+`vmsr`) | **162** | 39 | 39 |
| **NEON** data-processing (`0xF2/0xF3`) | **0** | **0** | **19,041** |
| **NEON** load/store (`0xF4`) | 3 (data) | 3 (data) | **83** |
| all `cond=1111` words | 558 | 5,525 | 23,783 |
| LDREX/STREX | 97 | 41 | 41 |
| `mcr/mrc p15` (all = DMB `c7,c10,5`) | 197 (194 real + 3 data) | 82 (80 + 2) | 1 |
| SWP/SWPB, MRS/MSR, SVC | 0 / 0 / 3 (data) | 0 / 0 / 3 | 0 / 0 / 3 |
| `sub sp, sp, #imm` (count / max) | 3,736 / `0xFFA` | 13,505 / `0xFFF` | 13,500 / `0xFFF` |
| `sub sp, sp, rX` (dynamic alloca) | 0 | 17 | 0 |

The 3 words counted as "SVC" are the same three constants in all three slices
(`0xCDAB89`, `0xE9D27E`) — literal data, not syscalls. Conclusion: **the armv6 slice needs only
ARMv6 + VFPv2**, the armv7 slice needs **19,124 NEON instructions** of extra interpreter work.

## 6. Rebase provenance and the one known gap

`nx_slice.py` produces `rebase.bin` as the union of:

1. `src/tools/macho_prep.py`'s whole scan (symbol-validated words in `__DATA`/`__TEXT` non-code
   sections, `__nl_symbol_ptr` locabs, `__symbol_stub4` literal words) — ported 1:1 including the
   per-owner "text/int table" rejection.
2. `src/tools/ios_prep.py:classic_binds` exact set (nl locals, stubs, external/local relocs) and
   `ios_prep.py:objc_walk` structural pointers (classes, metaclasses, `ro`, method/ivar/protocol/
   property lists, categories, `__cfstring`, `__mod_init_func`) — `exact |= optr`, as upstream.

Verification (run, not assumed): for 1.0.3 the result is **byte-identical** to running
`src/tools/macho_prep.py` on the same executable (`32,657` words, sha256 of the whole file
matches); for 1.0.5 it is the 35,239-word macho_prep set **plus 1,696 structural ObjC words**.
Those 1,696 are method-name/method-type pointers that macho_prep rejects only because 1.0.5 puts
strings in 1-byte-aligned `__objc_methname`/`__objc_classname`/`__objc_methtype` sections and its
`v & 3` rule drops unaligned targets (`__cstring` in 1.0.3 is 4-byte aligned, hence 0 extra
words). The structural ObjC walk covers all of them: `objc_walk` pointers missing from
`rebase.bin` = **0** for both versions.

Known gap (needs capstone, unavailable offline): `ios_prep.py`'s `CodeScan` also rebases
"absolute pointers" found in `__text` literal pools. `src/port_progress.md` records the tuned
1.0.3 production figure as **33,468** words (after removing 71 PIC offsets that had been
wrongly rebased); this script emits 32,657 (conservative) — a delta of **811 words inside
`__text`**. Measured shape of that space (`census.json → code_literals`):

| | 1.0.3 | 1.0.5 armv6 |
|---|---|---|
| `ldr/str` pc-relative literal loads in `__text` | 36,061 | 65,371 |
| distinct literal words / holding in-image values | 34,131 / 30,813 | 48,967 / 33,299 |
| literals followed by the PIC idiom `add rD,pc,rS` (≤48 insns) | 22,258 | 29,756 |
| `ldr pc,[pc,#imm]` absolute dispatch literals | **0** | **0** |
| high-confidence absolute-pointer candidates (function/string start, never PIC-added) | 194 | 277 |

So the code is PIC (`ldr` offset + `add rD,pc,rS`) and there are **no absolute jump-table
literals**; over-rebasing these words is the failure mode documented upstream (`0x30xxxxxx`
double pointers in static initializers). `--extra-code-literals` adds the 194/277 high-confidence
candidates if a missing-pointer bug is ever suspected (1.0.3 → 32,851 words). Default stays
conservative.

## 7. What the ARMv6 interpreter must handle (risks)

1. **VFPv2 short vectors (FPSCR.LEN)**: 162 blocks in 1.0.3 (`orr rX,rY,#0x30000` + `vmsr
   fpscr` … `vmul/vmla` scalar-pointer forms; `src/port_progress.md` counts 47 Irrlicht
   `CMatrix4` functions). The Cortex-A9 Vita had to translate them to NEON at load
   (`macho.c:patch_vfp_vectors`); an AArch64 interpreter must either implement `FPSCR.LEN`
   vector semantics or reuse that patch table (1.0.5 has 39 blocks and the armv7 slice 39 — the
   armv7 build already part-vectorised it as NEON).
2. **DMB via cp15**: 194 `mcr p15,0,rX,c7,c10,5` in 1.0.3 (80 in 1.0.5). Must be a no-op (or a
   barrier); no other cp15 access is real code.
3. **LDREX/STREX**: 97 / 41 — needs an exclusive monitor (single-threaded "always succeeds, or
   fail if the line was written" is enough; the game's threads are emulated).
4. **No SVC, no SWP, no MRS/MSR, no BKPT** in real code → no syscall or privileged simulation.
5. **Unaligned data**: 1.0.5's ObjC string sections are 1-byte aligned and code points at
   unaligned string starts; the memory layer must allow unaligned `ldr/str` (AArch64 does for
   normal memory — do not enable `SCTLR.A`-style alignment checks). 1.0.5's `_memset_pattern16`
   and the `___*_chk` imports are new too.
6. **Stack**: static frames up to `0xFFA` (4 KB, 3,736 call sites in 1.0.3), plus **dynamic
   `sub sp, sp, rX`** (0 in 1.0.3 / 17 in 1.0.5) → the interpreter/thread stack must be generous
   (≥ 1 MB, the iOS main-thread size of that era) and must support sp-relative dynamic adjustment.
7. **1.0.5 binds need LC_DYLD_INFO**: MH_PIE is 0 and dysymtab external relocs are empty, but
   4,462 of its 5,255 binds (all ObjC class refs, `__cfstring`, `__const`, `__data` pointers)
   exist **only** as dyld bind/weak/lazy opcodes. A loader that only reads the indirect symbol
   table will boot 1.0.5 with unresolved ObjC classes. `nx_slice.py` merges both sources
   (verified equal to `ios_prep.py:dyld_info_tables` output).
8. **No self-modifying code found**: no `LC_DATA_IN_CODE`, and the only writes into `__TEXT` are
   the loader's own 437/425 rebase words (plus, on Vita only, the VFP→NEON patch). If the NX port
   patches code too, do it before making `__TEXT` executable.
9. **Version choice**: 1.0.3 is the better first target — OpenAL (already HLE'd in `src/`), 29
   classes, no `__stub_helper`/`dyld_stub_binder` machinery, and its binds all come from the
   indirect table + external relocs. 1.0.5 adds AudioUnit/AVFoundation HLE work,
   `dyld_stub_binder`/`__stub_helper`, and the 4,462 extra dyld binds, but brings
   **LC_FUNCTION_STARTS with 19,390 exact function boundaries** (useful for AOT translation) and
   296 inits.
10. **Structural differences that do *not* matter**: both are non-PIE, both link at `0x1000`, both
    have contiguous `__TEXT`→`__DATA` (gap 0), `__PAGEZERO=0x1000`, cryptid 0, no TLS, no
    `LC_MAIN`, no segment gap > `0x10000`, and identical segment protection layout
    (r-x / rw- / r--). The fixed-base loader logic from `src/source/macho.c` transfers unchanged.

## Reproducing

```powershell
# 1.0.3 straight from the IPA  -> nx/data/103
python nx/tools/nx_slice.py --ipa "Iron Man 2 1.0.3.ipa" --out nx/data/103 --no-game-app `
       --census nx/data/103/census.json

# 1.0.5 from the extracted bundle, plus the import diff against 1.0.3
python nx/tools/nx_slice.py --app extract_105/Payload/IronMan2.app --out nx/data/105 --no-game-app `
       --census nx/data/105/census.json --compare nx/data/103/census.json `
       --diff-out nx/docs/imports_diff_103_105.txt

# full bundle staging (adds game_app/; 4,718 files / 366 MiB for 1.0.3)
python nx/tools/nx_slice.py --app extract_103/Payload/IronMan2.app --out nx/data/103 --force
```

`--no-game-app` keeps only `IronMan2` + `rebase.bin` + `binds.bin` + `slice_info.json`
(+ `census.json`); `slice_info.json:game_app.note` records that the bundle copy is generated on
demand. The staging path was validated once end-to-end: `game_app/` reproduced all 4,718 files
byte-identically with only the stray `Info copy.plist` excluded, and `game_app/IronMan2` is the
thin armv6 slice (`sha256 fc288b13…`, 7,548,576 B).
