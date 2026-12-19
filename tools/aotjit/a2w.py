#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/a2w.py <aarch64 ELF> <out.wasm>: a deliberately simple AArch64-to-wasm translator, the yardstick for
# what pisco's lifting ahead of time gains over a JIT that writes wasm itself and leaves the optimizing to the engine
# (docs/research/ios-aot-jit.md). It translates each guest function on its own, as a JIT sees it: one wasm function
# each, the guest registers in wasm locals (loaded at the entry, stored round every call and return; MEMREGS=1 keeps
# them in memory at every use instead, the way a block JIT does), forward branches as `br`, backward ones through a
# `br_table` dispatch loop, a compare fused with the conditional branch after it, calls to known functions direct
# and the others through a table (TARGETS=<file>, tools/aotjit/run.sh's targets.txt: the targets a profile saw at a
# site called directly when the address is one of them, an inline cache). Functions are the ELF's symbols. Only what
# fixtures/a64bench's integer workloads use (not float's NEON arithmetic): anything else calls env.trap when reached.
# The module has tools/perf/a64/aotrt.c's exports, run(k) and setup(), for tools/perf/a64/ab.mjs; with HYBRID it is
# the JIT half of tools/aotjit/hybrid.sh's mix with pisco's lifted code instead (below). Needs Python 3 and the
# capstone module (5.x)
import sys, struct, capstone as cs
from capstone import arm64 as A

import os
ELF, OUT = sys.argv[1], sys.argv[2]
TARGETS = {}
if os.environ.get('TARGETS'):
    for ln in open(os.environ['TARGETS']):
        w = ln.split()
        if w: TARGETS[int(w[0], 16)] = [int(x, 16) for x in w[1:]]
data = open(ELF, 'rb').read()

# --- ELF: program headers and symbols ---------------------------------------------------------------------------
e_phoff, = struct.unpack_from('<Q', data, 0x20); e_shoff, = struct.unpack_from('<Q', data, 0x28)
e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from('<HHHHH', data, 0x36)
loads = []
for i in range(e_phnum):
    p_type, p_flags, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align = struct.unpack_from('<IIQQQQQQ', data, e_phoff + i * e_phentsize)
    if p_type == 1: loads.append((p_vaddr, data[p_offset:p_offset + p_filesz], p_memsz, p_flags))
secs = [struct.unpack_from('<IIQQQQIIQQ', data, e_shoff + i * e_shentsize) for i in range(e_shnum)]
funcs = set()
for s in secs:
    if s[1] == 2:  # SYMTAB
        strtab = secs[s[6]]
        for k in range(s[5] // 24):
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from('<IBBHQQ', data, s[4] + k * 24)
            nm = data[strtab[4] + st_name:data.index(b'\0', strtab[4] + st_name)]
            if (st_info & 0xf == 2 or (st_info & 0xf == 0 and nm and not nm.startswith(b'$'))) and st_shndx: funcs.add(st_value)
entry, = struct.unpack_from('<Q', data, 0x18)
funcs = {x for x in funcs if any(l[0] <= x < l[0] + len(l[1]) and l[3] & 1 for l in loads)} | {entry}
code_seg = [l for l in loads if l[3] & 1][0]
CB, CODE = code_seg[0], code_seg[1]
md = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM); md.detail = True
insns = {i.address: i for i in md.disasm(CODE, CB)}
fl = sorted(funcs) + [CB + len(CODE)]
# HYBRID=<file>: the JIT half of a mix with pisco's lifted code in one wasm process (tools/aotjit/hybrid.sh): lines of
# a name and an address in the lifted module's memory, which this module imports (env.memory): G (the guest's memory:
# guest address a is G + a), X, SP and VR (the registers, where the lifted code keeps them) and FMAP (a free area for
# this module's table map and flags). HOT=<file of hex addresses>: the chunks the lifted module has (CHUNKS below);
# a function in one of them is a stub here that calls the chunk's own import, env.h_<hex>, with the registers in
# memory, and env.hot (the lifted a_run) when the chunk left by a branch. The module exports jit(pc), the lifted
# module's a_jit: it runs the guest function at pc and returns where it returned to, with bit 0 set
HYB = {}
if os.environ.get('HYBRID'):
    for ln in open(os.environ['HYBRID']):
        w = ln.split()
        if w: HYB[w[0]] = int(w[1], 0)
HOT = set()
if os.environ.get('HOT'): HOT = {int(w, 16) for w in open(os.environ['HOT']).read().split()}
HOTL = sorted(HOT)   # each hot chunk's own import, env.h_<hex> (the lifted module's chunk c_<hex>)
# CHUNKS=<file of hex addresses>: where the lifted module's chunks start (a chunk can hold more than one function);
# a function is hot when the chunk it is in is. By default each function is a chunk of its own
CHUNKS = sorted({int(w, 16) for w in open(os.environ['CHUNKS']).read().split()}) if os.environ.get('CHUNKS') else None
def hot_chunk(a):
    if CHUNKS is None: return a if a in HOT else None
    c = max([x for x in CHUNKS if x <= a], default=None)
    return c if c in HOT else None
NIMP = 2 + len(HOTL) if HYB else 1
# LIVE=1: tiering up while the program runs (tools/aotjit/live.sh). The guest's memory is at 16 MB and the
# registers at STATE, where a lifted module built with A_FIXED (rt/linux-a64/a64.h) finds them. Each function counts
# its entries and backward branches in CNT (an i32 each, in the order of <out>.funcs), and each blr and br keeps the
# targets it sees in TGT (NTARGETS u64 slots a site, default 64, in the order of <out>.sites; a target goes in the
# first free one of four slots from its hash, so a call costs the same however many it has seen): the profile. At its entry each
# function looks at TIER (an i32 each, as CNT): when that is not 0 it is a slot in the module's table (exported as
# __indirect_function_table, growable) that holds a lifted module's entry for the function, (pc) -> where it
# returned, and that runs instead, with the registers in memory. The module exports jit(pc) as with HYBRID, the
# lifted module's a_jit
LIVE = os.environ.get('LIVE') == '1'
CNT, TIER, TGT = 280 << 20, 281 << 20, 279 << 20   # TGT: NTARGETS targets an indirect call site (SITES: <out>.sites)
NTARGETS = int(os.environ.get('NTARGETS', '64'))
# each call a function makes counts in its CNT too (CALLS=0: only its entries and loops), so that a caller entered
# once that makes many calls (a frame's drawing code, a message sent from each line) is as hot as the code it calls,
# and lifted with it: left in the JIT, it crosses into the lifted code and back at each call (tools/aotjit/sitesprog.py:
# frames 9.8-11.5 ms after the first tier-up against 6.6-7.1 in the JIT; lifted with it, 5.4-5.5)
CALLS = LIVE and os.environ.get('CALLS', '1') != '0'
assert NTARGETS >= 2 and NTARGETS & (NTARGETS - 1) == 0, 'NTARGETS: a power of 2'
SITES = []
GB = HYB.get('G', 16 << 20 if LIVE else 0)   # LIVE: the guest's memory at 16 MB, where the lifted modules have it
fidx = {f: k + NIMP for k, f in enumerate(fl[:-1])}  # wasm function index: the imports (trap; hot) first; then one per guest function

