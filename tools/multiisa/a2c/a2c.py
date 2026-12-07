#!/usr/bin/env python3
# a2c: translate a static AArch64 Linux ELF ahead of time to C, for wasm32-wasi (a demo translator in the
# spirit of rv2c; decoding by Capstone). One C function holds the whole program: direct branches are
# gotos, a call (bl/blr) is a nested call of that function until the callee returns, indirect jumps go
# through a switch over the addresses that may be jumped to (adr/adrp constants, code addresses in data,
# jump tables, call targets).
# SPDX-License-Identifier: GPL-2.0-or-later
import os, struct, sys
import capstone
from capstone import arm64 as A

def sx(v, b):
    v &= (1 << b) - 1
    return v - (1 << b) if v >> (b - 1) else v

class Elf:
    def __init__(self, data):
        self.d = data
        assert data[:4] == b'\x7fELF' and data[4] == 2
        (self.type, self.machine, _, self.entry, self.phoff, _, _, _, self.phentsize, self.phnum) = struct.unpack_from('<HHIQQQIHHH', data, 16)
        assert self.machine == 183, 'not aarch64'
        self.ph = [struct.unpack_from('<IIQQQQQQ', data, self.phoff + i * self.phentsize) for i in range(self.phnum)]
        self.loads = [(va, data[off:off + fs], ms, fl) for (t, fl, off, va, pa, fs, ms, al) in self.ph if t == 1]

def regnum(n):
    if n in ('fp', 'x29', 'w29'): return 29
    if n in ('lr', 'x30', 'w30'): return 30
    return int(n[1:])

def is64(n): return n[0] == 'x' or n in ('fp', 'lr', 'sp', 'xzr')

def R(n):
    if n in ('xzr',): return '0ULL'
    if n in ('wzr',): return '0U'
    if n == 'sp': return 'SP'
    if n == 'wsp': return '((u32)SP)'
    if n[0] == 'w': return f'((u32)X[{regnum(n)}])'
    return f'X[{regnum(n)}]'

def SETR(n, e):
    if n in ('xzr', 'wzr'): return f'(void)({e});'
    if n == 'sp': return f'SP=(u64)({e});'
    if n == 'wsp': return f'SP=(u32)({e});'
    if n[0] == 'w': return f'X[{regnum(n)}]=(u32)({e});'
    return f'X[{regnum(n)}]=(u64)({e});'

def vreg(n): return int(n[1:])

VAS = {A.ARM64_VAS_16B: (1, 16), A.ARM64_VAS_8B: (1, 8), A.ARM64_VAS_8H: (2, 16), A.ARM64_VAS_4H: (2, 8),
       A.ARM64_VAS_4S: (4, 16), A.ARM64_VAS_2S: (4, 8), A.ARM64_VAS_2D: (8, 16), A.ARM64_VAS_1D: (8, 8),
       A.ARM64_VAS_1S: (4, 4), A.ARM64_VAS_1H: (2, 2), A.ARM64_VAS_1B: (1, 1)}
CC = {A.ARM64_CC_EQ: 'C_EQ', A.ARM64_CC_NE: 'C_NE', A.ARM64_CC_HS: 'C_HS', A.ARM64_CC_LO: 'C_LO', A.ARM64_CC_MI: 'C_MI',
      A.ARM64_CC_PL: 'C_PL', A.ARM64_CC_VS: 'C_VS', A.ARM64_CC_VC: 'C_VC', A.ARM64_CC_HI: 'C_HI', A.ARM64_CC_LS: 'C_LS',
      A.ARM64_CC_GE: 'C_GE', A.ARM64_CC_LT: 'C_LT', A.ARM64_CC_GT: 'C_GT', A.ARM64_CC_LE: 'C_LE', A.ARM64_CC_AL: 'C_AL'}

class Unsupported(Exception): pass

