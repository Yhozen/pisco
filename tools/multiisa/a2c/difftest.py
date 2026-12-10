#!/usr/bin/env python3
# difftest ELF [N]: check a2c instruction by instruction against Unicorn (QEMU's AArch64 core).
# For every distinct instruction shape in the ELF's code (mnemonic + operand kinds, up to N examples each),
# run the one instruction from the same random state in Unicorn and in a2c's C (compiled for the host),
# and compare x0-x30, sp, NZCV, v0-v31, the data memory and whether a branch was taken.
# Needs python3 with capstone and unicorn (e.g. a venv), and cc.
# A2C_RUST=<lifter binary>: test the C of pisco's AArch64 front end (crates/lifter/src/a64.rs, `lifter --a64-one`)
# instead of a2c.py's; a branch there is `return <target>;`, taken when the target is not the next instruction.
# SPDX-License-Identifier: GPL-2.0-or-later
import os, random, re, struct, subprocess, sys, tempfile
import capstone
from capstone import arm64 as A
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn import arm64_const as U
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import a2c

MEM = 0x40000          # data region [0, MEM): random bytes, the same in Unicorn and G
BASE = 0x20000         # base registers of memory instructions point here
SKIP = {'bl', 'blr', 'br', 'ret', 'b', 'svc', 'mrs', 'msr', 'nop', 'dmb', 'clrex', 'hint',
        'ldaxr', 'ldxr', 'ldaxrb', 'ldxrb', 'stlxr', 'stxr', 'stxrb', 'stlxrb'}  # exclusives: a2c treats them as plain (one thread)

def adrp_target(ins):
    w = struct.unpack('<I', bytes(ins.bytes))[0]
    imm = a2c.sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21) << 12
    return ((ins.address & ~0xfff) + imm) & (2**64 - 1)

def shape(ins):
    return ins.mnemonic + ' ' + re.sub(r'#-?0x[0-9a-f]+|#-?\d+|\b[xwvqdshb]\d+\b', lambda m: m.group(0)[0] if m.group(0)[0] != '#' else '#', ins.op_str)

def fnv(b):
    h = 1469598103934665603
    for x in b: h = ((h ^ x) * 1099511628211) & (2**64 - 1)
    return h