# --- wasm encoding -------------------------------------------------------------------------------------------------
def uleb(n):
    o = bytearray()
    while True:
        b = n & 0x7f; n >>= 7
        if n: o.append(b | 0x80)
        else: o.append(b); return bytes(o)
def sleb(n):
    o = bytearray()
    while True:
        b = n & 0x7f; n >>= 7
        if (n == 0 and not b & 0x40) or (n == -1 and b & 0x40): o.append(b); return bytes(o)
        o.append(b | 0x80)
def s64(v): v &= (1 << 64) - 1; return v - (1 << 64) if v >> 63 else v
def s32(v): v &= (1 << 32) - 1; return v - (1 << 32) if v >> 31 else v

STATE = 0x1000          # X0..X30 at +8i, SP at +248, N Z C V at +256.., V0..V31 at +512+16i
FMAP = HYB.get('FMAP', 0x10000)   # i32 table index per code word
NX, LSP, LN, LZ, LC, LV, LVR, LBB = 0, 31, 32, 33, 34, 35, 36, 68
T64 = [69, 70, 71, 72]; T32 = [73, 74, 75]; TV = 76; FA64, FB64, FR64, FA32, FB32, FR32 = 77, 78, 79, 80, 81, 82
FLAG_LOC = {'n': LN, 'z': LZ, 'c': LC, 'v': LV}

MEMREGS = os.environ.get('MEMREGS') == '1'   # the guest registers in memory at every use, the way a block JIT keeps them
S64, S32, SV = 83, 84, 85
def reg_home(l):  # (address, kind) of a guest register's local, or None
    if HYB:
        if l < 31: return HYB['X'] + 8 * l, 'i64'
        if l == 31: return HYB['SP'], 'i64'
        if 32 <= l < 36:  # the AAPCS64 keeps no flags across a call or a return, where the two modules meet: so this
            # module's own (after its table map) unless the layout names the lifted module's
            return HYB.get('NZCV'[l - 32], (HYB['FMAP'] + len(CODE) + 15 & ~15) + 4 * (l - 32)), 'i32'
        if 36 <= l < 68: return HYB['VR'] + 16 * (l - 36), 'v128'
        return None
    if l < 31: return STATE + 8 * l, 'i64'
    if l == 31: return STATE + 248, 'i64'
    if 32 <= l < 36: return STATE + 256 + 4 * (l - 32), 'i32'
    if 36 <= l < 68: return STATE + 512 + 16 * (l - 36), 'v128'
    return None
class Fn:
    def __init__(s, memregs=False): s.b = bytearray(); s.depth = 0; s.mr = memregs
    def op(s, *bs): s.b += bytes(bs)
    def get(s, l):
        h = reg_home(l) if s.mr else None
        if not h: s.b += b'\x20' + uleb(l); return
        s.i32c(h[0])
        s.b += {'i64': b'\x29\x03\x00', 'i32': b'\x28\x02\x00', 'v128': b'\xfd\x00\x04\x00'}[h[1]]
    def set(s, l):
        h = reg_home(l) if s.mr else None
        if not h: s.b += b'\x21' + uleb(l); return
        t = {'i64': S64, 'i32': S32, 'v128': SV}[h[1]]
        s.b += b'\x21' + uleb(t); s.i32c(h[0]); s.b += b'\x20' + uleb(t)
        s.b += {'i64': b'\x37\x03\x00', 'i32': b'\x36\x02\x00', 'v128': b'\xfd\x0b\x04\x00'}[h[1]]
    def tee(s, l):
        if s.mr and reg_home(l): raise Exception('tee of a register')
        s.b += b'\x22' + uleb(l)
    def i64c(s, v): s.b += b'\x42' + sleb(s64(v))
    def i32c(s, v): s.b += b'\x41' + sleb(s32(v))
    def mem(s, opc, align, off=0): s.b += bytes([opc]) + uleb(align) + uleb(off)
    def simd(s, n): s.b += b'\xfd' + uleb(n)

I64 = dict(add=0x7c, sub=0x7d, mul=0x7e, and_=0x83, or_=0x84, xor=0x85, shl=0x86, shr_s=0x87, shr_u=0x88, rotl=0x89, rotr=0x8a,
           eqz=0x50, eq=0x51, ne=0x52, lt_s=0x53, lt_u=0x54, gt_s=0x55, gt_u=0x56, le_s=0x57, le_u=0x58, ge_s=0x59, ge_u=0x5a, clz=0x79)
I32 = dict(add=0x6a, sub=0x6b, mul=0x6c, and_=0x71, or_=0x72, xor=0x73, shl=0x74, shr_s=0x75, shr_u=0x76, rotl=0x77, rotr=0x78,
           eqz=0x45, eq=0x46, ne=0x47, lt_s=0x48, lt_u=0x49, gt_s=0x4a, gt_u=0x4b, le_s=0x4c, le_u=0x4d, ge_s=0x4e, ge_u=0x4f, clz=0x67)

class Unsupported(Exception): pass

def regkind(i, r):
    n = i.reg_name(r)
    if n in ('sp', 'wsp'): return ('sp', 64 if n == 'sp' else 32, None)
    if n in ('xzr', 'wzr'): return ('zr', 64 if n == 'xzr' else 32, None)
    if n == 'fp': return ('x', 64, 29)
    if n == 'lr': return ('x', 64, 30)
    if n[0] in 'xw' and n[1:].isdigit(): return ('x', 64 if n[0] == 'x' else 32, int(n[1:]))
    if n[0] in 'vqdsbh' and n[1:].isdigit(): return ('v', {'v': 128, 'q': 128, 'd': 64, 's': 32, 'h': 16, 'b': 8}[n[0]], int(n[1:]))
    raise Unsupported('reg ' + n)

