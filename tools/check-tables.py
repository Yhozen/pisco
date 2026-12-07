#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""tools/check-tables.py <image.dll|exe> <lifted.c>... [--base hex]: every MSVC jump table the lifter recovered (a
`switch(t)` after `M32(B+I*4+rva)`, maybe an index table `M8(B+J+rva)` / `M16(B+J*2+rva)` before it), read again
from the file by the layout MSVC gives them, not by the compares the lifter followed: a table of offsets ends where
its index table starts (or the next table, or the first entry that is not code); an index table ends at the next
table or its first entry past the table of offsets. Prints each jump whose cases differ:
  wrong    a case that is no entry of its table (or of the entries its index table names): another jump's cases
  missing  an entry the index table names, or one inside a table the cases took only a prefix of (the run stops
           there: `no lifted function`)
Then one line of counts. Exit status 1 if any is wrong. --base: the address the image was lifted at (default
0x10000000, where the lifter puts an image lifted alone). Python's standard library only."""
import re, struct, sys

args = [a for a in sys.argv[1:] if not a.startswith('--')]
base = 0x10000000
if '--base' in sys.argv: base = int(sys.argv[sys.argv.index('--base') + 1], 16)
img, cfiles = args[0], [a for a in args[1:] if not re.fullmatch(r'[0-9a-fA-Fx]+', a)]
d = open(img, 'rb').read()
pe = struct.unpack_from('<I', d, 0x3c)[0]
nsec, optsz = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
secs = []
for i in range(nsec):
    s = pe + 24 + optsz + 40 * i
    vs, va, rs, ro = struct.unpack_from('<IIII', d, s + 8)
    ch = struct.unpack_from('<I', d, s + 36)[0]
    secs.append((va, max(vs, rs), ro, rs, bool(ch & 0x20000000)))
def off(rva):
    for va, sz, ro, rs, _ in secs:
        if va <= rva < va + rs: return ro + rva - va
def is_code(rva): return any(x and va <= rva < va + sz for va, sz, _, _, x in secs)
def u32(rva):
    o = off(rva); return struct.unpack_from('<I', d, o)[0] if o is not None and o + 4 <= len(d) else None
def un(rva, w):
    o = off(rva); return int.from_bytes(d[o:o + w], 'little') if o is not None else None

sw = re.compile(r'switch\(t\)\{(.*?)\}rt_call')
m32 = re.compile(r'M32\(\(R\[\d+\]\+R\[\d+\]\*4\+0x([0-9a-f]+)ull\)\)')
mix = re.compile(r'M(8|16)\(\(R\[\d+\]\+R\[\d+\]\*(1|2)\+0x([0-9a-f]+)ull\)\)')
found = []   # (where, tab, itab, width, cases)
switches = 0
for cf in cfiles:
    lines = open(cf).read().split('\n')
    for n, line in enumerate(lines):
        m = sw.search(line)
        if not m or not line.startswith('{u64 t=R['): continue
        switches += 1
        cases = set(int(x, 16) - base for x in re.findall(r'case 0x([0-9a-f]+)ull', m.group(1)))
        tab = itab = w = None
        for back in range(1, 13):
            t = lines[n - back]
            if tab is None:
                mm = m32.search(t)
                if mm: tab = int(mm.group(1), 16); continue
            else:
                mm = mix.search(t)
                if mm: itab, w = int(mm.group(3), 16), int(mm.group(1)) // 8; break
                if t.startswith('L_') or 'switch(' in t: break
        if tab is not None: found.append((f'{cf}:{n + 1}', tab, itab, w, cases))
starts = sorted({t for _, t, _, _, _ in found} | {i for _, _, i, _, _ in found if i is not None})
def next_after(a):
    for s in starts:
        if s > a: return s
    return a + 4 * 4096
seen, wrong, missing = set(), 0, 0
for where, tab, itab, w, cases in found:
    key = (tab, itab, frozenset(cases))
    if key in seen: continue
    seen.add(key)
    n = (itab - tab) // 4 if itab is not None and 0 < itab - tab <= 4 * 4096 else None
    end = next_after(tab)
    entries, run = [], []   # up to the next table; and up to the first entry that is not code (tables may overlap)
    for k in range(4096):
        a = tab + 4 * k
        if n is not None and k >= n: break
        e = u32(a)
        if e is None or not is_code(e): break
        run.append(e)
        if a < end: entries.append(e)
    if itab is not None:
        iend = next_after(itab)
        used = set()
        for k in range(1 << 16):
            a = itab + w * k
            if a >= iend: break
            v = un(a, w)
            if v is None or v >= len(entries): break
            used.add(v)
        expect = {entries[v] for v in used}
    else:
        expect = set(entries)
    bad = cases - set(entries if itab is not None else run)
    miss = expect - cases
    if itab is None and not bad:
        # a single table: the cases are a prefix of it; entries past that prefix are missing only if MSVC's layout says
        # the table goes on (the next table, not code, follows)
        miss = set()
        last = max((k for k, e in enumerate(entries) if e in cases), default=-1)
        if set(entries[:last + 1]) != cases: miss = set(entries[:last + 1]) - cases
    if bad or miss:
        what = 'wrong  ' if bad else 'missing'
        wrong += bool(bad); missing += bool(miss) and not bad
        print(f'{what} {where}: table {tab:#x}' + (f', index table {itab:#x} ({w}-byte)' if itab is not None else '')
              + (f'; not its entries: {sorted(hex(x) for x in bad)}' if bad else '')
              + (f'; not taken: {sorted(hex(x) for x in miss)}' if miss else ''))
print(f'{switches} switches, {len(found)} through a table of offsets from the image base, {len(seen)} distinct: {wrong} with a wrong case, {missing} missing some')
sys.exit(1 if wrong else 0)