def main():
    src, dst = sys.argv[1], sys.argv[2]
    e = Elf(open(src, 'rb').read())
    md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM); md.detail = True
    code = {}
    texts = [(va, b) for (va, b, ms, fl) in e.loads if fl & 1]
    for va, b in texts:
        for off in range(0, len(b) - 3, 4):
            l = list(md.disasm(b[off:off + 4], va + off))
            code[va + off] = l[0] if l else None
    lo = min(code); hi = max(code) + 4
    incode = lambda a: lo <= a < hi and a % 4 == 0 and code.get(a) is not None
    def rd32(a):
        for va, b, ms, fl in e.loads:
            if va <= a and a + 4 <= va + len(b): return struct.unpack_from('<I', b, a - va)[0]
        return None
    def rdn(a, n, signed=False):
        for va, b, ms, fl in e.loads:
            if va <= a and a + n <= va + len(b): return int.from_bytes(b[a - va:a - va + n], 'little', signed=signed)
        return None
    # ---- targets ----
    labels = set(); disp = {e.entry}
    def adrp_target(ins):
        w = struct.unpack('<I', bytes(ins.bytes))[0]
        imm = sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21) << 12
        return ((ins.address & ~0xfff) + imm) & (2**64 - 1)
    pages = {}
    order = sorted(code)
    for i, a in enumerate(order):
        ins = code[a]
        if ins is None: continue
        m = ins.mnemonic; ops = ins.operands
        if m == 'adr' and incode(ops[1].imm): disp.add(ops[1].imm)
        if m == 'adrp': pages[ins.reg_name(ops[0].reg)] = adrp_target(ins)
        elif m == 'add' and len(ops) == 3 and ops[2].type == A.ARM64_OP_IMM and ops[1].type == A.ARM64_OP_REG and ins.reg_name(ops[1].reg) in pages:
            t = pages[ins.reg_name(ops[1].reg)] + (ops[2].imm << (ops[2].shift.value if ops[2].shift.type else 0))
            if incode(t): disp.add(t)
        if m in ('b', 'bl') or m.startswith('b.') or m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
            t = ops[-1].imm; labels.add(t)
            if m == 'bl': disp.add(t)
        if m in ('bl', 'blr'): labels.add(a + 4)
        if m == 'br':
            # a jump table: adr T / adr B / ldr{b,h,sw} [T, I...] / add B, B, E{, lsl #2} / br B
            win = [code.get(order[k]) for k in range(max(0, i - 8), i)]
            adrs = {ins2.reg_name(ins2.operands[0].reg): ins2.operands[1].imm for ins2 in win if ins2 is not None and ins2.mnemonic == 'adr'}
            ld = [ins2 for ins2 in win if ins2 is not None and ins2.mnemonic in ('ldrb', 'ldrh', 'ldrsw') and ins2.operands[1].type == A.ARM64_OP_MEM]
            bound = None
            for k in range(i - 1, max(0, i - 16), -1):
                c2 = code.get(order[k])
                if c2 is not None and c2.mnemonic == 'cmp' and c2.operands[1].type == A.ARM64_OP_IMM: bound = c2.operands[1].imm + 1; break
            reg = ins.reg_name(ops[0].reg)
            if ld and reg in adrs:
                l2 = ld[-1]; tb = adrs.get(l2.reg_name(l2.operands[1].mem.base)); base = adrs[reg]
                sz = {'ldrb': 1, 'ldrh': 2, 'ldrsw': 4}[l2.mnemonic]; scale = 1 if l2.mnemonic == 'ldrsw' else 4
                if tb is not None:
                    for k in range(bound or 256):
                        v = rdn(tb + k * sz, sz, signed=(sz == 4))
                        if v is None: break
                        t = base + v * scale
                        if not incode(t):
                            if bound: raise Unsupported(f'jump table at {tb:#x}: entry {k} -> {t:#x}')
                            break
                        disp.add(t)
                    continue
            # a call through a register that is not a table: code addresses in data and adr constants cover it
    for va, b, ms, fl in e.loads:
        if fl & 1: continue
        for off in range(0, len(b) - 7, 8):
            v = struct.unpack_from('<Q', b, off)[0]
            if incode(v): disp.add(v)
    labels |= disp
    out = []
    W = out.append
    def lab(t): return f'goto L{t:x};' if t in labels else f'{{pc=0x{t:x}ULL;goto dispatch;}}'
    unsup = {}
    def opv(ins, o, w):
        T = 'u64' if w == 64 else 'u32'; S = 'i64' if w == 64 else 'i32'
        if o.type == A.ARM64_OP_IMM:
            v = o.imm << (o.shift.value if o.shift.type == A.ARM64_SFT_LSL else 0)
            return f'(({T})0x{v & ((1 << w) - 1):x}ULL)'
        n = ins.reg_name(o.reg); v = R(n)
        if o.ext:
            ext = {A.ARM64_EXT_UXTB: 'u8', A.ARM64_EXT_UXTH: 'u16', A.ARM64_EXT_UXTW: 'u32', A.ARM64_EXT_UXTX: 'u64',
                   A.ARM64_EXT_SXTB: 'i8', A.ARM64_EXT_SXTH: 'i16', A.ARM64_EXT_SXTW: 'i32', A.ARM64_EXT_SXTX: 'i64'}[o.ext]
            v = f'(({T})({S})({ext})({v}))' if ext[0] == 'i' else f'(({T})({ext})({v}))'
            if o.shift.type: v = f'(({T})({v}<<{o.shift.value}))'
            return v
        v = f'(({T}){v})'
        if o.shift.type:
            s = o.shift.value
            v = {A.ARM64_SFT_LSL: f'(({T})({v}<<{s}))', A.ARM64_SFT_LSR: f'(({T})({v}>>{s}))', A.ARM64_SFT_ASR: f'(({T})(({S}){v}>>{s}))',
                 A.ARM64_SFT_ROR: f'ROR{w}({v},{s})'}[o.shift.type]
        return v
    def ea(ins, o):
        m = o.mem; base = R(ins.reg_name(m.base))
        if m.index:
            n = ins.reg_name(m.index); v = R(n)
            if o.ext:
                ext = {A.ARM64_EXT_UXTW: 'u32', A.ARM64_EXT_SXTW: 'i32', A.ARM64_EXT_UXTX: 'u64', A.ARM64_EXT_SXTX: 'i64'}[o.ext]
                v = f'((u64)(i64)({ext})({v}))' if ext[0] == 'i' else f'((u64)({ext})({v}))'
            s = o.shift.value if o.shift.type else 0
            return f'({base}+({v}<<{s}))'
        return f'({base}+(u64){m.disp}LL)'
    for a in order:
        ins = code[a]
        if a in labels: W(f'L{a:x}:')
        if ins is None: W(f'trap(0x{a:x}ULL,"undecoded");'); continue
        m = ins.mnemonic; ops = ins.operands; nx = a + 4
        try:
            body = one(ins, m, ops, a, nx, opv, ea, lab, adrp_target)
        except (Unsupported, KeyError, IndexError, AttributeError, ValueError, TypeError) as ex:
            unsup[m] = unsup.get(m, 0) + 1
            body = f'trap(0x{a:x}ULL,"not translated: {m} {ins.op_str}");'
        W(f'/*{a:x} {m} {ins.op_str}*/ ' + body)
    hdr = ['#include "a2c-rt.h"']
    for i, (va, b, ms, fl) in enumerate(e.loads):
        hdr.append(f'static const unsigned char seg{i}[] = {{' + ','.join(str(x) for x in b) + '};')
    hdr.append('const struct a_seg a_segs[] = {' + ','.join(f'{{0x{va:x}ULL,seg{i},{len(b)},{ms}}}' for i, (va, b, ms, fl) in enumerate(e.loads)) + '};')
    hdr.append(f'const int a_nsegs = {len(e.loads)};')
    phdr = next((va + (e.phoff - 0) for (va, b, ms, fl) in e.loads if False), 0)
    # AT_PHDR: the program headers as loaded (in the first segment, at its file offset)
    first = min(e.loads, key=lambda s: s[0])
    hdr.append(f'const u64 a_entry = 0x{e.entry:x}ULL, a_phdr = 0x{first[0] + e.phoff:x}ULL; const int a_phnum = {e.phnum}, a_phent = {e.phentsize};')
    fn = ['u64 a_run(u64 pc) {', 'goto dispatch;'] + out + ['trap(0,"fell off the end");', 'dispatch:', 'switch(pc){']
    fn += [f'case 0x{t:x}ULL: goto L{t:x};' for t in sorted(disp) if t in labels]
    fn += ['}', 'trap(pc,"no translated code at this address");', '}']
    os.makedirs(dst, exist_ok=True)
    open(f'{dst}/prog.c', 'w').write('\n'.join(hdr + fn) + '\n')
    print(f'a2c: {len(code)} instructions, {len(labels)} labels, {len(disp)} dispatch targets, not translated: {unsup or "none"}', file=sys.stderr)