def main():
    src = sys.argv[1]; per = int(sys.argv[2]) if len(sys.argv) > 2 else 4
    e = a2c.Elf(open(src, 'rb').read())
    md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM); md.detail = True
    groups = {}
    for va, b, ms, fl in e.loads:
        if not fl & 1: continue
        for off in range(0, len(b) - 3, 4):
            l = list(md.disasm(b[off:off + 4], va + off))
            if not l or l[0].mnemonic in SKIP: continue
            groups.setdefault(shape(l[0]), []).append(l[0])
    rnd = random.Random(1)
    tests = []
    for k in sorted(groups):
        g = groups[k]
        for ins in rnd.sample(g, min(per, len(g))):
            for v in range(2):
                tests.append(ins)
    # C side
    body = []
    tmp = tempfile.mkdtemp(prefix='a2cdiff.')
    rust = os.environ.get('A2C_RUST')
    if rust:
        open(f'{tmp}/one.txt', 'w').write(''.join(f'{ins.address:x} {struct.unpack("<I", bytes(ins.bytes))[0]:x}\n' for ins in tests))
        rc = subprocess.run([rust, '--a64-one', f'{tmp}/one.txt'], check=True, capture_output=True, text=True).stdout.split('\n')
    for n, ins in enumerate(tests):
        if rust:
            c = rc[n]
            body.append(f'static u64 r{n}(void){{ {c} return 1; }}\n' if c != 'UNSUP' else f'static u64 r{n}(void){{ UNSUP=1; return 1; }}\n')
            body.append(f'static void t{n}(void){{ u64 t_=r{n}(); if(t_!=1&&t_!=0x{ins.address + 4:x}ULL) TAKEN=1; }}')
            continue
        lab = lambda t, n=n: f'{{TAKEN=1;return;}}'
        try:
            c = a2c.one(ins, ins.mnemonic, ins.operands, ins.address, ins.address + 4, a2c.opv, a2c.ea, lab, adrp_target)
        except Exception as ex:
            c = 'UNSUP=1;'
        body.append(f'static void t{n}(void){{ {c} }}')
    here = os.path.dirname(os.path.abspath(__file__))
    nregs = 32 + 1 + 1 + 1
    harness = f'''#include "a2c-rt.h"
#include <stdio.h>
#include <stdlib.h>
u8 G[{MEM}]; u64 X[32], SP, TPIDR, TPIDRRO; u32 N, Z, C, V; u8 VR[32][16]; int A_RET, TAKEN, UNSUP;
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) {{ return 0; }}
_Noreturn void trap(u64 pc, const char *why) {{ fprintf(stderr, "trap %llx %s\\n", (unsigned long long)pc, why); exit(3); }}
u64 a_run(u64 pc) {{ return 0; }} int A_RETX;
''' + '\n'.join(body) + '\nstatic void (*const T[])(void) = {' + ','.join(f't{n}' for n in range(len(tests))) + '''};
int main(void) {
	static u8 mem0[sizeof G];
	if (fread(mem0, 1, sizeof G, stdin) != sizeof G) return 2;
	for (;;) {
		u32 n; u64 st[34]; u8 vr[512];
		if (fread(&n, 4, 1, stdin) != 1) return 0;
		if (fread(st, 8, 34, stdin) != 34 || fread(vr, 1, 512, stdin) != 512) return 2;
		memcpy(G, mem0, sizeof G); memcpy(X, st, 31 * 8); X[31] = 0; SP = st[31]; NZCVI((u32)(st[32] >> 28)); memcpy(VR, vr, 512);
		TAKEN = 0; UNSUP = 0; T[n]();
		st[31] = SP; st[32] = (u64)(N << 31 | Z << 30 | C << 29 | V << 28); st[33] = TAKEN | UNSUP << 1;
		memcpy(st, X, 31 * 8);
		fwrite(st, 8, 34, stdout); fwrite(VR, 1, 512, stdout);
		u64 h = 1469598103934665603ULL; for (u32 i = 0; i < sizeof G; i++) h = (h ^ G[i]) * 1099511628211ULL;
		fwrite(&h, 8, 1, stdout); fflush(stdout);
	}
}
'''
    open(f'{tmp}/h.c', 'w').write(harness)
    subprocess.run(['cc', '-O1', '-w', '-fno-strict-aliasing', f'-I{here}', '-o', f'{tmp}/h', f'{tmp}/h.c', '-lm'], check=True)
    mem0 = bytes(rnd.getrandbits(8) for _ in range(MEM))
    p = subprocess.Popen([f'{tmp}/h'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    p.stdin.write(mem0); p.stdin.flush()
    h0 = fnv(mem0)
    bad = {}; unsup = {}; ok = 0
    specials = [0, 1, 2**63, 2**64 - 1, 0x7fffffff, 0x80000000, 0xffffffff, 2**63 - 1]
    for n, ins in enumerate(tests):
        hasmem = any(o.type == A.ARM64_OP_MEM for o in ins.operands) or ins.mnemonic in ('ld1r', 'st1')
        if hasmem:
            regs = [rnd.randrange(0, 0x100) * (8 if rnd.random() < 0.5 else 1) for _ in range(31)]
            for o in ins.operands:
                if o.type == A.ARM64_OP_MEM and o.mem.base not in (0, A.ARM64_REG_SP, A.ARM64_REG_WSP):
                    regs[a2c.regnum(ins.reg_name(o.mem.base))] = BASE
            sp = BASE + 0x1000
        else:
            regs = [rnd.choice(specials) if rnd.random() < 0.15 else rnd.getrandbits(64) for _ in range(31)]
            sp = BASE + 0x1000
        nzcv = rnd.getrandbits(4) << 28
        vr = bytes(rnd.getrandbits(8) for _ in range(512))
        if n % 2 == 1 and not hasmem:  # the second run of each example: small values (shift amounts, indexes)
            regs = [rnd.randrange(0, 70) for _ in range(31)]
        # unicorn
        mu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        mu.mem_map(0, MEM); mu.mem_write(0, mem0)
        page = ins.address & ~0xfff
        if page < MEM: continue
        mu.mem_map(page, 0x1000); mu.mem_write(ins.address, bytes(ins.bytes))
        mu.reg_write(U.UC_ARM64_REG_CPACR_EL1, 3 << 20)
        for i in range(29): mu.reg_write(U.UC_ARM64_REG_X0 + i, regs[i])
        mu.reg_write(U.UC_ARM64_REG_X29, regs[29]); mu.reg_write(U.UC_ARM64_REG_X30, regs[30])
        mu.reg_write(U.UC_ARM64_REG_SP, sp); mu.reg_write(U.UC_ARM64_REG_NZCV, nzcv)
        for i in range(32): mu.reg_write(U.UC_ARM64_REG_Q0 + i, int.from_bytes(vr[16 * i:16 * i + 16], 'little'))
        try:
            mu.emu_start(ins.address, ins.address + 4, count=1)
        except Exception as ex:
            continue  # faults (e.g. an address outside the data region): not comparable
        ur = [mu.reg_read(U.UC_ARM64_REG_X0 + i) for i in range(29)] + [mu.reg_read(U.UC_ARM64_REG_X29), mu.reg_read(U.UC_ARM64_REG_X30)]
        usp = mu.reg_read(U.UC_ARM64_REG_SP); unz = mu.reg_read(U.UC_ARM64_REG_NZCV) & 0xf0000000
        uv = b''.join(mu.reg_read(U.UC_ARM64_REG_Q0 + i).to_bytes(16, 'little') for i in range(32))
        upc = mu.reg_read(U.UC_ARM64_REG_PC); utaken = upc != ins.address + 4
        um = bytes(mu.mem_read(0, MEM)); h = 1469598103934665603
        # (hash in Python is slow; compare memory by the C side's hash of the same algorithm)
        p.stdin.write(struct.pack('<I', n) + struct.pack('<34Q', *(regs + [sp, nzcv, 0])) + vr); p.stdin.flush()
        out = p.stdout.read(34 * 8 + 512 + 8)
        if len(out) < 34 * 8 + 512 + 8:
            bad.setdefault(ins.mnemonic, []).append((ins, 'crashed')); p = None; break
        st = struct.unpack_from('<34Q', out); cv = out[272:784]; ch = struct.unpack_from('<Q', out, 784)[0]
        if st[33] & 2: unsup[ins.mnemonic] = unsup.get(ins.mnemonic, 0) + 1; continue
        diffs = []
        for i in range(31):
            if st[i] != ur[i]: diffs.append(f'x{i} {st[i]:#x} want {ur[i]:#x}')
        if st[31] != usp: diffs.append(f'sp {st[31]:#x} want {usp:#x}')
        if st[32] != unz: diffs.append(f'nzcv {st[32] >> 28:04b} want {unz >> 28:04b}')
        for i in range(32):
            if cv[16 * i:16 * i + 16] != uv[16 * i:16 * i + 16]: diffs.append(f'v{i} {cv[16*i:16*i+16].hex()} want {uv[16*i:16*i+16].hex()}')
        if bool(st[33] & 1) != utaken: diffs.append(f'taken {bool(st[33] & 1)} want {utaken}')
        hh = fnv(um) if um != mem0 else h0
        if ch != hh: diffs.append('memory differs')
        if diffs: bad.setdefault(ins.mnemonic, []).append((ins, diffs))
        else: ok += 1
    print(f'difftest ({"pisco a64.rs" if rust else "a2c.py"}): {len(groups)} shapes, {len(tests)} runs, {ok} agree, unsupported: {unsup or "none"}')
    for m, l in sorted(bad.items()):
        ins, d = l[0]
        print(f'  {m}: {len(l)} differ, e.g. {ins.address:#x} {ins.mnemonic} {ins.op_str}: {d if isinstance(d, str) else "; ".join(d[:4])}')

if __name__ == '__main__':
    main()
