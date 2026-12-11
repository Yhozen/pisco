#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""a64-coverage.py FILE... : what of an AArch64 program the AArch64 front end lifts, before lifting it.

FILE is a static ELF, a Mach-O (thin, or fat: its arm64e slice, else arm64) or a dyld shared cache file (each
subcache file of a split cache given as one more FILE). Every word of the executable segments (a cache's executable
mappings) is counted; each distinct word goes once through `lifter --a64-one` (crates/lifter/src/a64.rs), and the
words it would trap on are summed by mnemonic (llvm-objdump's, since the lifter does not name what it cannot lift).
Prints the share of instructions lifted and the mnemonics that are not, most frequent first. Reads the files, runs
nothing of them, and writes nothing.

  LIFTER=<lifter binary> (target/release/lifter by default)   TOP=<n> (40)
"""
import collections, os, struct, subprocess, sys, tempfile

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LIFTER = os.environ.get('LIFTER', os.path.join(R, 'target/release/lifter'))
CPU_ARM64 = 0x0100000c


def elf_text(d):
    if d[:4] != b'\x7fELF' or d[4] != 2 or struct.unpack_from('<H', d, 18)[0] != 183:
        return None
    phoff, = struct.unpack_from('<Q', d, 32); phent, phn = struct.unpack_from('<HH', d, 54)
    out = []
    for k in range(phn):
        t, fl, off, va, _pa, fs, _ms = struct.unpack_from('<IIQQQQQ', d, phoff + phent * k)
        if t == 1 and fl & 1:
            out.append((va, off, fs))
    return out


def macho_text(d, base=0):
    magic, = struct.unpack_from('<I', d, base)
    if magic != 0xfeedfacf:
        return None
    cpu, sub, _ft, ncmds, _sz, _fl = struct.unpack_from('<iIIIII', d, base + 4)
    if cpu != CPU_ARM64:
        return None
    out, p = [], base + 32
    for _ in range(ncmds):
        cmd, csz = struct.unpack_from('<II', d, p)
        if cmd == 0x19:   # LC_SEGMENT_64: the sections with S_ATTR_PURE_INSTRUCTIONS or S_ATTR_SOME_INSTRUCTIONS
            nsect, = struct.unpack_from('<I', d, p + 64)
            for s in range(nsect):
                q = p + 72 + 80 * s
                addr, size, off = struct.unpack_from('<QQI', d, q + 32)
                flags, = struct.unpack_from('<I', d, q + 64)
                if flags & 0x80000400 and flags & 0xff == 0:
                    out.append((addr, base + off, size))
        p += csz
    return out


def fat_text(d):
    if d[:4] not in (b'\xca\xfe\xba\xbe', b'\xca\xfe\xba\xbf'):
        return None
    wide = d[3] == 0xbf
    n, = struct.unpack_from('>I', d, 4)
    arches = []
    for k in range(n):
        if wide:
            cpu, sub, off, _size = struct.unpack_from('>iIQQ', d, 8 + 32 * k)
        else:
            cpu, sub, off, _size = struct.unpack_from('>iIII', d, 8 + 20 * k)
        if cpu == CPU_ARM64:
            arches.append(((sub & 0xff) == 2, off))   # CPU_SUBTYPE_ARM64E first
    for _e, off in sorted(arches, reverse=True):
        t = macho_text(d, off)
        if t is not None:
            return t
    return None


def cache_text(d):
    if not d.startswith(b'dyld_v1') or b'arm64' not in d[:16]:
        return None
    moff, mcount = struct.unpack_from('<II', d, 0x10)
    out = []
    for k in range(mcount):
        addr, size, foff, _maxp, initp = struct.unpack_from('<QQQII', d, moff + 32 * k)
        if initp & 4 and size:
            out.append((addr, foff, min(size, len(d) - foff)))
    return out


def main(files):
    if not files:
        sys.exit(__doc__)
    count = collections.Counter(); where = {}
    for f in files:
        d = open(f, 'rb').read()
        segs = elf_text(d) or fat_text(d) or macho_text(d) or cache_text(d)
        if segs is None:
            sys.exit(f'{f}: not an AArch64 ELF, Mach-O or dyld shared cache')
        for va, off, size in segs:
            n = size // 4
            words = struct.unpack_from(f'<{n}I', d, off)
            count.update(words)
            for k, w in enumerate(words):
                where.setdefault(w, va + 4 * k)
    uniq = list(count)
    with tempfile.TemporaryDirectory() as t:
        inp = os.path.join(t, 'one.txt')
        with open(inp, 'w') as o:
            o.writelines(f'{where[w]:x} {w:08x}\n' for w in uniq)
        lifted = subprocess.run([LIFTER, '--a64-one', inp], capture_output=True, text=True, check=True).stdout.split('\n')
        bad = [w for w, c in zip(uniq, lifted) if c == 'UNSUP']
        names = {}
        if bad:   # the mnemonic of each, by llvm-objdump
            dis = subprocess.run(['llvm-mc', '--disassemble', '--triple=aarch64', '-mattr=+v9.5a,+all'],
                                 input=' '.join(f'0x{b:02x}' for w in bad for b in struct.pack('<I', w)), capture_output=True, text=True).stdout
            ms = [l.split()[0] for l in dis.split('\n') if l.startswith('\t') and not l.lstrip().startswith('.')]
            names = dict(zip(bad, ms)) if len(ms) == len(bad) else {}
    total = sum(count.values()); nbad = sum(count[w] for w in bad)
    print(f'{total} instructions ({len(uniq)} distinct words): {total - nbad} lifted ({100 * (total - nbad) / max(total, 1):.3f}%), '
          f'{nbad} not ({len(bad)} distinct words)')
    by = collections.Counter()
    for w in bad:
        by[names.get(w, f'word {w:08x}')] += count[w]
    for m, c in by.most_common(int(os.environ.get('TOP', '40'))):
        print(f'  {c:>10}  {m}')


if __name__ == '__main__':
    main(sys.argv[1:])
