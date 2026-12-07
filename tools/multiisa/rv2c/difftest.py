#!/usr/bin/env python3
# difftest ELF LIFTER [N]: check pisco's RV64 front end (crates/lifter/src/rv64.rs, rv2c ported to Rust)
# instruction by instruction against Unicorn (QEMU's RISC-V core). For every distinct instruction name in the
# ELF's executable sections (up to N examples each, 2 random states per example), run the one instruction from
# the same state in Unicorn and in the C that `LIFTER --rv64-one` writes for it (compiled for the host, with
# rt/linux-rv64/rv64.h), and compare x1-x31, f0-f31, the next pc and the data memory.
# Not compared: fflags (the runtime does not keep them), and the upper 32 bits of a single-precision result:
# Unicorn 2.1's RISC-V core (QEMU 5.0) does not NaN-box them (fmv.w.x keeps the old upper half), the lifted
# C boxes them as the spec says. A NaN result that differs only in sign/payload (the host's default NaN
# vs RISC-V's canonical 0x7ff8000000000000 / 0x7fc00000) is counted apart, as "NaN bits". Skipped: calls (jal/jalr with rd=ra: a nested run),
# ecall/ebreak, CSR access, fences, lr/sc (rv2c's are plain loads/stores, one thread).
# Needs python3 with unicorn (e.g. a venv) and cc.
# SPDX-License-Identifier: GPL-2.0-or-later
import os, random, struct, subprocess, sys, tempfile
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV64
from unicorn import riscv_const as U

MEM = 0x40000          # data region [0, MEM): random bytes, the same in Unicorn and G
BASE = 0x20000         # registers of memory instructions point near here

def fnv(b):
    h = 1469598103934665603
    for x in b: h = ((h ^ x) * 1099511628211) & (2**64 - 1)
    return h

def code_words(d):
    # executable sections (SHF_EXECINSTR), decoded linearly: 4 bytes when the low two bits are 11, else 2
    shoff, = struct.unpack_from('<Q', d, 0x28); shentsize, shnum = struct.unpack_from('<HH', d, 0x3a)
    for i in range(shnum):
        o = shoff + i * shentsize
        typ, flags, addr, off, size = struct.unpack_from('<IQQQQ', d, o + 4)
        if typ != 1 or not flags & 4: continue
        p = 0
        while p + 2 <= size:
            h, = struct.unpack_from('<H', d, off + p)
            if h & 3 == 3:
                if p + 4 > size: break
                w, = struct.unpack_from('<I', d, off + p); yield addr + p, w, 4; p += 4
            else:
                yield addr + p, h, 2; p += 2

SKIP = {'ecall', 'ebreak', 'fence', 'fence.i', 'lr.w', 'lr.d', 'sc.w', 'sc.d'}
def memop(n):
    return n in ('lb', 'lh', 'lw', 'ld', 'lbu', 'lhu', 'lwu', 'sb', 'sh', 'sw', 'sd', 'flw', 'fld', 'fsw', 'fsd') or n.startswith('amo')

