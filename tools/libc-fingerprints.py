#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/libc-fingerprints.py OUT.rs ORIGIN=ELF ...: the C library's hot helpers (memcpy, memset, strlen, ...) as they are
# in reference builds (unstripped static x86-64 ELFs), for the lifter's LIFTER_HLE=1 to know them by their bytes in a
# stripped app (crates/lifter/src/libcfp.rs). Each function is taken whole, from its symbol to its size (or to the next
# symbol), with each branch out of it named by the symbol it goes to: a function that leaves for one that is not in the
# list is left out (what it does then is not known). The lifter masks the addresses itself (crates/lifter/src/libcfp.rs).
#   ORIGIN: a label for where the build came from (e.g. zig-0.16.0-O2, musl-1.2.5-asm), in the table's comments.
# The table as it is (zig 0.16.0's C library at each -O, the same at O0-O3 and at Os/Oz; musl 1.2.5's x86-64 assembly):
#   for o in O0 O1 O2 O3; do zig cc -target x86_64-linux-musl -static -$o tools/libcfp/ref.c -o ref-zig-$o; done
#   for o in Os Oz; do zig cc -target x86_64-linux-musl -static -$o -g tools/libcfp/ref.c -o ref-zig-$o; done   (-g: symbols)
#   printf '.globl _start\n_start: call memmove\n call memcpy\n call memset\n hlt\n' > start.s; as start.s -o start.o
#   for f in memcpy memmove memset; do as musl-1.2.5/src/string/x86_64/$f.s -o $f.o; done
#   ld -static -nostdlib -Ttext=0x401000 start.o memcpy.o memmove.o memset.o -o ref-musl125-asm
#   tools/libc-fingerprints.py crates/lifter/src/libcfp_refs.rs zig-0.16.0-O2=ref-zig-O2 zig-0.16.0-O0=ref-zig-O0 \
#     zig-0.16.0-O1=ref-zig-O1 zig-0.16.0-O3=ref-zig-O3 zig-0.16.0-Os=ref-zig-Os zig-0.16.0-Oz=ref-zig-Oz musl-1.2.5-asm=ref-musl125-asm
# A check (tools/libcfp/hletest.c, stripped, each -O): native, lifted, and lifted with LIFTER_HLE=1 print the same.
import re, struct, subprocess, sys

NAMES = ["memcpy", "memmove", "memset", "strlen", "strnlen", "memchr", "strchr", "memcmp", "bcmp", "strcmp", "strncmp"]
ALIASES = {"__memcpy_fwd": "memcpy"}  # musl's memmove goes to memcpy by this name (the same address)

def segments(path):
    d = open(path, "rb").read()
    assert d[:4] == b"\x7fELF" and d[4] == 2, path
    phoff, = struct.unpack_from("<Q", d, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", d, 0x36)
    segs = []
    for k in range(phnum):
        t, fl, off, va, pa, fsz, msz, al = struct.unpack_from("<IIQQQQQQ", d, phoff + k * phentsize)
        if t == 1: segs.append((va, off, fsz))
    return d, segs

def read(d, segs, va, n):
    for sva, off, fsz in segs:
        if sva <= va and va + n <= sva + fsz: return d[off + va - sva: off + va - sva + n]
    raise ValueError(hex(va))

def syms(path):
    out = subprocess.run(["nm", "-S", "--defined-only", path], capture_output=True, text=True, check=True).stdout
    by_name, addrs = {}, set()
    for l in out.splitlines():
        f = l.split()
        if len(f) == 4: a, s, t, n = int(f[0], 16), int(f[1], 16), f[2], f[3]
        elif len(f) == 3: a, s, t, n = int(f[0], 16), 0, f[1], f[2]
        else: continue
        if t.lower() not in "tw": continue
        addrs.add(a)
        by_name.setdefault(n, (a, s))
    return by_name, sorted(addrs)

BR = re.compile(r"^\s*([0-9a-f]+):\s+(?:[0-9a-f]{2} )+\s*\t(call|jmp|j[a-z]+|loop[a-z]*)\s+([0-9a-f]+) <")

def main():
    out, specs = sys.argv[1], [a.split("=", 1) for a in sys.argv[2:]]
    seen, rows = set(), []
    for origin, path in specs:
        d, segs = segments(path)
        by_name, addrs = syms(path)
        at = {}
        for n, (a, s) in by_name.items():
            if n in NAMES or n in ALIASES: at.setdefault(a, ALIASES.get(n, n))
        for name in NAMES:
            if name not in by_name: continue
            a, size = by_name[name]
            if size == 0:  # (hand-written assembly: to the next symbol or the end of its segment)
                end = next(sva + fsz for sva, off, fsz in segs if sva <= a < sva + fsz)
                size = min(next((x for x in addrs if x > a), end), end) - a
            if size == 0: continue
            dis = subprocess.run(["objdump", "-d", "-w", f"--start-address={a:#x}", f"--stop-address={a + size:#x}", path], capture_output=True, text=True, check=True).stdout
            ext, ok = [], True
            for l in dis.splitlines():
                m = BR.match(l)
                if not m: continue
                t = int(m[3], 16)
                if a <= t < a + size: continue
                if t not in at: print(f"{origin} {name}: leaves for {t:#x}, not a known function: left out", file=sys.stderr); ok = False; break
                ext.append((t, at[t]))
            if not ok: continue
            b = read(d, segs, a, size)
            key = (name, b, tuple((t - a, n) for t, n in sorted(set(ext))))
            if key in seen: continue
            seen.add(key)
            rows.append((name, origin, a, b, sorted(set(ext))))
    with open(out, "w") as f:
        f.write("// SPDX-License-Identifier: GPL-2.0-or-later\n// generated by tools/libc-fingerprints.py; do not edit\n")
        f.write("// (the bytes of functions of zig's compiler_rt and C library, MIT, and musl's src/string/x86_64/*.s, MIT)\n")
        f.write("pub const REFS: &[super::Ref] = &[\n")
        for name, origin, a, b, ext in rows:
            f.write(f"    // {name} of {origin}: {len(b)} B\n")
            f.write(f"    super::Ref {{ name: \"{name}\", origin: \"{origin}\", va: {a:#x}, ext: &[{', '.join(f'({t:#x}, \"{n}\")' for t, n in ext)}],\n        bytes: &[")
            f.write(", ".join(f"0x{x:02x}" for x in b))
            f.write("] },\n")
        f.write("];\n")
    print(f"{len(rows)} references", file=sys.stderr)

main()