def translate(fstart, fend):
    f = Fn(MEMREGS)
    addrs = [a for a in range(fstart, fend, 4)]
    # basic blocks: starts at the function's start, at in-function branch targets and after branches
    leaders = {fstart}
    for a in addrs:
        i = insns.get(a)
        if not i: continue
        m = i.mnemonic
        if m in ('b', 'bl', 'cbz', 'cbnz', 'tbz', 'tbnz') or m.startswith('b.') or m in ('ret', 'br', 'blr', 'brk'):
            if a + 4 < fend: leaders.add(a + 4)
            if m != 'bl':
                for o in i.operands:
                    if o.type == A.ARM64_OP_IMM and fstart <= o.imm < fend and m != 'brk': leaders.add(o.imm)
    # a switch's jump table: clang's br x follows (within a few instructions) x = the table's base + an entry << 2
    def jtab(a):
        i = insns.get(a)
        if i is None or i.mnemonic != 'br': return False
        for b in range(a - 4, max(fstart, a - 16) - 4, -4):
            p = insns.get(b)
            if p is not None and p.mnemonic == 'add' and len(p.operands) == 3 and p.operands[0].reg == i.operands[0].reg \
                    and p.operands[2].type == A.ARM64_OP_REG and p.operands[2].shift.type == 1 and p.operands[2].shift.value == 2:
                return True
        return False
    if any(jtab(a) for a in addrs):
        leaders |= {a for a in addrs if a in insns}; inbr = True
    else: inbr = False
    bbs = sorted(leaders); bbi = {a: k for k, a in enumerate(bbs)}; nb = len(bbs)
    # registers the function names
    used = set(); written = set()
    for a in addrs:
        i = insns.get(a)
        if not i: continue
        try: rr, ww = i.regs_access()
        except cs.CsError: rr, ww = [], []
        for r in list(rr) + list(ww):
            try: k = regkind(i, r)
            except Unsupported: continue
            if k[0] == 'x': used.add(('x', k[2]))
            elif k[0] == 'sp': used.add(('sp', 0))
            elif k[0] == 'v': used.add(('v', k[2]))
        for r in ww:
            try: k = regkind(i, r)
            except Unsupported: continue
            if k[0] == 'x': written.add(('x', k[2]))
            elif k[0] == 'sp': written.add(('sp', 0))
            elif k[0] == 'v': written.add(('v', k[2]))
        if i.mnemonic in ('cmp', 'cmn', 'tst') or i.mnemonic in ('adds', 'subs', 'ands', 'bics', 'adcs', 'sbcs', 'ccmp', 'ccmn') or i.mnemonic.startswith('b.') or i.mnemonic in ('csel', 'csinc', 'csinv', 'csneg', 'cset', 'csetm', 'cinc', 'cinv', 'cneg'):
            for k in 'nzcv': used.add(('f', k))
            if i.mnemonic in ('cmp', 'cmn', 'tst', 'adds', 'subs', 'ands', 'bics', 'adcs', 'sbcs', 'ccmp', 'ccmn'):
                for k in 'nzcv': written.add(('f', k))
        if i.mnemonic in ('bl', 'blr', 'ret', 'br', 'b'):
            used.add(('x', 30))
        if i.mnemonic in ('bl', 'blr'): written.add(('x', 30))
    def addr_of(r):
        if r[0] == 'x': return reg_home(NX + r[1])[0]
        if r[0] == 'sp': return reg_home(LSP)[0]
        if r[0] == 'f': return reg_home(FLAG_LOC[r[1]])[0]
        return reg_home(LVR + r[1])[0]
    def loc_of(r):
        if r[0] == 'x': return NX + r[1]
        if r[0] == 'sp': return LSP
        if r[0] == 'f': return FLAG_LOC[r[1]]
        return LVR + r[1]
    def load_regs(rs):
        if MEMREGS: return
        for r in sorted(rs):
            f.i32c(addr_of(r))
            if r[0] == 'f': f.mem(0x28, 2)
            elif r[0] == 'v': f.simd(0); f.b += uleb(4) + uleb(0)
            else: f.mem(0x29, 3)
            f.set(loc_of(r))
    def store_regs(rs):
        if MEMREGS: return
        for r in sorted(rs):
            f.i32c(addr_of(r)); f.get(loc_of(r))
            if r[0] == 'f': f.mem(0x36, 2)
            elif r[0] == 'v': f.simd(11); f.b += uleb(4) + uleb(0)
            else: f.mem(0x37, 3)
    used |= written
    kf = fl.index(fstart)
    def count():
        if LIVE: f.i32c(CNT + 4 * kf); f.i32c(CNT + 4 * kf); f.mem(0x28, 2); f.i32c(1); f.op(I32['add']); f.mem(0x36, 2)
    if LIVE:
        count(); f.i32c(TIER + 4 * kf); f.mem(0x28, 2); f.op(0x22); f.b += uleb(T32[0]); f.op(0x04, 0x40)
        f.i64c(fstart); f.get(T32[0]); f.op(0x11); f.b += uleb(2) + uleb(0); f.op(0x1a, 0x0f, 0x0b)
    load_regs(used)

    # register reads/writes. get(i, op, w): the operand's value as i64 (w=64) or i32 (w=32)
    def rget(i, reg, w):
        kind, rw, n = regkind(i, reg)
        if kind == 'zr':
            f.i64c(0) if w == 64 else f.i32c(0); return
        f.get(LSP if kind == 'sp' else NX + n)
        if w == 32: f.op(0xa7)
    def rset_end(i, reg, w):  # value on stack (i64 when w == 64, i32 when 32: zero-extended)
        kind, rw, n = regkind(i, reg)
        if w == 32: f.op(0xad)
        if kind == 'zr': f.op(0x1a); return  # drop
        f.set(LSP if kind == 'sp' else NX + n)
    def width(i, reg): return regkind(i, reg)[1]
    def T(w): return I64 if w == 64 else I32
    def const(w, v): f.i64c(v) if w == 64 else f.i32c(v)
    def extended(i, o, w):  # a register operand with an extend (UXTB 1 UXTH 2 UXTW 3 UXTX 4 SXTB 5 SXTH 6 SXTW 7 SXTX 8)
        rget(i, o.reg, 64)
        e = o.ext
        if e in (1, 2, 3): f.i64c({1: 0xff, 2: 0xffff, 3: 0xffffffff}[e]); f.op(I64['and_'])
        elif e in (5, 6, 7): f.op({5: 0xc2, 6: 0xc3, 7: 0xc4}[e])  # i64.extend8_s, extend16_s, extend32_s
        if o.shift.type and o.shift.value: f.i64c(o.shift.value); f.op(I64['shl'])
        if w == 32: f.op(0xa7)
    # capstone shift types: LSL 1, MSL 2, LSR 3, ASR 4, ROR 5
    def shifted(i, o, w):
        if o.ext: return extended(i, o, w)
        rget(i, o.reg, w)
        if o.shift.type and o.shift.value:
            const(w, o.shift.value)
            f.op(T(w)[{1: 'shl', 3: 'shr_u', 4: 'shr_s', 5: 'rotr'}[o.shift.type]])
    def operand(i, o, w):
        if o.type == A.ARM64_OP_REG: shifted(i, o, w)
        elif o.type == A.ARM64_OP_IMM:
            v = o.imm
            if o.shift.type == 1: v <<= o.shift.value
            const(w, v)
        else: raise Unsupported('operand')
    def flags_nz(w, tmp):  # result in tmp
        f.get(tmp); const(w, 0); f.op(T(w)['lt_s']); f.set(LN)
        f.get(tmp); f.op(T(w)['eqz']); f.set(LZ)
    def addsub(i, w, sub, setflags, dst, a_op, b_op):
        if not setflags:
            operand(i, a_op, w); operand(i, b_op, w); f.op(T(w)['sub' if sub else 'add']); rset_end(i, dst.reg, w); return
        ta, tb, r = (FA64, FB64, FR64) if w == 64 else (FA32, FB32, FR32)
        operand(i, a_op, w); f.set(ta); operand(i, b_op, w); f.set(tb)
        f.get(ta); f.get(tb); f.op(T(w)['sub' if sub else 'add']); f.set(r)
        flags_nz(w, r)
        if sub:
            f.get(ta); f.get(tb); f.op(T(w)['ge_u']); f.set(LC)
            f.get(ta); f.get(tb); f.op(T(w)['xor']); f.get(ta); f.get(r); f.op(T(w)['xor']); f.op(T(w)['and_']); const(w, 0); f.op(T(w)['lt_s']); f.set(LV)
        else:
            f.get(r); f.get(ta); f.op(T(w)['lt_u']); f.set(LC)
            f.get(ta); f.get(tb); f.op(T(w)['xor']); const(w, -1); f.op(T(w)['xor']); f.get(ta); f.get(r); f.op(T(w)['xor']); f.op(T(w)['and_']); const(w, 0); f.op(T(w)['lt_s']); f.set(LV)
        if dst is not None: f.get(r); rset_end(i, dst.reg, w)
        last_cmp[0] = (w, ta, tb, 'sub' if sub else 'add')
    def cond(cc):  # pushes an i32 0/1
        lc = last_cmp[0]
        if lc and lc[3] == 'sub' and cc in (1, 2, 3, 4, 9, 10, 11, 12, 13, 14):
            w, ta, tb, _ = lc
            f.get(ta); f.get(tb)
            f.op(T(w)[{1: 'eq', 2: 'ne', 3: 'ge_u', 4: 'lt_u', 9: 'gt_u', 10: 'le_u', 11: 'ge_s', 12: 'lt_s', 13: 'gt_s', 14: 'le_s'}[cc]])
            return
        if lc and lc[3] == 'logic' and cc in (1, 2):
            w, tr, _, _ = lc
            f.get(tr); f.op(T(w)['eqz'])
            if cc == 2: f.op(I32['eqz'])
            return
        g = f.get
        if cc == 1: g(LZ)
        elif cc == 2: g(LZ); f.op(I32['eqz'])
        elif cc == 3: g(LC)
        elif cc == 4: g(LC); f.op(I32['eqz'])
        elif cc == 5: g(LN)
        elif cc == 6: g(LN); f.op(I32['eqz'])
        elif cc == 7: g(LV)
        elif cc == 8: g(LV); f.op(I32['eqz'])
        elif cc == 9: g(LC); g(LZ); f.op(I32['eqz']); f.op(I32['and_'])
        elif cc == 10: g(LC); f.op(I32['eqz']); g(LZ); f.op(I32['or_'])
        elif cc == 11: g(LN); g(LV); f.op(I32['eq'])
        elif cc == 12: g(LN); g(LV); f.op(I32['ne'])
        elif cc == 13: g(LZ); f.op(I32['eqz']); g(LN); g(LV); f.op(I32['eq']); f.op(I32['and_'])
        elif cc == 14: g(LZ); g(LN); g(LV); f.op(I32['ne']); f.op(I32['or_'])
        else: f.i32c(1)

    def base_wb(i, mo, delta):
        kind, rw, n = regkind(i, mo.mem.base)
        l = LSP if kind == 'sp' else NX + n
        f.get(l); f.i64c(delta); f.op(I64['add']); f.set(l)
    def ldst(i, store, regs, mo, size_override=None, signed=False, post=None, pre=False):
        # pre: the base moves by its disp first, then the access at the new base; post: the access, then the base moves
        # regs: list of register operands; consecutive at size each
        # (the address once, before the first load: ldp x0, x1, [x0] loads both from x0 as it was)
        m = mo.mem
        bk, _, bn = regkind(i, m.base)
        f.get(LSP if bk == 'sp' else NX + bn)
        if m.index:
            ik = regkind(i, m.index)
            f.get(NX + ik[2])
            if mo.ext == 3: f.i64c(0xffffffff); f.op(I64['and_'])
            elif mo.ext == 7: f.op(0xc4)
            if mo.shift.type and mo.shift.value: f.i64c(mo.shift.value); f.op(I64['shl'])
            f.op(I64['add'])
        d = 0 if (post is not None or pre) else m.disp
        if d: f.i64c(d); f.op(I64['add'])
        if len(regs) > 1: f.set(T64[3])
        for k, ro in enumerate(regs):
            kind, rw, n = regkind(i, ro.reg)
            sz = size_override or rw // 8
            off = k * sz
            if len(regs) > 1:
                f.get(T64[3])
                if off: f.i64c(off); f.op(I64['add'])
            f.op(0xa7)
            if kind == 'v':
                if store:
                    f.get(LVR + n)
                    if sz == 16: f.simd(11); f.b += uleb(0) + uleb(GB)
                    elif sz == 8: f.simd(91); f.b += uleb(0) + uleb(GB) + bytes([0])   # v128.store64_lane 0
                    elif sz == 4: f.simd(90); f.b += uleb(0) + uleb(GB) + bytes([0])
                    else: raise Unsupported('vstore size')
                else:
                    if sz == 16: f.simd(0); f.b += uleb(0) + uleb(GB)
                    elif sz == 8: f.simd(93); f.b += uleb(0) + uleb(GB)   # v128.load64_zero
                    elif sz == 4: f.simd(92); f.b += uleb(0) + uleb(GB)
                    else: raise Unsupported('vload size')
                    f.set(LVR + n)
                continue
            if store:
                if kind == 'zr': f.i64c(0)
                else: f.get(NX + n)
                f.mem({1: 0x3c, 2: 0x3d, 4: 0x3e, 8: 0x37}[sz], 0, GB)
            else:
                f.mem({(1, 0): 0x31, (2, 0): 0x33, (4, 0): 0x35, (8, 0): 0x29, (1, 1): 0x30, (2, 1): 0x32, (4, 1): 0x34}[(sz, int(signed))], 0, GB)
                if signed and rw == 32: f.i64c(0xffffffff); f.op(I64['and_'])
                if kind == 'zr': f.op(0x1a)
                else: f.set(NX + n)
        if post is not None: base_wb(i, mo, post)
    # control flow helpers: depth of the label for basic block j, seen from inside block k's code
    extra = [0]
    def br_to(cur, j):
        if j > cur:
            f.op(0x0c); f.b += uleb(j - cur - 1 + extra[0])
        else:
            count(); f.i32c(j); f.set(LBB); f.op(0x0c); f.b += uleb(nb - 1 - cur + extra[0])
    def exit_store(): store_regs(written)
    def call_known(t, tail):
        if t not in fidx: f.i64c(t); f.op(0x10, 0); return
        if CALLS and not tail: count()
        exit_store()
        if tail: f.op(0x12); f.b += uleb(fidx[t]); return
        f.op(0x10); f.b += uleb(fidx[t]); load_regs(used)
    def call_reg(i, reg, tail, link=None):
        kind, rw, n = regkind(i, reg)
        if CALLS and not tail: count()
        f.get(NX + n); f.set(T64[2]); f.get(NX + n); f.i64c(CB); f.op(I64['sub']); f.set(T64[3])
        if link is not None: f.i64c(link); f.set(NX + 30)
        if LIVE:   # the profile's targets: NTARGETS slots a site, a target in the first free one of four from its hash
            base = TGT + 8 * NTARGETS * len(SITES); SITES.append(i.address); m = 8 * NTARGETS - 1
            f.get(T64[2]); f.i64c(2); f.op(I64['shr_u']); f.op(0xa7); f.i32c(0x9e3779b1); f.op(I32['mul'])
            f.i32c(32 - NTARGETS.bit_length() + 1); f.op(I32['shr_u']); f.i32c(3); f.op(I32['shl']); f.set(T32[2])
            f.op(0x02, 0x40)
            for k in range(4):
                for _ in range(2):   # the slot's address: once to look, once to store
                    f.get(T32[2]); f.i32c(8 * k); f.op(I32['add']); f.i32c(m); f.op(I32['and_'])
                    if _ == 0: f.mem(0x29, 3, base); f.tee(T64[0]); f.get(T64[2]); f.op(I64['eq']); f.op(0x0d, 0); f.get(T64[0]); f.op(I64['eqz']); f.op(0x04, 0x40)
                f.get(T64[2]); f.mem(0x37, 3, base); f.op(0x0c, 1); f.op(0x0b)
            f.op(0x0b)
        exit_store()
        # TARGETS: the targets a profile saw at this site, called directly when the address is one of them (a
        # JIT's inline cache, decided at translation time); anything else goes through the table
        tg = [t for t in TARGETS.get(i.address, []) if t in fidx]
        for t in tg:
            f.get(T64[2]); f.i64c(t); f.op(I64['eq']); f.op(0x04, 0x40)
            if tail: f.op(0x12); f.b += uleb(fidx[t]); f.op(0x05)
            else: f.op(0x10); f.b += uleb(fidx[t]); f.op(0x05)
        f.i32c(0)  # call_indirect's table index: FMAP[(x - CB) >> 2], 0 out of range (the trap)
        f.get(T64[3]); f.i64c(len(CODE)); f.op(I64['lt_u'])
        f.op(0x04, 0x7f)  # if (result i32)
        f.get(T64[3]); f.i64c(2); f.op(I64['shr_u']); f.op(0xa7); f.i32c(2); f.op(I32['shl']); f.mem(0x28, 2, FMAP)
        f.op(0x05); f.i32c(0); f.op(0x0b)
        f.op(I32['add'])
        if tail:
            f.op(0x13); f.b += uleb(0) + uleb(0)
            for t in tg: f.op(0x0b)
            return
        f.op(0x11); f.b += uleb(0) + uleb(0)
        for t in tg: f.op(0x0b)
        load_regs(used)

    # the dispatch loop and the nested blocks
    f.op(0x03, 0x40)            # loop
    for _ in range(nb): f.op(0x02, 0x40)   # nb blocks
    f.get(LBB); f.op(0x0e); f.b += uleb(nb) + b''.join(uleb(k) for k in range(nb)) + uleb(nb - 1)
    unsupported = {}
    for k, a0 in enumerate(bbs):
        f.op(0x0b)  # end of block k: block k's code follows
        a1 = bbs[k + 1] if k + 1 < nb else fend
        last_cmp = [None]
        a = a0; ended = False
        while a < a1:
            i = insns.get(a)
            if i is None:
                f.i64c(a); f.op(0x10, 0); ended = True; a += 4; continue
            m = i.mnemonic; ops = i.operands
            start_len = len(f.b)
            try:
                isv = any(o.type == A.ARM64_OP_REG and regkind(i, o.reg)[0] == 'v' for o in ops)
                if isv and m in ('add', 'sub', 'mul') and ops[0].vas in (1, 9, 12):
                    vas = ops[0].vas; dn, an, bn = (regkind(i, o.reg)[2] for o in ops[:3])
                    if m == 'mul' and vas == 1:   # no i8x16.mul: the even bytes from i16x8.mul, the odd ones shifted down and back
                        f.get(LVR + an); f.get(LVR + bn); f.simd(0x95); f.b += b'\xfd\x0c' + bytes([0xff, 0] * 8); f.simd(0x4e)
                        f.get(LVR + an); f.i32c(8); f.simd(0x8d); f.get(LVR + bn); f.i32c(8); f.simd(0x8d); f.simd(0x95); f.i32c(8); f.simd(0x8b)
                        f.simd(0x50)
                    else:
                        f.get(LVR + an); f.get(LVR + bn)
                        f.simd({('add', 1): 0x6e, ('sub', 1): 0x71, ('add', 9): 0xae, ('sub', 9): 0xb1, ('mul', 9): 0xb5, ('add', 12): 0xce, ('sub', 12): 0xd1, ('mul', 12): 0xd5}[(m, vas)])
                    f.set(LVR + dn)
                elif m == 'movi' and ops[0].vas in (1, 9) and ops[1].type == A.ARM64_OP_IMM:
                    vn = regkind(i, ops[0].reg)[2]; v = ops[1].imm; sh = ops[1].shift.value
                    if ops[1].shift.type == A.ARM64_SFT_LSL: v <<= sh
                    elif ops[1].shift.type == A.ARM64_SFT_MSL: v = (v << sh) | ((1 << sh) - 1)   # (msl shifts ones in)
                    if ops[0].vas == 1: f.i32c(v & 0xff); f.simd(0x0f)
                    else: f.i32c(v); f.simd(0x11)
                    f.set(LVR + vn)
                elif isv and m not in ('mov', 'dup', 'movi', 'ldr', 'str', 'ldp', 'stp', 'ldur', 'stur'): raise Unsupported(m)
                elif m == 'nop': pass
                elif m in ('mov', 'movz', 'movn'):
                    d = ops[0]; w = width(i, d.reg)
                    if regkind(i, d.reg)[0] == 'v':
                        s = ops[1]
                        if s.type == A.ARM64_OP_REG and regkind(i, s.reg)[0] == 'v' and d.vector_index == -1 and s.vector_index == -1:
                            f.get(LVR + regkind(i, s.reg)[2]); f.set(LVR + regkind(i, d.reg)[2])
                        elif s.type == A.ARM64_OP_REG and regkind(i, s.reg)[0] == 'v' and d.vector_index == -1 and width(i, d.reg) in (32, 64):
                            # (mov d0, v1.d[1]: the lane into a scalar, the rest of the register zero)
                            w64 = width(i, d.reg) == 64
                            const(64 if w64 else 32, 0); f.simd(18 if w64 else 17)
                            f.get(LVR + regkind(i, s.reg)[2]); f.simd(29 if w64 else 27); f.b += bytes([s.vector_index])
                            f.simd(30 if w64 else 28); f.b += bytes([0]); f.set(LVR + regkind(i, d.reg)[2])
                        elif s.type == A.ARM64_OP_REG and d.vector_index != -1 and regkind(i, s.reg)[:2] == ('x', 64):
                            vn = regkind(i, d.reg)[2]
                            f.get(LVR + vn); rget(i, s.reg, 64); f.simd(30); f.b += bytes([d.vector_index]); f.set(LVR + vn)
                        else: raise Unsupported('vmov')
                    elif ops[1].type == A.ARM64_OP_IMM:
                        v = ops[1].imm
                        if ops[1].shift.type == 1: v <<= ops[1].shift.value
                        if m == 'movn': v = ~v
                        const(w, v); rset_end(i, d.reg, w)
                    else:
                        if regkind(i, ops[1].reg)[0] == 'v': raise Unsupported('mov from v')
                        rget(i, ops[1].reg, w); rset_end(i, d.reg, w)
                elif m == 'movk':
                    d = ops[0]; w = width(i, d.reg); sh = ops[1].shift.value if ops[1].shift.type else 0
                    rget(i, d.reg, w); const(w, ~(0xffff << sh)); f.op(T(w)['and_']); const(w, ops[1].imm << sh); f.op(T(w)['or_']); rset_end(i, d.reg, w)
                elif m in ('add', 'sub', 'adds', 'subs') and regkind(i, ops[0].reg)[0] != 'v':
                    w = width(i, ops[0].reg)
                    addsub(i, w, m.startswith('sub'), m.endswith('s'), ops[0], ops[1], ops[2])
                elif m in ('cmp', 'cmn'):
                    w = width(i, ops[0].reg)
                    addsub(i, w, m == 'cmp', True, None, ops[0], ops[1])
                elif m in ('and', 'orr', 'eor', 'ands', 'tst', 'bic', 'orn', 'eon') and regkind(i, ops[0].reg)[0] != 'v':
                    if m == 'tst': d, a_, b_ = None, ops[0], ops[1]
                    else: d, a_, b_ = ops
                    w = width(i, a_.reg if d is None else d.reg)
                    operand(i, a_, w); operand(i, b_, w)
                    if m in ('bic', 'orn', 'eon'): const(w, -1); f.op(T(w)['xor'])
                    f.op(T(w)[{'and': 'and_', 'ands': 'and_', 'tst': 'and_', 'bic': 'and_', 'orr': 'or_', 'orn': 'or_', 'eor': 'xor', 'eon': 'xor'}[m]])
                    if m in ('ands', 'tst'):
                        tr = FR64 if w == 64 else FR32; f.set(tr); flags_nz(w, tr); f.i32c(0); f.set(LC); f.i32c(0); f.set(LV)
                        last_cmp[0] = (w, tr, None, 'logic')
                        if d is not None: f.get(tr); rset_end(i, d.reg, w)
                    else: rset_end(i, d.reg, w)
                elif m in ('lsl', 'lsr', 'asr', 'ror'):
                    d = ops[0]; w = width(i, d.reg)
                    rget(i, ops[1].reg, w)
                    if ops[2].type == A.ARM64_OP_IMM: const(w, ops[2].imm)
                    else: rget(i, ops[2].reg, w)
                    f.op(T(w)[{'lsl': 'shl', 'lsr': 'shr_u', 'asr': 'shr_s', 'ror': 'rotr'}[m]]); rset_end(i, d.reg, w)
                elif m in ('mul', 'madd', 'msub', 'mneg'):
                    d = ops[0]; w = width(i, d.reg)
                    if m in ('madd', 'msub'): rget(i, ops[3].reg, w)
                    rget(i, ops[1].reg, w); rget(i, ops[2].reg, w); f.op(T(w)['mul'])
                    if m == 'madd': f.op(T(w)['add'])
                    if m == 'msub': f.op(T(w)['sub'])
                    if m == 'mneg': raise Unsupported('mneg')
                    rset_end(i, d.reg, w)
                elif m in ('umaddl', 'smaddl', 'umull', 'smull'):
                    d = ops[0]
                    if m in ('umaddl', 'smaddl'): rget(i, ops[3].reg, 64)
                    for o in ops[1:3]:
                        rget(i, o.reg, 32); f.op(0xad if m[0] == 'u' else 0xac)
                    f.op(I64['mul'])
                    if m in ('umaddl', 'smaddl'): f.op(I64['add'])
                    rset_end(i, d.reg, 64)
                elif m == 'bfi':
                    d = ops[0]; w = width(i, d.reg); lsb, wd = ops[2].imm, ops[3].imm
                    mask = ((1 << wd) - 1) << lsb
                    rget(i, d.reg, w); const(w, ~mask); f.op(T(w)['and_'])
                    rget(i, ops[1].reg, w); const(w, lsb); f.op(T(w)['shl']); const(w, mask); f.op(T(w)['and_']); f.op(T(w)['or_'])
                    rset_end(i, d.reg, w)
                elif m in ('sxtw', 'sxtb', 'sxth'):
                    d = ops[0]; w = width(i, d.reg)
                    rget(i, ops[1].reg, 64); f.op({'sxtb': 0xc2, 'sxth': 0xc3, 'sxtw': 0xc4}[m])
                    if w == 32: f.op(0xa7)
                    rset_end(i, d.reg, w)
                elif m in ('uxtw', 'uxtb', 'uxth'):
                    d = ops[0]; w = width(i, d.reg)
                    rget(i, ops[1].reg, w); const(w, {'uxtb': 0xff, 'uxth': 0xffff, 'uxtw': 0xffffffff}[m]); f.op(T(w)['and_'])
                    rset_end(i, d.reg, w)
                elif m in ('ubfx', 'sbfx', 'ubfiz'):
                    d = ops[0]; w = width(i, d.reg); lsb, wd = ops[2].imm, ops[3].imm
                    rget(i, ops[1].reg, w)
                    if m == 'ubfx': const(w, lsb); f.op(T(w)['shr_u']); const(w, (1 << wd) - 1); f.op(T(w)['and_'])
                    elif m == 'sbfx': const(w, w - lsb - wd); f.op(T(w)['shl']); const(w, w - wd); f.op(T(w)['shr_s'])
                    else: const(w, (1 << wd) - 1); f.op(T(w)['and_']); const(w, lsb); f.op(T(w)['shl'])
                    rset_end(i, d.reg, w)
                elif m in ('csel', 'csinc', 'csinv', 'csneg'):
                    d = ops[0]; w = width(i, d.reg)
                    rget(i, ops[1].reg, w); rget(i, ops[2].reg, w)
                    if m == 'csinc': const(w, 1); f.op(T(w)['add'])
                    if m == 'csinv': const(w, -1); f.op(T(w)['xor'])
                    if m == 'csneg': raise Unsupported('csneg')
                    cond(i.cc); f.op(0x1b); rset_end(i, d.reg, w)
                elif m in ('cset', 'csetm', 'cinc'):
                    d = ops[0]; w = width(i, d.reg)
                    if m == 'cinc':
                        rget(i, ops[1].reg, w); cond(i.cc)
                        if w == 64: f.op(0xad)
                        f.op(T(w)['add'])
                    else:
                        cond(i.cc)
                        if w == 64: f.op(0xad)
                        if m == 'csetm': raise Unsupported('csetm')
                    rset_end(i, d.reg, w)
                elif m in ('adrp', 'adr'):
                    f.i64c(ops[1].imm); rset_end(i, ops[0].reg, 64)
                elif m in ('ldr', 'str', 'ldur', 'stur', 'ldrb', 'strb', 'ldrh', 'strh', 'ldrsw', 'ldrsb', 'ldrsh', 'ldurb', 'sturb'):
                    store = m.startswith('st')
                    if ops[1].type != A.ARM64_OP_MEM: raise Unsupported('ldr literal')
                    sz = {'b': 1, 'h': 2}.get(m.rstrip('w')[-1]) if m not in ('ldr', 'str', 'ldur', 'stur') else None
                    if m == 'ldrsw': sz = 4
                    if m in ('ldrsb',): sz = 1
                    if m in ('ldrsh',): sz = 2
                    signed = m.startswith('ldrs')
                    post = ops[2].imm if len(ops) > 2 and ops[2].type == A.ARM64_OP_IMM else None
                    pre = i.writeback and post is None
                    if pre: base_wb(i, ops[1], ops[1].mem.disp)
                    ldst(i, store, [ops[0]], ops[1], sz, signed, post, pre)
                elif m in ('ldp', 'stp'):
                    store = m == 'stp'
                    post = ops[3].imm if len(ops) > 3 and ops[3].type == A.ARM64_OP_IMM else None
                    pre = i.writeback and post is None
                    mo = ops[2]
                    if pre: base_wb(i, mo, mo.mem.disp)
                    ldst(i, store, [ops[0], ops[1]], mo, None, False, post, pre)
                elif m == 'dup' and ops[1].type == A.ARM64_OP_REG and regkind(i, ops[1].reg)[0] == 'x':
                    vn = regkind(i, ops[0].reg)[2]
                    if ops[0].vas == 12: rget(i, ops[1].reg, 64); f.simd(18)
                    elif ops[0].vas == 9: rget(i, ops[1].reg, 32); f.simd(17)
                    else: raise Unsupported('dup vas')
                    f.set(LVR + vn)
                elif m == 'movi' and ops[0].vas in (12, 0) and ops[1].imm == 0:
                    vn = regkind(i, ops[0].reg)[2]; f.i64c(0); f.simd(18); f.set(LVR + vn)
                elif m == 'b':
                    t = ops[0].imm
                    if fstart <= t < fend: br_to(k, bbi[t])
                    else: call_known(t, True)
                    ended = True
                elif m.startswith('b.'):
                    t = ops[0].imm
                    cond(i.cc)
                    if fstart <= t < fend:
                        j = bbi[t]
                        if j > k: f.op(0x0d); f.b += uleb(j - k - 1)
                        else:
                            f.op(0x04, 0x40); extra[0] = 1; br_to(k, j); extra[0] = 0; f.op(0x0b)
                    else:
                        f.op(0x04, 0x40); call_known(t, True); f.op(0x0b)
                elif m in ('cbz', 'cbnz'):
                    w = width(i, ops[0].reg); rget(i, ops[0].reg, w); f.op(T(w)['eqz'])
                    if m == 'cbnz': f.op(I32['eqz'])
                    t = ops[1].imm; j = bbi[t]
                    if j > k: f.op(0x0d); f.b += uleb(j - k - 1)
                    else: f.op(0x04, 0x40); extra[0] = 1; br_to(k, j); extra[0] = 0; f.op(0x0b)
                elif m in ('tbz', 'tbnz'):
                    rget(i, ops[0].reg, 64); f.i64c(ops[1].imm); f.op(I64['shr_u']); f.i64c(1); f.op(I64['and_']); f.op(0xa7)
                    if m == 'tbz': f.op(I32['eqz'])
                    t = ops[2].imm; j = bbi[t]
                    if j > k: f.op(0x0d); f.b += uleb(j - k - 1)
                    else: f.op(0x04, 0x40); extra[0] = 1; br_to(k, j); extra[0] = 0; f.op(0x0b)
                elif m == 'bl':
                    f.i64c(a + 4); f.set(NX + 30); call_known(ops[0].imm, False)
                elif m == 'blr':
                    call_reg(i, ops[0].reg, False, a + 4)
                elif m == 'br' and inbr and jtab(a):   # inside the function: its block (every address leads one); else a tail call
                    n = regkind(i, ops[0].reg)[2]
                    f.get(NX + n); f.i64c(fstart); f.op(I64['sub']); f.i64c(fend - fstart); f.op(I64['lt_u']); f.op(0x04, 0x40)
                    count(); f.get(NX + n); f.i64c(fstart); f.op(I64['sub']); f.i64c(2); f.op(I64['shr_u']); f.op(0xa7); f.set(LBB)
                    f.op(0x0c); f.b += uleb(nb - 1 - k + 1); f.op(0x0b)
                    call_reg(i, ops[0].reg, True); ended = True
                elif m == 'br':
                    call_reg(i, ops[0].reg, True); ended = True
                elif m == 'ret':
                    exit_store(); f.op(0x0f); ended = True
                elif m == 'brk':
                    f.i64c(a); f.op(0x10, 0); ended = True
                else:
                    raise Unsupported(m)
            except Unsupported as ex:
                del f.b[start_len:]
                unsupported[m] = unsupported.get(m, 0) + 1
                f.i64c(a); f.op(0x10, 0)
            a += 4
        if not ended and k + 1 == nb:
            call_known(fend, True)  # falls through into the next function
    f.op(0x0b)   # end loop
    f.op(0x0b)   # end function
    return f.b, unsupported

