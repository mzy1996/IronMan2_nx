#!/usr/bin/env python3
"""nx_slice.py -- stage an iOS Iron Man 2 (Gameloft 2010) build for the Nintendo Switch port.

Given an IPA or an extracted ``.app`` directory it produces a staged data directory:

  <out>/IronMan2          thin armv6 Mach-O executable (the slice the NX interpreter runs)
  <out>/rebase.bin        'RBS1', u32 count, count * u32 vmaddr   (absolute words)
  <out>/binds.bin         'BND1', u32 count, count * {u32 vmaddr, u32 addend, u8 lazy, cstring sym}
  <out>/slice_info.json   facts about the chosen slice (segments, entry, counts, imports)
  <out>/game_app/         copy of Payload/IronMan2.app/ (executable replaced by the thin slice)
  <out>/census.json       optional (--census): instruction census, all ARM slices

Rebase/binds algorithms are ports of the two upstream host tools, which encode what the
existing Vita runtime (src/source/macho.c) expects:

  src/tools/macho_prep.py  ->  rebase_macho_prep()      ('RBS1' words: symbol-validated scan)
  src/tools/ios_prep.py    ->  classic_binds()          ('BND1' from the indirect table,
                               objc_walk()               external relocs, stubs, weak symbols)
                               dyld_info_tables()        (only used when LC_DYLD_INFO carries
                                                          bind opcodes; 1.0.5 does, 1.0.3 not)

Differences from ios_prep.py's "classic" path, and why:
  * rebase.bin is the union of the macho_prep.py scan, the exact tables and
    ios_prep.py:objc_walk's structural pointers (ios_prep.py does `exact |= optr`).  For 1.0.3
    that union is byte-identical to macho_prep.py alone; for 1.0.5 it adds 1696 words, because
    1.0.5 puts 1-byte-aligned strings in __objc_methname/__objc_classname/__objc_methtype and
    macho_prep.py's `v & 3` alignment rule rejects those (valid) method-name pointers.
  * ios_prep.py's code-literal discovery (CodeScan) needs capstone, which is not available
    offline here. It only *adds* words inside __text literal pools. This script instead
    measures that risk: see the `code_literals` block in census.json (how many words inside
    __text look like literal-pool entries holding in-image values).
  * ios_prep.py gates the dyld_info bind/rebase opcodes on the MH_PIE flag. The 1.0.5 slice
    is *not* PIE (flags 0x18085) but its LC_DYLD_INFO carries 8 KiB bind + 41 KiB weak-bind
    + 9 KiB lazy-bind opcodes and 0 bytes of rebase opcodes, and dysymtab external relocs are
    empty. Using only the classic table would miss 4462 of 5255 binds (all ObjC class refs),
    so bind opcodes are consumed whenever they exist and merged (dyld wins per slot).

Usage:
  python nx_slice.py --ipa "Iron Man 2 1.0.3.ipa" --out nx/data/103
  python nx_slice.py --app extract_105/Payload/IronMan2.app --out nx/data/105
  python nx_slice.py --app ... --out ... --no-game-app --census nx/data/105/census.json
  python nx_slice.py --app ... --out ... --no-game-app --compare nx/data/103/census.json \\
                     --diff-out nx/docs/imports_diff_103_105.txt
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import zipfile
from collections import Counter

# --------------------------------------------------------------------------- Mach-O constants
MH_MAGIC = 0xFEEDFACE
FAT_MAGIC_BE = b'\xca\xfe\xba\xbe'
CPU_TYPE_ARM = 12
ARM_SUBTYPES = {5: 'armv4tm', 6: 'armv6', 7: 'armv5', 8: 'armv4t', 9: 'armv7', 10: 'armv7f',
                11: 'armv7s', 12: 'armv7k', 13: 'armv8', 14: 'armv6m', 15: 'armv7m', 16: 'armv7em'}

LC_SEGMENT, LC_SYMTAB, LC_DYSYMTAB, LC_UNIXTHREAD = 0x1, 0x2, 0xB, 0x5
LC_LOAD_DYLIB, LC_LOAD_DYLINKER, LC_UUID = 0xC, 0xE, 0x1B
LC_ENCRYPTION_INFO, LC_VERSION_MIN_IPHONEOS = 0x21, 0x25
LC_DYLD_INFO, LC_DYLD_INFO_ONLY, LC_FUNCTION_STARTS, LC_DATA_IN_CODE = 0x22, 0x80000022, 0x26, 0x29
LC_MAIN, LC_CODE_SIGNATURE, LC_BUILD_VERSION = 0x80000028, 0x1D, 0x32

S_ZEROFILL, S_NON_LAZY, S_LAZY, S_STUBS, S_GB_ZEROFILL = 0x1, 0x6, 0x7, 0x8, 0xC
INDIRECT_LOCAL, INDIRECT_ABS = 0x80000000, 0x40000000
N_STAB, N_TYPE, N_SECT, N_EXT = 0xE0, 0x0E, 0x0E, 0x01
N_ARM_THUMB_DEF = 0x0008
MH_PIE = 0x200000

# Names that are data (variables/classes), not functions -- verbatim from src/tools/ios_prep.py
# (DATA_PREFIXES) so report.txt / runtime import classification stays identical.
DATA_PREFIXES = ('_OBJC_CLASS_$_', '_OBJC_METACLASS_$_', '_OBJC_EHTYPE_', '_kCF', '_kEAGL', '_kAudio',
                 '_kCG', '_kSC', '_kUT', '_kSec', '_kAB', '_kCT', '_kCV', '_UIApplication', '_UIKeyboard',
                 '_UITextField', '_UIDevice', '_UIScreen', '_NSDefault', '_NSRunLoop', '_NSLocale',
                 '_NSError', '_NSURL', '_NSFile', '_NSUnderlying', '_NSInvalid', '_NSGeneric', '_NSFound',
                 '_MPMedia', '_MPMovie', '_MPMusic', '_GK', '_AVAudio', '_AVMedia', '_AVLayer',
                 '___CFConstantStringClassReference', '___stderrp', '___stdoutp', '___stdinp',
                 '__DefaultRuneLocale', '___stack_chk_guard', '__objc_empty', '___sF', '_NX',
                 '_environ', '_optarg', '_optind', '_mach_task_self_', '_vm_page_size', '_errno',
                 '_CGPointZero', '_CGRectZero', '_CGSizeZero', '_CGAffineTransformIdentity',
                 '_CGRectInfinite', '_CGRectNull', '__ZTV', '__ZTI', '__ZTS', '__ZNSs4_Rep20_S_empty',
                 '__ZSt4cout', '__ZSt4cerr', '__ZSt4endl', '_UIEdgeInsetsZero', '_NSZeroRect')


def is_data_name(n):
    """Same rule as src/tools/ios_prep.py:is_data_name (and macho.c:is_data_name)."""
    return n.startswith(DATA_PREFIXES) or (n.endswith('Key') or n.endswith('Notification')) and not n.startswith('_obj')


# ==================================================================================== Mach-O
class MachO:
    """Thin 32-bit Mach-O reader (port of the parser in src/tools/ios_prep.py:MachO)."""

    def __init__(self, raw, name='<memory>'):
        self.name = name
        self.raw = raw
        self.size = len(raw)
        (self.magic, self.cputype, self.cpusubtype, self.filetype, self.ncmds, self.sizeofcmds,
         self.flags) = struct.unpack_from('<7I', raw, 0)
        if self.magic != MH_MAGIC:
            raise ValueError('%s: no es MH_MAGIC 0xFEEDFACE (magic=0x%08X)' % (name, self.magic))
        self.segs, self.sects = [], []
        self.symtab = self.dysym = self.dyldinfo = None
        self.entry, self.entry_kind = None, None
        self.lc_main = None
        self.crypt = None
        self.vermin = None
        self.build_version = None
        self.func_starts = None
        self.uuid = None
        self.dylibs = []
        self.lc_commands = []
        o = 28
        for _ in range(self.ncmds):
            cmd, size = struct.unpack_from('<2I', raw, o)
            self.lc_commands.append((cmd, size, o))
            if cmd == LC_SEGMENT:
                name16 = raw[o + 8:o + 24].rstrip(b'\0').decode('latin1')
                vm, vs, fo, fs, mp, ip, ns, fl = struct.unpack_from('<8I', raw, o + 24)
                self.segs.append(dict(name=name16, vm=vm, vs=vs, fo=fo, fs=fs, maxprot=mp,
                                      initprot=ip, nsects=ns, flags=fl))
                for i in range(ns):
                    so = o + 56 + i * 68
                    sn = raw[so:so + 16].rstrip(b'\0').decode('latin1')
                    sg = raw[so + 16:so + 32].rstrip(b'\0').decode('latin1')
                    a, s, of, al, ro, nr, f, r1, r2 = struct.unpack_from('<9I', raw, so + 32)
                    self.sects.append(dict(name=sn, seg=sg, addr=a, size=s, off=of, align=al, reloff=ro,
                                           nreloc=nr, flags=f, type=f & 0xFF, r1=r1, r2=r2))
            elif cmd == LC_SYMTAB:
                self.symtab = struct.unpack_from('<4I', raw, o + 8)
            elif cmd == LC_DYSYMTAB:
                self.dysym = struct.unpack_from('<18I', raw, o + 8)
            elif cmd in (LC_DYLD_INFO, LC_DYLD_INFO_ONLY):
                self.dyldinfo = struct.unpack_from('<10I', raw, o + 8)
            elif cmd == LC_UNIXTHREAD:
                self.entry = struct.unpack_from('<17I', raw, o + 16)[15]
                self.entry_kind = 'LC_UNIXTHREAD'
            elif cmd == LC_MAIN:
                self.lc_main = struct.unpack_from('<Q', raw, o + 8)[0]
                self.entry_kind = 'LC_MAIN'
            elif cmd == LC_ENCRYPTION_INFO:
                self.crypt = struct.unpack_from('<3I', raw, o + 8)
            elif cmd == LC_VERSION_MIN_IPHONEOS:
                self.vermin = struct.unpack_from('<2I', raw, o + 8)
            elif cmd == LC_BUILD_VERSION:
                self.build_version = struct.unpack_from('<4I', raw, o + 8)
            elif cmd == LC_FUNCTION_STARTS:
                self.func_starts = self._uleb_starts(*struct.unpack_from('<2I', raw, o + 8))
            elif cmd == LC_UUID:
                self.uuid = raw[o + 8:o + 24].hex()
            elif cmd == LC_LOAD_DYLIB:
                no = struct.unpack_from('<I', raw, o + 8)[0]
                self.dylibs.append(raw[o + no:o + size].split(b'\0')[0].decode('latin1'))
            o += size
        self.syms = []
        if self.symtab:
            so, ns, sto, _ss = self.symtab
            for i in range(ns):
                strx, typ, sect, desc, val = struct.unpack_from('<IBBHI', raw, so + i * 12)
                e = raw.index(b'\0', sto + strx)
                self.syms.append((raw[sto + strx:e].decode('latin1'), typ, sect, desc, val))
        seg = lambda n: next((s for s in self.segs if s['name'] == n), None)
        self.text_seg = seg('__TEXT')
        self.lo = min(s['vm'] for s in self.segs if s['name'] not in ('__PAGEZERO', '__LINKEDIT'))
        self.hi = max(s['vm'] + s['vs'] for s in self.segs if s['name'] not in ('__PAGEZERO', '__LINKEDIT'))

    # -- helpers ---------------------------------------------------------------------
    def _uleb_starts(self, fo, fs):
        text = next((s for s in self.segs if s['name'] == '__TEXT'), None)
        out, addr, p, end = [], text['vm'] if text else 0, fo, fo + fs
        while p < end:
            v, sh = 0, 0
            while True:
                b = self.raw[p]
                p += 1
                v |= (b & 0x7F) << sh
                sh += 7
                if not b & 0x80:
                    break
            if v == 0:
                break
            addr += v
            out.append(addr)
        return out

    def file_off(self, vm):
        for s in self.segs:
            if s['vm'] <= vm < s['vm'] + s['fs']:
                return s['fo'] + vm - s['vm']
        return None

    def u32(self, vm):
        fo = self.file_off(vm)
        if fo is None or fo + 4 > len(self.raw):
            return 0
        return struct.unpack_from('<I', self.raw, fo)[0]

    def cstr(self, vm):
        fo = self.file_off(vm)
        if fo is None:
            return ''
        return self.raw[fo:self.raw.index(b'\0', fo)].decode('latin1')

    def sect(self, name, seg=None):
        for s in self.sects:
            if s['name'] == name and (seg is None or s['seg'] == seg):
                return s
        return None

    def section_of(self, vm):
        for s in self.sects:
            if s['addr'] <= vm < s['addr'] + s['size']:
                return s
        return None

    def defined_symbols(self):
        """N_SECT symbols defined in this image -> address (low bit set for Thumb)."""
        out = {}
        for name, typ, sect, desc, val in self.syms:
            if not typ & N_STAB and (typ & N_TYPE) == N_SECT and (typ & N_EXT):
                out.setdefault(name, val | (1 if desc & N_ARM_THUMB_DEF else 0))
        return out


# ============================================================ rebase (src/tools/macho_prep.py)
def rebase_macho_prep(m):
    """Port of src/tools/macho_prep.py (parse/valid_target/main body).

    Returns (words, stats, rejected, dropped).  Identical output to running macho_prep.py on
    the same thin executable (verified byte-for-byte for both versions).
    """
    segs, sects, d = m.segs, m.sects, m.raw
    lo = min(s['vm'] for s in segs if s['vs'] and s['name'] != '__PAGEZERO')
    hi = max(s['vm'] + s['vs'] for s in segs if s['name'] != '__LINKEDIT')

    def read32(va):
        for s in segs:
            if s['vm'] <= va < s['vm'] + s['fs']:
                return struct.unpack_from('<I', d, s['fo'] + va - s['vm'])[0]
        return 0

    def sect_of(va):
        for s in sects:
            if s['addr'] <= va < s['addr'] + s['size']:
                return s
        return None

    # defined symbols (the binary is not stripped in either version)
    syms, names = [], []
    for name, typ, sect, desc, val in m.syms:
        names.append(name)
        if typ & N_STAB or (typ & N_TYPE) != N_SECT:
            continue
        syms.append((val, bool(desc & N_ARM_THUMB_DEF), name))
    syms.sort()
    sym_addrs = [s[0] for s in syms]
    text = m.sect('__text')
    func_entry = {}
    for a, thumb, n in syms:
        if text['addr'] <= a < text['addr'] + text['size']:
            func_entry[a] = n
            func_entry[a | 1] = n
    stubs = m.sect('__symbol_stub4')
    if stubs:  # pointers to import stubs (function tables) are valid targets too
        for a in range(stubs['addr'], stubs['addr'] + stubs['size'], 12):
            func_entry[a] = 'stub'

    def valid_target(v):
        if not (lo <= v < hi):
            return None
        s = sect_of(v & ~1)
        if s is None:
            return None
        if s['name'] in ('__text', '__symbol_stub4'):
            return 'func' if v in func_entry else None
        if s['name'] in ('__cstring', '__ustring'):
            ok = v == s['addr'] or read32(v - 1) & 0xFF == 0 if s['name'] == '__cstring' else True
            return 'cstr' if ok else None
        if v & 3 and s['name'] not in ('__const', '__data'):
            return None
        i = bisect_right(sym_addrs, v) - 1
        if i >= 0 and sym_addrs[i] == v:
            return 'sym'
        if s['type'] == S_ZEROFILL or s['name'] in ('__common', '__bss'):
            return 'bss-interior' if i >= 0 else None
        return 'interior' if v == s['addr'] or (i >= 0 and v - sym_addrs[i] < 0x10000) else None

    # slots the runtime resolves from binds.bin: never rebased
    iso, nind = m.dysym[12], m.dysym[13]
    extreloff, nextrel = m.dysym[14], m.dysym[15]
    handled, imports, local_ptr_slots = set(), Counter(), []
    for s in sects:
        if s['type'] in (S_NON_LAZY, S_LAZY):
            for i in range(s['size'] // 4):
                idx = struct.unpack_from('<I', d, iso + (s['r1'] + i) * 4)[0]
                slot = s['addr'] + i * 4
                handled.add(slot)
                if idx & INDIRECT_LOCAL:
                    local_ptr_slots.append(slot)
                elif not idx & INDIRECT_ABS:
                    imports[names[idx]] += 1
    for i in range(nextrel):
        addr, info = struct.unpack_from('<iI', d, extreloff + i * 8)
        handled.add(addr)
        imports[names[info & 0xFFFFFF]] += 1

    rebase, stats, rejected, rejected_list = [], Counter(), Counter(), []
    scan = [s for s in sects
            if s['type'] != S_ZEROFILL
            and s['name'] not in ('__text', '__symbol_stub4', '__cstring', '__ustring')
            and s['seg'] in ('__DATA', '__TEXT')]
    # per owner symbol in __data/__const: too many in-range-but-invalid words -> text/int table
    owner_ok, owner_bad, owner_hits = Counter(), Counter(), {}
    for s in scan:
        for va in range(s['addr'] + (-s['addr'] & 3), s['addr'] + s['size'] - 3, 4):
            if va in handled:
                continue
            v = read32(va)
            k = valid_target(v)
            owner = None
            if s['name'] in ('__data', '__const'):
                i = bisect_right(sym_addrs, va) - 1
                owner = syms[i][2] if i >= 0 and sym_addrs[i] >= s['addr'] else '%s.%s' % (s['seg'], s['name'])
            if k:
                if owner:
                    owner_ok[owner] += 1
                    owner_hits.setdefault(owner, []).append((va, s['name'], k))
                else:
                    rebase.append(va)
                    stats[(s['name'], k)] += 1
            elif lo <= v < hi:
                rejected[s['name']] += 1
                rejected_list.append((va, v))
                if owner:
                    owner_bad[owner] += 1
    dropped = []
    for owner, hits in owner_hits.items():
        if owner_bad[owner] > owner_ok[owner]:
            dropped.append((owner, owner_ok[owner], owner_bad[owner]))
            # keep pointers to a real symbol/function/string
            for va, sn, k in hits:
                if k in ('sym', 'func', 'cstr'):
                    rebase.append(va)
                    stats[(sn, k)] += 1
            continue
        for va, sn, k in hits:
            rebase.append(va)
            stats[(sn, k)] += 1
    rebase += local_ptr_slots
    stats[('__nl_symbol_ptr', 'local')] = len(local_ptr_slots)
    # __symbol_stub4 is not PIC: ldr ip,[pc]; ldr pc,[ip]; .long &__la_symbol_ptr[i]
    if stubs:
        stub_lits = list(range(stubs['addr'] + 8, stubs['addr'] + stubs['size'], 12))
        bad = [a for a in stub_lits if not (read32(a - 8) == 0xE59FC000 and lo <= read32(a) < hi)]
        if bad:
            raise AssertionError('__symbol_stub4 inesperado en 0x%X (%d literales)' % (bad[0], len(bad)))
        rebase += stub_lits
        stats[('__symbol_stub4', 'la_ptr')] = len(stub_lits)
    return rebase, stats, rejected, dropped


def bisect_right(a, x):
    lo, hi = 0, len(a)
    while lo < hi:
        mid = (lo + hi) // 2
        if x < a[mid]:
            hi = mid
        else:
            lo = mid + 1
    return lo


def uleb(d, p):
    v = sh = 0
    while True:
        b = d[p]
        p += 1
        v |= (b & 0x7F) << sh
        sh += 7
        if not b & 0x80:
            return v, p


def sleb(d, p):
    v = sh = 0
    while True:
        b = d[p]
        p += 1
        v |= (b & 0x7F) << sh
        sh += 7
        if not b & 0x80:
            if b & 0x40:
                v -= 1 << sh
            return v, p


# ============================================================ binds (src/tools/ios_prep.py)
def local_or_ext(m, idx, addr, addend, lazy):
    """src/tools/ios_prep.py:local_or_ext -- weak/coalesced symbols defined here become a
    bind with an empty name whose addend is the absolute address (loader writes addend+slide)."""
    name, typ, sect, desc, val = m.syms[idx]
    if not typ & N_STAB and (typ & N_TYPE) == N_SECT:
        return (addr, (val | (1 if desc & N_ARM_THUMB_DEF else 0)) + addend, lazy, '')
    return (addr, addend, lazy, name)


def classic_binds(m):
    """src/tools/ios_prep.py:classic_binds -- imports via the indirect symbol table and
    external relocations.  Returns (binds, exact_rebases)."""
    binds, rebases = [], set()
    d = m.d if hasattr(m, 'd') else m.raw
    iso = m.dysym[12]
    for s in m.sects:
        t = s['type']
        if t in (S_LAZY, S_NON_LAZY):
            for j in range(s['size'] // 4):
                idx = struct.unpack_from('<I', d, iso + (s['r1'] + j) * 4)[0]
                a = s['addr'] + j * 4
                if idx & INDIRECT_LOCAL:
                    if not idx & INDIRECT_ABS:
                        rebases.add(a)
                    continue
                if idx & INDIRECT_ABS:
                    continue
                binds.append(local_or_ext(m, idx, a, 0, t == S_LAZY))
        elif t == S_STUBS and s['r2'] in (8, 12) and s['seg'] == '__TEXT' and \
                m.u32(s['addr']) in (0xE51FF004, 0xE59FC000):
            n = s['r2']
            for j in range(s['size'] // n):
                rebases.add(s['addr'] + j * n + n - 4)
    extreloff, nextrel, locreloff, nlocrel = m.dysym[14], m.dysym[15], m.dysym[16], m.dysym[17]
    for i in range(nextrel):
        addr, info = struct.unpack_from('<iI', d, extreloff + i * 8)
        symnum, pcrel, length, ext, typ = ((info & 0xFFFFFF), (info >> 24) & 1, (info >> 25) & 3,
                                          (info >> 27) & 1, info >> 28)
        if not (ext and length == 2 and not pcrel and typ == 0):
            raise AssertionError('reloc externa rara en 0x%x' % addr)
        binds.append(local_or_ext(m, symnum, addr, m.u32(addr), False))
    for i in range(nlocrel):
        addr, info = struct.unpack_from('<II', d, locreloff + i * 8)
        rebases.add(addr & 0xFFFFFF if addr & 0x80000000 else addr)
    return binds, rebases


def dyld_info_tables(m):
    """src/tools/ios_prep.py:dyld_info_tables -- exact rebase/bind tables from LC_DYLD_INFO."""
    rb_off, rb_sz, bd_off, bd_sz, wk_off, wk_sz, lz_off, lz_sz, _e_off, _e_sz = m.dyldinfo
    segs, d = m.segs, m.raw
    rebases = []
    p, end, seg, off, typ = rb_off, rb_off + rb_sz, 0, 0, 1
    while p < end:
        b = d[p]
        p += 1
        op, imm = b & 0xF0, b & 0x0F
        if op == 0x00:
            break
        elif op == 0x10:
            typ = imm
        elif op == 0x20:
            seg = imm
            off, p = uleb(d, p)
        elif op == 0x30:
            v, p = uleb(d, p)
            off += v
        elif op == 0x40:
            off += imm * 4
        elif op == 0x50:
            for _ in range(imm):
                rebases.append(segs[seg]['vm'] + off)
                off += 4
        elif op == 0x60:
            n, p = uleb(d, p)
            for _ in range(n):
                rebases.append(segs[seg]['vm'] + off)
                off += 4
        elif op == 0x70:
            rebases.append(segs[seg]['vm'] + off)
            v, p = uleb(d, p)
            off += 4 + v
        elif op == 0x80:
            n, p = uleb(d, p)
            skip, p = uleb(d, p)
            for _ in range(n):
                rebases.append(segs[seg]['vm'] + off)
                off += 4 + skip
        else:
            raise ValueError('rebase opcode %x' % op)

    binds = []

    def run_binds(start, size, lazy):
        p, end = start, start + size
        seg = off = addend = 0
        name = ''
        while p < end:
            b = d[p]
            p += 1
            op, imm = b & 0xF0, b & 0x0F
            if op == 0x00:
                if lazy:
                    continue
                break
            elif op in (0x10, 0x30, 0x50):
                pass
            elif op == 0x20:
                _, p = uleb(d, p)
            elif op == 0x40:
                e = d.index(b'\0', p)
                name = d[p:e].decode('latin1')
                p = e + 1
            elif op == 0x60:
                addend, p = sleb(d, p)
            elif op == 0x70:
                seg = imm
                off, p = uleb(d, p)
            elif op == 0x80:
                v, p = uleb(d, p)
                off = (off + v) & 0xFFFFFFFF
            elif op == 0x90:
                binds.append((segs[seg]['vm'] + off, addend, lazy, name))
                off += 4
            elif op == 0xA0:
                binds.append((segs[seg]['vm'] + off, addend, lazy, name))
                v, p = uleb(d, p)
                off = (off + 4 + v) & 0xFFFFFFFF
            elif op == 0xB0:
                binds.append((segs[seg]['vm'] + off, addend, lazy, name))
                off += 4 + imm * 4
            elif op == 0xC0:
                n, p = uleb(d, p)
                skip, p = uleb(d, p)
                for _ in range(n):
                    binds.append((segs[seg]['vm'] + off, addend, lazy, name))
                    off += 4 + skip
            else:
                raise ValueError('bind opcode %x' % op)

    run_binds(bd_off, bd_sz, False)
    run_binds(wk_off, wk_sz, False)
    run_binds(lz_off, lz_sz, True)
    return rebases, binds


def all_binds(m):
    """classic table binds, plus dyld_info bind opcodes when present (dyld wins per slot).

    Returns (binds, exact_rebases, source) with binds sorted by slot and deduplicated.
    """
    binds, exact = classic_binds(m)
    source = ['classic']
    if m.dyldinfo and (m.dyldinfo[1] or m.dyldinfo[3] or m.dyldinfo[5] or m.dyldinfo[7]):
        rb, db = dyld_info_tables(m)
        exact |= set(rb)
        if rb:
            source.append('dyld_rebase')
        if db:
            defined = m.defined_symbols()
            remapped = 0
            fixed = []
            for a, add, lazy, name in db:
                if name in defined:  # weak/coalesced symbol defined in this image
                    fixed.append((a, defined[name] + add, lazy, ''))
                    remapped += 1
                else:
                    fixed.append((a, add, lazy, name))
            slot = {b[0]: b for b in binds}
            n_over = 0
            for b in fixed:
                if b[0] in slot:
                    n_over += 1
                slot[b[0]] = b
            binds = [slot[k] for k in sorted(slot)]
            source.append('dyld_bind(%d slots, %d local remaps, %d over classic)' % (
                len(fixed), remapped, n_over))
    binds.sort(key=lambda b: b[0])
    return binds, exact, ' + '.join(source)


def objc_walk(m, bound):
    """src/tools/ios_prep.py:objc_walk -- structural walk of ObjC 2 metadata.
    Returns (pointers, IMPs)."""
    ptrs, imps, seen = set(), set(), set()

    def P(a):
        if a in bound:
            return None
        v = m.u32(a)
        if v and m.lo <= v < m.hi:
            ptrs.add(a)
            return v
        return None

    def mlist(a):
        if not a or a in seen:
            return
        seen.add(a)
        ent = m.u32(a) & ~3
        n = m.u32(a + 4)
        for i in range(n):
            e = a + 8 + i * ent
            P(e)
            P(e + 4)
            if P(e + 8):
                imps.add(P(e + 8))

    def ivlist(a):
        if not a or a in seen:
            return
        seen.add(a)
        ent, n = m.u32(a), m.u32(a + 4)
        for i in range(n):
            e = a + 8 + i * ent
            P(e)
            P(e + 4)
            P(e + 8)

    def plist(a):
        if not a or a in seen:
            return
        seen.add(a)
        ent, n = m.u32(a), m.u32(a + 4)
        for i in range(n):
            P(a + 8 + i * ent)
            P(a + 12 + i * ent)

    def protos(a):
        if not a or a in seen:
            return
        seen.add(a)
        n = m.u32(a)
        for i in range(n):
            proto(P(a + 4 + i * 4))

    def proto(a):
        if not a or a in seen:
            return
        seen.add(a)
        P(a)
        P(a + 4)
        protos(P(a + 8))
        for k in (12, 16, 20, 24):
            mlist(P(a + k))
        plist(P(a + 28))

    def ro(a):
        if not a or a in seen:
            return
        seen.add(a)
        P(a + 12)
        P(a + 16)
        mlist(P(a + 20))
        protos(P(a + 24))
        ivlist(P(a + 28))
        P(a + 32)
        plist(P(a + 36))

    def cls(a):
        if not a or a in seen:
            return
        seen.add(a)
        isa = P(a)
        sup = P(a + 4)
        P(a + 8)
        P(a + 12)
        ro(P(a + 16) and (m.u32(a + 16) & ~3))
        if isa:
            cls(isa)
        if sup:
            cls(sup)

    for name in ('__objc_classlist', '__objc_nlclslist'):
        s = m.sect(name)
        if s:
            for i in range(s['size'] // 4):
                cls(P(s['addr'] + i * 4))
    for name in ('__objc_catlist', '__objc_nlcatlist'):
        s = m.sect(name)
        if s:
            for i in range(s['size'] // 4):
                c = P(s['addr'] + i * 4)
                if c and c not in seen:
                    seen.add(c)
                    P(c)
                    P(c + 4)
                    mlist(P(c + 8))
                    mlist(P(c + 12))
                    protos(P(c + 16))
                    plist(P(c + 20))
    for name in ('__objc_protolist', '__objc_selrefs', '__objc_classrefs', '__objc_superrefs',
                 '__objc_protorefs'):
        s = m.sect(name)
        if s:
            for i in range(s['size'] // 4):
                v = P(s['addr'] + i * 4)
                if name == '__objc_protolist':
                    proto(v)
    s = m.sect('__cfstring')
    if s:
        for i in range(s['size'] // 16):
            P(s['addr'] + i * 16 + 8)
    for name in ('__mod_init_func', '__mod_term_func'):
        s = m.sect(name)
        if s:
            for i in range(s['size'] // 4):
                v = P(s['addr'] + i * 4)
                if v:
                    imps.add(v)
    return ptrs, imps


def objc_class_names(m):
    out = []
    s = m.sect('__objc_classlist')
    if not s:
        return out
    for i in range(s['size'] // 4):
        c = m.u32(s['addr'] + i * 4)
        if not c:
            continue
        ro = m.u32(c + 16) & ~3
        nm = m.u32(ro + 16) if ro else 0
        out.append(m.cstr(nm) if nm else '?')
    return out


# ===================================================================================== census
def isa_census(m):
    """Instruction census over __TEXT,__text (4-byte-aligned words, ARM mode).

    The binaries contain no Thumb code at all (0 of N __text symbols carry
    N_ARM_THUMB_DEF and none has an odd n_value), so every word is an ARM instruction
    boundary or a literal-pool/data word.  Masks are tight so that literal pools do not
    dominate: the armv6 slices act as the control (0 words in the cond=1111 NEON space).
    """
    t = m.sect('__text')
    n = t['size'] // 4
    words = struct.unpack_from('<%dI' % n, m.raw, t['off'])
    c = Counter()
    svc_imm = Counter()
    max_sub_sp = 0
    for i, w in enumerate(words):
        cond = w >> 28
        # ---- VFP (coprocessor 10/11), cond != 1111
        if cond != 0xF and (w & 0x0F000E00) == 0x0D000A00:
            c['vfp_load_store'] += 1                     # vldr/vstr/vpush/vpop (ldc/stc p10/p11)
        elif cond != 0xF and (w & 0x0F000E10) == 0x0E000A00:
            c['vfp_data_proc'] += 1                      # vadd/vmul/vmla/vmov/... (cdp p10/p11)
        elif cond != 0xF and (w & 0x0F000E10) == 0x0E000A10:
            c['vfp_mcr_mrc'] += 1                        # vmrs/vmsr (mcr/mrc p10/p11)
        # ---- ARMv7/NEON space: cond == 1111 (does not exist in ARMv6)
        if cond == 0xF:
            c['cond_1111_words'] += 1
            b = (w >> 25) & 7
            c['cond_1111_bits27_25_%d' % b] += 1
            if b == 1:
                c['neon_data_proc'] += 1                 # 0xF2/0xF3: Advanced SIMD data processing
            elif b == 2:
                c['neon_load_store'] += 1                # 0xF4: Advanced SIMD element/structure ld/st
        # ---- system instructions
        if (w & 0x0F000F00) == 0x0E000F00 and (w & 0x10):
            c['cp15_mcr_mrc'] += 1                       # mcr/mrc p15 (here: DMB, c7/c10/5)
        if (w & 0x0FF00FFF) in (0x01900F9F, 0x01800F9F, 0x01A00F9F, 0x01C00F9F):
            c['ldrex_strex'] += 1
        if (w & 0x0FB00FF0) == 0x01000090:
            c['swp'] += 1                                # legacy SWP/SWPB (not in ARMv8)
        if (w & 0x0FBF0FFF) == 0x010F0000:
            c['mrs'] += 1
        if (w & 0x0FBFF000) == 0x0129F000:
            c['msr_cpsr'] += 1
        if (w & 0x0FF000F0) == 0x01200070:
            c['bkpt'] += 1
        if (w >> 24) == 0xEF:                            # SVC (formerly SWI), cond=1110
            c['svc'] += 1
            svc_imm[w & 0xFFFFFF] += 1
        # ---- stack frames
        if (w & 0x0FEFF000) == 0x024DD000:          # sub sp, sp, #imm
            c['sub_sp_imm'] += 1
            max_sub_sp = max(max_sub_sp, w & 0xFFF)
        if (w & 0x0FEFF010) == 0x004DD000:          # sub sp, sp, rX (dynamic alloca / VLA)
            c['sub_sp_reg'] += 1
    # VFP short-vector (FPSCR.LEN) blocks: orr rX,rY,#0x30000 then vmsr fpscr
    # (same 2-instruction signature as src/source/macho.c:patch_vfp_vectors)
    blocks = 0
    for i in range(1, n):
        if (words[i - 1] & 0x0FE00FFF) == 0x03800803 and (words[i] & 0x0FFF0FFF) == 0x0EE10A10:
            blocks += 1
    # ARM vs Thumb entry points in the symbol table
    arm = thumb = 0
    for name, typ, sect, desc, val in m.syms:
        if (typ & N_TYPE) == N_SECT and (typ & N_STAB) == 0 and 1 <= sect <= len(m.sects) \
                and m.sects[sect - 1]['name'] == '__text':
            if desc & N_ARM_THUMB_DEF or val & 1:
                thumb += 1
            else:
                arm += 1
    c['thumb2_insns'] = 0  # no Thumb code exists -> no Thumb-2 encoding can be executed
    for k in ('vfp_load_store', 'vfp_data_proc', 'vfp_mcr_mrc', 'cond_1111_words', 'cond_1111_bits27_25_0',
              'cond_1111_bits27_25_1', 'cond_1111_bits27_25_2', 'cond_1111_bits27_25_3',
              'cond_1111_bits27_25_4', 'cond_1111_bits27_25_5', 'cond_1111_bits27_25_6',
              'cond_1111_bits27_25_7', 'neon_data_proc', 'neon_load_store', 'cp15_mcr_mrc',
              'ldrex_strex', 'swp', 'mrs', 'msr_cpsr', 'bkpt', 'svc', 'sub_sp_imm', 'sub_sp_reg'):
        c.setdefault(k, 0)
    return {
        'text_words': n,
        'text_addr': t['addr'],
        'text_size': t['size'],
        'text_syms_arm': arm,
        'text_syms_thumb': thumb,
        'thumb2_insns': 0,
        'vfp_total': c['vfp_load_store'] + c['vfp_data_proc'] + c['vfp_mcr_mrc'],
        'vfp_vector_blocks': blocks,
        'max_sub_sp_imm': max_sub_sp,
        'svc_immediates': {'0x%X' % k: v for k, v in svc_imm.most_common(8)},
        **{k: v for k, v in sorted(c.items())},
    }


def string_starts(m):
    """First byte of every NUL-terminated string in the string sections (ios_prep.py:cstarts)."""
    out = set()
    for s in m.sects:
        if s['name'] in ('__cstring', '__ustring', '__objc_methname', '__objc_classname', '__objc_methtype'):
            prev, fo = True, s['off']
            for k in range(s['size']):
                if prev:
                    out.add(s['addr'] + k)
                prev = m.raw[fo + k] == 0
    return out


def code_literal_risk(m):
    """Quantify the words inside __text that the macho_prep scan deliberately ignores.

    For every ARM single-register pc-relative load we compute its literal address; if that
    literal holds a value inside the image it would need rebasing *if* it were an absolute
    address.  This is the set ios_prep.py's capstone CodeScan reasons about.  To tell
    absolute pointers from position-independent offsets we also look for the PIC idiom
    `add rD, pc, rS` (or `add rD, rS, pc`) within the next 48 instructions, where rS is the
    register the literal was loaded into: those literals are code-relative offsets.

    Returns (stats, candidates) where candidates are literal *slots* holding a value that is
    a __text function start or a string start and that is never used with the PIC add idiom:
    the high-confidence subset of the absolute pointers ios_prep.py's scan recovers.
    """
    t = m.sect('__text')
    n = t['size'] // 4
    words = struct.unpack_from('<%dI' % n, m.raw, t['off'])
    text0, text1 = t['addr'], t['addr'] + t['size']
    literals, loads, pc_jumps = set(), [], 0
    for i, w in enumerate(words):
        cond = w >> 28
        if cond == 0xF:                       # NEON space: not an ARM ldr
            continue
        if (w & 0x0E000000) != 0x04000000:    # bits 27-26 must be 01 (single data transfer)
            continue
        if (w & 0x03000000) != 0x01000000:    # bit25=0 (immediate offset), P=1 (pre-indexed)
            continue
        if (w & 0x000F0000) != 0x000F0000:    # Rn = pc
            continue
        u = (w >> 23) & 1
        imm12 = w & 0xFFF
        pc = text0 + i * 4
        a = ((pc + 8) & ~3) + (imm12 if u else -imm12)
        if not (text0 <= a < text1):
            continue
        rd = (w >> 12) & 0xF
        if rd == 0xF and (w >> 20) & 1:      # `ldr pc, [pc, #imm]`: the literal is an address
            if m.lo <= m.u32(a) < m.hi:
                pc_jumps += 1
            continue
        literals.add(a)
        loads.append((i, rd))
    pcrel = 0
    pic_lits = set()
    for i, rd in loads:
        # 48 instructions: Iron Man 2 loads the PIC offset up to ~31 instructions before its
        # `add rX, pc, rX` (same window as ios_prep.py:CodeScan._classify_use).
        for j in range(i + 1, min(i + 49, n)):
            w = words[j]
            if (w & 0x0FE00000) != 0x00800000:            # data-processing register, ADD
                continue
            if ((w >> 21) & 0xF) != 0x4:
                continue
            rn, rm = (w >> 16) & 0xF, w & 0xF
            if (rn == 15 and rm == rd) or (rm == 15 and rn == rd):
                pcrel += 1
                pic_lits.add(loads_lit_addr(t, i, words))
                break
    # high-confidence absolute literal pointers
    funcs, strs = set(), string_starts(m)
    for name, typ, sect, desc, val in m.syms:
        if (typ & N_TYPE) == N_SECT and not typ & N_STAB and 1 <= sect <= len(m.sects) \
                and m.sects[sect - 1]['name'] == '__text':
            funcs.add(val & ~1)
    cands = []
    for a in sorted(literals):
        if a in pic_lits:
            continue
        v = m.u32(a)
        if not (m.lo <= v < m.hi):
            continue
        tgt = v & ~1
        if tgt in funcs and is_arm_prologue(m, tgt):
            cands.append(a)
        elif v in strs or tgt in strs:
            cands.append(a)
    in_image = sum(1 for a in literals if m.lo <= m.u32(a) < m.hi)
    ex = [['0x%X' % a, '0x%X' % m.u32(a)] for a in sorted(literals) if m.lo <= m.u32(a) < m.hi][:8]
    return {
        'pc_relative_loads_in_text': len(loads),
        'pc_relative_literals_in_text': len(literals),
        'literals_holding_in_image_value': in_image,
        'literals_used_as_pic_offset(add_rd_pc_rs)': pcrel,
        'ldr_pc_literal_absolute': pc_jumps,
        'absolute_pointer_candidates': len(cands),
        'absolute_pointer_candidate_addrs': ['0x%X' % a for a in cands],
        'examples': ex,
    }


def loads_lit_addr(t, i, words):
    w = words[i]
    u = (w >> 23) & 1
    pc = t['addr'] + i * 4
    a = ((pc + 8) & ~3) + ((w & 0xFFF) if u else -(w & 0xFFF))
    return a


def is_arm_prologue(m, v):
    """ARM function prologue heuristic of ios_prep.py:CodeScan.prologue (no disassembler)."""
    t = m.sect('__text')
    if v & 3 or not (t['addr'] <= v < t['addr'] + t['size']):
        return False
    w = m.u32(v)
    return (w & 0xFFFF4000) == 0xE92D4000 or w == 0xE1A0C00D or (w & 0xFFFFF000) == 0xE52DE000


# ============================================================================== bundle access
SKIP_DIRS = ('_CodeSignature', 'SC_Info', '__MACOSX')
SKIP_FILES = ('CodeResources', 'iTunesMetadata.plist', 'embedded.mobileprovision',
              '.DS_Store', 'Info copy.plist')


class FsBundle:
    def __init__(self, root):
        self.root = root
        self.is_zip = False

    def members(self):
        for dirpath, dirnames, filenames in os.walk(self.root):
            dirnames[:] = sorted(d for d in dirnames if d not in SKIP_DIRS)
            for f in sorted(filenames):
                full = os.path.join(dirpath, f)
                rel = os.path.relpath(full, self.root).replace(os.sep, '/')
                yield rel, os.path.getsize(full)

    def read(self, rel):
        with open(os.path.join(self.root, *rel.split('/')), 'rb') as f:
            return f.read()

    def open(self, rel):
        return open(os.path.join(self.root, *rel.split('/')), 'rb')


class ZipBundle:
    def __init__(self, zf, prefix):
        self.zf = zf
        self.prefix = prefix
        self.is_zip = True

    def members(self):
        for info in self.zf.infolist():
            if info.is_dir() or not info.filename.startswith(self.prefix):
                continue
            rel = info.filename[len(self.prefix):]
            if not rel:
                continue
            yield rel, info.file_size

    def read(self, rel):
        return self.zf.read(self.prefix + rel)

    def open(self, rel):
        return self.zf.open(self.prefix + rel)


def skipped(rel, keep_sc_info=False):
    parts = rel.split('/')
    if any(p in SKIP_DIRS and not (keep_sc_info and p == 'SC_Info') for p in parts[:-1]):
        return True
    if parts[0] in SKIP_DIRS and not (keep_sc_info and parts[0] == 'SC_Info'):
        return True
    name = parts[-1]
    if name in SKIP_FILES or name.startswith('._'):
        return True
    return False


def bundle_version(bundle, exe_name='IronMan2'):
    """CFBundleShortVersionString from Info.plist (binary or XML plist), else None."""
    for plist in ('Info.plist',):
        try:
            data = bundle.read(plist)
        except Exception:
            continue
        try:
            txt = data.decode('utf-8', 'ignore')
            m = re.search(r'<key>CFBundleShortVersionString</key>\s*<string>([^<]+)</string>', txt)
            if m:
                return m.group(1).strip()
        except Exception:
            pass
        try:
            pl = parse_bplist(data)
            for k in ('CFBundleShortVersionString', 'CFBundleVersion'):
                if isinstance(pl.get(k), str):
                    return pl[k].strip()
        except Exception:
            pass
    return None


# --- minimal binary plist (bplist00) reader: plistlib is unusable on this host's python
def parse_bplist(d):
    if d[:8] != b'bplist00':
        raise ValueError('not bplist')
    off_size, ref_size = d[-26], d[-25]
    num_objects, top, table_off = struct.unpack_from('>QQQ', d, len(d) - 24)

    def offset_of(i):
        return int.from_bytes(d[table_off + i * off_size:table_off + (i + 1) * off_size], 'big')

    def read_int(p, n):
        return int.from_bytes(d[p:p + n], 'big')

    def obj(i, depth=0):
        if depth > 32:
            return None
        p = offset_of(i)
        marker = d[p]
        typ, count = marker >> 4, marker & 0xF
        p += 1
        if count == 0xF and typ not in (0x0,):
            cnt_marker = d[p]
            n = 1 << (cnt_marker & 0xF)
            count = read_int(p + 1, n)
            p += 1 + n
        if typ == 0x0:
            return {0x00: None, 0x08: False, 0x09: True}.get(count)
        if typ == 0x1:
            n = 1 << count
            return read_int(p, n) - (1 << (8 * n) if read_int(p, n) >> (8 * n - 1) else 0)
        if typ == 0x2:
            return struct.unpack('>f', d[p:p + 4])[0] if count == 2 else struct.unpack('>d', d[p:p + 8])[0]
        if typ == 0x3:
            return struct.unpack('>d', d[p:p + 8])[0]
        if typ == 0x4:
            return d[p:p + count]
        if typ == 0x5:
            return d[p:p + count].decode('latin1')
        if typ == 0x6:
            return d[p:p + 2 * count].decode('utf-16-be', 'replace')
        if typ == 0x8:
            return read_int(p, count + 1)
        if typ == 0xA:
            return [obj(read_int(p + k * ref_size, ref_size), depth + 1) for k in range(count)]
        if typ == 0xD:
            out = {}
            for k in range(count):
                key = obj(read_int(p + k * ref_size, ref_size), depth + 1)
                val = obj(read_int(p + (count + k) * ref_size, ref_size), depth + 1)
                out[key] = val
            return out
        raise ValueError('bplist marker 0x%02x' % marker)

    return obj(top)


# ============================================================================ staging helpers
def sha256(b):
    return hashlib.sha256(b).hexdigest()


def write_rebase(path, words):
    with open(path, 'wb') as f:
        f.write(struct.pack('<2I', 0x31534252, len(words)))
        if words:
            f.write(struct.pack('<%dI' % len(words), *words))


def write_binds(path, binds):
    with open(path, 'wb') as f:
        f.write(struct.pack('<2I', 0x31444E42, len(binds)))
        for a, add, lazy, name in binds:
            f.write(struct.pack('<IIB', a, add & 0xFFFFFFFF, 1 if lazy else 0))
            f.write(name.encode('latin1') + b'\0')


def verify_rebase(path, m, lo, hi):
    with open(path, 'rb') as f:
        d = f.read()
    magic, count = struct.unpack_from('<2I', d, 0)
    assert magic == 0x31534252, 'rebase.bin magic'
    assert len(d) == 8 + 4 * count, 'rebase.bin length'
    words = struct.unpack_from('<%dI' % count, d, 8) if count else ()
    assert list(words) == sorted(set(words)), 'rebase.bin no está ordenado/único'
    bad = [w for w in words if not (lo <= w < hi) or w & 3]
    assert not bad, 'rebase.bin: %d palabras fuera de imagen/desalineadas (0x%X)' % (len(bad), bad[0])
    return count


def verify_binds(path, lo, hi):
    with open(path, 'rb') as f:
        d = f.read()
    magic, count = struct.unpack_from('<2I', d, 0)
    assert magic == 0x31444E42, 'binds.bin magic'
    p, names, lazy = 8, Counter(), 0
    for _ in range(count):
        vm, add = struct.unpack_from('<II', d, p)
        lz = d[p + 8]
        e = d.index(b'\0', p + 9)
        name = d[p + 9:e].decode('latin1')
        assert lo <= vm < hi, 'binds.bin: slot fuera de imagen 0x%X' % vm
        p = e + 1
        if name:
            names[name] += 1
        else:
            lazy += 1
    assert p == len(d), 'binds.bin: %d bytes sobrantes' % (len(d) - p)
    return count, names


def stage_app(bundle, dst, exe_name, thin, keep_sc_info, skip_self=True):
    """Copy the bundle to dst, writing `thin` as the executable instead of the fat one."""
    files = bytes_ = skipped_n = 0
    exe_written = False
    for rel, size in bundle.members():
        if skipped(rel, keep_sc_info):
            skipped_n += 1
            continue
        out = os.path.join(dst, *rel.split('/'))
        os.makedirs(os.path.dirname(out), exist_ok=True)
        if skip_self and rel == exe_name:
            with open(out, 'wb') as f:
                f.write(thin)
            exe_written = True
            files += 1
            bytes_ += len(thin)
            continue
        with bundle.open(rel) as src, open(out, 'wb') as f:
            shutil.copyfileobj(src, f, 1 << 20)
        files += 1
        bytes_ += size
    if not exe_written and skip_self:
        with open(os.path.join(dst, exe_name), 'wb') as f:
            f.write(thin)
        files += 1
        bytes_ += len(thin)
    return files, bytes_, skipped_n


# ======================================================================================== main
def find_app_in_zip(zf):
    names = [i.filename for i in zf.infolist()]
    cands = sorted({n.split('/')[1] for n in names
                    if n.startswith('Payload/') and len(n.split('/')) > 2 and n.split('/')[1].endswith('.app')})
    if not cands:
        raise SystemExit('no encuentro Payload/*.app en el IPA')
    prefix = 'Payload/%s/' % cands[0]
    return prefix


def version_from_name(path):
    m = re.search(r'(\d+\.\d+(?:\.\d+)?)', os.path.basename(path))
    return m.group(1) if m else None


def fmt_flags(flags):
    names = [('MH_NOUNDEFS', 0x1), ('MH_DYLDLINK', 0x4), ('MH_TWOLEVEL', 0x80), ('MH_SPLIT_SEGS', 0x20),
             ('MH_PREBOUND', 0x10), ('MH_NONLAZY', 0x10000), ('MH_BINDS_TO_WEAK', 0x8000),
             ('MH_ALLOW_STACK_EXECUTION', 0x20000), ('MH_PIE', 0x200000)]
    return [n for n, b in names if flags & b]


def slice_report(m, rebase_words, bind_list, exact, source):
    by_sec_r = Counter()
    for w in rebase_words:
        s = m.section_of(w)
        by_sec_r['%s.%s' % (s['seg'], s['name']) if s else '?'] += 1
    by_sec_b = Counter()
    for a, _add, _lazy, _n in bind_list:
        s = m.section_of(a)
        by_sec_b['%s.%s' % (s['seg'], s['name']) if s else '?'] += 1
    names = Counter(b[3] for b in bind_list if b[3])
    return {
        'rebase_by_section': dict(sorted(by_sec_r.items(), key=lambda kv: -kv[1])),
        'binds_by_section': dict(sorted(by_sec_b.items(), key=lambda kv: -kv[1])),
        'unique_imports': len(names),
        'import_slots': sum(names.values()),
        'local_bind_slots': sum(1 for b in bind_list if not b[3]),
        'lazy_bind_slots': sum(1 for b in bind_list if b[2]),
        'exact_rebases_from_tables': len(exact),
        'binds_source': source,
    }


def main(argv=None):
    ap = argparse.ArgumentParser(
        description='Stage an Iron Man 2 iOS build for the NX (armv6) port: thin slice + rebase.bin + binds.bin.',
        formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument('--ipa', help='path to the .ipa (zip)')
    src.add_argument('--app', help='path to an extracted Payload/IronMan2.app directory')
    ap.add_argument('--out', required=True, help='staging directory, e.g. nx/data/103')
    ap.add_argument('--arch', default='auto', choices=('auto', 'armv6', 'armv7'),
                    help='slice to select (default: armv6 when present)')
    ap.add_argument('--version', default=None, help='version label (default: Info.plist / file name)')
    ap.add_argument('--no-game-app', action='store_true',
                    help='do not copy the .app bundle (kept only the thin exe + tables)')
    ap.add_argument('--keep-sc-info', action='store_true', help='copy SC_Info (DRM) too')
    ap.add_argument('--census', metavar='JSON', help='write the instruction census (all ARM slices)')
    ap.add_argument('--compare', metavar='JSON',
                    help='previous census.json/slice_info.json -> write an import diff')
    ap.add_argument('--diff-out', metavar='FILE', help='import diff output (with --compare)')
    ap.add_argument('--force', action='store_true', help='overwrite a non-empty --out')
    ap.add_argument('--extra-code-literals', action='store_true',
                    help='also rebase the high-confidence absolute pointers found in __text literal '
                         'pools (function/string addresses never used with the PIC add idiom)')
    args = ap.parse_args(argv)

    out = os.path.abspath(args.out)
    if os.path.isdir(out) and os.listdir(out) and not args.force:
        raise SystemExit('%s no está vacío (usá --force para sobreescribir)' % out)
    os.makedirs(out, exist_ok=True)

    zipf = None
    if args.ipa:
        zipf = zipfile.ZipFile(args.ipa)
        prefix = find_app_in_zip(zipf)
        bundle = ZipBundle(zipf, prefix)
        app_label = prefix.rstrip('/')
    else:
        bundle = FsBundle(args.app)
        app_label = os.path.abspath(args.app)

    exe_name = 'IronMan2'
    raw = bundle.read(exe_name)
    fat = raw[:4] == FAT_MAGIC_BE
    slices = []
    if fat:
        n = struct.unpack_from('>I', raw, 4)[0]
        for i in range(n):
            cpu, sub, off, size, align = struct.unpack_from('>5I', raw, 8 + i * 20)
            slices.append(dict(index=i, cputype=cpu, cpusubtype=sub,
                               arch=ARM_SUBTYPES.get(sub, 'arm?%d' % sub),
                               offset=off, size=size, align=align))
    else:
        slices.append(dict(index=0, cputype=struct.unpack_from('<I', raw, 4)[0],
                           cpusubtype=struct.unpack_from('<I', raw, 8)[0],
                           arch=ARM_SUBTYPES.get(struct.unpack_from('<I', raw, 8)[0], 'arm?'),
                           offset=0, size=len(raw), align=0))

    arm = [s for s in slices if s['cputype'] == CPU_TYPE_ARM]
    if not arm:
        raise SystemExit('el binario no trae ningún slice ARM: %s' % slices)
    want = args.arch
    pick = None
    if want == 'auto':
        pick = next((s for s in arm if s['cpusubtype'] == 6), arm[0])   # armv6 preferred
    else:
        pick = next((s for s in arm if s['arch'] == want), None)
    if pick is None:
        raise SystemExit('no hay slice %s (hay: %s)' % (want, [s['arch'] for s in arm]))
    thin = raw[pick['offset']:pick['offset'] + pick['size']]
    m = MachO(thin, '%s[%s]' % (app_label, pick['arch']))

    version = args.version or bundle_version(bundle) or version_from_name(
        args.ipa or args.app) or 'unknown'

    # ---- rebase: macho_prep.py scan, plus the exact tables (nl_symbol_ptr locals, stubs,
    #      external relocs, dyld rebase opcodes if any) plus the structural ObjC/cfstring
    #      pointers of ios_prep.py:objc_walk (`exact |= optr`).  The ObjC term matters for
    #      1.0.5: its __objc_methname/__objc_classname/__objc_methtype are 1-byte aligned, so
    #      method-name pointers are unaligned and macho_prep.py's `v & 3` rule drops them.
    prep_words, prep_stats, prep_rejected, prep_dropped = rebase_macho_prep(m)
    binds, exact, bind_source = all_binds(m)
    objc_ptrs, objc_imps = objc_walk(m, {b[0] for b in binds})
    code_lits = code_literal_risk(m)
    base = set(prep_words) | exact
    added_objc = objc_ptrs - base
    extra_lit = set()
    if args.extra_code_literals:
        extra_lit = {int(a, 16) for a in code_lits['absolute_pointer_candidate_addrs']} - base
    rebase_words = sorted(base | objc_ptrs | extra_lit)
    for w in rebase_words:
        if not (m.lo <= w < m.hi):
            raise SystemExit('palabra de rebase fuera de la imagen: 0x%X' % w)
        if w & 3:
            raise SystemExit('palabra de rebase desalineada: 0x%X' % w)

    # ---- write the thin executable + tables
    exe_out = os.path.join(out, exe_name)
    with open(exe_out, 'wb') as f:
        f.write(thin)
    write_rebase(os.path.join(out, 'rebase.bin'), rebase_words)
    write_binds(os.path.join(out, 'binds.bin'), binds)
    n_rb = verify_rebase(os.path.join(out, 'rebase.bin'), m, m.lo, m.hi)
    n_bd, bind_names = verify_binds(os.path.join(out, 'binds.bin'), m.lo, m.hi)
    assert n_rb == len(rebase_words) and n_bd == len(binds)

    # ---- structural facts
    cen_sel = isa_census(m)
    rep = slice_report(m, rebase_words, binds, exact, bind_source)
    objc_names = objc_class_names(m)
    missing = sorted(objc_ptrs - set(rebase_words))
    mod_init = m.sect('__mod_init_func')
    zero_fill = {s['name']: s['vm'] + s['vs'] - (s['vm'] + s['fs'])
                 for s in m.segs if s['name'] not in ('__PAGEZERO', '__LINKEDIT')}
    gaps = {}
    order = [s for s in m.segs if s['name'] not in ('__PAGEZERO', '__LINKEDIT')]
    for i in range(1, len(order)):
        gap = order[i]['vm'] - (order[i - 1]['vm'] + order[i - 1]['vs'])
        gaps['%s+%s' % (order[i - 1]['name'], order[i]['name'])] = gap
    tls_sects = [s['name'] for s in m.sects if 'thread' in s['name'] or s['name'] == '__thread_vars']
    tls_lc = [hex(c) for c, sz, o in m.lc_commands if c in (0x23, 0x80000033)]

    info = {
        'generated_by': 'nx/tools/nx_slice.py',
        'generated_utc': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'),
        'source': {
            'ipa': os.path.abspath(args.ipa) if args.ipa else None,
            'app': app_label,
            'version': version,
            'executable': exe_name,
            'fat': fat,
            'slices': slices,
        },
        'arch': {
            'name': pick['arch'],
            'cputype': pick['cputype'],
            'cpusubtype': pick['cpusubtype'],
            'slice_offset': pick['offset'],
            'slice_size': pick['size'],
            'selected_index': pick['index'],
        },
        'mach_header': {
            'magic': '0x%08X' % m.magic,
            'filetype': m.filetype,
            'ncmds': m.ncmds,
            'sizeofcmds': m.sizeofcmds,
            'flags': '0x%X' % m.flags,
            'flags_decoded': fmt_flags(m.flags),
            'pie': bool(m.flags & MH_PIE),
        },
        'entry': {
            'kind': m.entry_kind,
            'pc': m.entry if m.entry is not None else (m.text_seg['vm'] + m.lc_main if m.lc_main is not None else None),
            'lc_main_entryoff': m.lc_main,
        },
        'platform': {
            'lc_version_min_iphoneos': ('0x%X' % m.vermin[0]) if m.vermin else None,
            'lc_version_min_iphoneos_sdk': ('0x%X' % m.vermin[1]) if m.vermin else None,
            'lc_build_version': m.build_version,
            'lc_uuid': m.uuid,
            'dylibs': m.dylibs,
        },
        'encryption': {
            'lc_encryption_info': m.crypt,
            'cryptid': m.crypt[2] if m.crypt else None,
        },
        'image': {'lo': m.lo, 'hi': m.hi, 'size': m.hi - m.lo},
        'segments': [dict(name=s['name'], vmaddr=s['vm'], vmsize=s['vs'], fileoff=s['fo'],
                          filesize=s['fs'], initprot=s['initprot'], maxprot=s['maxprot'],
                          nsects=s['nsects'],
                          zero_fill=s['vm'] + s['vs'] - (s['vm'] + s['fs'])) for s in m.segs],
        'segment_gaps': gaps,
        'zero_fill': zero_fill,
        'sections': [dict(seg=s['seg'], name=s['name'], addr=s['addr'], size=s['size'],
                          offset=s['off'], flags=s['flags'], type=s['type'],
                          reserved1=s['r1'], reserved2=s['r2']) for s in m.sects],
        'tls': {'sections': tls_sects, 'load_commands': tls_lc},
        'mod_init_func': mod_init['size'] // 4 if mod_init else 0,
        'function_starts': len(m.func_starts) if m.func_starts else 0,
        'symtab': {'nsyms': len(m.syms),
                   'text_arm': cen_sel['text_syms_arm'],
                   'text_thumb': cen_sel['text_syms_thumb']},
        'rebase': {'count': len(rebase_words), 'by_section': rep['rebase_by_section'],
                   'algorithm': 'macho_prep.py scan | exact tables | objc_walk structural ptrs',
                   'words': len(rebase_words),
                   'macho_prep_only': len(prep_words),
                   'structural_objc_added': len(added_objc),
                   'extra_code_literals_added': len(extra_lit)},
        'binds': {'count': len(binds), 'unique_imports': rep['unique_imports'],
                  'import_slots': rep['import_slots'], 'local_bind_slots': rep['local_bind_slots'],
                  'lazy_bind_slots': rep['lazy_bind_slots'], 'by_section': rep['binds_by_section'],
                  'source': bind_source, 'exact_rebases_from_tables': rep['exact_rebases_from_tables']},
        'objc': {'classes': len(objc_names), 'names': objc_names,
                 'structural_pointers': len(objc_ptrs),
                 'structural_pointers_added_to_rebase': len(added_objc),
                 'structural_pointers_missing_from_rebase': len(missing),
                 'missing_examples': ['0x%X' % a for a in missing[:8]],
                 'imps': len(objc_imps)},
        'imports': sorted(bind_names),
        'code_literals': {k: v for k, v in code_lits.items()
                          if k not in ('absolute_pointer_candidate_addrs', 'examples')},
        'artifacts': {
            'exe': exe_name, 'exe_size': len(thin), 'exe_sha256': sha256(thin),
            'rebase_bin': 'rebase.bin', 'binds_bin': 'binds.bin',
        },
        'game_app': {
            'path': 'game_app/' if not args.no_game_app else None,
            'present': False,
            'note': None,
        },
        'notes': [
            'thin %s slice %s: offset 0x%X size %d bytes' % (
                'extracted from FAT' if fat else 'already thin', pick['arch'], pick['offset'], pick['size']),
            'rebase.bin: %d words; binds.bin: %d slots / %d external symbols (%s)' % (
                len(rebase_words), len(binds), rep['unique_imports'], bind_source),
        ],
    }

    # ---- bundle staging
    if args.no_game_app:
        info['game_app']['note'] = ('not copied: generated on demand (run nx_slice.py without '
                                   '--no-game-app, or copy the .app next to the executable)')
    else:
        gdir = os.path.join(out, 'game_app')
        os.makedirs(gdir, exist_ok=True)
        files, nbytes, skipped_n = stage_app(bundle, gdir, exe_name, thin, args.keep_sc_info)
        info['game_app'].update(present=True, files=files, bytes=nbytes, skipped=skipped_n,
                                note='full copy of %s (executable replaced by the thin armv6 slice)' % app_label)

    # ---- census (all ARM slices, so 1.0.5 also reports its armv7 slice)
    if args.census:
        census = {'generated_by': 'nx/tools/nx_slice.py', 'version': version,
                  'source': info['source']['ipa'] or app_label, 'slices': {}}
        for s in arm:
            raw_slice = raw[s['offset']:s['offset'] + s['size']]
            mm = MachO(raw_slice, '%s[%s]' % (app_label, s['arch']))
            cen = isa_census(mm)
            cen['code_literals'] = code_literal_risk(mm)
            cen['mach_header'] = {'magic': '0x%08X' % mm.magic, 'ncmds': mm.ncmds,
                                  'sizeofcmds': mm.sizeofcmds, 'flags': '0x%X' % mm.flags,
                                  'pie': bool(mm.flags & MH_PIE)}
            cen['entry'] = {'kind': mm.entry_kind, 'pc': mm.entry, 'lc_main': mm.lc_main}
            cen['platform'] = {'lc_version_min_iphoneos': ('0x%X' % mm.vermin[0]) if mm.vermin else None,
                               'lc_version_min_iphoneos_sdk': ('0x%X' % mm.vermin[1]) if mm.vermin else None,
                               'lc_build_version': mm.build_version, 'lc_uuid': mm.uuid}
            cen['segments'] = [dict(name=x['name'], vmaddr=x['vm'], vmsize=x['vs'], fileoff=x['fo'],
                                    filesize=x['fs'], initprot=x['initprot']) for x in mm.segs]
            cen['dyld_info'] = mm.dyldinfo
            cen['encryption_cryptid'] = mm.crypt[2] if mm.crypt else None
            cen['function_starts'] = len(mm.func_starts) if mm.func_starts else 0
            cen['objc_classes'] = len(objc_class_names(mm))
            cen['mod_init_func'] = (mm.sect('__mod_init_func') or {'size': 0})['size'] // 4
            bnds, ex, src_name = all_binds(mm)
            cen['binds'] = {'count': len(bnds), 'unique_imports': len({b[3] for b in bnds if b[3]}),
                            'source': src_name}
            cen['rebase_macho_prep'] = len(rebase_macho_prep(mm)[0])
            cen['imports'] = sorted({b[3] for b in bnds if b[3]})
            census['slices'][s['arch']] = cen
        with open(args.census, 'w', encoding='utf-8') as f:
            json.dump(census, f, indent=1, sort_keys=True)
        info['notes'].append('census: %s' % os.path.abspath(args.census))

    with open(os.path.join(out, 'slice_info.json'), 'w', encoding='utf-8') as f:
        json.dump(info, f, indent=1, sort_keys=False)

    # ---- import diff against another census/slice_info
    if args.compare:
        with open(args.compare, encoding='utf-8') as f:
            other = json.load(f)
        other_imports, other_label = None, os.path.basename(args.compare)
        if 'slices' in other:                       # census.json
            for k in ('armv6', 'armv7'):
                if k in other['slices']:
                    other_imports = other['slices'][k]['imports']
                    other_label = 'census[%s]' % k
                    break
        else:
            other_imports = other.get('imports')
        if other_imports is None:
            raise SystemExit('--compare: no encuentro la lista de imports en %s' % args.compare)
        here = set(info['imports'])
        them = set(other_imports)
        lines = ['import diff: %s (%s, %d symbols) vs %s (%s, %d symbols)' % (
            other_label, other.get('version', '?'), len(them), version, pick['arch'], len(here)), '']
        only_here = sorted(here - them)
        only_them = sorted(them - here)
        lines.append('== imported by %s (%s) but NOT by %s (%s): %d' % (
            version, pick['arch'], other.get('version', '?'), other_label, len(only_here)))
        lines += ['  ' + n for n in only_here]
        lines.append('')
        lines.append('== imported by %s (%s) but NOT by %s (%s): %d' % (
            other.get('version', '?'), other_label, version, pick['arch'], len(only_them)))
        lines += ['  ' + n for n in only_them]
        lines.append('')
        lines.append('== shared: %d' % len(here & them))
        text = '\n'.join(lines) + '\n'
        dest = args.diff_out or os.path.join(out, 'imports_diff.txt')
        with open(dest, 'w', encoding='utf-8') as f:
            f.write(text)
        print('import diff -> %s (%d only here, %d only there)' % (dest, len(only_here), len(only_them)))

    # ---- console summary
    print('=== Iron Man 2 %s  [%s]' % (version, pick['arch']))
    print('  source      : %s' % (info['source']['ipa'] or app_label))
    print('  thin slice  : %s offset 0x%X size %d -> %s (sha256 %s)' % (
        'FAT' if fat else 'thin', pick['offset'], pick['size'], exe_out, info['artifacts']['exe_sha256'][:16]))
    print('  mach header : magic %s ncmds %d flags %s pie=%s' % (
        info['mach_header']['magic'], m.ncmds, info['mach_header']['flags'], info['mach_header']['pie']))
    print('  image       : 0x%X-0x%X  entry %s 0x%X  cryptid %s' % (
        m.lo, m.hi, m.entry_kind, info['entry']['pc'], info['encryption']['cryptid']))
    print('  segments    : %s' % ', '.join('%s(0x%X+0x%X)' % (s['name'], s['vm'], s['vs']) for s in m.segs))
    print('  rebase.bin  : %d words  %s' % (len(rebase_words), rep['rebase_by_section']))
    print('  binds.bin   : %d slots  %d external symbols  %d local  %d lazy  [%s]' % (
        len(binds), rep['unique_imports'], rep['local_bind_slots'], rep['lazy_bind_slots'], bind_source))
    print('  objc        : %d classes, %d structural ptrs (%d missing from rebase)' % (
        len(objc_names), len(objc_ptrs), len(missing)))
    print('  mod_init    : %d entries   function_starts: %d' % (info['mod_init_func'], info['function_starts']))
    print('  code lits   : %d pc-rel literals, %d hold in-image values, %d PIC offsets, '
          '%d absolute candidates%s' % (
              code_lits['pc_relative_literals_in_text'], code_lits['literals_holding_in_image_value'],
              code_lits['literals_used_as_pic_offset(add_rd_pc_rs)'],
              code_lits['absolute_pointer_candidates'],
              ' (rebased)' if args.extra_code_literals else ''))
    if info['game_app']['present']:
        print('  game_app    : %d files, %.1f MiB (%d skipped)' % (
            info['game_app']['files'], info['game_app']['bytes'] / 1048576.0, info['game_app']['skipped']))
    else:
        print('  game_app    : not copied (--no-game-app)')
    if zipf:
        zipf.close()
    return 0


if __name__ == '__main__':
    sys.exit(main())
