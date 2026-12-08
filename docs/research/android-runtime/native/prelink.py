#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# prelink.py <lib.so> <out.elf> <entries.txt> [base hex]: an Android x86-64 shared object as the lifter's ELF front
# door takes one today (a fixed image, ET_EXEC, no PT_DYNAMIC), for a census of its code. What a loader would do, done
# here once: the image moved to a base, its relative relocations applied, and the relocations against its own symbols.
# Imports stay zero (the census only reads code). entries.txt gets the addresses code is known to start at: exported
# functions, .init_array, and every relocated pointer into an executable segment (vtables, tables of functions).
# A research harness (docs/research/android-runtime.md), not part of pisco build.
import struct, sys

src, dst, ents = sys.argv[1], sys.argv[2], sys.argv[3]
base = int(sys.argv[4], 16) if len(sys.argv) > 4 else 0x10000000
d = bytearray(open(src, "rb").read())
assert d[:4] == b"\x7fELF" and d[4] == 2 and struct.unpack_from("<H", d, 18)[0] == 62, "an x86-64 ELF is expected"
e_phoff, e_shoff = struct.unpack_from("<QQ", d, 32)
e_phentsize, e_phnum, e_shentsize, e_shnum = struct.unpack_from("<HHHH", d, 54)
loads, dyn = [], None
for i in range(e_phnum):
    o = e_phoff + i * e_phentsize
    p_type, p_flags, p_off, p_va, p_pa, p_fsz, p_msz, p_al = struct.unpack_from("<IIQQQQQQ", d, o)
    if p_type == 1: loads.append((p_va, p_off, p_fsz, p_msz, p_flags))
    if p_type == 2: dyn = (p_off, p_fsz)
# Android's linker puts the read-only data in the executable segment; the lifter takes an executable segment for
# code. So the new program headers are PT_LOADs only, and an executable one is cut where its sections say code is.
code = []
for i in range(e_shnum):
    o = e_shoff + i * e_shentsize
    sh_flags, sh_addr, sh_off, sh_size = struct.unpack_from("<QQQQ", d, o + 8)
    if sh_flags & 4 and sh_size:
        if code and code[-1][1] >= sh_addr - 16: code[-1][1] = sh_addr + sh_size
        else: code.append([sh_addr, sh_addr + sh_size])
pieces = []
for (v, o, fs, ms, fl) in loads:
    if not fl & 1: pieces.append((v, o, fs, ms, fl)); continue
    at = v
    for (a, b) in code:
        if a > at: pieces.append((at, o + at - v, a - at, a - at, fl & ~1))
        pieces.append((a, o + a - v, b - a, b - a, fl)); at = b
    if at < v + ms: pieces.append((at, o + at - v, max(0, v + fs - at), v + ms - at, fl & ~1))
def off(va):
    for (v, o, fs, ms, fl) in loads:
        if v <= va < v + fs: return o + (va - v)
    return None
def is_code(va): return any(v <= va < v + ms and fl & 1 for (v, o, fs, ms, fl) in loads)
tags = {}
for i in range(0, dyn[1], 16):
    t, v = struct.unpack_from("<qQ", d, dyn[0] + i)
    if t == 0: break
    tags.setdefault(t, v)
symtab = off(tags[6])
def sym(n):
    name, info, other, shndx, value, size = struct.unpack_from("<IBBHQQ", d, symtab + n * 24)
    return info, shndx, value
entries, counts = set(), {}
def rela(at, size):
    for i in range(0, size, 24):
        r_off, r_info, r_add = struct.unpack_from("<QQq", d, off(at) + i)
        typ, s = r_info & 0xffffffff, r_info >> 32
        counts[typ] = counts.get(typ, 0) + 1
        o = off(r_off)
        if o is None: continue
        if typ == 8: val = r_add                        # R_X86_64_RELATIVE
        elif typ in (1, 6, 7):                          # R_X86_64_64, GLOB_DAT, JUMP_SLOT
            info, shndx, value = sym(s)
            if shndx == 0: continue                     # an import: left for the runtime
            val = value + (r_add if typ == 1 else 0)
        else: continue
        struct.pack_into("<Q", d, o, val + base)
        if is_code(val): entries.add(val + base)
if 7 in tags: rela(tags[7], tags[8])
if 23 in tags: rela(tags[23], tags[2])
# the dynamic symbol table's functions (its length: up to the string table, which follows it)
n = (off(tags[5]) - symtab) // 24 if off(tags[5]) > symtab else 0
exported = 0
for i in range(1, n):
    info, shndx, value = sym(i)
    if shndx != 0 and info & 15 == 2 and is_code(value): entries.add(value + base); exported += 1
for t, sz in ((25, 27), (26, 28)):                      # DT_INIT_ARRAY, DT_FINI_ARRAY: already relocated above
    if t in tags:
        for i in range(0, tags[sz], 8):
            v = struct.unpack_from("<Q", d, off(tags[t]) + i)[0]
            if is_code(v - base): entries.add(v)
struct.pack_into("<H", d, 16, 2)                        # ET_EXEC
e_entry = struct.unpack_from("<Q", d, 24)[0]
struct.pack_into("<Q", d, 24, (e_entry + base) if e_entry else min(entries))
for i in range(e_shnum):                                # sections' addresses too
    o = e_shoff + i * e_shentsize
    a = struct.unpack_from("<Q", d, o + 16)[0]
    if a: struct.pack_into("<Q", d, o + 16, a + base)
while len(d) % 8: d.append(0)
struct.pack_into("<Q", d, 32, len(d)); struct.pack_into("<H", d, 56, len(pieces))   # the new program headers, at the end
for (v, o, fs, ms, fl) in pieces: d += struct.pack("<IIQQQQQQ", 1, fl, o, v + base, v + base, fs, ms, 0x1000)
open(dst, "wb").write(d)
open(ents, "w").write("".join(f"{a:x}\n" for a in sorted(entries)))
print(f"{src}: relocations {counts}, exported functions {exported}, code entries {len(entries)}", file=sys.stderr)