bodies = []; allun = {}
def hot_stub(a):  # the lifted module has this function: hand it over with the registers in memory
    # the chunk straight (no lookup); when it left by a branch rather than a ret (bit 0 clear), a_run goes on there
    f = Fn(); f.i64c(a); f.op(0x10); f.b += uleb(2 + HOTL.index(hot_chunk(a))); f.tee(T64[0]); f.i64c(1); f.op(I64['and_']); f.op(I64['eqz'])
    f.op(0x04, 0x40); f.get(T64[0]); f.op(0x10, 1); f.op(0x1a, 0x0b); f.op(0x0b); return f.b, {}
for k in range(len(fl) - 1):
    body, un = hot_stub(fl[k]) if HYB and hot_chunk(fl[k]) is not None else translate(fl[k], fl[k + 1])
    for m, n in un.items(): allun[m] = allun.get(m, 0) + n
    bodies.append(body)
print('unsupported (trap if reached):', ' '.join('%s:%d' % kv for kv in sorted(allun.items())), file=sys.stderr)

# --- module ---------------------------------------------------------------------------------------------------------
def sec(n, b): return bytes([n]) + uleb(len(b)) + b
def vec(items): return uleb(len(items)) + b''.join(items)
types = vec([b'\x60' + vec([]) + vec([]),                 # 0: () -> ()
             b'\x60' + vec([b'\x7e']) + vec([]),          # 1: (i64) -> ()   trap
             b'\x60' + vec([b'\x7e']) + vec([b'\x7e']),   # 2: (i64) -> i64  run
             ])