def one(ins, m, ops, a, nx, opv, ea, lab, adrp_target):
    rn = lambda k: ins.reg_name(ops[k].reg)
    w = 64 if (ops and ops[0].type == A.ARM64_OP_REG and is64(rn(0))) else 32
    T = 'u64' if w == 64 else 'u32'; S = 'i64' if w == 64 else 'i32'
    sfx = str(w)
    V = lambda k: opv(ins, ops[k], w)
    cc = CC.get(ins.cc)
    vec = lambda k: ops[k].type == A.ARM64_OP_REG and ins.reg_name(ops[k].reg)[0] == 'v'
    if m == 'nop' or m == 'dmb' or m == 'clrex' or m == 'hint': return ';'
    if m == 'mov':
        if vec(0) and vec(1) and ops[0].vector_index == -1:
            return f'memcpy(VR[{vreg(rn(0))}],VR[{vreg(rn(1))}],16);' if VAS[ops[0].vas][1] == 16 else f'{{u64 t_;memcpy(&t_,VR[{vreg(rn(1))}],8);SETV64({vreg(rn(0))},t_);}}'
        if vec(1):  # umov
            es = VAS[ops[1].vas][0]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
            return f'{{{t} t_;memcpy(&t_,VR[{vreg(rn(1))}]+{es * ops[1].vector_index},{es});{SETR(rn(0), "t_")}}}'
        if vec(0):  # ins element from gpr
            es = VAS[ops[0].vas][0]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
            return f'{{{t} t_=({t}){R(rn(1))};memcpy(VR[{vreg(rn(0))}]+{es * ops[0].vector_index},&t_,{es});}}'
        return SETR(rn(0), V(1))
    if m in ('add', 'sub') and vec(0):
        es, n = VAS[ops[0].vas]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]; op = '+' if m == 'add' else '-'
        return vlane(rn, n, es, t, f'a_{op}b_')
    if m == 'mul' and vec(0):
        es, n = VAS[ops[0].vas]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
        return vlane(rn, n, es, t, 'a_*b_')
    if m in ('add', 'sub'):
        op = '+' if m == 'add' else '-'
        return SETR(rn(0), f'({T})({opv(ins, ops[1], w)}{op}{V(2)})')
    if m in ('adds', 'subs', 'cmp', 'cmn'):
        k = 1 if m in ('adds', 'subs') else 0
        f = 'ADDS' if m in ('adds', 'cmn') else 'SUBS'
        e = f'{f}{sfx}({opv(ins, ops[k], w)},{V(k + 1)})'
        return SETR(rn(0), e) if k else f'(void){e};'
    if m in ('adc', 'adcs', 'sbc', 'sbcs'):
        b = V(2) if m in ('adc', 'adcs') else f'(~{V(2)})'
        if m in ('adcs', 'sbcs'): return SETR(rn(0), f'ADDC{sfx}({V(1)},({T}){b},C)')
        return SETR(rn(0), f'({T})({V(1)}+({T}){b}+C)')
    if m == 'ngc': return SETR(rn(0), f'({T})(~{V(1)}+C)')
    if m in ('neg', 'negs'):
        return SETR(rn(0), f'SUBS{sfx}(0,{V(1)})' if m == 'negs' else f'({T})(0-{V(1)})')
    if m == 'mvn': return SETR(rn(0), f'({T})~{V(1)}')
    if m in ('and', 'orr', 'eor', 'bic', 'orn', 'ands', 'tst') and not vec(0):
        if m == 'tst': return f'(void)LOG{sfx}({V(0)}&{V(1)});'
        b = V(2)
        e = {'and': f'{V(1)}&{b}', 'ands': f'{V(1)}&{b}', 'orr': f'{V(1)}|{b}', 'eor': f'{V(1)}^{b}', 'bic': f'{V(1)}&~{b}', 'orn': f'{V(1)}|~{b}'}[m]
        if m == 'ands': return SETR(rn(0), f'LOG{sfx}({e})')
        return SETR(rn(0), f'({T})({e})')
    if m == 'orr' and vec(0):
        n = VAS[ops[0].vas][1]
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=VR[{vreg(rn(1))}][i]|VR[{vreg(rn(2))}][i];memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m in ('lsl', 'lsr', 'asr', 'ror'):
        if ops[2].type == A.ARM64_OP_IMM: s = str(ops[2].imm)
        else: s = f'({R(rn(2))}&{w - 1})'
        v = f'(({T}){R(rn(1))})'
        e = {'lsl': f'({T})({v}<<{s})', 'lsr': f'({T})({v}>>{s})', 'asr': f'({T})(({S}){v}>>{s})', 'ror': f'ROR{sfx}({v},{s})'}[m]
        return SETR(rn(0), e)
    if m in ('ubfx', 'sbfx', 'ubfiz', 'sbfiz', 'bfxil', 'bfi'):
        lsb, wid = ops[2].imm, ops[3].imm; mask = f'(({T})0x{(1 << wid) - 1:x}ULL)'; v = f'(({T}){R(rn(1))})'
        if m == 'ubfx': return SETR(rn(0), f'({v}>>{lsb})&{mask}')
        if m == 'sbfx': return SETR(rn(0), f'({T})((({S})({v}<<{w - lsb - wid}))>>{w - wid})')
        if m == 'ubfiz': return SETR(rn(0), f'({T})(({v}&{mask})<<{lsb})')
        if m == 'sbfiz': return SETR(rn(0), f'({T})(((({S})({v}<<{w - wid}))>>{w - wid})<<{lsb})')
        d = f'(({T}){R(rn(0))})'
        if m == 'bfxil': return SETR(rn(0), f'({d}&~{mask})|(({v}>>{lsb})&{mask})')
        return SETR(rn(0), f'({d}&~({T})({mask}<<{lsb}))|({T})(({v}&{mask})<<{lsb})')
    if m in ('sxtw', 'sxth', 'sxtb', 'uxtb', 'uxth'):
        t = {'sxtw': 'i32', 'sxth': 'i16', 'sxtb': 'i8', 'uxtb': 'u8', 'uxth': 'u16'}[m]
        return SETR(rn(0), f'({T})({S})({t}){R(rn(1))}' if t[0] == 'i' else f'({T})({t}){R(rn(1))}')
    if m == 'extr':
        s = ops[3].imm
        return SETR(rn(0), f'({T})((({T}){R(rn(2))}>>{s})|(({T}){R(rn(1))}<<{w - s}))' if s else R(rn(2)))
    if m == 'clz': return SETR(rn(0), f'CLZ{sfx}({R(rn(1))})')
    if m == 'mul': return SETR(rn(0), f'({T})({V(1)}*{V(2)})')
    if m == 'madd': return SETR(rn(0), f'({T})({V(3)}+{V(1)}*{V(2)})')
    if m == 'msub': return SETR(rn(0), f'({T})({V(3)}-{V(1)}*{V(2)})')
    if m == 'mneg': return SETR(rn(0), f'({T})(0-{V(1)}*{V(2)})')
    if m in ('umull', 'smull', 'umaddl', 'smaddl') and not vec(0):
        if m[0] == 'u': p = f'((u64)(u32){R(rn(1))}*(u64)(u32){R(rn(2))})'
        else: p = f'((u64)((i64)(i32){R(rn(1))}*(i64)(i32){R(rn(2))}))'
        return SETR(rn(0), f'{R(rn(3))}+{p}' if m.endswith('addl') else p)
    if m == 'umulh': return SETR(rn(0), f'(u64)(((u128){R(rn(1))}*(u128){R(rn(2))})>>64)')
    if m == 'smulh': return SETR(rn(0), f'(u64)(((i128)(i64){R(rn(1))}*(i128)(i64){R(rn(2))})>>64)')
    if m in ('udiv', 'sdiv'):
        if m == 'udiv': return f'{{{T} d_={V(2)};{SETR(rn(0), f"d_?{V(1)}/d_:0")}}}'
        return f'{{{S} n_=({S}){V(1)},d_=({S}){V(2)};{SETR(rn(0), f"d_==0?0:(d_==-1?({T})(0-({T})n_):({T})(n_/d_))")}}}'
    if m in ('csel', 'csinc', 'csinv', 'csneg'):
        b = {'csel': V(2), 'csinc': f'({T})({V(2)}+1)', 'csinv': f'({T})~{V(2)}', 'csneg': f'({T})(0-{V(2)})'}[m]
        return SETR(rn(0), f'{cc}?{V(1)}:{b}')
    if m == 'cset': return SETR(rn(0), f'{cc}?1:0')
    if m == 'csetm': return SETR(rn(0), f'{cc}?({T})~({T})0:0')
    if m == 'cinc': return SETR(rn(0), f'{cc}?({T})({V(1)}+1):{V(1)}')
    if m == 'cinv': return SETR(rn(0), f'{cc}?({T})~{V(1)}:{V(1)}')
    if m == 'cneg': return SETR(rn(0), f'{cc}?({T})(0-{V(1)}):{V(1)}')
    if m in ('ccmp', 'ccmn'):
        f = 'SUBS' if m == 'ccmp' else 'ADDS'
        return f'if({cc})(void){f}{sfx}({V(0)},{V(1)});else NZCVI({ops[2].imm});'
    if m == 'movk':
        s = ops[1].shift.value if ops[1].shift.type else 0
        return SETR(rn(0), f'((({T}){R(rn(0))})&~(({T})0xffffULL<<{s}))|(({T})0x{ops[1].imm:x}ULL<<{s})')
    if m in ('movz', 'movn'): raise Unsupported(m)
    if m == 'adr': return SETR(rn(0), f'0x{ops[1].imm:x}ULL')
    if m == 'adrp': return SETR(rn(0), f'0x{adrp_target(ins):x}ULL')
    # ---- branches ----
    if m == 'b': return lab(ops[0].imm)
    if m.startswith('b.'): return f'if({cc}){lab(ops[0].imm)}'
    if m in ('cbz', 'cbnz'): return f'if({R(rn(0))}{"==" if m == "cbz" else "!="}0){lab(ops[1].imm)}'
    if m in ('tbz', 'tbnz'):
        return f'if(((({R(rn(0))})>>{ops[1].imm})&1){"==0" if m == "tbz" else "!=0"}){lab(ops[2].imm)}'
    if m == 'bl': return f'X[30]=0x{nx:x}ULL;{{u64 r_=a_run(0x{ops[0].imm:x}ULL);if(UNLIKELY(r_!=0x{nx:x}ULL)){{pc=r_;goto dispatch;}}}}'
    if m == 'blr': return f'{{u64 t_={R(rn(0))};X[30]=0x{nx:x}ULL;u64 r_=a_run(t_);if(UNLIKELY(r_!=0x{nx:x}ULL)){{pc=r_;goto dispatch;}}}}'
    if m == 'br': return f'pc={R(rn(0))};goto dispatch;'
    if m == 'ret': return f'return {R(rn(0)) if ops else "X[30]"};'
    if m == 'svc': return 'X[0]=SYS(X[8],X[0],X[1],X[2],X[3],X[4],X[5]);'
    if m == 'mrs':
        if 'tpidr_el0' in ins.op_str: return SETR(rn(0), 'TPIDR')
        raise Unsupported(m)
    if m == 'msr':
        if 'tpidr_el0' in ins.op_str: return f'TPIDR={R(ins.reg_name(ops[1].reg))};'
        raise Unsupported(m)
    # ---- memory ----
    if m in ('ldr', 'ldrb', 'ldrh', 'ldrsb', 'ldrsh', 'ldrsw', 'ldur', 'ldurb', 'ldurh', 'ldursb', 'ldursh', 'ldursw',
             'str', 'strb', 'strh', 'stur', 'sturb', 'sturh', 'ldp', 'stp', 'ldaxr', 'ldxr', 'ldaxrb', 'ldxrb', 'ldar', 'ldarb',
             'stlr', 'stlrb', 'stlxr', 'stxr', 'stxrb', 'stlxrb'):
        status = None
        if m in ('stlxr', 'stxr', 'stxrb', 'stlxrb'):
            status = rn(0); ops = ops[1:]
            m = {'stlxr': 'str', 'stxr': 'str', 'stxrb': 'strb', 'stlxrb': 'strb'}[m]
        m = {'ldaxr': 'ldr', 'ldxr': 'ldr', 'ldaxrb': 'ldrb', 'ldxrb': 'ldrb', 'ldar': 'ldr', 'ldarb': 'ldrb', 'stlr': 'str', 'stlrb': 'strb'}.get(m, m)
        m = m.replace('ldur', 'ldr').replace('stur', 'str')
        pair = m in ('ldp', 'stp')
        regs = [ins.reg_name(o.reg) for o in ops if o.type == A.ARM64_OP_REG]
        mem = next(o for o in ops if o.type == A.ARM64_OP_MEM)
        post = [o for o in ops if o.type == A.ARM64_OP_IMM]
        s = '{u64 a_=' + (R(ins.reg_name(mem.mem.base)) if post else ea(ins, mem)) + ';'
        off = 0
        for r in regs:
            k = r[0]
            if m in ('ldrb', 'strb'): sz = 1
            elif m in ('ldrh', 'strh'): sz = 2
            elif m in ('ldrsb',): sz = 1
            elif m in ('ldrsh',): sz = 2
            elif m == 'ldrsw': sz = 4
            else: sz = {'x': 8, 'w': 4, 'q': 16, 'd': 8, 's': 4, 'h': 2, 'b': 1}.get(k, 8) if r not in ('fp', 'lr', 'xzr', 'wzr') else (8 if r != 'wzr' else 4)
            addr = f'a_+{off}' if off else 'a_'
            if m.startswith('ld'):
                if k in 'qdshb' and r[1:].isdigit():
                    s += f'memset(VR[{vreg(r)}],0,16);memcpy(VR[{vreg(r)}],G+(u32)({addr}),{sz});'
                elif m in ('ldrsb', 'ldrsh', 'ldrsw'):
                    t = {1: 'i8', 2: 'i16', 4: 'i32'}[sz]
                    s += SETR(r, f'({"u64" if is64(r) else "u32"})({"i64" if is64(r) else "i32"})LD({t},{addr})')
                else:
                    t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[sz]
                    s += SETR(r, f'LD({t},{addr})')
            else:
                if k in 'qdshb' and r[1:].isdigit():
                    s += f'memcpy(G+(u32)({addr}),VR[{vreg(r)}],{sz});'
                else:
                    t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[sz]
                    s += f'ST({t},{addr},{R(r)});'
            off += sz
        if ins.writeback:
            b = ins.reg_name(mem.mem.base)
            s += SETR(b, f'a_+(u64){post[0].imm}LL') if post else SETR(b, 'a_')
        if status: s += SETR(status, '0')
        return s + '}'
    # ---- floating point (scalar double) ----
    if m == 'fmov':
        d, n = rn(0), (rn(1) if ops[1].type == A.ARM64_OP_REG else None)
        if ops[1].type == A.ARM64_OP_FP:
            return f'SETD({vreg(d)},{repr(float(ops[1].fp))});' if d[0] == 'd' else f'{{float f_={repr(float(ops[1].fp))}f;u32 b_;memcpy(&b_,&f_,4);SETV32({vreg(d)},b_);}}'
        if d[0] == 'd' and n[0] == 'x': return f'SETV64({vreg(d)},{R(n)});'
        if d[0] == 's' and n[0] == 'w': return f'SETV32({vreg(d)},{R(n)});'
        if d[0] == 'x' and n[0] == 'd': return SETR(d, f'VD({vreg(n)})')
        if d[0] == 'w' and n[0] == 's': return SETR(d, f'(u32)VD({vreg(n)})')
        if d[0] == 'd' and n[0] == 'd': return f'SETV64({vreg(d)},VD({vreg(n)}));'
        raise Unsupported(m)
    if m == 'fcmp':
        b = '0.0' if ops[1].type == A.ARM64_OP_FP else f'FD({vreg(rn(1))})'
        if rn(0)[0] != 'd': raise Unsupported(m)
        return f'FCMP(FD({vreg(rn(0))}),{b});'
    if m in ('fdiv', 'fmul', 'fadd', 'fsub') and rn(0)[0] == 'd':
        op = {'fdiv': '/', 'fmul': '*', 'fadd': '+', 'fsub': '-'}[m]
        return f'SETD({vreg(rn(0))},FD({vreg(rn(1))}){op}FD({vreg(rn(2))}));'
    if m in ('ucvtf', 'scvtf') and rn(0)[0] == 'd':
        n = rn(1); t = ('u' if m == 'ucvtf' else 'i') + ('64' if is64(n) else '32')
        return f'SETD({vreg(rn(0))},(double)({t}){R(n)});'
    if m == 'fcvtzu' and rn(1)[0] == 'd' and rn(0)[0] == 'w': return SETR(rn(0), f'FCVTZU32(FD({vreg(rn(1))}))')
    # ---- vector ----
    if m == 'movi':
        es, n = VAS[ops[0].vas]; v = ops[1].imm
        if ops[1].shift.type == A.ARM64_SFT_LSL: v <<= ops[1].shift.value
        elif ops[1].shift.type: raise Unsupported('movi msl')
        if es == 8 and v < 256 and v not in (0,): raise Unsupported('movi 2d mask')
        t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n // es};i++){{{t} e_=({t})0x{v:x}ULL;memcpy(r_+i*{es},&e_,{es});}}memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m == 'dup' and not vec(1):
        es, n = VAS[ops[0].vas]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
        return f'{{u8 r_[16]={{0}};{t} e_=({t}){R(rn(1))};for(int i=0;i<{n // es};i++)memcpy(r_+i*{es},&e_,{es});memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m in ('smull', 'smull2', 'smlal', 'smlal2', 'umull', 'umull2', 'umlal', 'umlal2') and vec(0):
        es, n = VAS[ops[0].vas]; hs = es // 2; half = 8 if m.endswith('2') else 0
        st = {1: 'i8', 2: 'i16', 4: 'i32'}[hs] if m[0] == 's' else {1: 'u8', 2: 'u16', 4: 'u32'}[hs]
        dt = {2: 'i16', 4: 'i32', 8: 'i64'}[es] if m[0] == 's' else {2: 'u16', 4: 'u32', 8: 'u64'}[es]
        acc = 'mlal' in m
        return (f'{{u8 r_[16];memcpy(r_,VR[{vreg(rn(0))}],16);for(int i=0;i<{16 // es};i++){{{st} a_,b_;{dt} d_;memcpy(&a_,VR[{vreg(rn(1))}]+{half}+i*{hs},{hs});'
                f'memcpy(&b_,VR[{vreg(rn(2))}]+{half}+i*{hs},{hs});memcpy(&d_,r_+i*{es},{es});d_={"d_+" if acc else ""}({dt})(({dt})a_*({dt})b_);memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{vreg(rn(0))}],r_,16);}}')
    if m in ('addv', 'umaxv', 'uminv'):
        es, n = VAS[ops[1].vas]; t = {1: 'u8', 2: 'u16', 4: 'u32'}[es]
        f = {'addv': 'r_+=e_', 'umaxv': 'if(e_>r_)r_=e_', 'uminv': 'if(e_<r_)r_=e_'}[m]
        init = 'e0_' if m != 'addv' else '0'
        return (f'{{{t} r_,e0_,e_;memcpy(&e0_,VR[{vreg(rn(1))}],{es});r_={init};for(int i=0;i<{n // es};i++){{memcpy(&e_,VR[{vreg(rn(1))}]+i*{es},{es});{f};}}'
                f'memset(VR[{vreg(rn(0))}],0,16);memcpy(VR[{vreg(rn(0))}],&r_,{es});}}')
    if m == 'cnt':
        n = VAS[ops[0].vas][1]
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=__builtin_popcount(VR[{vreg(rn(1))}][i]);memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m in ('cmeq', 'cmhi') and vec(2):
        es, n = VAS[ops[0].vas]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]; op = '==' if m == 'cmeq' else '>'
        return vlane(rn, n, es, t, f'(a_{op}b_)?({t})~({t})0:0')
    if m in ('bsl', 'bit', 'bif'):
        n = VAS[ops[0].vas][1]; d, a_, b_ = (f'VR[{vreg(rn(k))}][i]' for k in range(3))
        e = {'bsl': f'({d}&{a_})|(~{d}&{b_})', 'bit': f'({d}&~{b_})|({a_}&{b_})', 'bif': f'({d}&{b_})|({a_}&~{b_})'}[m]
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]={e};memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m == 'ext':
        n = VAS[ops[0].vas][1]; k = ops[3].imm
        return f'{{u8 c_[32],r_[16]={{0}};memcpy(c_,VR[{vreg(rn(1))}],{n});memcpy(c_+{n},VR[{vreg(rn(2))}],{n});memcpy(r_,c_+{k},{n});memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    raise Unsupported(m)

def vlane(rn, n, es, t, expr):
    return (f'{{u8 r_[16]={{0}};for(int i=0;i<{n // es};i++){{{t} a_,b_,d_;memcpy(&a_,VR[{vreg(rn(1))}]+i*{es},{es});memcpy(&b_,VR[{vreg(rn(2))}]+i*{es},{es});'
            f'd_=({t})({expr});memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{vreg(rn(0))}],r_,16);}}')

main()