def main():
    src, lifter = sys.argv[1], sys.argv[2]; per = int(sys.argv[3]) if len(sys.argv) > 3 else 6
    d = open(src, 'rb').read()
    words = list(code_words(d))
    tmp = tempfile.mkdtemp(prefix='rvdiff.')
    open(f'{tmp}/all.txt', 'w').write(''.join(f'{a:x} {w:x}\n' for a, w, _ in words))
    lines = subprocess.run([lifter, '--rv64-one', f'{tmp}/all.txt'], check=True, capture_output=True, text=True).stdout.split('\n')
    groups = {}
    for (a, w, sz), l in zip(words, lines):
        n, _, c = l.partition('\t')
        if n == 'UNSUP' or n in SKIP or n.startswith('csr'): continue
        if n in ('jal', 'jalr') and 'rv_call' in c: continue
        groups.setdefault(n, []).append((a, w, sz, c))
    rnd = random.Random(1)
    tests = []
    for k in sorted(groups):
        for t in rnd.sample(groups[k], min(per, len(groups[k]))):
            tests += [(k,) + t] * 2
    xs = ','.join(f'x{i}=X[{i}]' for i in range(1, 32)); fs = ','.join(f'f{i}=F[{i}]' for i in range(32))
    back = ''.join(f'X[{i}]=x{i};' for i in range(1, 32)) + ''.join(f'F[{i}]=f{i};' for i in range(32))
    body = [f'static void t{n}(u64 *X, u64 *F, u64 *PC){{ u64 {xs}; u64 {fs}; u64 pc=1; {{ {c} }} goto end_; dispatch: ; out: ; end_: {back} *PC=pc; }}'
            for n, (_, a, w, sz, c) in enumerate(tests)]
    here = os.path.dirname(os.path.abspath(__file__))
    rt = os.path.join(here, '../../../rt/linux-rv64')
    harness = f'''#include "rv64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
u8 G[{MEM}]; int exiting; u64 rv_fcsr;
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) {{ return 0; }}
_Noreturn void trap(u64 pc, const char *why) {{ fprintf(stderr, "trap %llx %s\\n", (unsigned long long)pc, why); exit(3); }}
u64 CSR_R(int c) {{ return 0; }} void CSR_W(int c, u64 v) {{ }}
''' + '\n'.join(body) + '\nstatic void (*const T[])(u64 *, u64 *, u64 *) = {' + ','.join(f't{n}' for n in range(len(tests))) + '''};
int main(void) {
	static u8 mem0[sizeof G];
	if (fread(mem0, 1, sizeof G, stdin) != sizeof G) return 2;
	for (;;) {
		u32 n; u64 X[32], F[32], pc;
		if (fread(&n, 4, 1, stdin) != 1) return 0;
		if (fread(X, 8, 32, stdin) != 32 || fread(F, 8, 32, stdin) != 32) return 2;
		memcpy(G, mem0, sizeof G); rv_fcsr = 0;
		T[n](X, F, &pc);
		fwrite(X, 8, 32, stdout); fwrite(F, 8, 32, stdout); fwrite(&pc, 8, 1, stdout);
		u64 h = 1469598103934665603ULL; for (u32 i = 0; i < sizeof G; i++) h = (h ^ G[i]) * 1099511628211ULL;
		fwrite(&h, 8, 1, stdout); fflush(stdout);
	}
}
'''
    open(f'{tmp}/h.c', 'w').write(harness)
    subprocess.run(['cc', '-O1', '-w', '-fno-strict-aliasing', f'-I{rt}', '-o', f'{tmp}/h', f'{tmp}/h.c', '-lm'], check=True)
    mem0 = bytes(rnd.getrandbits(8) for _ in range(MEM)); h0 = fnv(mem0)
    p = subprocess.Popen([f'{tmp}/h'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    p.stdin.write(mem0); p.stdin.flush()
    specials = [0, 1, 2**63, 2**64 - 1, 0x7fffffff, 0x80000000, 0xffffffff, 2**63 - 1, 0xffffffff80000000]
    fvals = [0.0, -0.0, 1.0, -1.0, 0.5, -2.5, 3.75, 1e10, -1e-10, 123456.789, 2.0**31, -2.0**31, 2.0**63, 4294967295.0, 1.5, 2.5, -0.5, float('inf'), float('-inf')]
    bad = {}; ok = 0; skipped = 0; nanbits = {}
    for n, (name, a, w, sz, c) in enumerate(tests):
        if memop(name):
            regs = [BASE + rnd.randrange(0, 0x100) * 8 for _ in range(32)]
        elif n % 2 == 1:
            regs = [rnd.randrange(0, 70) for _ in range(32)]  # small values: shift amounts, indexes
        else:
            regs = [rnd.choice(specials) if rnd.random() < 0.15 else rnd.getrandbits(64) for _ in range(32)]
        regs[0] = 0; regs[2] = BASE + 0x1000
        single = name.endswith('.s') or '.s.' in name or name.endswith('.w.x') or name in ('flw', 'fsw', 'fmv.x.w') or (name.startswith('fcvt.') and name.endswith('.s'))
        if '.d.s' in name or name.startswith('fcvt.') and name.split('.')[-1] == 's': single = True
        if name.startswith('fcvt.s.d') or name.startswith('fcvt.') and name.split('.')[-1] == 'd': single = False
        def fv():
            v = rnd.choice(fvals) * (rnd.random() * 2 if rnd.random() < 0.5 else 1)
            if single: return 0xffffffff00000000 | struct.unpack('<I', struct.pack('<f', v))[0]
            return struct.unpack('<Q', struct.pack('<d', v))[0]
        fregs = [fv() for _ in range(32)]
        mu = Uc(UC_ARCH_RISCV, UC_MODE_RISCV64)
        mu.mem_map(0, MEM); mu.mem_write(0, mem0)
        page = a & ~0xfff
        if page < MEM: skipped += 1; continue
        mu.mem_map(page, 0x2000); mu.mem_write(a, struct.pack('<I' if sz == 4 else '<H', w))
        mu.reg_write(U.UC_RISCV_REG_MSTATUS, mu.reg_read(U.UC_RISCV_REG_MSTATUS) | (3 << 13))
        for i in range(1, 32): mu.reg_write(U.UC_RISCV_REG_X0 + i, regs[i])
        for i in range(32): mu.reg_write(U.UC_RISCV_REG_F0 + i, fregs[i])
        mu.reg_write(U.UC_RISCV_REG_FCSR, 0)
        try:
            mu.emu_start(a, a + sz, count=1)
        except Exception:
            skipped += 1; continue  # faults: not comparable
        ux = [0] + [mu.reg_read(U.UC_RISCV_REG_X0 + i) for i in range(1, 32)]
        uf = [mu.reg_read(U.UC_RISCV_REG_F0 + i) for i in range(32)]
        upc = mu.reg_read(U.UC_RISCV_REG_PC); um = bytes(mu.mem_read(0, MEM))
        p.stdin.write(struct.pack('<I', n) + struct.pack('<32Q', *regs) + struct.pack('<32Q', *fregs)); p.stdin.flush()
        out = p.stdout.read(8 * 66)
        if len(out) < 8 * 66: bad.setdefault(name, []).append((a, w, c, 'crashed')); break
        v = struct.unpack('<66Q', out)
        cx, cf, cpc, ch = list(v[:32]), list(v[32:64]), v[64], v[65]
        cx[0] = 0
        if cpc == 1: cpc = a + sz
        diffs = [f'x{i} {cx[i]:#x} want {ux[i]:#x}' for i in range(1, 32) if cx[i] != ux[i]]
        sres = (name.endswith('.s') and not name.startswith(('fcvt.d', 'feq', 'flt', 'fle', 'fclass', 'fcvt.w', 'fcvt.l', 'fmv.x'))) or name.startswith('fcvt.s.') or name in ('fmv.w.x', 'flw')
        def isnan(v, s1): return (v & 0x7f800000) == 0x7f800000 and v & 0x7fffff if s1 else (v & 0x7ff0000000000000) == 0x7ff0000000000000 and v & 0xfffffffffffff
        for i in range(32):
            if cf[i] == uf[i] or (sres and (cf[i] ^ uf[i]) & 0xffffffff == 0): continue
            if isnan(cf[i] & (0xffffffff if sres else ~0), sres) and isnan(uf[i] & (0xffffffff if sres else ~0), sres): nanbits[name] = nanbits.get(name, 0) + 1; continue
            diffs.append(f'f{i} {cf[i]:#x} want {uf[i]:#x}')
        if cpc != upc: diffs.append(f'pc {cpc:#x} want {upc:#x}')
        if ch != (fnv(um) if um != mem0 else h0): diffs.append('memory differs')
        if diffs: bad.setdefault(name, []).append((a, w, c, diffs))
        else: ok += 1
    print(f'rv64 difftest (pisco rv64.rs): {len(groups)} instruction names, {len(tests)} runs, {ok} agree, {skipped} not comparable (faults); NaN bits only: {nanbits or "none"}')
    for m, l in sorted(bad.items()):
        a, w, c, dd = l[0]
        print(f'  {m}: {len(l)} differ, e.g. {a:#x} {w:08x} `{c}`: {dd if isinstance(dd, str) else "; ".join(dd[:4])}')

if __name__ == '__main__':
    main()