imports = [b'\x03env' + b'\x04trap' + b'\x00' + uleb(1)]
if HYB:
    imports += [b'\x03env' + b'\x03hot' + b'\x00' + uleb(2)]
    imports += [b'\x03env' + uleb(len(b'h_%x' % a)) + b'h_%x' % a + b'\x00' + uleb(2) for a in HOTL]
    imports += [b'\x03env' + b'\x06memory' + b'\x02\x00' + uleb(300 * 16)]
imports = vec(imports)
nguest = len(bodies)
# functions: guest ones (type 0), then run (type 2), setup (type 0), trapstub (type 0, table slot 0)
funcs_sec = vec([uleb(0)] * nguest + [uleb(2), uleb(0), uleb(0)] + ([uleb(2)] if HYB or LIVE else []))
RUN, SETUP, TRAPSTUB, JIT = nguest + NIMP, nguest + NIMP + 1, nguest + NIMP + 2, nguest + NIMP + 3
table = vec([b'\x70\x00' + uleb(nguest + 1)])
memory = vec([] if HYB else [b'\x00' + uleb(300 * 16)])
exports = vec([b'\x03run\x00' + uleb(RUN), b'\x05setup\x00' + uleb(SETUP), b'\x06memory\x02' + uleb(0)] + ([b'\x03jit\x00' + uleb(JIT)] if HYB or LIVE else [])
               + ([b'\x19__indirect_function_table\x01\x00'] if LIVE else []))
elem = vec([b'\x00' + b'\x41\x00\x0b' + vec([uleb(TRAPSTUB)] + [uleb(fidx[a]) for a in fl[:-1]])])
# table index of guest function k is k+1; FMAP[(a - CB)/4] = that index
fmap = bytearray(4 * (len(CODE) // 4))
for k, a in enumerate(fl[:-1]): struct.pack_into('<I', fmap, 4 * ((a - CB) // 4), k + 1)
def code_body(locals_, body): b = vec(locals_) + body; return uleb(len(b)) + b
LOCALS = [uleb(32) + b'\x7e', uleb(4) + b'\x7f', uleb(32) + b'\x7b', uleb(1) + b'\x7f', uleb(4) + b'\x7e', uleb(3) + b'\x7f', uleb(1) + b'\x7b', uleb(3) + b'\x7e', uleb(3) + b'\x7f', uleb(1) + b'\x7e', uleb(1) + b'\x7f', uleb(1) + b'\x7b']
codes = [code_body(LOCALS, b) for b in bodies]
MEM_MB = 256
run = Fn(); XA = reg_home(0)[0]
for r in range(31): run.i32c(XA + 8 * r); run.i64c(0); run.mem(0x37, 3)
run.i32c(XA); run.get(0); run.mem(0x37, 3)
run.i32c(reg_home(LSP)[0]); run.i64c((MEM_MB << 20) - 4096); run.mem(0x37, 3)
run.op(0x10); run.b += uleb(fidx[entry])
run.i32c(XA); run.mem(0x29, 3); run.op(0x0b)
codes.append(code_body([], bytes(run.b)))
codes.append(code_body([], b'\x0b'))
ts = Fn(); ts.i64c(0); ts.op(0x10, 0); ts.op(0x00, 0x0b)
codes.append(code_body([], bytes(ts.b)))
if HYB or LIVE:  # jit(pc): the guest function at pc, through the table; then x30 (where it returned to) with bit 0 set
    j = Fn()
    j.i32c(0); j.get(0); j.i64c(CB); j.op(I64['sub']); j.i64c(len(CODE)); j.op(I64['lt_u'])
    j.op(0x04, 0x7f); j.get(0); j.i64c(CB); j.op(I64['sub']); j.i64c(2); j.op(I64['shr_u']); j.op(0xa7); j.i32c(2); j.op(I32['shl']); j.mem(0x28, 2, FMAP)
    j.op(0x05); j.i32c(0); j.op(0x0b); j.op(I32['add'])
    j.op(0x11); j.b += uleb(0) + uleb(0)
    j.i32c(XA + 240); j.mem(0x29, 3); j.i64c(1); j.op(I64['or_']); j.op(0x0b)
    codes.append(code_body([], bytes(j.b)))
datas = [] if HYB else [b'\x00\x41' + sleb(s32(va + GB)) + b'\x0b' + uleb(len(b)) + b for va, b, ms, fl_ in loads if b]
datas.append(b'\x00\x41' + sleb(FMAP) + b'\x0b' + uleb(len(fmap)) + bytes(fmap))
mod = b'\x00asm\x01\x00\x00\x00' + sec(1, types) + sec(2, imports) + sec(3, funcs_sec) + sec(4, table) + sec(5, memory) + sec(7, exports) + sec(9, elem) + sec(10, vec(codes)) + sec(11, vec(datas))
open(OUT, 'wb').write(mod)
if LIVE:
    assert 8 * NTARGETS * len(SITES) <= CNT - TGT, 'too many call sites for TGT: a smaller NTARGETS'
    open(OUT + '.sites', 'w').write(''.join('%x\n' % a for a in SITES))
    open(OUT + '.funcs', 'w').write(''.join('%x\n' % a for a in fl[:-1]))
print('%d functions, %d bytes' % (nguest, len(mod)), file=sys.stderr)
