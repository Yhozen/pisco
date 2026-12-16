#!/usr/bin/env python3
# a2c: translate a static AArch64 Linux ELF ahead of time to C, for wasm32-wasi (a demo translator in the
# spirit of rv2c; decoding by Capstone). One C function holds the whole program: direct branches are
# gotos, a call (bl/blr) is a nested call of that function until the callee returns, indirect jumps go
# through a switch over the addresses that may be jumped to (adr/adrp constants, code addresses in data,
# jump tables, call targets).
# SPDX-License-Identifier: GPL-2.0-or-later
import os, re, struct, sys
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
        # executable sections, when the section headers are there (a segment may hold rodata too)
        self.code = []
        shoff, = struct.unpack_from('<Q', data, 0x28); shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x3a)
        if shoff and shnum and shoff + shnum * shentsize <= len(data):
            secs = [struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize) for i in range(shnum)]
            self.code = [(sh[3], sh[5]) for sh in secs if sh[1] == 1 and sh[2] & 4 and sh[5]]  # PROGBITS, SHF_EXECINSTR

def regnum(n):
    if n in ('fp', 'x29', 'w29'): return 29
    if n in ('lr', 'x30', 'w30'): return 30
    return int(n[1:])

def is64(n): return n[0] == 'x' or n in ('fp', 'lr', 'sp', 'xzr')

def gpr(n):  # a general register's name: a SIMD&FP scalar (b0, h0, s0, d0, q0) is not X[n]
    if n[0] not in 'wx' and n not in ('fp', 'lr'): raise Unsupported(n)

def R(n):
    if n in ('xzr',): return '0ULL'
    if n in ('wzr',): return '0U'
    if n == 'sp': return 'SP'
    if n == 'wsp': return '((u32)SP)'
    gpr(n)
    if n[0] == 'w': return f'((u32)X[{regnum(n)}])'
    return f'X[{regnum(n)}]'

def SETR(n, e):
    if n in ('xzr', 'wzr'): return f'(void)({e});'
    if n == 'sp': return f'SP=(u64)({e});'
    if n == 'wsp': return f'SP=(u32)({e});'
    gpr(n)
    if n[0] == 'w': return f'X[{regnum(n)}]=(u32)({e});'
    return f'X[{regnum(n)}]=(u64)({e});'

def vreg(n): return int(n[1:])

VAS = {A.ARM64_VAS_16B: (1, 16), A.ARM64_VAS_8B: (1, 8), A.ARM64_VAS_8H: (2, 16), A.ARM64_VAS_4H: (2, 8),
       A.ARM64_VAS_4S: (4, 16), A.ARM64_VAS_2S: (4, 8), A.ARM64_VAS_2D: (8, 16), A.ARM64_VAS_1D: (8, 8),
       A.ARM64_VAS_1S: (4, 4), A.ARM64_VAS_1H: (2, 2), A.ARM64_VAS_1B: (1, 1)}
CC = {A.ARM64_CC_EQ: 'C_EQ', A.ARM64_CC_NE: 'C_NE', A.ARM64_CC_HS: 'C_HS', A.ARM64_CC_LO: 'C_LO', A.ARM64_CC_MI: 'C_MI',
      A.ARM64_CC_PL: 'C_PL', A.ARM64_CC_VS: 'C_VS', A.ARM64_CC_VC: 'C_VC', A.ARM64_CC_HI: 'C_HI', A.ARM64_CC_LS: 'C_LS',
      A.ARM64_CC_GE: 'C_GE', A.ARM64_CC_LT: 'C_LT', A.ARM64_CC_GT: 'C_GT', A.ARM64_CC_LE: 'C_LE', A.ARM64_CC_AL: 'C_AL',
      A.ARM64_CC_NV: 'C_AL'}  # NV behaves as AL in A64

class Unsupported(Exception): pass


# arm64e (FEAT_PAuth) and FEAT_LRCPC forms, run as kwemu runs an arm64e program, with the pointer authentication keys
# off: an authenticated branch, call, return or load is the plain one, LDAPR the LDAR, LDAPUR/STLUR the LDUR/STUR.
# The instruction is seen through a view with the mapped mnemonic (om: the decoded one, for the comment), so the
# analysis and one() see br/blr/ret/ldr; the operands Capstone gives no memory operand for are read from its text.
# (crates/lifter/src/a64.rs norm(), the same)
NORM = {'braa': 'br', 'brab': 'br', 'braaz': 'br', 'brabz': 'br', 'blraa': 'blr', 'blrab': 'blr', 'blraaz': 'blr', 'blrabz': 'blr',
        'retaa': 'ret', 'retab': 'ret', 'ldraa': 'ldr', 'ldrab': 'ldr', 'ldapr': 'ldar', 'ldaprb': 'ldarb', 'ldaprh': 'ldarh',
        'ldapur': 'ldur', 'ldapurb': 'ldurb', 'ldapurh': 'ldurh', 'ldapursb': 'ldursb', 'ldapursh': 'ldursh', 'ldapursw': 'ldursw',
        'stlur': 'stur', 'stlurb': 'sturb', 'stlurh': 'sturh',
        # (LDTR*, STTR*: the unprivileged forms, which at EL0 are the program's own LDUR* and STUR*)
        'ldtr': 'ldur', 'ldtrb': 'ldurb', 'ldtrh': 'ldurh', 'ldtrsb': 'ldursb', 'ldtrsh': 'ldursh', 'ldtrsw': 'ldursw',
        'sttr': 'stur', 'sttrb': 'sturb', 'sttrh': 'sturh'}


class Normed:
    def __init__(self, ins, m, ops, wb):
        self._i, self.mnemonic, self.om, self.operands, self.writeback = ins, m, ins.mnemonic, ops, wb

    def __getattr__(self, k):
        return getattr(self._i, k)


def norm(ins):
    to = NORM.get(ins.mnemonic) if ins is not None else None
    if to is None:
        return ins
    ops, wb = list(ins.operands), ins.writeback
    if to in ('br', 'blr'):
        ops = ops[:1]
    elif to == 'ret':
        ops = []
    elif not any(o.type == A.ARM64_OP_MEM for o in ops):
        mm = re.search(r'\[(\w+)(?:, #(-?(?:0x[0-9a-f]+|\d+)))?\](!?)', ins.op_str)
        base = next((k for k in range(1, 1024) if mm and ins.reg_name(k) == mm.group(1)), None)
        if base is None:
            return ins
        from types import SimpleNamespace as NS
        ops = [o for o in ops if o.type == A.ARM64_OP_REG] + [NS(type=A.ARM64_OP_MEM, mem=NS(base=base, index=0, disp=int(mm.group(2) or '0', 0)),
                                                                   ext=0, shift=NS(type=0, value=0), vector_index=-1, reg=0, vas=0)]
        wb = mm.group(3) == '!'
    return Normed(ins, to, ops, wb)

def main():
    src, dst = sys.argv[1], sys.argv[2]
    e = Elf(open(src, 'rb').read())
    md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM); md.detail = True
    code = {}
    texts = [(va, b) for (va, b, ms, fl) in e.loads if fl & 1]
    for va, b in texts:
        for off in range(0, len(b) - 3, 4):
            if e.code and not any(cv <= va + off < cv + cs for cv, cs in e.code): continue
            l = list(md.disasm(b[off:off + 4], va + off))
            code[va + off] = norm(l[0]) if l else None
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
    labels = set(); disp = {e.entry}; funcs = {e.entry}; pconst = set(); jtb = set()
    def adrp_target(ins):
        w = struct.unpack('<I', bytes(ins.bytes))[0]
        imm = sx(((w >> 5) & 0x7ffff) << 2 | ((w >> 29) & 3), 21) << 12
        return ((ins.address & ~0xfff) + imm) & (2**64 - 1)
    pages = {}
    order = sorted(code)
    jt_tables = jt_ok = 0; jt_fail = []; pos = {x: k for k, x in enumerate(order)}
    def const_before(i, r, depth=0, lenient=False):
        # the value of register r before order[i], when an adrp (+ add #imm) in the last 3000 instructions set
        # it, also through one spill to a stack slot (str r, [sp, #o] ... ldr r2, [sp, #o])
        add = 0
        for k in range(i - 1, max(0, i - 3000), -1):
            c2 = code.get(order[k])
            if c2 is None or not c2.operands or c2.operands[0].type != A.ARM64_OP_REG: continue
            if depth == 0 and c2.mnemonic == 'ldr' and c2.reg_name(c2.operands[0].reg) == r and len(c2.operands) == 2 \
                    and c2.operands[1].type == A.ARM64_OP_MEM and c2.reg_name(c2.operands[1].mem.base) == 'sp' and not c2.writeback:
                off = c2.operands[1].mem.disp
                for q in range(k - 1, max(0, k - 3000), -1):
                    c3 = code.get(order[q])
                    if c3 is None or c3.mnemonic not in ('str', 'stp') or c3.operands[-1].type != A.ARM64_OP_MEM: continue
                    mm = c3.operands[-1]
                    if c3.reg_name(mm.mem.base) != 'sp' or c3.writeback: continue
                    for n_, o3 in enumerate(c3.operands[:-1]):
                        if mm.mem.disp + 8 * n_ == off:
                            v = const_before(q, c3.reg_name(o3.reg), 1)
                            return None if v is None else v + add
                return None
            if c2.reg_name(c2.operands[0].reg) != r or c2.mnemonic in ('str', 'strb', 'strh', 'stp', 'stur', 'cmp', 'cmn', 'tst', 'cbz', 'cbnz', 'tbz', 'tbnz', 'blr', 'br', 'ret'): continue
            if c2.mnemonic == 'adrp': return (adrp_target(c2) + add) & (2**64 - 1)
            if c2.mnemonic == 'adr': return c2.operands[1].imm + add
            if c2.mnemonic == 'add' and len(c2.operands) == 3 and c2.operands[2].type == A.ARM64_OP_IMM and c2.operands[1].type == A.ARM64_OP_REG:
                add += c2.operands[2].imm << (c2.operands[2].shift.value if c2.operands[2].shift.type else 0)
                r = c2.reg_name(c2.operands[1].reg); continue
            if lenient: continue  # another path's definition (this scan is linear): look further back
            return None
        return None
    for i, a in enumerate(order):
        ins = code[a]
        if ins is None: continue
        m = ins.mnemonic; ops = ins.operands
        if m == 'adr' and incode(ops[1].imm): disp.add(ops[1].imm)
        if m == 'adrp': pages[ins.reg_name(ops[0].reg)] = adrp_target(ins)
        elif m == 'add' and len(ops) == 3 and ops[2].type == A.ARM64_OP_IMM and ops[1].type == A.ARM64_OP_REG and ins.reg_name(ops[1].reg) in pages:
            t = pages[ins.reg_name(ops[1].reg)] + (ops[2].imm << (ops[2].shift.value if ops[2].shift.type else 0))
            if incode(t): disp.add(t); pconst.add(t)
        if m in ('b', 'bl') or m.startswith('b.') or m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
            t = ops[-1].imm; labels.add(t)
            if m == 'bl': disp.add(t); funcs.add(t)
        if m in ('bl', 'blr'): labels.add(a + 4)
        if m == 'br':
            # a jump table: [adr|adrp+add] T ... ldr{b,h,sw,} E, [T, I...] ... [adr] B ... add R, B, E{, ext/lsl #s} ... br R
            jt_tables += 1
            win = [code.get(order[k]) for k in range(max(0, i - 12), i)]
            reg = ins.reg_name(ops[0].reg)
            add_ = next((c2 for c2 in reversed(win) if c2 is not None and c2.mnemonic == 'add' and len(c2.operands) == 3
                         and c2.operands[0].type == A.ARM64_OP_REG and c2.reg_name(c2.operands[0].reg) == reg
                         and c2.operands[2].type == A.ARM64_OP_REG), None)
            if add_ is None: continue  # a call through a register: code addresses in data and adr constants cover it
            o2 = add_.operands[2]; ereg = regnum(add_.reg_name(o2.reg))
            scale = 1 << (o2.shift.value if o2.shift.type else 0)
            sgn = o2.ext in (A.ARM64_EXT_SXTB, A.ARM64_EXT_SXTH, A.ARM64_EXT_SXTW)
            base = const_before(pos[add_.address], add_.reg_name(add_.operands[1].reg))
            jtb.add(base)
            l2 = next((c2 for c2 in reversed(win) if c2 is not None and c2.mnemonic in ('ldrb', 'ldrh', 'ldrsw', 'ldr', 'ldrsb', 'ldrsh')
                       and c2.operands[0].type == A.ARM64_OP_REG and c2.operands[1].type == A.ARM64_OP_MEM
                       and regnum(c2.reg_name(c2.operands[0].reg)) == ereg), None)
            if l2 is None or base is None: jt_fail.append(a); continue
            tb = const_before(pos[l2.address], l2.reg_name(l2.operands[1].mem.base))
            sz = {'ldrb': 1, 'ldrsb': 1, 'ldrh': 2, 'ldrsh': 2, 'ldrsw': 4, 'ldr': 4}[l2.mnemonic]
            sgn = sgn or l2.mnemonic in ('ldrsb', 'ldrsh', 'ldrsw')
            bound = None
            for k in range(i - 1, max(0, i - 16), -1):
                c2 = code.get(order[k])
                if c2 is not None and c2.mnemonic == 'cmp' and c2.operands[1].type == A.ARM64_OP_IMM: bound = c2.operands[1].imm + 1; break
            if tb is None: tb = const_before(pos[l2.address], l2.reg_name(l2.operands[1].mem.base), lenient=True)  # checked by the bound below
            if tb is None: jt_fail.append(a); continue
            for k in range(bound or 256):
                v = rdn(tb + k * sz, sz, signed=sgn)
                if v is None: break
                t = (base + v * scale) & (2**64 - 1)
                if not incode(t):
                    if bound: jt_fail.append(a)
                    break
                disp.add(t)
            if not jt_fail or jt_fail[-1] != a: jt_ok += 1
            continue
    for va, b, ms, fl in e.loads:
        if fl & 1: continue
        for off in range(0, len(b) - 7, 8):
            v = struct.unpack_from('<Q', b, off)[0]
            if incode(v): disp.add(v); funcs.add(v)
    labels |= disp
    # adrp+add code addresses other than jump-table anchors are function pointers (Doom's colfunc =
    # R_DrawColumn): they get functions of their own too, instead of being a switch case inside whatever
    # function precedes them. A2C_NO_PFUNCS=1 turns this off.
    if not os.environ.get('A2C_NO_PFUNCS'): funcs |= pconst - jtb
    # Chunks: one C function per range that starts at a function (call target, code address in data, entry),
    # so clang compiles many small functions instead of one huge one. Inside a chunk, branches are gotos;
    # a branch out of it returns the target address to a_run's loop, which finds the chunk that holds it.
    starts = sorted(f for f in funcs if incode(f))
    cur = [0, 0]
    chunk_of = lambda t: starts[max(0, __import__('bisect').bisect_right(starts, t) - 1)]
    out = []
    W = out.append
    def lab(t):
        if cur[0] <= t < cur[1] and t in labels: return f'goto L{t:x};'
        return f'return 0x{t:x}ULL;'
    unsup = {}
    # every label reached from another chunk (or through a switch) is an entry of its own chunk
    entries = set(disp)
    for a in order:
        ins = code[a]
        if ins is None: continue
        m = ins.mnemonic
        if m in ('b', 'cbz', 'cbnz', 'tbz', 'tbnz') or m.startswith('b.'):
            t = ins.operands[-1].imm
            if chunk_of(t) != chunk_of(a): entries.add(t)
        if m in ('bl', 'blr'): entries.add(a + 4)
    labels |= entries
    bounds = starts + [hi]
    chunks = []
    for k, st in enumerate(starts):
        en = bounds[k + 1]; cur[0], cur[1] = st, en
        out.clear()
        W(f'u64 c_{st:x}(u64 pc) {{')
        W(f'if(pc==0x{st:x}ULL)goto L{st:x};')
        W('dispatch: switch(pc){' + ''.join(f'case 0x{t:x}ULL:goto L{t:x};' for t in sorted(entries | {st}) if st <= t < en) + '}')
        W(f'if(pc>=0x{st:x}ULL&&pc<0x{en:x}ULL)trap(pc,"no translated code at this address");')
        W('return pc;')
        nins = 0
        for a in range(st, en, 4):
            ins = code.get(a)
            if a in labels or a == st: W(f'L{a:x}:')
            if ins is None:
                w = rd32(a)
                W((raw(w, a) if w is not None else None) or f'trap(0x{a:x}ULL,"undecoded");'); continue
            m = ins.mnemonic; ops = ins.operands; nx = a + 4; nins += 1
            try:
                if m == 'bl':
                    t = ops[0].imm
                    body = f'X[30]=0x{nx:x}ULL;{{u64 r_=a_finish(c_{chunk_of(t):x}(0x{t:x}ULL));if(UNLIKELY(r_!=0x{nx:x}ULL)){{pc=r_;goto dispatch;}}}}'
                elif m == 'blr':
                    body = f'{{u64 t_={R(ins.reg_name(ops[0].reg))};X[30]=0x{nx:x}ULL;u64 r_=a_finish(a_chunk(t_)(t_));if(UNLIKELY(r_!=0x{nx:x}ULL)){{pc=r_;goto dispatch;}}}}'
                elif m == 'ret':
                    body = f'return ({R(ins.reg_name(ops[0].reg)) if ops else "X[30]"})|1;'
                else:
                    body = one(ins, m, ops, a, nx, opv, ea, lab, adrp_target)
            except (Unsupported, KeyError, IndexError, AttributeError, ValueError, TypeError) as ex:
                om = getattr(ins, 'om', m)
                unsup[om] = unsup.get(om, 0) + 1
                body = f'trap(0x{a:x}ULL,"not translated: {om} {ins.op_str}");'
            W(f'/*{a:x} {getattr(ins, "om", m)} {ins.op_str}*/ ' + body)
        W(f'return 0x{en:x}ULL;')
        W('}')
        chunks.append((st, nins, '\n'.join(out)))
    hdr = ['#include "a2c-rt.h"']
    for i, (va, b, ms, fl) in enumerate(e.loads):
        hdr.append(f'static const unsigned char seg{i}[] = {{' + ','.join(str(x) for x in b) + '};')
    hdr.append('const struct a_seg a_segs[] = {' + ','.join(f'{{0x{va:x}ULL,seg{i},{len(b)},{ms}}}' for i, (va, b, ms, fl) in enumerate(e.loads)) + '};')
    hdr.append(f'const int a_nsegs = {len(e.loads)};')
    phdr = next((va + (e.phoff - 0) for (va, b, ms, fl) in e.loads if False), 0)
    # AT_PHDR: the program headers as loaded (in the first segment, at its file offset)
    first = min(e.loads, key=lambda s: s[0])
    hdr.append(f'const u64 a_entry = 0x{e.entry:x}ULL, a_phdr = 0x{first[0] + e.phoff:x}ULL; const int a_phnum = {e.phnum}, a_phent = {e.phentsize};')
    os.makedirs(dst, exist_ok=True)
    decl = ''.join(f'u64 c_{st:x}(u64);\n' for st in starts)
    open(f'{dst}/prog.h', 'w').write('#include "a2c-rt.h"\n' + decl + 'typedef u64 (*a_fn)(u64);\nextern u64 a_ck[1024]; extern a_fn a_cf[1024];\na_fn a_chunk_slow(u64 pc);\n'
        'static inline a_fn a_chunk(u64 pc) { unsigned h = (unsigned)(pc >> 2) & 1023; return UNLIKELY(a_ck[h] != pc) ? a_chunk_slow(pc) : a_cf[h]; }\n'
        'static inline u64 a_finish(u64 r) { while (!(r & 1)) r = a_chunk(r)(r); return r & ~1ULL; }\n')
    main_c = ['#include "prog.h"'] + hdr[1:]
    main_c.append('static const u64 a_starts[] = {' + ','.join(f'0x{st:x}ULL' for st in starts) + '};')
    main_c.append('static const a_fn a_fns[] = {' + ','.join(f'c_{st:x}' for st in starts) + '};')
    main_c.append(f'static u64 c_none(u64 pc) {{ trap(pc, "no translated code at this address"); }}')
    # a direct-mapped cache in front of the binary search (indirect calls, branches into another function)
    main_c.append('u64 a_ck[1024] = {[0 ... 1023] = 1}; a_fn a_cf[1024];')
    main_c.append(f'a_fn a_chunk_slow(u64 pc) {{ unsigned h = (unsigned)(pc >> 2) & 1023; int lo = 0; if (pc < 0x{starts[0]:x}ULL || pc >= 0x{hi:x}ULL) return c_none; int n = {len(starts)}; while (n - lo > 1) {{ int m = (lo + n) / 2; if (a_starts[m] <= pc) lo = m; else n = m; }} a_ck[h] = pc; a_cf[h] = a_fns[lo]; return a_fns[lo]; }}')
    main_c.append('u64 a_run(u64 pc) { u64 r = a_finish(a_chunk(pc)(pc)); return r; }')
    open(f'{dst}/prog.c', 'w').write('\n'.join(main_c) + '\n')
    nfiles = max(1, min(32, sum(c[1] for c in chunks) // 2500))
    per = sum(c[1] for c in chunks) / nfiles + 1
    files, acc, part = [], 0, []
    for c in chunks:
        part.append(c[2]); acc += c[1]
        if acc >= per: files.append(part); part, acc = [], 0
    if part: files.append(part)
    for k, f in enumerate(files):
        open(f'{dst}/chunk{k}.c', 'w').write('#include "prog.h"\n' + '\n'.join(f) + '\n')
    print(f'a2c: {len(code)} instructions, {len(starts)} functions in {len(files)} files, {jt_ok} jump tables (unresolved: {" ".join(hex(x) for x in jt_fail) or "none"}), {len(labels)} labels, {len(disp)} dispatch targets, not translated: {unsup or "none"}', file=sys.stderr)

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


LSE_OPS = ('add', 'clr', 'eor', 'set', 'smax', 'smin', 'umax', 'umin')


def lse(m):
    """an LSE atomic's mnemonic: (kind, operation, access bytes by suffix or 0), else None (a64.rs lse(), the same)"""
    if m.startswith('casp'): kind, op, rest = 'casp', '', m[4:]
    elif m.startswith('cas'): kind, op, rest = 'cas', '', m[3:]
    elif m.startswith('swp'): kind, op, rest = 'swp', '', m[3:]
    elif m[:2] in ('ld', 'st'):
        op = next((o for o in LSE_OPS if m[2:].startswith(o)), None)
        if op is None: return None
        kind, rest = m[:2], m[2 + len(op):]
    else: return None
    sz = 0
    if kind != 'casp' and rest.endswith(('b', 'h')): sz = 1 if rest[-1] == 'b' else 2; rest = rest[:-1]
    if rest not in ('', 'a', 'l', 'al'): return None
    return kind, op, sz

def one(ins, m, ops, a, nx, opv, ea, lab, adrp_target):
    rn = lambda k: ins.reg_name(ops[k].reg)
    w = 64 if (ops and ops[0].type == A.ARM64_OP_REG and is64(rn(0))) else 32
    T = 'u64' if w == 64 else 'u32'; S = 'i64' if w == 64 else 'i32'
    sfx = str(w)
    V = lambda k: opv(ins, ops[k], w)
    cc = CC.get(ins.cc)
    vec = lambda k: ops[k].type == A.ARM64_OP_REG and ins.reg_name(ops[k].reg)[0] == 'v'
    if m == 'nop' or m == 'dmb' or m == 'clrex' or m == 'hint' or m in ('prfm', 'prfum'): return ';'
    if m in ('bti', 'paciasp', 'autiasp', 'pacibsp', 'autibsp', 'paciaz', 'autiaz', 'pacibz', 'autibz', 'pacia1716', 'autia1716',
             'pacib1716', 'autib1716', 'xpaclri', 'yield', 'csdb', 'esb'): return ';'  # hints by name: no-ops for a program
    # the arm64e forms outside the HINT space, with the keys off (as kwemu runs them): PAC* and AUT* leave the pointer as it
    # is; XPACI/XPACD strip the PAC field as Linux's 48-bit address space with top-byte-ignore has it (bits 54:48 set to
    # bit 55). PACGA is translated below, with the key 0.
    if m in ('pacia', 'pacib', 'pacda', 'pacdb', 'autia', 'autib', 'autda', 'autdb',
             'paciza', 'pacizb', 'pacdza', 'pacdzb', 'autiza', 'autizb', 'autdza', 'autdzb'): return ';'
    if m in ('xpaci', 'xpacd'):
        x = R(rn(0))
        return SETR(rn(0), f'({x}&~(0x7fULL<<48))|((0ULL-(({x}>>55)&1))&(0x7fULL<<48))')
    # barriers and cache maintenance by address: nothing for one program's view of its memory (DC ZVA, which writes, below)
    if m in ('isb', 'dsb', 'ssbb', 'pssbb', 'sb', 'ic') or (m == 'dc' and 'zva' not in ins.op_str): return ';'
    # (DC CVADP, which Capstone 5 shows as SYS #3, C7, C13, #1)
    if m == 'sys' and ins.op_str.startswith('#3, c7, c13, #1,'): return ';'
    # CRC32B/H/W/X and CRC32C*: the reflected CRC of the low bytes of Rm into Rn, no inversions (rt CRC32)
    if m.startswith('crc32'):
        r = m[5:]; c = '0xedb88320u'
        if r.startswith('c'): c = '0x82f63b78u'; r = r[1:]
        n = {'b': 1, 'h': 2, 'w': 4, 'x': 8}[r]
        return SETR(rn(0), f'CRC32({R(rn(1))},{R(rn(2))},{n},{c})')
    # LSE atomics, as the C11 atomics of the access; CASP two plain accesses (a64.rs, the same)
    k = lse(m)
    if k is not None:
        kind, op, bsz = k
        mo = next(o for o in ops if o.type == A.ARM64_OP_MEM)
        regs = [ins.reg_name(o.reg) for o in ops if o.type == A.ARM64_OP_REG]
        r0 = regs[0]
        sz = bsz or (8 if is64(r0) else 4)
        t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[sz]; bits = 8 * sz
        p = f'MP({t},a_)'
        s = f'{{u64 a_={ea(ins, mo)};'
        SC = '__ATOMIC_SEQ_CST'
        if kind == 'casp':
            if len(regs) != 4: raise Unsupported(m)
            s += (f'{t} o0_=LD({t},a_),o1_=LD({t},a_+{sz});if(o0_==({t}){R(regs[0])}&&o1_==({t}){R(regs[1])}){{ST({t},a_,{R(regs[2])});ST({t},a_+{sz},{R(regs[3])});}}'
                  + SETR(regs[0], 'o0_') + SETR(regs[1], 'o1_'))
        elif kind == 'cas':
            s += f'{t} e_=({t}){R(r0)};ACAS({t},a_,e_,({t}){R(regs[1])});' + SETR(r0, 'e_')
        elif kind == 'swp':
            s += f'{t} o_=__atomic_exchange_n({p},({t}){R(r0)},{SC});' + SETR(regs[1], 'o_')
        else:
            rt = ('xzr' if sz == 8 else 'wzr') if kind == 'st' else regs[1]
            v = f'({t}){R(r0)}'
            if op in ('add', 'clr', 'eor', 'set'):
                f, v = {'add': ('add', v), 'clr': ('and', f'({t})~{v}'), 'eor': ('xor', v), 'set': ('or', v)}[op]
                s += f'{t} o_=__atomic_fetch_{f}({p},{v},{SC});'
            else:
                cmp = {'smax': f'(i{bits})v_>(i{bits})o_', 'smin': f'(i{bits})v_<(i{bits})o_', 'umax': 'v_>o_', 'umin': 'v_<o_'}[op]
                s += f'{t} v_={v},o_;ARMW({t},a_,o_,{cmp}?v_:o_);'  # a compare-and-swap loop in the runtime, one load and store for the prover
            s += SETR(rt, 'o_')
        return s + '}'
    # FJCVTZS (FEAT_JSCVT): JavaScript's ToInt32 of a double; Z set where the conversion was exact, N, C and V clear
    if m == 'fjcvtzs' and rn(0)[0] == 'w' and rn(1)[0] == 'd':
        return f'{{u64 r_=FJCVTZS(VD({vreg(rn(1))}));{SETR(rn(0), "(u32)r_")}N=0;Z=(u32)(r_>>32)^1;C=0;V=0;}}'
    for f in (fp16v, half, simd):
        r = f(ins, m, ops, a)
        if r is not None: return r
    if m not in ('mov', 'umov', 'smov', 'dup', 'ins', 'fmov', 'st1', 'mul', 'mla', 'mls', 'smull', 'smull2', 'umull', 'umull2',
                 'smlal', 'smlal2', 'umlal', 'umlal2', 'sdot', 'udot') and any(o.type == A.ARM64_OP_REG and o.vector_index != -1 for o in ops):
        raise Unsupported(m + ' by element')
    # SDOT and UDOT (DotProd): each 32-bit lane plus the dot product of its four bytes of Vn and of Vm (or of Vm's
    # group of four bytes the index names)
    if m in ('sdot', 'udot') and vec(0):
        n = VAS[ops[0].vas][1]; d, x, y = vreg(rn(0)), vreg(rn(1)), vreg(rn(2)); vi = ops[2].vector_index
        t = 'i8' if m == 'sdot' else 'u8'; yoff = f'{4 * vi}' if vi >= 0 else '4*i'
        return (f'{{u8 r_[16]={{0}};for(int i=0;i<{n // 4};i++){{u32 s_;memcpy(&s_,VR[{d}]+4*i,4);for(int k=0;k<4;k++)'
                f's_+=(u32)((i32)({t})VR[{x}][4*i+k]*(i32)({t})VR[{y}][{yoff}+k]);memcpy(r_+4*i,&s_,4);}}memcpy(VR[{d}],r_,16);}}')
    if m == 'mov':
        if vec(0) and vec(1) and ops[0].vector_index == -1:
            return f'memcpy(VR[{vreg(rn(0))}],VR[{vreg(rn(1))}],16);' if VAS[ops[0].vas][1] == 16 else f'{{u64 t_;memcpy(&t_,VR[{vreg(rn(1))}],8);SETV64({vreg(rn(0))},t_);}}'
        if vec(0) and vec(1):  # ins element from element
            es = VAS[ops[0].vas][0]
            return f'{{u64 t_=VGET({vreg(rn(1))},{es},{ops[1].vector_index});memcpy(VR[{vreg(rn(0))}]+{es * ops[0].vector_index},&t_,{es});}}'
        if vec(1):  # umov
            es = VAS[ops[1].vas][0] if ops[1].vas in VAS else {'b': 1, 'h': 2, 's': 4, 'd': 8}[re.search(r'v\d+\.([bhsd])\[', ins.op_str).group(1)]
            t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
            if rn(0)[0] in 'bhsd':  # into a SIMD&FP scalar: the element in its low bytes, the rest zero
                return f'{{{t} t_;memcpy(&t_,VR[{vreg(rn(1))}]+{es * ops[1].vector_index},{es});memset(VR[{vreg(rn(0))}],0,16);memcpy(VR[{vreg(rn(0))}],&t_,{es});}}'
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
        return vlane(rn, n, es, t, '(u32)a_*b_', ops[2].vector_index)   # ((u32): u16 * u16 would be int * int, which overflows)
    if m in ('mla', 'mls') and vec(0):
        es, n = VAS[ops[0].vas]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]; d = vreg(rn(0))
        boff = f'{ops[2].vector_index * es}' if ops[2].vector_index >= 0 else f'i*{es}'
        return (f'{{u8 r_[16]={{0}};for(int i=0;i<{n // es};i++){{{t} a_,b_,d_;memcpy(&a_,VR[{vreg(rn(1))}]+i*{es},{es});memcpy(&b_,VR[{vreg(rn(2))}]+{boff},{es});'
                f'memcpy(&d_,VR[{d}]+i*{es},{es});d_=({t})(d_{"+" if m == "mla" else "-"}(u32)a_*b_);memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{d}],r_,16);}}')
    if m in ('add', 'sub') and rn(0)[0] == 'd':
        return f'SETV64({vreg(rn(0))},VD({vreg(rn(1))}){"+" if m == "add" else "-"}VD({vreg(rn(2))}));'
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
    if m == 'ngcs': return SETR(rn(0), f'ADDC{sfx}(0,({T})(~{V(1)}),C)')
    if m == 'neg' and rn(0)[0] == 'd': return f'SETV64({vreg(rn(0))},0-VD({vreg(rn(1))}));'
    if m in ('neg', 'negs') and not vec(0):
        return SETR(rn(0), f'SUBS{sfx}(0,{V(1)})' if m == 'negs' else f'({T})(0-{V(1)})')
    if m in ('mvn', 'not') and vec(0):
        n = VAS[ops[0].vas][1]
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=~VR[{vreg(rn(1))}][i];memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m in ('neg', 'abs') and vec(0):
        es, n = VAS[ops[0].vas]
        e = f'0-VGET({vreg(rn(1))},{es},i)' if m == 'neg' else f'(VGETS({vreg(rn(1))},{es},i)<0?0-VGET({vreg(rn(1))},{es},i):VGET({vreg(rn(1))},{es},i))'
        return vgen(vreg(rn(0)), n // es, es, e)
    if m == 'mvn': return SETR(rn(0), f'({T})~{V(1)}')
    if m in ('and', 'orr', 'eor', 'bic', 'orn', 'ands', 'tst') and not vec(0):
        if m == 'tst': return f'(void)LOG{sfx}({V(0)}&{V(1)});'
        b = V(2)
        e = {'and': f'{V(1)}&{b}', 'ands': f'{V(1)}&{b}', 'orr': f'{V(1)}|{b}', 'eor': f'{V(1)}^{b}', 'bic': f'{V(1)}&~{b}', 'orn': f'{V(1)}|~{b}'}[m]
        if m == 'ands': return SETR(rn(0), f'LOG{sfx}({e})')
        return SETR(rn(0), f'({T})({e})')
    if m == 'orr' and vec(0) and len(ops) == 3 and vec(2):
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
        # (the sign-extended field shifted left unsigned: a negative signed value shifted left is undefined in C)
        if m == 'sbfiz': return SETR(rn(0), f'({T})(({T})((({S})({v}<<{w - wid}))>>{w - wid})<<{lsb})')
        d = f'(({T}){R(rn(0))})'
        if m == 'bfxil': return SETR(rn(0), f'({d}&~{mask})|(({v}>>{lsb})&{mask})')
        return SETR(rn(0), f'({d}&~({T})({mask}<<{lsb}))|({T})(({v}&{mask})<<{lsb})')
    if m in ('sxtw', 'sxth', 'sxtb', 'uxtb', 'uxth'):
        t = {'sxtw': 'i32', 'sxth': 'i16', 'sxtb': 'i8', 'uxtb': 'u8', 'uxth': 'u16'}[m]
        return SETR(rn(0), f'({T})({S})({t}){R(rn(1))}' if t[0] == 'i' else f'({T})({t}){R(rn(1))}')
    if m == 'extr':
        s = ops[3].imm
        return SETR(rn(0), f'({T})((({T}){R(rn(2))}>>{s})|(({T}){R(rn(1))}<<{w - s}))' if s else R(rn(2)))
    # (CLS of a lane: the lane sign-extended to s, the leading zeros of s^(s>>1) are the sign's run, the sign bit too)
    if m in ('cls', 'clz') and vec(0):
        es, n = VAS[ops[0].vas]; x = vreg(rn(1)); z = 64 - 8 * es
        e = f'CLZ64(VGET({x},{es},i))-{z}' if m == 'clz' else f'CLZ64((u64)(VGETS({x},{es},i)^(VGETS({x},{es},i)>>1)))-{z + 1}'
        return vgen(vreg(rn(0)), n // es, es, e)
    if m == 'clz': return SETR(rn(0), f'CLZ{sfx}({R(rn(1))})')
    # CLS: the leading zeros of x<N-1:1> EOR x<N-2:0>, an N-1-bit value (its top bit cleared here, so one less)
    if m == 'cls': x = f'(({T}){R(rn(1))})'; return SETR(rn(0), f'({T})(CLZ{sfx}(({T})({x}^({x}>>1))&(({T})~({T})0>>1))-1)')
    if m == 'bfc':
        lsb, wid = ops[1].imm, ops[2].imm
        return SETR(rn(0), f'(({T}){R(rn(0))})&~({T})(0x{(1 << wid) - 1:x}ULL<<{lsb})')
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
    if m in ('movz', 'movn'):  # (as Capstone shows them: #0 with a shift; any other is MOV)
        s = ops[1].shift.value if ops[1].shift.type else 0
        return SETR(rn(0), f'({T}){"~" if m == "movn" else ""}(0x{ops[1].imm & 0xffff:x}ULL<<{s})')
    if m == 'adr': return SETR(rn(0), f'0x{ops[1].imm & (2**64 - 1):x}ULL')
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
    # (svc #0x80: Darwin's system call, its number in X16; the runtime's SVC80 has the registers. Any other: Linux's,
    # which ignores the immediate)
    if m == 'svc' and (ops[0].imm if ops else 0) == 0x80: return f'SVC80(0x{a:x}ULL);'
    if m == 'svc': return 'X[0]=SYS(X[8],X[0],X[1],X[2],X[3],X[4],X[5]);'
    if m == 'mrs':
        if 'tpidr_el0' in ins.op_str: return SETR(rn(0), 'TPIDR')
    if m == 'msr':
        if 'tpidr_el0' in ins.op_str: return f'TPIDR={R(ins.reg_name(ops[1].reg))};'
    # PSTATE's DIT (data-independent timing, which Apple's corecrypto sets around its constant-time code), SSBS and TCO
    # (MTE's tag check override): bits 24, 12 and 25 of PSX (a2c-rt.h), as MRS reads them; no effect on what the code computes
    if m in ('mrs', 'msr'):
        f = ins.op_str.split(', ')
        reg, other = (f[1] if len(f) > 1 else '', f[0]) if m == 'mrs' else (f[0], f[1] if len(f) > 1 else '')
        bit = {'dit': 24, 'ssbs': 12, 'tco': 25}.get(reg)
        if bit is not None:
            if m == 'mrs': return SETR(rn(0), f'(PSX&0x{1 << bit:x}ULL)')
            if other.startswith('#'): return f'PSX=(PSX&~0x{1 << bit:x}ULL)|0x{(parse_imm(other[1:]) & 1) << bit:x}ULL;'
            return f'PSX=(PSX&~0x{1 << bit:x}ULL)|({R(rn(1))}&0x{1 << bit:x}ULL);'
        # Apple's SPRR/TPRO permission register (s3_6_c15_c1_5) and TPIDR2_EL0 (SME's): read 0, writes ignored, as
        # iDroid's kernel emulates them on a CPU without them
        if reg in ('s3_6_c15_c1_5', 'tpidr2_el0'): return SETR(rn(0), '0') if m == 'mrs' else ';'
        # CTR_EL0: the cache's lines, 64 bytes (a Cortex-A72's, as MIDR_EL1)
        if m == 'mrs' and reg == 'ctr_el0': return SETR(rn(0), '0x8444c004ULL')
    r = mte(ins, m, ops)
    if r is not None: return r
    # ---- memory ----
    if m in ('ldr', 'ldrb', 'ldrh', 'ldrsb', 'ldrsh', 'ldrsw', 'ldur', 'ldurb', 'ldurh', 'ldursb', 'ldursh', 'ldursw',
             'str', 'strb', 'strh', 'stur', 'sturb', 'sturh', 'ldp', 'stp', 'ldpsw', 'ldnp', 'stnp', 'ldaxr', 'ldxr', 'ldaxrb', 'ldxrb', 'ldar', 'ldarb',
             'stlr', 'stlrb', 'stlxr', 'stxr', 'stxrb', 'stlxrb', 'ldarh', 'ldaxrh', 'ldxrh', 'stlrh', 'stlxrh', 'stxrh', 'ldaxp', 'ldxp', 'stlxp', 'stxp'):
        status = None
        if m in ('stlxr', 'stxr', 'stxrb', 'stlxrb', 'stlxrh', 'stxrh', 'stlxp', 'stxp'):
            status = rn(0); ops = ops[1:]
            m = {'stlxr': 'str', 'stxr': 'str', 'stxrb': 'strb', 'stlxrb': 'strb', 'stlxrh': 'strh', 'stxrh': 'strh', 'stlxp': 'stp', 'stxp': 'stp'}[m]
        m = {'ldaxr': 'ldr', 'ldxr': 'ldr', 'ldaxrb': 'ldrb', 'ldxrb': 'ldrb', 'ldar': 'ldr', 'ldarb': 'ldrb', 'ldaxrh': 'ldrh', 'ldxrh': 'ldrh',
             'ldarh': 'ldrh', 'ldaxp': 'ldp', 'ldxp': 'ldp', 'stlr': 'str', 'stlrb': 'strb', 'stlrh': 'strh'}.get(m, m)
        m = m.replace('ldur', 'ldr').replace('stur', 'str')
        m = {'ldnp': 'ldp', 'stnp': 'stp'}.get(m, m)
        pair = m in ('ldp', 'stp', 'ldpsw')
        regs = [ins.reg_name(o.reg) for o in ops if o.type == A.ARM64_OP_REG]
        mem = next((o for o in ops if o.type == A.ARM64_OP_MEM), None)
        post = [o for o in ops if o.type == A.ARM64_OP_IMM]
        if mem is None:  # a literal load: ldr Rt, label
            if not m.startswith('ld') or len(post) != 1: raise Unsupported(m)
            s = f'{{u64 a_=0x{post[0].imm & (2**64 - 1):x}ULL;'; post = []
        else:
            s = '{u64 a_=' + (R(ins.reg_name(mem.mem.base)) if post else ea(ins, mem)) + ';'
        off = 0
        for r in regs:
            k = r[0]
            if m in ('ldrb', 'strb'): sz = 1
            elif m in ('ldrh', 'strh'): sz = 2
            elif m in ('ldrsb',): sz = 1
            elif m in ('ldrsh',): sz = 2
            elif m in ('ldrsw', 'ldpsw'): sz = 4
            else: sz = {'x': 8, 'w': 4, 'q': 16, 'd': 8, 's': 4, 'h': 2, 'b': 1}.get(k, 8) if r not in ('fp', 'lr', 'xzr', 'wzr') else (8 if r != 'wzr' else 4)
            addr = f'a_+{off}' if off else 'a_'
            if m.startswith('ld'):
                if k in 'qdshb' and r[1:].isdigit():
                    s += f'memset(VR[{vreg(r)}],0,16);memcpy(VR[{vreg(r)}],G+(u32)({addr}),{sz});'
                elif m in ('ldrsb', 'ldrsh', 'ldrsw', 'ldpsw'):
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
        if ins.writeback and mem is not None:
            b = ins.reg_name(mem.mem.base)
            s += SETR(b, f'a_+(u64){post[0].imm}LL') if post else SETR(b, 'a_')
        if status: s += SETR(status, '0')
        return s + '}'
    # ---- floating point (scalar double) ----
    if m == 'fmov':
        d, n = rn(0), (rn(1) if ops[1].type == A.ARM64_OP_REG else None)
        if ops[1].type == A.ARM64_OP_FP and vec(0):  # every lane; the upper half zero for a 64-bit arrangement
            es, n_ = VAS[ops[0].vas]
            if es == 4: b = struct.unpack('<I', struct.pack('<f', ops[1].fp))[0]
            elif es == 8: b = struct.unpack('<Q', struct.pack('<d', ops[1].fp))[0]
            else: raise Unsupported(m)
            return f'{{u8 r_[16]={{0}};u64 b_=0x{b:x}ULL;for(int i=0;i<{n_ // es};i++)memcpy(r_+i*{es},&b_,{es});memcpy(VR[{vreg(d)}],r_,16);}}'
        if ops[1].type == A.ARM64_OP_FP:
            return f'SETD({vreg(d)},{repr(float(ops[1].fp))});' if d[0] == 'd' else f'{{float f_={repr(float(ops[1].fp))}f;u32 b_;memcpy(&b_,&f_,4);SETV32({vreg(d)},b_);}}'
        if d[0] == 'd' and n[0] == 'x': return f'SETV64({vreg(d)},{R(n)});'
        if d[0] == 's' and n[0] == 'w': return f'SETV32({vreg(d)},{R(n)});'
        if d[0] == 'x' and n[0] == 'd': return SETR(d, f'VD({vreg(n)})')
        if d[0] == 'w' and n[0] == 's': return SETR(d, f'(u32)VD({vreg(n)})')
        if d[0] == 'd' and n[0] == 'd': return f'SETV64({vreg(d)},VD({vreg(n)}));'
        if d[0] == 's' and n[0] == 's': return f'SETV32({vreg(d)},(u32)VD({vreg(n)}));'
    if m == 'fcmp':
        F = {'d': 'FD', 's': 'FS'}.get(rn(0)[0])
        if F is None: raise Unsupported(m)
        b = '0.0' if ops[1].type == A.ARM64_OP_FP else f'{F}({vreg(rn(1))})'
        return f'FCMP({F}({vreg(rn(0))}),{b});'
    if m in ('fdiv', 'fmul', 'fadd', 'fsub') and rn(0)[0] == 'd':
        op = {'fdiv': '/', 'fmul': '*', 'fadd': '+', 'fsub': '-'}[m]
        x, y = f'FD({vreg(rn(1))})', f'FD({vreg(rn(2))})'
        return f'SETD({vreg(rn(0))},FOPD({x}{op}{y},{x},{y}));'
    # a fixed-point conversion (#fbits): to an integer of the value times 2^fbits, from one divided by it
    if m in ('fcvtzs', 'fcvtzu', 'scvtf', 'ucvtf') and len(ops) > 2 and ops[2].type == A.ARM64_OP_IMM \
            and not (m in ('scvtf', 'ucvtf') and rn(0)[0] == 'd' and rn(1)[0] in 'wx'):
        fb = ops[2].imm
        if not 1 <= fb <= 64: raise Unsupported(m)
        p = repr(float(1 << fb)); d, n = rn(0)[0], rn(1)[0]
        if m.startswith('fcvtz'):
            x = {'s': f'((double)FS({vreg(rn(1))})*{p})', 'd': f'(FD({vreg(rn(1))})*{p})'}.get(n)
            if x is None: raise Unsupported(m)
            u = 'U' if m == 'fcvtzu' else 'S'
            if d == 'w': return SETR(rn(0), f'FCVTZ{u}32({x})')
            if d == 'x': return SETR(rn(0), f'FCVTZ{u}64({x})')
            if d == 's': return f'SETV32({vreg(rn(0))},(u32)FCVTZ{u}32({x}));'
            if d == 'd': return f'SETV64({vreg(rn(0))},FCVTZ{u}64({x}));'
            raise Unsupported(m)
        sg = 'u' if m == 'ucvtf' else 'i'
        if n in 'wx': v = f'({sg}{64 if n == "x" else 32}){R(rn(1))}'
        elif n == 's': v = f'({sg}32)(u32)VD({vreg(rn(1))})'
        elif n == 'd': v = f'({sg}64)VD({vreg(rn(1))})'
        else: raise Unsupported(m)
        if d == 's': return f'SETS({vreg(rn(0))},(float){v}/{p}f);'
        if d == 'd': return f'SETD({vreg(rn(0))},(double){v}/{p});'
        raise Unsupported(m)
    if m in ('ucvtf', 'scvtf') and rn(0)[0] == 'd' and rn(1)[0] == 'd':
        return f'SETD({vreg(rn(0))},(double)({"u64" if m == "ucvtf" else "i64"})VD({vreg(rn(1))}));'
    if m in ('ucvtf', 'scvtf') and rn(0)[0] == 's' and rn(1)[0] == 's':
        return f'SETS({vreg(rn(0))},(float)({"u32" if m == "ucvtf" else "i32"})(u32)VD({vreg(rn(1))}));'
    if m in ('ucvtf', 'scvtf') and rn(0)[0] == 'd':
        n = rn(1); t = ('u' if m == 'ucvtf' else 'i') + ('64' if is64(n) else '32')
        fb = ops[2].imm if len(ops) > 2 and ops[2].type == A.ARM64_OP_IMM else 0
        return f'SETD({vreg(rn(0))},(double)({t}){R(n)}' + (f'/{float(1 << fb)!r}' if fb else '') + ');'
    if m == 'fcvtzu' and rn(1)[0] == 'd' and rn(0)[0] == 'w': return SETR(rn(0), f'FCVTZU32(FD({vreg(rn(1))}))')
    # ---- vector ----
    if m == 'movi' and vec(0) and ops[0].vas in VAS and VAS[ops[0].vas][0] < 8:
        es, n = VAS[ops[0].vas]; v = ops[1].imm
        if ops[1].shift.type == A.ARM64_SFT_LSL: v <<= ops[1].shift.value
        elif ops[1].shift.type == A.ARM64_SFT_MSL: v = (v << ops[1].shift.value) | ((1 << ops[1].shift.value) - 1)
        elif ops[1].shift.type: raise Unsupported('movi')
        if es == 8 and v < 256 and v not in (0,): raise Unsupported('movi 2d mask')
        t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n // es};i++){{{t} e_=({t})0x{v:x}ULL;memcpy(r_+i*{es},&e_,{es});}}memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m == 'dup' and not vec(1):
        es, n = VAS[ops[0].vas]; t = {1: 'u8', 2: 'u16', 4: 'u32', 8: 'u64'}[es]
        return f'{{u8 r_[16]={{0}};{t} e_=({t}){R(rn(1))};for(int i=0;i<{n // es};i++)memcpy(r_+i*{es},&e_,{es});memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m in ('smull', 'smull2', 'smlal', 'smlal2', 'umull', 'umull2', 'umlal', 'umlal2') and vec(0):
        es, n = VAS[ops[0].vas]; hs = es // 2; ho = 8 if m.endswith('2') else 0
        st = {1: 'i8', 2: 'i16', 4: 'i32'}[hs] if m[0] == 's' else {1: 'u8', 2: 'u16', 4: 'u32'}[hs]
        dt = {2: 'i16', 4: 'i32', 8: 'i64'}[es] if m[0] == 's' else {2: 'u16', 4: 'u32', 8: 'u64'}[es]
        acc = 'mlal' in m
        ut = f'u{8 * es}'   # (the sum unsigned: a signed one overflows)
        boff = f'{ops[2].vector_index * hs}' if ops[2].vector_index >= 0 else f'{ho}+i*{hs}'
        e = f'({dt})(({ut})d_+({ut})(({dt})a_*({dt})b_))' if acc else f'({dt})(({dt})a_*({dt})b_)'
        return (f'{{u8 r_[16];memcpy(r_,VR[{vreg(rn(0))}],16);for(int i=0;i<{16 // es};i++){{{st} a_,b_;{dt} d_;memcpy(&a_,VR[{vreg(rn(1))}]+{ho}+i*{hs},{hs});'
                f'memcpy(&b_,VR[{vreg(rn(2))}]+{boff},{hs});memcpy(&d_,r_+i*{es},{es});d_={e};memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{vreg(rn(0))}],r_,16);}}')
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
    # ---- more NEON (lane by lane, through VGET / VGETS) ----
    if m == 'umov': return one(ins, 'mov', ops, a, nx, opv, ea, lab, adrp_target)
    if m in ('and', 'bic', 'orr', 'eor') and vec(0) and len(ops) == 3 and vec(2):
        n = VAS[ops[0].vas][1]; d, x, y = (vreg(rn(k)) for k in range(3))
        e = {'and': 'x_&y_', 'bic': 'x_&~y_', 'orr': 'x_|y_', 'eor': 'x_^y_'}[m]
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++){{u8 x_=VR[{x}][i],y_=VR[{y}][i];r_[i]={e};}}memcpy(VR[{d}],r_,16);}}'
    if m in ('orr', 'bic', 'mvni', 'movi') and vec(0) and ops[1].type == A.ARM64_OP_IMM:
        es, n = VAS[ops[0].vas]; v = ops[1].imm
        if ops[1].shift.type == A.ARM64_SFT_LSL: v <<= ops[1].shift.value
        elif ops[1].shift.type == A.ARM64_SFT_MSL: v = (v << ops[1].shift.value) | ((1 << ops[1].shift.value) - 1)
        elif ops[1].shift.type: raise Unsupported(m)
        d = vreg(rn(0)); v &= (1 << (8 * es)) - 1
        e = {'orr': f'VGET({d},{es},i)|0x{v:x}ULL', 'bic': f'VGET({d},{es},i)&~0x{v:x}ULL', 'mvni': f'~0x{v:x}ULL', 'movi': f'0x{v:x}ULL'}[m]
        return vgen(d, n // es, es, e)
    if m == 'movi' and rn(0)[0] == 'd':
        return f'SETV64({vreg(rn(0))},0x{ops[1].imm & (2**64 - 1):x}ULL);'
    if m in ('cmeq', 'cmtst', 'cmhi', 'cmgt', 'cmge', 'cmhs', 'cmle', 'cmlt') and vec(0):
        es, n = VAS[ops[0].vas]; x = vreg(rn(1))
        if m in ('cmle', 'cmlt') and vec(2): raise Unsupported(m)  # (only the form against #0)
        sg = 'S' if m in ('cmgt', 'cmge', 'cmle', 'cmlt') else ''
        y = f'VGET{sg}({vreg(rn(2))},{es},i)' if vec(2) else '0'
        xx = f'VGET{sg}({x},{es},i)'
        c = {'cmeq': f'{xx}=={y}', 'cmtst': f'({xx}&{y})!=0', 'cmhi': f'{xx}>{y}', 'cmgt': f'{xx}>{y}', 'cmge': f'{xx}>={y}', 'cmhs': f'{xx}>={y}',
             'cmle': f'{xx}<={y}', 'cmlt': f'{xx}<{y}'}[m]
        return vgen(vreg(rn(0)), n // es, es, f'({c})?~0ULL:0')
    if m == 'dup' and vec(1):
        es, n = VAS[ops[0].vas]
        return vgen(vreg(rn(0)), n // es, es, f'VGET({vreg(rn(1))},{es},{ops[1].vector_index})')
    if m in ('shl', 'sshr', 'ushr', 'ssra', 'usra') and vec(0):
        es, n = VAS[ops[0].vas]; k = ops[2].imm; x = vreg(rn(1)); d = vreg(rn(0)); b = 8 * es
        e = {'shl': f'VGET({x},{es},i)<<{k}', 'sshr': f'(u64)(VGETS({x},{es},i)>>{min(k, b - 1)})', 'ushr': f'({k}>={b}?0:VGET({x},{es},i)>>{k})',
             'ssra': f'VGET({d},{es},i)+(u64)(VGETS({x},{es},i)>>{min(k, b - 1)})', 'usra': f'VGET({d},{es},i)+({k}>={b}?0:VGET({x},{es},i)>>{k})'}[m]
        return vgen(d, n // es, es, e)
    if m in ('shll', 'sshll', 'ushll', 'shll2', 'sshll2', 'ushll2'):
        es, n = VAS[ops[0].vas]; hs = es // 2; k = ops[2].imm; x = vreg(rn(1)); off = (8 // hs) if m.endswith('2') else 0
        g = 'VGETS' if m.startswith('ss') else 'VGET'
        return vgen(vreg(rn(0)), n // es, es, f'(u64){g}({x},{hs},i+{off})<<{k}')
    if m == 'xtn':
        es, n = VAS[ops[0].vas]
        return vgen(vreg(rn(0)), n // es, es, f'VGET({vreg(rn(1))},{2 * es},i)')
    if m in ('uzp1', 'zip1'):
        es, n = VAS[ops[0].vas]; c = n // es; x, y = vreg(rn(1)), vreg(rn(2))
        if m == 'uzp1': e = f'i<{c // 2}?VGET({x},{es},2*i):VGET({y},{es},2*(i-{c // 2}))'
        else: e = f'(i&1)?VGET({y},{es},i>>1):VGET({x},{es},i>>1)'
        return vgen(vreg(rn(0)), c, es, e)
    if m in ('smin', 'smax', 'umin', 'umax') and vec(0):
        es, n = VAS[ops[0].vas]; g = 'VGETS' if m[0] == 's' else 'VGET'; x, y = vreg(rn(1)), vreg(rn(2)); op = '<' if m.endswith('min') else '>'
        return vgen(vreg(rn(0)), n // es, es, f'(u64)({g}({x},{es},i){op}{g}({y},{es},i)?{g}({x},{es},i):{g}({y},{es},i))')
    if m in ('sminv', 'smaxv'):
        es, n = VAS[ops[1].vas]; x = vreg(rn(1)); op = '<' if m == 'sminv' else '>'
        return f'{{i64 r_=VGETS({x},{es},0);for(int i=1;i<{n // es};i++){{i64 e_=VGETS({x},{es},i);if(e_{op}r_)r_=e_;}}SETV64({vreg(rn(0))},(u64)r_&0x{(1 << (8 * es)) - 1:x}ULL);}}'
    if m in ('umaxp', 'uminp', 'smaxp', 'sminp', 'addp') and vec(0) and vec(2):
        es, n = VAS[ops[0].vas]; c = n // es; x, y = vreg(rn(1)), vreg(rn(2))
        f = {'maxp': 'p_>q_?p_:q_', 'minp': 'p_<q_?p_:q_'}.get(m[1:], 'p_+q_')
        v = (f'i64 p_=VGETS(s_,{es},j_),q_=VGETS(s_,{es},j_+1);u64 d_=(u64)({f});' if m[0] == 's'
             else f'u64 p_=VGET(s_,{es},j_),q_=VGET(s_,{es},j_+1),d_={f};')
        return (f'{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{int s_=i<{c // 2}?{x}:{y},j_=2*(i%{c // 2});{v}'
                f'memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{vreg(rn(0))}],r_,16);}}')
    if m == 'addp' and not vec(0):
        x = vreg(rn(1)); return f'SETV64({vreg(rn(0))},VGET({x},8,0)+VGET({x},8,1));'
    if m == 'ushl' and vec(0):
        es, n = VAS[ops[0].vas]; x, y = vreg(rn(1)), vreg(rn(2)); b = 8 * es
        return vgen(vreg(rn(0)), n // es, es, f'({{i8 s_=(i8)VGET({y},{es},i);u64 v_=VGET({x},{es},i);s_>=0?(s_>={b}?0:v_<<s_):(-s_>={b}?0:v_>>-s_);}})')
    if m == 'ld1r':
        es, n = VAS[ops[0].vas]; mem = ops[1]; base = ins.reg_name(mem.mem.base)
        s = f'{{u64 a_={R(base)};u64 e_=0;memcpy(&e_,G+(u32)a_,{es});' + vgen(vreg(rn(0)), n // es, es, 'e_')
        if ins.writeback:
            inc = ops[2].imm if len(ops) > 2 and ops[2].type == A.ARM64_OP_IMM else (R(ins.reg_name(ops[2].reg)) if len(ops) > 2 else es)
            s += SETR(base, f'a_+(u64)({inc})')
        return s + '}'
    if m == 'st1' and ops[0].vector_index != -1 and len(ops) == 2:
        es = VAS[ops[0].vas][0]; base = ins.reg_name(ops[1].mem.base)
        if ins.writeback:  # post-index by the element's size (no third operand)
            return f'{{u64 a_={R(base)};memcpy(G+(u32)a_,VR[{vreg(rn(0))}]+{es * ops[0].vector_index},{es});{SETR(base, f"a_+(u64)({es})")}}}'
        return f'memcpy(G+(u32){R(base)},VR[{vreg(rn(0))}]+{es * ops[0].vector_index},{es});'
    if m == 'rev':
        return SETR(rn(0), f'__builtin_bswap{w}({R(rn(1))})')
    if m in ('fabs', 'fneg', 'fsqrt') and rn(0)[0] in 'sd':
        k = rn(0)[0]; F, SET = ('FS', 'SETS') if k == 's' else ('FD', 'SETD'); x = f'{F}({vreg(rn(1))})'
        e = {'fabs': f'__builtin_fabs{"f" if k == "s" else ""}({x})', 'fneg': f'-{x}', 'fsqrt': f'FOP1{k.upper()}(__builtin_sqrt{"f" if k == "s" else ""}({x}),{x})'}[m]
        return f'{SET}({vreg(rn(0))},{e});'
    if m in ('fdiv', 'fmul', 'fadd', 'fsub') and rn(0)[0] == 's':
        op = {'fdiv': '/', 'fmul': '*', 'fadd': '+', 'fsub': '-'}[m]
        x, y = f'FS({vreg(rn(1))})', f'FS({vreg(rn(2))})'
        return f'SETS({vreg(rn(0))},FOPS({x}{op}{y},{x},{y}));'
    if m in ('ucvtf', 'scvtf') and rn(0)[0] == 's':
        n_ = rn(1); t = ('u' if m == 'ucvtf' else 'i') + ('64' if is64(n_) else '32')
        return f'SETS({vreg(rn(0))},(float)({t}){R(n_)});'
    if m == 'fcvt':
        d, n_ = rn(0), rn(1)
        if d[0] == 'd' and n_[0] == 's': return f'SETD({vreg(d)},FCVTDS(FS({vreg(n_)})));'
        if d[0] == 's' and n_[0] == 'd': return f'SETS({vreg(d)},FCVTSD(FD({vreg(n_)})));'
    if m == 'fcvtzs' and rn(0)[0] == 'w' and rn(1)[0] in 'sd':
        return SETR(rn(0), f'FCVTZS32({"FS" if rn(1)[0] == "s" else "FD"}({vreg(rn(1))}))')
    # ---- what Alpine's busybox adds ----
    if m == 'brk': return f'trap(0x{a:x}ULL,"brk");'
    if m == 'bics': return SETR(rn(0), f'LOG{sfx}({V(1)}&~{V(2)})')
    if m == 'eon': return SETR(rn(0), f'({T})({V(1)}^~{V(2)})')
    if m == 'rbit': return SETR(rn(0), f'RBIT{sfx}({R(rn(1))})')
    if m == 'rev16' and not vec(0): return SETR(rn(0), f'({T})REV16_64({R(rn(1))})')
    if m == 'rev32' and not vec(0): return SETR(rn(0), f'((u64)__builtin_bswap32((u32)({R(rn(1))}>>32))<<32)|__builtin_bswap32((u32){R(rn(1))})')
    if m in ('rev16', 'rev32', 'rev64') and vec(0):
        es, n = VAS[ops[0].vas]; g = {'rev16': 2, 'rev32': 4, 'rev64': 8}[m]
        if es > 1:  # elements of es bytes reversed in each container of g, each element's bytes kept in order
            if es >= g: raise Unsupported(m)
            return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=VR[{vreg(rn(1))}][(i/{g})*{g}+{g - es}-((i%{g})/{es})*{es}+i%{es}];memcpy(VR[{vreg(rn(0))}],r_,16);}}'
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++)r_[i]=VR[{vreg(rn(1))}][(i/{g})*{g}+{g - 1}-i%{g}];memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    if m in ('smsubl', 'umsubl'):
        p_ = f'((u64)(u32){R(rn(1))}*(u64)(u32){R(rn(2))})' if m[0] == 'u' else f'((u64)((i64)(i32){R(rn(1))}*(i64)(i32){R(rn(2))}))'
        return SETR(rn(0), f'{R(rn(3))}-{p_}')
    if m in ('smnegl', 'umnegl'):
        p_ = f'((u64)(u32){R(rn(1))}*(u64)(u32){R(rn(2))})' if m[0] == 'u' else f'((u64)((i64)(i32){R(rn(1))}*(i64)(i32){R(rn(2))}))'
        return SETR(rn(0), f'0-{p_}')
    # FlagM and FlagM2: flags only
    if m == 'cfinv': return 'C^=1;'
    if m == 'axflag': return '{u32 v_=V;Z|=v_;C&=v_^1;N=0;V=0;}'
    if m == 'xaflag': return '{u32 c_=C,z_=Z;N=(c_|z_)^1;Z=z_&c_;C=c_|z_;V=(c_^1)&z_;}'
    if m in ('setf8', 'setf16'):
        b = 7 if m == 'setf8' else 15
        return f'{{u32 t_={R(rn(0))};N=(t_>>{b})&1;Z=(t_&0x{(1 << (b + 1)) - 1:x}u)==0;V=((t_>>{b + 1})^(t_>>{b}))&1;}}'
    if m == 'rmif':
        sh, mk = ops[1].imm & 63, ops[2].imm
        o = f'{{u64 t_={R(rn(0))};' + (f't_=(t_>>{sh})|(t_<<{(64 - sh) & 63});' if sh else '')
        for k, f in ((3, 'N'), (2, 'Z'), (1, 'C'), (0, 'V')):
            if mk >> k & 1: o += f'{f}=(t_>>{k})&1;'
        return o + '}'
    if m == 'pacga': return SETR(rn(0), f'PACGA({R(rn(1))},{R(rn(2))})')  # the keys 0, as kwemu runs
    if m == 'mrs':
        if 'fpcr' in ins.op_str or 'fpsr' in ins.op_str: return SETR(rn(0), '0')
        if 'dczid_el0' in ins.op_str: return SETR(rn(0), '0x14')  # DZP: DC ZVA prohibited (block size 64)
        if 'tpidrro_el0' in ins.op_str: return SETR(rn(0), 'TPIDRRO')  # Darwin's thread pointer (the runtime's SVC80 sets it)
        if 'cntfrq_el0' in ins.op_str: return SETR(rn(0), '24000000')
        # (also through Apple's names for the counter: ACNTPCT_EL0 s3_4_c15_c10_5, ACNTVCT_EL0 s3_4_c15_c10_6)
        if ins.op_str.endswith(('cntvct_el0', 'cntpct_el0', 'cntvctss_el0', 'cntpctss_el0', 's3_4_c15_c10_5', 's3_4_c15_c10_6')):
            return SETR(rn(0), 'CNTVCT()')
        sr = ins.op_str.rsplit(', ', 1)[-1]
        if sr == 'midr_el1': return SETR(rn(0), 'MIDR')
        # the ID registers (op0 3, op1 0, CRn 0, CRm 0-7), which Linux answers for a program: a2c-rt.h's, else 0
        w = struct.unpack('<I', bytes(ins.bytes))[0]
        if w >> 20 == 0xd53 and (w >> 19) & 1 and (w >> 16) & 7 == 0 and (w >> 12) & 15 == 0 and (w >> 8) & 15 < 8:
            return SETR(rn(0), {(0, 0): 'MIDR', (0, 5): 'MPIDR', (4, 0): 'ID_AA64PFR0', (4, 1): 'ID_AA64PFR1', (6, 0): 'ID_AA64ISAR0',
                                (6, 1): 'ID_AA64ISAR1', (7, 2): 'ID_AA64MMFR2'}.get(((w >> 8) & 15, (w >> 5) & 7), '0'))
        # RNDR, RNDRRS (FEAT_RNG): a number and NZCV 0000, success; a2c-rt.c says where the number comes from
        if sr in ('rndr', 'rndrrs'): return SETR(rn(0), 'RNDR()') + 'N=Z=C=V=0;'
    if m == 'msr' and ('fpcr' in ins.op_str or 'fpsr' in ins.op_str): return ';'
    if m == 'dc' and 'zva' in ins.op_str: return f'memset(G+(u32)({R(ins.reg_name(ops[-1].reg))}&~63ULL),0,64);'
    if m == 'fcmpe': return one(ins, 'fcmp', ops, a, nx, opv, ea, lab, adrp_target)
    if m == 'fcsel':
        k = rn(0)[0]
        if k == 'd': return f'SETV64({vreg(rn(0))},{cc}?VD({vreg(rn(1))}):VD({vreg(rn(2))}));'
        if k == 's': return f'SETV32({vreg(rn(0))},{cc}?(u32)VD({vreg(rn(1))}):(u32)VD({vreg(rn(2))}));'
    if m in ('fcvtzs', 'fcvtzu') and rn(1)[0] == 'd':
        f = 'FCVTZS64' if m == 'fcvtzs' else 'FCVTZU64'
        if rn(0)[0] == 'd': return f'SETV64({vreg(rn(0))},{f}(FD({vreg(rn(1))})));'
        if rn(0)[0] == 'x': return SETR(rn(0), f'{f}(FD({vreg(rn(1))}))')
        if rn(0)[0] == 'w' and m == 'fcvtzu': return SETR(rn(0), f'FCVTZU32(FD({vreg(rn(1))}))')
    if m in ('fcvtzs', 'fcvtzu') and len(ops) == 2 and rn(1)[0] in 'sd':
        u = 'U' if m == 'fcvtzu' else 'S'; x = f'{"FS" if rn(1)[0] == "s" else "FD"}({vreg(rn(1))})'
        if rn(0)[0] == 'w': return SETR(rn(0), f'FCVTZ{u}32({x})')
        if rn(0)[0] == 'x': return SETR(rn(0), f'FCVTZ{u}64({x})')
        if rn(0)[0] == 's': return f'SETV32({vreg(rn(0))},(u32)FCVTZ{u}32({x}));'
        raise Unsupported(m)
    # FMSUB a-n*m, FNMADD -a-n*m, FNMSUB -a+n*m: the operands negated, not the result, as FPMulAdd(addend, n, m) has it
    if m in ('fmadd', 'fmsub', 'fnmadd', 'fnmsub') and rn(0)[0] in 'sd':
        k = rn(0)[0]; F, SET, fma = ('FS', 'SETS', 'FMAS') if k == 's' else ('FD', 'SETD', 'FMAD')
        x, y, z = (f'{F}({vreg(rn(i))})' for i in (1, 2, 3))
        e = {'fmadd': f'{fma}({z},{x},{y})', 'fmsub': f'{fma}({z},-{x},{y})', 'fnmadd': f'{fma}(-{z},-{x},{y})', 'fnmsub': f'{fma}(-{z},{x},{y})'}[m]
        return f'{SET}({vreg(rn(0))},{e});'
    if m == 'fmov' and vec(1) and ops[1].vector_index == 1: return SETR(rn(0), f'VGET({vreg(rn(1))},8,1)')
    if m == 'fmov' and vec(0) and ops[0].vector_index == 1:
        return f'{{u64 t_={R(rn(1))};memcpy(VR[{vreg(rn(0))}]+8,&t_,8);}}'
    if m in ('fneg', 'fabs') and vec(0):
        es, n = VAS[ops[0].vas]; b = 8 * es - 1
        e = f'VGET({vreg(rn(1))},{es},i)^(1ULL<<{b})' if m == 'fneg' else f'VGET({vreg(rn(1))},{es},i)&~(1ULL<<{b})'
        return vgen(vreg(rn(0)), n // es, es, e)
    if m in ('frintm', 'frintp', 'frintz', 'frinta', 'frintn', 'frintx', 'frinti') and rn(0)[0] in 'sd':
        k = rn(0)[0]; F, SET, sf = ('FS', 'SETS', 'f') if k == 's' else ('FD', 'SETD', '')
        f = {'frintm': 'floor', 'frintp': 'ceil', 'frintz': 'trunc', 'frinta': 'round', 'frintn': 'roundeven', 'frintx': 'rint', 'frinti': 'nearbyint'}[m]
        x = f'{F}({vreg(rn(1))})'
        return f'{SET}({vreg(rn(0))},FOP1{k.upper()}(__builtin_{f}{sf}({x}),{x}));'
    if m in ('shl', 'ushr', 'sshr') and rn(0)[0] == 'd':
        k = ops[2].imm; x = f'VD({vreg(rn(1))})'
        e = {'shl': f'{x}<<{k}', 'ushr': f'({k}>=64?0:{x}>>{k})', 'sshr': f'(u64)((i64){x}>>{min(k, 63)})'}[m]
        return f'SETV64({vreg(rn(0))},{e});'
    if m in ('uqsub', 'uqadd') and not vec(0) and rn(0)[0] in 'bhsd':
        es = {'b': 1, 'h': 2, 's': 4, 'd': 8}[rn(0)[0]]; mx = (1 << (8 * es)) - 1
        x, y = f'VGET({vreg(rn(1))},{es},0)', f'VGET({vreg(rn(2))},{es},0)'
        e = f'({x}>{y}?{x}-{y}:0)' if m == 'uqsub' else f'({x}+{y}>0x{mx:x}ULL||{x}+{y}<{x}?0x{mx:x}ULL:{x}+{y})'
        return f'SETV64({vreg(rn(0))},{e});'
    if m in ('uqsub', 'uqadd') and vec(0):
        es, n = VAS[ops[0].vas]; mx = (1 << (8 * es)) - 1
        x, y = f'VGET({vreg(rn(1))},{es},i)', f'VGET({vreg(rn(2))},{es},i)'
        e = f'({x}>{y}?{x}-{y}:0)' if m == 'uqsub' else f'({x}+{y}>0x{mx:x}ULL||{x}+{y}<{x}?0x{mx:x}ULL:{x}+{y})'
        return vgen(vreg(rn(0)), n // es, es, e)
    if m == 'zip2':
        es, n = VAS[ops[0].vas]; c = n // es; x, y = vreg(rn(1)), vreg(rn(2))
        return vgen(vreg(rn(0)), c, es, f'(i&1)?VGET({y},{es},{c // 2}+(i>>1)):VGET({x},{es},{c // 2}+(i>>1))')
    if m == 'uzp2':
        es, n = VAS[ops[0].vas]; c = n // es; x, y = vreg(rn(1)), vreg(rn(2))
        return vgen(vreg(rn(0)), c, es, f'i<{c // 2}?VGET({x},{es},2*i+1):VGET({y},{es},2*(i-{c // 2})+1)')
    if m == 'tbl' and len(ops) == 3:
        n = VAS[ops[0].vas][1]; t, ix = vreg(rn(1)), vreg(rn(2))
        return f'{{u8 r_[16]={{0}};for(int i=0;i<{n};i++){{u8 k_=VR[{ix}][i];r_[i]=k_<16?VR[{t}][k_]:0;}}memcpy(VR[{vreg(rn(0))}],r_,16);}}'
    raise Unsupported(m)


# ---- helpers of the forms below (a64.rs has the same) ----
def parse_imm(s):
    s = s.strip()
    return int(s[2:], 16) if s.startswith('0x') else int(s)


def half_bits(f):
    """a half-precision immediate's bits (FMOV Hd, #imm: every such value is a normal half)"""
    if f == 0.0: raise Unsupported('half 0')
    b = struct.unpack('<Q', struct.pack('<d', f))[0]; e = ((b >> 52) & 0x7ff) - 1023; mt = b & ((1 << 52) - 1)
    if not -14 <= e <= 15 or mt & ((1 << 42) - 1): raise Unsupported('half')
    return (b >> 63) << 15 | (e + 15) << 10 | (mt >> 42)


def find_lane(s):
    mm = re.search(r'v\d+\.([bhsd])\[', s)
    return mm.group(1) if mm else None


def p2(fb): return repr(float(2 ** fb))


class Ops:
    """the operands as a64.rs's closures see them: a register's first letter (None for another kind or none at all),
    its number, its lane index (-1 for none)"""
    def __init__(self, ins, ops):
        self.ins, self.ops, self.n = ins, ops, len(ops)

    def rc(self, k):
        if k >= self.n or self.ops[k].type != A.ARM64_OP_REG: return None
        nm = self.ins.reg_name(self.ops[k].reg)
        return nm[0] if nm else None

    def isv(self, k): return self.rc(k) == 'v'
    def isr(self, k, c): x = self.rc(k); return x is not None and x in c
    def vr(self, k): return vreg(self.ins.reg_name(self.ops[k].reg))
    def rn(self, k): return self.ins.reg_name(self.ops[k].reg)
    def vi(self, k): return self.ops[k].vector_index if k < self.n else -1
    def wid(self, k): return VAS[self.ops[k].vas]

    def sca(self, k):  # a scalar SIMD&FP register's element size
        return {'b': 1, 'h': 2, 's': 4, 'd': 8}.get(self.rc(k))

    def shape(self, k):
        e = self.sca(k)
        return (e, e) if e is not None else self.wid(k)

    def imm(self, k):
        if self.ops[k].type != A.ARM64_OP_IMM: raise Unsupported('imm')
        return self.ops[k].imm


# ---- the AdvSIMD and floating-point forms the code of Apple's compilers uses beyond the ones in one() (the helpers:
# a2c-rt.h LFOP, LFMA, LRINT, FCVTI, LFCM, LSLI, LSRI). None: not one of them.
def simd(ins, m, ops, a):
    o = Ops(ins, ops); n = o.n; isv, isr, vr, vi, wid = o.isv, o.isr, o.vr, o.vi, o.wid
    # ---- loads and stores of structures ----
    if m in ('ld1', 'ld2', 'ld3', 'ld4', 'st1', 'st2', 'st3', 'st4', 'ld2r', 'ld3r', 'ld4r') and not (m == 'st1' and n == 2 and vi(0) >= 0):
        mpos = next((k for k, x in enumerate(ops) if x.type == A.ARM64_OP_MEM), None)
        if mpos is None: raise Unsupported(m)
        regs = [vr(k) for k in range(mpos)]
        mo = ops[mpos]
        if mo.mem.disp != 0 or mo.mem.index != 0: raise Unsupported(m)
        lane = max([vi(k) for k in range(mpos)], default=-1); rep = m.endswith('r')  # (Capstone puts a lane's index on one register of the list)
        if ops[0].vas in VAS: es, cnt = VAS[ops[0].vas]
        else:
            c = find_lane(ins.op_str)
            if c is None: raise Unsupported(m)
            es, cnt = {'b': 1, 'h': 2, 's': 4}.get(c, 8), 0
        k = len(regs); rb = cnt  # (a register's bytes: 8 or 16; 0 for a lane)
        st = m.startswith('st')
        structs = int(m[2])  # (ld1 with 4 registers: 1, each register whole; ld4: 4, interleaved)
        total = k * es if lane >= 0 or rep else k * rb
        s = f'{{u64 a_={R(ins.reg_name(mo.mem.base))};u8 t_[64];const int rg_[]={{{",".join(str(r) for r in regs)}}};'
        if not st: s += f'memcpy(t_,G+(u32)a_,{total});'
        if lane >= 0:
            s += (f'for(int r=0;r<{k};r++)memcpy(t_+r*{es},VR[rg_[r]]+{lane * es},{es});' if st
                  else f'for(int r=0;r<{k};r++)memcpy(VR[rg_[r]]+{lane * es},t_+r*{es},{es});')
        elif rep:
            s += f'for(int r=0;r<{k};r++){{u8 v_[16]={{0}};for(int i=0;i<{rb // es};i++)memcpy(v_+i*{es},t_+r*{es},{es});memcpy(VR[rg_[r]],v_,16);}}'
        elif structs == 1:
            s += (f'for(int r=0;r<{k};r++)memcpy(t_+r*{rb},VR[rg_[r]],{rb});' if st
                  else f'for(int r=0;r<{k};r++){{memset(VR[rg_[r]],0,16);memcpy(VR[rg_[r]],t_+r*{rb},{rb});}}')
        else:
            if structs != k: raise Unsupported(m)
            s += (f'for(int i=0;i<{rb // es};i++)for(int r=0;r<{k};r++)memcpy(t_+(i*{k}+r)*{es},VR[rg_[r]]+i*{es},{es});' if st
                  else f'for(int r=0;r<{k};r++)memset(VR[rg_[r]],0,16);for(int i=0;i<{rb // es};i++)for(int r=0;r<{k};r++)memcpy(VR[rg_[r]]+i*{es},t_+(i*{k}+r)*{es},{es});')
        if st: s += f'memcpy(G+(u32)a_,t_,{total});'
        if ins.writeback:
            nx_ = ops[mpos + 1] if mpos + 1 < n else None
            inc = (str(nx_.imm) if nx_ is not None and nx_.type == A.ARM64_OP_IMM
                   else R(ins.reg_name(nx_.reg)) if nx_ is not None and nx_.type == A.ARM64_OP_REG else str(total))
            s += SETR(ins.reg_name(mo.mem.base), f'a_+(u64)({inc})')
        return s + '}'
    # ---- integer lanes ----
    two = m.endswith('2') and not m.startswith('crc32')
    base = m[:-1] if two else m
    if base in ('uaddl', 'saddl', 'usubl', 'ssubl', 'uabdl', 'sabdl', 'uaddw', 'saddw', 'usubw', 'ssubw', 'uabal', 'sabal') and isv(0):
        es = wid(0)[0]; hs = es // 2
        if hs == 0: raise Unsupported(m)
        off = 8 // hs if two else 0
        g = 'VGETS' if base[0] == 's' else 'VGET'
        d, x, y = vr(0), vr(1), vr(2)
        xa = f'{g}({x},{es},i)' if base.endswith('w') else f'{g}({x},{hs},i+{off})'
        ya = f'{g}({y},{hs},i+{off})'
        if base[1:4] == 'add': e = f'(u64){xa}+(u64){ya}'
        elif base[1:4] == 'sub': e = f'(u64){xa}-(u64){ya}'
        else:
            e = f'(u64)({xa}>{ya}?{xa}-{ya}:{ya}-{xa})'
            if base.endswith('al'): e = f'VGET({d},{es},i)+{e}'
        return vgen(d, 16 // es, es, e)
    if m in ('uabd', 'sabd', 'uaba', 'saba', 'uhadd', 'shadd', 'urhadd', 'srhadd', 'uhsub', 'shsub', 'trn1', 'trn2', 'orn') and isv(0) and isv(2):
        es, nb = wid(0); d, x, y = vr(0), vr(1), vr(2)
        g = 'VGETS' if m[0] == 's' else 'VGET'
        xa, ya = f'{g}({x},{es},i)', f'{g}({y},{es},i)'
        if m in ('uabd', 'sabd'): e = f'(u64)({xa}>{ya}?{xa}-{ya}:{ya}-{xa})'
        elif m in ('uaba', 'saba'): e = f'VGET({d},{es},i)+(u64)({xa}>{ya}?{xa}-{ya}:{ya}-{xa})'
        elif m in ('uhadd', 'shadd'): e = f'(u64)(({xa}+{ya})>>1)'
        elif m in ('urhadd', 'srhadd'): e = f'(u64)(({xa}+{ya}+1)>>1)'
        elif m in ('uhsub', 'shsub'): e = f'(u64)(({xa}-{ya})>>1)'
        elif m in ('trn1', 'trn2'): p = 1 if m == 'trn2' else 0; e = f'(i&1)?VGET({y},{es},(i&~1)+{p}):VGET({x},{es},i+{p})'
        else: e = f'{xa}|~{ya}'
        if m in ('uhadd', 'shadd', 'urhadd', 'srhadd', 'uhsub', 'shsub') and es == 8: raise Unsupported(m)
        return vgen(d, nb // es, es, e)
    if base in ('shrn', 'rshrn', 'addhn', 'subhn', 'raddhn', 'rsubhn') and isv(0):
        hs = wid(0)[0]; es = 2 * hs; d, x = vr(0), vr(1); b = 8 * hs
        if base.endswith('shrn'):
            k = ops[2].imm; r = f'+((u128)1<<{k - 1})' if base == 'rshrn' else ''
            v = f'(u64)(((u128)VGET({x},{es},i){r})>>{k})'
        else:
            y = vr(2); op = '+' if 'add' in base else '-'; r = f'+((u64)1<<{b - 1})' if base[0] == 'r' else ''
            v = f'(u64)((VGET({x},{es},i){op}VGET({y},{es},i){r})>>{b})'
        c = 8 // hs; off = 8 if two else 0; keep = f'memcpy(r_,VR[{d}],8);' if two else ''
        return f'{{u8 r_[16]={{0}};{keep}for(int i=0;i<{c};i++){{u64 d_={v};memcpy(r_+{off}+i*{hs},&d_,{hs});}}memcpy(VR[{d}],r_,16);}}'
    if m in ('sli', 'sri') and isv(0):
        es, nb = wid(0); d, x = vr(0), vr(1); k = ops[2].imm
        return vgen(d, nb // es, es, f'{"LSLI" if m == "sli" else "LSRI"}({8 * es},VGET({d},{es},i),VGET({x},{es},i),{k})')
    if (m == 'tbl' and n >= 4 or m == 'tbx' and n >= 3) and isv(0):
        nb = wid(0)[1]; d = vr(0); ix = vr(n - 1)
        tabs = [str(vr(k)) for k in range(1, n - 1)]; k = len(tabs)
        miss = f'VR[{d}][i]' if m == 'tbx' else '0'
        return (f'{{u8 t_[64],r_[16]={{0}};const int tg_[]={{{",".join(tabs)}}};for(int r=0;r<{k};r++)memcpy(t_+16*r,VR[tg_[r]],16);'
                f'for(int i=0;i<{nb};i++){{u8 k_=VR[{ix}][i];r_[i]=k_<{16 * k}?t_[k_]:{miss};}}memcpy(VR[{d}],r_,16);}}')
    if m in ('cmeq', 'cmhi', 'cmhs', 'cmgt', 'cmge', 'cmtst') and isr(0, 'd') and isr(1, 'd') and isr(2, 'd'):
        x, y = f'VD({vr(1)})', f'VD({vr(2)})'
        c = {'cmeq': f'{x}=={y}', 'cmhi': f'{x}>{y}', 'cmhs': f'{x}>={y}', 'cmgt': f'(i64){x}>(i64){y}', 'cmge': f'(i64){x}>=(i64){y}'}.get(m, f'({x}&{y})!=0')
        return f'SETV64({vr(0)},({c})?~0ULL:0);'
    # ---- floating point on lanes ----
    k = {'fadd': 0, 'fsub': 1, 'fmul': 2, 'fdiv': 3, 'fmax': 4, 'fmin': 5, 'fmaxnm': 6, 'fminnm': 7, 'fabd': 8, 'fnmul': 9}.get(m)
    if k is not None:
        if isv(0):
            es, nb = wid(0); d, x, y = vr(0), vr(1), vr(2)
            if m == 'fnmul' or es < 4: raise Unsupported(m)
            yi = str(vi(2)) if vi(2) >= 0 else 'i'
            return vgen(d, nb // es, es, f'LFOP({k},{es},VGET({x},{es},i),VGET({y},{es},{yi}))')
        # (by element: the scalar times a lane of Vm)
        if isr(0, 'sd') and isr(1, 'sd') and isv(2) and vi(2) >= 0 and k in (2, 9):
            d, x, y = vr(0), vr(1), vr(2)
            if isr(0, 'd'): return f'SETV64({d},LFOP({k},8,VD({x}),VGET({y},8,{vi(2)})));'
            return f'SETV32({d},(u32)LFOP({k},4,(u32)VD({x}),VGET({y},4,{vi(2)})));'
        if isr(0, 'sd') and isr(1, 'sd') and isr(2, 'sd') and k >= 4:
            d, x, y = vr(0), vr(1), vr(2)
            return f'SETV64({d},LFOP({k},8,VD({x}),VD({y})));' if isr(0, 'd') else f'SETV32({d},(u32)LFOP({k},4,(u32)VD({x}),(u32)VD({y})));'
        return None
    if m in ('fmla', 'fmls') and isr(0, 'sd') and isv(2) and vi(2) >= 0:
        es = 8 if isr(0, 'd') else 4; d, x, y = vr(0), vr(1), vr(2)
        neg = ('^0x80000000ULL' if es == 4 else '^0x8000000000000000ULL') if m == 'fmls' else ''
        e = f'LFMA({es},VGET({d},{es},0),VGET({x},{es},0){neg},VGET({y},{es},{vi(2)}))'
        return f'SETV64({d},{e});' if es == 8 else f'SETV32({d},(u32){e});'
    if m in ('fmla', 'fmls') and isv(0):
        es, nb = wid(0); d, x, y = vr(0), vr(1), vr(2)
        if es < 4: raise Unsupported(m)
        yi = str(vi(2)) if vi(2) >= 0 else 'i'
        neg = ('^0x80000000ULL' if es == 4 else '^0x8000000000000000ULL') if m == 'fmls' else ''
        return vgen(d, nb // es, es, f'LFMA({es},VGET({d},{es},i),VGET({x},{es},i){neg},VGET({y},{es},{yi}))')
    # FMULX: FMUL but for 0 times infinity, which is 2 (signed); FRECPX: the exponent's complement
    if m == 'fmulx' and (isv(0) or isr(0, 'sd')):
        es, nb = wid(0) if isv(0) else (8, 8) if isr(0, 'd') else (4, 4)
        if es < 4: raise Unsupported(m)
        d, x, y = vr(0), vr(1), vr(2)
        xi = 'i' if isv(0) else '0'; yi = str(vi(2)) if vi(2) >= 0 else 'i' if isv(0) else '0'
        return vgen(d, nb // es, es, f'LFMULX({es},VGET({x},{es},{xi}),VGET({y},{es},{yi}))')
    if m == 'frecpx' and isr(0, 'sd'):
        es = 8 if isr(0, 'd') else 4
        return vgen(vr(0), 1, es, f'LRECPX({es},VGET({vr(1)},{es},0))')
    k = {'frintn': 0, 'frintp': 1, 'frintm': 2, 'frintz': 3, 'frinta': 4, 'frintx': 5, 'frinti': 6}.get(m)
    if k is not None:
        if not isv(0): return None
        es, nb = wid(0)
        if es < 4: raise Unsupported(m)
        return vgen(vr(0), nb // es, es, f'LRINT({k},{es},VGET({vr(1)},{es},i))')
    if m in ('fcvtzs', 'fcvtzu', 'scvtf', 'ucvtf') and isv(0) and n == 2:
        es, nb = wid(0); x = vr(1)
        if es < 4: raise Unsupported(m)
        l = f'VGET({x},{es},i)'
        e = {('fcvtzs', 8): f'FCVTZS64(BF64({l}))', ('fcvtzu', 8): f'FCVTZU64(BF64({l}))',
             ('fcvtzs', 4): f'(u32)FCVTZS32((double)BF32((u32){l}))', ('fcvtzu', 4): f'(u32)FCVTZU32((double)BF32((u32){l}))',
             ('scvtf', 8): f'FB64((double)(i64){l})', ('ucvtf', 8): f'FB64((double){l})',
             ('scvtf', 4): f'FB32((float)(i32){l})', ('ucvtf', 4): f'FB32((float)(u32){l})'}[(m, 8 if es == 8 else 4)]
        return vgen(vr(0), nb // es, es, e)
    # (of halves: FCVTL .4s from .4h, FCVTN .4h from .4s; FCVTXN: a double to a single rounded to odd)
    if base in ('fcvtl', 'fcvtn', 'fcvtxn') and isv(0) and wid(0)[0] != (8 if base == 'fcvtl' else 4):
        d, x = vr(0), vr(1)
        if base == 'fcvtl':
            if wid(0)[0] != 4: raise Unsupported(m)
            return vgen(d, 4, 4, f'FB32(FCVTSH((u16)VGET({x},2,i+{4 if two else 0})))')
        if wid(0)[0] != 2 or base == 'fcvtxn': raise Unsupported(m)
        off, keep = (8, f'memcpy(r_,VR[{d}],8);') if two else (0, '')
        return f'{{u8 r_[16]={{0}};{keep}for(int i=0;i<4;i++){{u16 d_=F2H(BF32((u32)VGET({x},4,i)));memcpy(r_+{off}+2*i,&d_,2);}}memcpy(VR[{d}],r_,16);}}'
    if base == 'fcvtxn':
        d, x = vr(0), vr(1)
        if isr(0, 's') and isr(1, 'd'): return f'SETV32({d},FCVTXN(VD({x})));'
        if not isv(0): raise Unsupported(m)
        off, keep = (8, f'memcpy(r_,VR[{d}],8);') if two else (0, '')
        return f'{{u8 r_[16]={{0}};{keep}for(int i=0;i<2;i++){{u32 d_=FCVTXN(VGET({x},8,i));memcpy(r_+{off}+4*i,&d_,4);}}memcpy(VR[{d}],r_,16);}}'
    if base in ('fcvtl', 'fcvtn') and isv(0):
        d, x = vr(0), vr(1)
        if base == 'fcvtl':
            if wid(0)[0] != 8: raise Unsupported(m)
            return vgen(d, 2, 8, f'FB64(FCVTDS(BF32((u32)VGET({x},4,i+{2 if two else 0}))))')
        if wid(0)[0] != 4: raise Unsupported(m)
        off, keep = (8, f'memcpy(r_,VR[{d}],8);') if two else (0, '')
        return f'{{u8 r_[16]={{0}};{keep}for(int i=0;i<2;i++){{u32 d_=FB32(FCVTSD(BF64(VGET({x},8,i))));memcpy(r_+{off}+4*i,&d_,4);}}memcpy(VR[{d}],r_,16);}}'
    if m in ('fcmeq', 'fcmge', 'fcmgt', 'fcmle', 'fcmlt', 'facge', 'facgt') and (isv(0) or isr(0, 'sd')):
        es, nb = wid(0) if isv(0) else (8, 8) if isr(0, 'd') else (4, 4); x = vr(1)
        if es < 4: raise Unsupported(m)
        k = {'fcmeq': 0, 'fcmge': 1, 'fcmgt': 2, 'fcmle': 3, 'fcmlt': 4, 'facge': 5, 'facgt': 6}[m]
        v2 = isv(2) or isr(2, 'sd')
        if v2: y = f'VGET({vr(2)},{es},i)'
        elif ops[2].type in (A.ARM64_OP_FP, A.ARM64_OP_IMM): y = '0'
        else: raise Unsupported(m)
        if (k in (3, 4) and v2) or (k >= 5 and not v2): raise Unsupported(m)
        return vgen(vr(0), nb // es, es, f'LFCM({k},{es},VGET({x},{es},i),{y})')
    # ---- scalar floating point ----
    if m in ('fccmp', 'fccmpe') and isr(0, 'sd'):
        f = 'FD' if isr(0, 'd') else 'FS'
        return f'if({CC.get(ins.cc)})FCMP({f}({vr(0)}),{f}({vr(1)}));else NZCVI({ops[2].imm});'
    k = {'fcvtns': 0, 'fcvtnu': 0, 'fcvtps': 1, 'fcvtpu': 1, 'fcvtms': 2, 'fcvtmu': 2, 'fcvtas': 4, 'fcvtau': 4}.get(m)
    if k is not None:
        if not (isr(0, 'wx') and isr(1, 'sd')) or n != 2: return simd2(ins, m, ops, a)
        x = f'FD({vr(1)})' if isr(1, 'd') else f'(double)FS({vr(1)})'
        return SETR(o.rn(0), f'FCVTI({k},{x},{64 if isr(0, "x") else 32},{int(m.endswith("s"))})')
    # (FMOV between X29 or X30, which Capstone names fp and lr, and a double)
    if m == 'fmov' and n == 2 and ops[1].type == A.ARM64_OP_REG:
        d, s = o.rn(0), o.rn(1)
        if d in ('fp', 'lr') and isr(1, 'd'): return SETR(d, f'VD({vr(1)})')
        if s in ('fp', 'lr') and isr(0, 'd'): return f'SETV64({vr(0)},{R(s)});'
    # ---- NZCV ----
    if m == 'mrs' and ins.op_str.endswith('nzcv'): return SETR(o.rn(0), '((u64)N<<31|(u64)Z<<30|(u64)C<<29|(u64)V<<28)')
    if m == 'msr' and ins.op_str.startswith('nzcv'): return f'NZCVI((u32)(({R(o.rn(1) if n > 1 else o.rn(0))})>>28)&15);'
    return simd2(ins, m, ops, a)


# ---- crypto (AES, PMULL, SHA-1, SHA-256, SHA-512, SHA-3, SM3, SM4), saturating and rounding integer lanes, pairwise
# and across-lane forms, estimates ----
def simd2(ins, m, ops, a):
    o = Ops(ins, ops); n = o.n; isv, vr, vi, wid, sca, shape, imm = o.isv, o.vr, o.vi, o.wid, o.sca, o.shape, o.imm
    two = m.endswith('2') and not m.startswith('sha')
    base = m[:-1] if two else m
    s = None
    if m == 'udf': s = f'trap(0x{a:x}ULL,"udf");'
    elif m in ('aese', 'aesd'): s = f'AESED({vr(0)},{vr(1)},{int(m == "aesd")});'
    elif m in ('aesmc', 'aesimc'): s = f'AESMIX({vr(0)},{vr(1)},{int(m == "aesimc")});'
    elif m in ('sha1c', 'sha1p', 'sha1m'): s = f'SHA1HASH({vr(0)},{vr(1)},{vr(2)},{"cpm".index(m[4])});'
    elif m == 'sha1h': s = f'{{u32 t_;memcpy(&t_,VR[{vr(1)}],4);SETV32({vr(0)},ROL32(t_,30));}}'
    elif m == 'sha1su0': s = f'SHA1SU0({vr(0)},{vr(1)},{vr(2)});'
    elif m == 'sha1su1': s = f'SHA1SU1({vr(0)},{vr(1)});'
    elif m in ('sha256h', 'sha256h2'): s = f'SHA256HASH({vr(0)},{vr(1)},{vr(2)},{int(m == "sha256h")});'
    elif m == 'sha256su0': s = f'SHA256SU0({vr(0)},{vr(1)});'
    elif m == 'sha256su1': s = f'SHA256SU1({vr(0)},{vr(1)},{vr(2)});'
    elif m == 'sha512h': s = f'SHA512H({vr(0)},{vr(1)},{vr(2)});'
    elif m == 'sha512h2': s = f'SHA512H2({vr(0)},{vr(1)},{vr(2)});'
    elif m == 'sha512su0': s = f'SHA512SU0({vr(0)},{vr(1)});'
    elif m == 'sha512su1': s = f'SHA512SU1({vr(0)},{vr(1)},{vr(2)});'
    elif m == 'sm3ss1': s = f'SM3SS1({vr(0)},{vr(1)},{vr(2)},{vr(3)});'
    elif m in ('sm3tt1a', 'sm3tt1b', 'sm3tt2a', 'sm3tt2b'):
        s = f'SM3TT({vr(0)},{vr(1)},{vr(2)},{vi(2)},{int(m.startswith("sm3tt2"))},{int(m.endswith("b"))});'
    elif m == 'sm3partw1': s = f'SM3PARTW1({vr(0)},{vr(1)},{vr(2)});'
    elif m == 'sm3partw2': s = f'SM3PARTW2({vr(0)},{vr(1)},{vr(2)});'
    elif m == 'sm4e': s = f'SM4R({vr(0)},{vr(1)},0,0);'
    elif m == 'sm4ekey': s = f'SM4R({vr(0)},{vr(1)},{vr(2)},1);'
    elif m == 'eor3': s = vgen(vr(0), 16, 1, f'VGET({vr(1)},1,i)^VGET({vr(2)},1,i)^VGET({vr(3)},1,i)')
    elif m == 'bcax': s = vgen(vr(0), 16, 1, f'VGET({vr(1)},1,i)^(VGET({vr(2)},1,i)&~VGET({vr(3)},1,i))')
    elif m == 'rax1': s = vgen(vr(0), 2, 8, f'VGET({vr(1)},8,i)^ROR64(VGET({vr(2)},8,i),63)')
    elif m == 'xar': s = vgen(vr(0), 2, 8, f'ROR64(VGET({vr(1)},8,i)^VGET({vr(2)},8,i),{imm(3)})')
    elif m in ('pmull', 'pmull2') and isv(0):
        off = 1 if two else 0; d, x, y = vr(0), vr(1), vr(2)
        if '.1q' in ins.op_str: s = f'{{u128 p_=CLMUL(VGET({x},8,{off}),VGET({y},8,{off}),64);memcpy(VR[{d}],&p_,16);}}'
        elif wid(0)[0] == 2: s = vgen(d, 8, 2, f'(u64)CLMUL(VGET({x},1,i+{8 * off}),VGET({y},1,i+{8 * off}),8)')
        else: raise Unsupported(m)
    elif m == 'pmul' and isv(0): s = vgen(vr(0), wid(0)[1], 1, f'(u64)CLMUL(VGET({vr(1)},1,i),VGET({vr(2)},1,i),8)')
    elif m == 'rbit' and isv(0): s = vgen(vr(0), wid(0)[1], 1, f'(u64)(RBIT32((u32)VGET({vr(1)},1,i))>>24)')
    elif m == 'smov':
        o1 = ops[1]
        if o1.vas in VAS: es = VAS[o1.vas][0]
        else:
            c = find_lane(ins.op_str)
            if c is None: raise Unsupported(m)
            es = {'b': 1, 'h': 2}.get(c, 4)
        s = SETR(o.rn(0), f'(u64)VGETS({vr(1)},{es},{o1.vector_index})')
    elif m == 'xtn2':
        es = wid(0)[0]; x = vr(1); d = vr(0)
        s = f'{{u8 r_[16];memcpy(r_,VR[{d}],8);for(int i=0;i<{8 // es};i++){{u64 t_=VGET({x},{2 * es},i);memcpy(r_+8+i*{es},&t_,{es});}}memcpy(VR[{d}],r_,16);}}'
    if s is not None: return s
    # ---- saturating and rounding integer lanes; a scalar (b h s d) is lane 0 of one, the rest of the register zero ----
    out = lambda d, es, nb, e: vgen(d, nb // es, es, e)
    if (m in ('sqadd', 'sqsub', 'uqadd', 'uqsub', 'sshl', 'srshl', 'urshl', 'sqshl', 'uqshl', 'sqrshl', 'uqrshl', 'sqdmulh', 'sqrdmulh', 'sqrdmlah', 'sqrdmlsh')
            and n == 3 and (isv(2) or sca(2) is not None) and not (m in ('uqadd', 'uqsub') and (isv(0) or sca(0) is not None))) \
            or (m == 'ushl' and sca(0) == 8):  # (USHL: the scalar form; one() has the vector one)
        es, nb = shape(0); d, x, y = vr(0), vr(1), vr(2)
        yi = str(vi(2)) if vi(2) >= 0 else 'i'
        xa, ya = f'VGET({x},{es},i)', f'VGET({y},{es},{yi})'
        sg = int(not m.startswith('u'))
        if m == 'sqadd': e = f'SSAT(LEXT({xa},{es},1)+LEXT({ya},{es},1),{es})'
        elif m == 'sqsub': e = f'SSAT(LEXT({xa},{es},1)-LEXT({ya},{es},1),{es})'
        elif m in ('sqdmulh', 'sqrdmulh'): e = f'LQDMULH({es},{int(m == "sqrdmulh")},0,0,{xa},{ya})'
        elif m in ('sqrdmlah', 'sqrdmlsh'): e = f'LQDMULH({es},1,{1 if m == "sqrdmlah" else -1},VGET({d},{es},i),{xa},{ya})'
        else:
            rnd = int('rshl' in m); sat = 1 if m.startswith('sq') else 2 if m.startswith('uq') else 0
            e = f'LSHL({es},{es},{sg},{rnd},{sat},{xa},(i8)VGET({y},{es},i))'
        if m in ('sqdmulh', 'sqrdmulh', 'sqrdmlah', 'sqrdmlsh') and es not in (2, 4): raise Unsupported(m)
        return out(d, es, nb, e)
    if m in ('srshr', 'urshr', 'srsra', 'ursra', 'sqshl', 'uqshl', 'sqshlu') and n == 3 and ops[2].type == A.ARM64_OP_IMM:
        es, nb = shape(0); d, x = vr(0), vr(1); k = imm(2)
        sg = int(m[0] == 's')
        if m in ('srshr', 'urshr'): e = f'LSHL({es},{es},{sg},1,0,VGET({x},{es},i),{-k})'
        elif m in ('srsra', 'ursra'): e = f'VGET({d},{es},i)+LSHL({es},{es},{sg},1,0,VGET({x},{es},i),{-k})'
        else: e = f'LSHL({es},{es},{sg},0,{1 if m == "sqshl" else 2},VGET({x},{es},i),{k})'
        return out(d, es, nb, e)
    # narrowing: (SQ|UQ)(R)SHR(U)N(2), SQXTN(2), SQXTUN(2), UQXTN(2): lanes of the source's es/2
    if base in ('sqshrn', 'sqrshrn', 'sqshrun', 'sqrshrun', 'uqshrn', 'uqrshrn', 'sqxtn', 'sqxtun', 'uqxtn'):
        hs = shape(0)[0]; es = 2 * hs; d, x = vr(0), vr(1)
        sg = int(base[0] == 's'); sat = 2 if base.startswith('uq') or base.endswith('un') else 1
        k = imm(2) if 'shr' in base else 0
        v = f'LSHL({es},{hs},{sg},{int("rshr" in base)},{sat},VGET({x},{es},i),{-k})'
        if sca(0) is not None: return f'{{u64 i=0;SETV64({d},({v})&0x{(1 << (8 * hs)) - 1:x});}}'
        c = 8 // hs; off = 8 if two else 0; keep = f'memcpy(r_,VR[{d}],8);' if two else ''
        return f'{{u8 r_[16]={{0}};{keep}for(int i=0;i<{c};i++){{u64 d_={v};memcpy(r_+{off}+i*{hs},&d_,{hs});}}memcpy(VR[{d}],r_,16);}}'
    # saturating doubling widening multiplies: SQDMULL, SQDMLAL, SQDMLSL (2: the upper halves; by element; scalar). The
    # product saturates, then the sum
    if base in ('sqdmull', 'sqdmlal', 'sqdmlsl'):
        es, nb = shape(0); hs = es // 2
        if hs not in (2, 4): raise Unsupported(m)
        d, x, y = vr(0), vr(1), vr(2); off = 8 // hs if two else 0
        yi = str(vi(2)) if vi(2) >= 0 else f'i+{off}'
        p = f'SSAT(2*LEXT(VGET({x},{hs},i+{off}),{hs},1)*LEXT(VGET({y},{hs},{yi}),{hs},1),{es})'
        if base == 'sqdmull': e = p
        else: e = f'SSAT(LEXT(VGET({d},{es},i),{es},1){"+" if base == "sqdmlal" else "-"}LEXT({p},{es},1),{es})'
        return out(d, es, nb, e)
    if m in ('usqadd', 'suqadd', 'sqneg', 'sqabs') and n == 2:
        es, nb = shape(0); d, x = vr(0), vr(1)
        dv, xs, xu = f'VGET({d},{es},i)', f'LEXT(VGET({x},{es},i),{es},1)', f'LEXT(VGET({x},{es},i),{es},0)'
        e = {'usqadd': f'USAT(LEXT({dv},{es},0)+{xs},{es})', 'suqadd': f'SSAT(LEXT({dv},{es},1)+{xu},{es})',
             'sqneg': f'SSAT(-{xs},{es})'}.get(m, f'SSAT({xs}<0?-{xs}:{xs},{es})')
        return out(d, es, nb, e)
    # widening multiplies: SMLSL, UMLSL (SMULL, SMLAL in one()); by element too
    if base in ('smlsl', 'umlsl') and isv(0):
        es = wid(0)[0]; hs = es // 2; off = 8 // hs if two else 0; d, x, y = vr(0), vr(1), vr(2)
        g = 'VGETS' if base[0] == 's' else 'VGET'
        yi = str(vi(2)) if vi(2) >= 0 else f'i+{off}'
        return vgen(d, 16 // es, es, f'VGET({d},{es},i)-(u64)({g}({x},{hs},i+{off})*{g}({y},{hs},{yi}))')
    # pairwise and across lanes
    if m in ('uaddlp', 'saddlp', 'uadalp', 'sadalp'):
        es, nb = wid(0); hs = es // 2; d, x = vr(0), vr(1); g = 'VGETS' if m[0] == 's' else 'VGET'
        acc = f'VGET({d},{es},i)+' if 'dal' in m else ''
        return vgen(d, nb // es, es, f'{acc}(u64)({g}({x},{hs},2*i)+{g}({x},{hs},2*i+1))')
    if m in ('uaddlv', 'saddlv'):
        es, nb = wid(1); x = vr(1); g = 'VGETS' if m[0] == 's' else 'VGET'
        return f'{{u64 s_=0;for(int i=0;i<{nb // es};i++)s_+=(u64){g}({x},{es},i);SETV64({vr(0)},s_&0x{(1 << (16 * es)) - 1:x});}}'
    k = {'faddp': 0, 'fmaxp': 4, 'fmaxv': 4, 'fminp': 5, 'fminv': 5, 'fmaxnmp': 6, 'fmaxnmv': 6, 'fminnmp': 7, 'fminnmv': 7}.get(m)
    if k is not None:
        if m.endswith('v'):
            es, nb = wid(1)
            if es != 4 or nb != 16: raise Unsupported(m)
            x = vr(1)
            return f'SETV32({vr(0)},(u32)LFOP({k},4,LFOP({k},4,VGET({x},4,0),VGET({x},4,1)),LFOP({k},4,VGET({x},4,2),VGET({x},4,3))));'
        if not isv(0):  # (scalar: the pair of Vn's two lanes)
            es = sca(0)
            if es is None: raise Unsupported(m)
            x = vr(1)
            if es < 4: raise Unsupported(m)
            return f'SETV64({vr(0)},LFOP({k},{es},VGET({x},{es},0),VGET({x},{es},1)));'
        es, nb = wid(0); c = nb // es; x, y = vr(1), vr(2)
        if es < 4: raise Unsupported(m)
        return (f'{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{int s_=i<{c // 2}?{x}:{y},j_=2*(i%{c // 2});u64 d_=LFOP({k},{es},VGET(s_,{es},j_),VGET(s_,{es},j_+1));'
                f'memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{vr(0)}],r_,16);}}')
    # floating-point lanes: square root, estimates and their steps, conversions with a rounding or fixed point
    if m in ('fsqrt', 'frecpe', 'frsqrte', 'frecps', 'frsqrts') and (isv(0) or m != 'fsqrt' and (sca(0) or 0) >= 4):
        es, nb = shape(0); d = vr(0); x = vr(1)
        if es < 4: raise Unsupported(m)
        l = f'VGET({x},{es},i)'
        if m == 'fsqrt':
            e = (f'FB32(FOP1S(__builtin_sqrtf(BF32((u32){l})),BF32((u32){l})))' if es == 4
                 else f'FB64(FOP1D(__builtin_sqrt(BF64({l})),BF64({l})))')
        elif m in ('frecpe', 'frsqrte'): e = f'LRECPE({es},{int(m == "frsqrte")},{l})'
        else: e = f'LRSTEP({es},{int(m == "frsqrts")},{l},VGET({vr(2)},{es},i))'
        return out(d, es, nb, e)
    k = {'fcvtns': 0, 'fcvtnu': 0, 'fcvtps': 1, 'fcvtpu': 1, 'fcvtms': 2, 'fcvtmu': 2, 'fcvtzs': 3, 'fcvtzu': 3, 'fcvtas': 4, 'fcvtau': 4}.get(m)
    if k is not None:
        if not isv(0) and not ((sca(0) or 0) >= 4 and sca(1) == sca(0) and k != 3): return None  # (scalar: S or D to the same; FCVTZ* are one()'s)
        es, nb = shape(0)
        if es < 4: raise Unsupported(m)
        x = vr(1)
        fb = imm(2) if n > 2 else 0; sc = f'*{p2(fb)}' if fb > 0 else ''
        v = f'((double)BF32((u32)VGET({x},4,i)){sc})' if es == 4 else f'(BF64(VGET({x},8,i)){sc})'
        return out(vr(0), es, nb, f'FCVTI({k},{v},{8 * es},{int(m.endswith("s"))})')
    if m in ('scvtf', 'ucvtf') and isv(0) and n == 3:
        es, nb = wid(0)
        if es < 4: raise Unsupported(m)
        x = vr(1); p = p2(imm(2)); l = f'VGET({x},{es},i)'
        e = {('scvtf', 8): f'FB64((double)(i64){l}/{p})', ('ucvtf', 8): f'FB64((double){l}/{p})',
             ('scvtf', 4): f'FB32((float)((double)(i32){l}/{p}))', ('ucvtf', 4): f'FB32((float)((double)(u32){l}/{p}))'}[(m, 8 if es == 8 else 4)]
        return out(vr(0), es, nb, e)
    # FEAT_FCMA: FCMLA (by element too), FCADD, on pairs of lanes
    if m in ('fcmla', 'fcadd') and isv(0):
        es, nb = wid(0); d, x, y = vr(0), vr(1), vr(2); p = nb // es // 2
        rot = int(imm(n - 1) / 90)
        m0, m1 = (f'{2 * vi(2)}', f'{2 * vi(2) + 1}') if vi(2) >= 0 else ('2*e', '2*e+1')
        if m == 'fcmla':
            call = f'LFCMLA({es},{rot},VGET({d},{es},2*e),VGET({d},{es},2*e+1),VGET({x},{es},2*e),VGET({x},{es},2*e+1),VGET({y},{es},{m0}),VGET({y},{es},{m1}),&a_,&b_)'
        else:
            call = f'LFCADD({es},{rot},VGET({x},{es},2*e),VGET({x},{es},2*e+1),VGET({y},{es},{m0}),VGET({y},{es},{m1}),&a_,&b_)'
        return (f'{{u8 r_[16]={{0}};for(int e=0;e<{p};e++){{u64 a_,b_;{call};memcpy(r_+2*e*{es},&a_,{es});memcpy(r_+(2*e+1)*{es},&b_,{es});}}'
                f'memcpy(VR[{d}],r_,16);}}')
    # FEAT_FHM: FMLAL, FMLSL (2: the upper halves), by element too
    if base in ('fmlal', 'fmlsl') and isv(0):
        nb = wid(0)[1]; c = nb // 4; d, x, y = vr(0), vr(1), vr(2); off = c if two else 0
        neg = '^0x8000' if base == 'fmlsl' else ''
        mi = str(vi(2)) if vi(2) >= 0 else f'i+{off}'
        return vgen(d, c, 4, f'LFMLAL(VGET({d},4,i),VGET({x},2,i+{off}){neg},VGET({y},2,{mi}))')
    # FEAT_FRINTTS: FRINT32Z, FRINT32X, FRINT64Z, FRINT64X
    if m in ('frint32z', 'frint32x', 'frint64z', 'frint64x'):
        es, nb = shape(0)
        if es < 4: raise Unsupported(m)
        return out(vr(0), es, nb, f'LRINTN({es},{3 if m.endswith("z") else 0},{m[5:7]},VGET({vr(1)},{es},i))')
    # I8MM: USDOT, SUDOT (by element), SMMLA, UMMLA, USMMLA
    if m in ('usdot', 'sudot') and isv(0):
        nb = wid(0)[1]; d, x, y = vr(0), vr(1), vr(2)
        tx, ty = ('u8', 'i8') if m == 'usdot' else ('i8', 'u8')
        yoff = f'{4 * vi(2)}' if vi(2) >= 0 else '4*i'
        return (f'{{u8 r_[16]={{0}};for(int i=0;i<{nb // 4};i++){{u32 s_;memcpy(&s_,VR[{d}]+4*i,4);for(int k=0;k<4;k++)'
                f's_+=(u32)((i32)({tx})VR[{x}][4*i+k]*(i32)({ty})VR[{y}][{yoff}+k]);memcpy(r_+4*i,&s_,4);}}memcpy(VR[{d}],r_,16);}}')
    if m in ('smmla', 'ummla', 'usmmla'):
        d, x, y = vr(0), vr(1), vr(2)
        tx, ty = {'smmla': ('i8', 'i8'), 'ummla': ('u8', 'u8')}.get(m, ('u8', 'i8'))
        return (f'{{u8 r_[16];memcpy(r_,VR[{d}],16);for(int i=0;i<2;i++)for(int j=0;j<2;j++){{u32 s_;memcpy(&s_,r_+4*(2*i+j),4);'
                f'for(int k=0;k<8;k++)s_+=(u32)((i32)({tx})VR[{x}][8*i+k]*(i32)({ty})VR[{y}][8*j+k]);memcpy(r_+4*(2*i+j),&s_,4);}}memcpy(VR[{d}],r_,16);}}')
    return None


# ---- half precision: FEAT_FP16's scalar forms, and FCVT, FMOV to and from a half (the helpers: a2c-rt.h). None when
# the instruction is not one of them.
def half(ins, m, ops, a):
    o = Ops(ins, ops); isr, vr = o.isr, o.vr
    h0, h1 = isr(0, 'h'), isr(1, 'h')
    if not (h0 or h1) or not (m.startswith('f') or m in ('scvtf', 'ucvtf')): return None

    def fbits():
        if o.n > 2 and ops[2].type == A.ARM64_OP_IMM:
            f = ops[2].imm
            if not 1 <= f <= 64: raise Unsupported(m)
            return f
        return 0
    cc = CC.get(ins.cc)
    if m == 'fmov' and h0 and ops[1].type == A.ARM64_OP_FP: return f'SETH({vr(0)},0x{half_bits(ops[1].fp):x});'
    if m == 'fmov' and h0 and h1: return f'SETH({vr(0)},HB({vr(1)}));'
    if m == 'fmov' and h0 and isr(1, 'wx'): return f'SETH({vr(0)},(u16){R(o.rn(1))});'
    if m == 'fmov' and h1 and isr(0, 'wx'): return SETR(o.rn(0), f'HB({vr(1)})')
    if m in ('fadd', 'fsub', 'fmul', 'fdiv') and h0 and h1 and isr(2, 'h'):
        op = {'fadd': '+', 'fsub': '-', 'fmul': '*', 'fdiv': '/'}[m]
        return f'{{u16 a_=HB({vr(1)}),b_=HB({vr(2)});SETH({vr(0)},HOP2(H2F(a_){op}H2F(b_),a_,b_));}}'
    # (FNMUL and FABD: FPNeg and FPAbs of the product and the difference, a NaN's sign too)
    if m in ('fnmul', 'fabd') and h0 and h1 and isr(2, 'h'):
        op, f = ('*', '^0x8000') if m == 'fnmul' else ('-', '&0x7fff')
        return f'{{u16 a_=HB({vr(1)}),b_=HB({vr(2)});SETH({vr(0)},HOP2(H2F(a_){op}H2F(b_),a_,b_){f});}}'
    if m in ('fmax', 'fmin', 'fmaxnm', 'fminnm') and h0 and h1 and isr(2, 'h'):
        k = {'fmax': 4, 'fmin': 5, 'fmaxnm': 6, 'fminnm': 7}[m]
        return f'SETH({vr(0)},(u16)FMM({k},2,HB({vr(1)}),HB({vr(2)})));'
    if m in ('fccmp', 'fccmpe') and h0 and h1: return f'if({cc})FCMP(H2D(HB({vr(0)})),H2D(HB({vr(1)})));else NZCVI({ops[2].imm});'
    if m in ('fcvtns', 'fcvtnu', 'fcvtps', 'fcvtpu', 'fcvtms', 'fcvtmu', 'fcvtas', 'fcvtau') and h1 and isr(0, 'wx') and o.n == 2:
        k = {'fcvtn': 0, 'fcvtp': 1, 'fcvtm': 2}.get(m[:5], 4)
        return SETR(o.rn(0), f'FCVTI({k},H2D(HB({vr(1)})),{64 if isr(0, "x") else 32},{int(m.endswith("s"))})')
    if m == 'fabs' and h0 and h1: return f'SETH({vr(0)},HB({vr(1)})&0x7fff);'
    if m == 'fneg' and h0 and h1: return f'SETH({vr(0)},HB({vr(1)})^0x8000);'
    if m in ('fsqrt', 'frintm', 'frintp', 'frintz', 'frinta', 'frintn', 'frintx', 'frinti') and h0 and h1:
        f = {'fsqrt': 'sqrt', 'frintm': 'floor', 'frintp': 'ceil', 'frintz': 'trunc', 'frinta': 'round', 'frintn': 'roundeven', 'frintx': 'rint'}.get(m, 'nearbyint')
        return f'{{u16 a_=HB({vr(1)});SETH({vr(0)},HOP1(__builtin_{f}f(H2F(a_)),a_));}}'
    if m in ('fcmp', 'fcmpe') and h0:
        if ops[1].type == A.ARM64_OP_FP: b = '0.0'
        elif h1: b = f'H2D(HB({vr(1)}))'
        else: raise Unsupported(m)
        return f'FCMP(H2D(HB({vr(0)})),{b});'
    if m == 'fcsel' and h0 and h1: return f'SETH({vr(0)},{cc}?HB({vr(1)}):HB({vr(2)}));'
    # (FPMulAdd(addend, op1, op2) with the operands negated, as for single and double)
    if m in ('fmadd', 'fmsub', 'fnmadd', 'fnmsub') and h0:
        na, nn = {'fmadd': ('', ''), 'fmsub': ('', '^0x8000'), 'fnmadd': ('^0x8000', '^0x8000')}.get(m, ('^0x8000', ''))
        return f'SETH({vr(0)},HFMA(HB({vr(3)}){na},HB({vr(1)}){nn},HB({vr(2)})));'
    if m == 'fcvt' and h1 and isr(0, 's'): return f'SETS({vr(0)},FCVTSH(HB({vr(1)})));'
    if m == 'fcvt' and h1 and isr(0, 'd'): return f'SETD({vr(0)},FCVTDH(HB({vr(1)})));'
    if m == 'fcvt' and h0 and isr(1, 's'): return f'SETH({vr(0)},F2H(FS({vr(1)})));'
    if m == 'fcvt' and h0 and isr(1, 'd'): return f'SETH({vr(0)},D2H(FD({vr(1)})));'
    if m in ('fcvtzs', 'fcvtzu') and h1 and isr(0, 'wx'):
        fb = fbits(); x = f'(H2D(HB({vr(1)}))*{p2(fb)})' if fb > 0 else f'H2D(HB({vr(1)}))'
        return SETR(o.rn(0), f'FCVTZ{"U" if m == "fcvtzu" else "S"}{64 if isr(0, "x") else 32}({x})')
    if m in ('scvtf', 'ucvtf') and h0 and isr(1, 'wx'):
        r = R(o.rn(1)); fb = fbits()
        if m == 'ucvtf': neg, mag = '0', f'(u64){r}'
        else:
            t = 'i64' if isr(1, 'x') else 'i32'
            neg, mag = f'(({t}){r}<0)', f'(({t}){r}<0?0-(u64)({t}){r}:(u64)({t}){r})'
        return f'SETH({vr(0)},HRND({neg},{mag},{-fb}));'
    raise Unsupported(m)


# ---- FEAT_FP16's AdvSIMD forms: lanes of .4h and .8h, and the scalar forms of a half only AdvSIMD has (FMULX, the
# compares, the estimates, a conversion between a half and a 16-bit integer, by element) ----
def fp16v(ins, m, ops, a):
    o = Ops(ins, ops); n = o.n; reg, vr, vi = o.rc, o.vr, o.vi
    vh = lambda k: reg(k) == 'v' and ops[k].vas in VAS and VAS[ops[k].vas][0] == 2
    byel = n > 2 and vi(2) >= 0
    scalar_only = (m in ('fmulx', 'fcmeq', 'fcmge', 'fcmgt', 'fcmle', 'fcmlt', 'facge', 'facgt', 'frecps', 'frsqrts', 'frecpe', 'frsqrte', 'frecpx')
                   or (m.startswith('fcvt') and reg(1) == 'h') or (m in ('scvtf', 'ucvtf') and reg(1) == 'h')
                   or (m in ('fmul', 'fmla', 'fmls') and byel))
    if vh(0): d, c = vr(0), VAS[ops[0].vas][1] // 2
    elif reg(0) == 'h' and (scalar_only or (n == 2 and (vh(1) or ops[1].vas == A.ARM64_VAS_2H))): d, c = vr(0), 1
    else: return None
    if not m.startswith('f') and m not in ('scvtf', 'ucvtf'): return None
    src = lambda k: f'VGET({vr(k)},2,{vi(k) if vi(k) >= 0 else "i"})'
    imm = lambda k: ops[k].imm if k < n and ops[k].type == A.ARM64_OP_IMM else None
    lop = {'fadd': 0, 'fsub': 1, 'fmul': 2, 'fdiv': 3, 'fmax': 4, 'fmin': 5, 'fmaxnm': 6, 'fminnm': 7, 'fabd': 8, 'fmulx': 10}.get(m)
    red = {'faddp': 0, 'fmaxp': 4, 'fmaxv': 4, 'fminp': 5, 'fminv': 5, 'fmaxnmp': 6, 'fmaxnmv': 6, 'fminnmp': 7, 'fminnmv': 7}.get(m)
    # across lanes (FMAXV and the rest: a pairwise tree), a pair of a .2h, and the pairwise vector forms
    if red is not None:
        if c == 1:
            x = vr(1); l = 2 if ops[1].vas == A.ARM64_VAS_2H else VAS[ops[1].vas][1] // 2

            def tree(lo, w):
                return f'VGET({x},2,{lo})' if w == 1 else f'HLOP({red},{tree(lo, w // 2)},{tree(lo + w // 2, w // 2)})'
            return vgen(d, 1, 2, tree(0, l))
        x, y = vr(1), vr(2)
        return (f'{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{int s_=i<{c // 2}?{x}:{y},j_=2*(i%{c // 2});u64 d_=HLOP({red},VGET(s_,2,j_),VGET(s_,2,j_+1));'
                f'memcpy(r_+i*2,&d_,2);}}memcpy(VR[{d}],r_,16);}}')
    if m == 'fmov' and n == 2 and ops[1].type == A.ARM64_OP_FP: return vgen(d, c, 2, f'0x{half_bits(ops[1].fp):x}')
    a1 = src(1)
    if lop is not None and n == 3: e = f'HLOP({lop},{a1},{src(2)})'
    elif m in ('fmla', 'fmls'): e = f'HFMA((u16)VGET({d},2,i),(u16){a1}{"^0x8000" if m == "fmls" else ""},(u16){src(2)})'
    elif m in ('fcmeq', 'fcmge', 'fcmgt', 'fcmle', 'fcmlt', 'facge', 'facgt'):
        k = {'fcmeq': 0, 'fcmge': 1, 'fcmgt': 2, 'fcmle': 3, 'fcmlt': 4, 'facge': 5, 'facgt': 6}[m]
        b = '0' if n > 2 and ops[2].type in (A.ARM64_OP_FP, A.ARM64_OP_IMM) else src(2)
        e = f'LFCM({k},2,{a1},{b})'
    elif m == 'fsqrt': e = f'HOP1(__builtin_sqrtf(H2F((u16){a1})),(u16){a1})'
    elif m in ('frintn', 'frintp', 'frintm', 'frintz', 'frinta', 'frintx', 'frinti'): e = f'LRINT({"npmzaxi".index(m[5])},2,{a1})'
    elif m in ('frecpe', 'frsqrte'): e = f'LRECPE(2,{int(m == "frsqrte")},{a1})'
    elif m in ('frecps', 'frsqrts'): e = f'LRSTEP(2,{int(m == "frsqrts")},{a1},{src(2)})'
    elif m == 'frecpx': e = f'HRECPX({a1})'
    elif m.startswith('fcvt') and len(m) == 6 and m[4] in 'npmza' and m[5] in 'su':
        fb = imm(2) or 0
        if not 0 <= fb <= 16: raise Unsupported(m)
        e = f'FCVTI({"npmza".index(m[4])},H2D((u16){a1})*{p2(fb)},16,{int(m.endswith("s"))})'
    elif m in ('scvtf', 'ucvtf'):
        fb = imm(2) or 0
        if not 0 <= fb <= 16: raise Unsupported(m)
        e = (f'HRND((i16){a1}<0,(u64)((i16){a1}<0?-(i32)(i16){a1}:(i32)(i16){a1}),{-fb})' if m == 'scvtf'
             else f'HRND(0,(u64)(u16){a1},{-fb})')
    else: return None
    return vgen(d, c, 2, e)


# ---- MTE as on a CPU whose tag access is off (SCTLR_EL1.ATA0 0, as a Linux process has until it asks for MTE; the
# counterpart of pointer authentication with its keys off): a tag reads and is generated as 0 (IRG, ADDG, SUBG, LDG), a
# tag store does nothing (STG, ST2G, STGP's tag, DC GVA), the zeroing stores still zero their 16 or 32 bytes (STZG,
# STZ2G, DC GZVA); SUBP, SUBPS and GMI on the addresses' 56 bits and their tags ----
TAGLESS = '0xf0ffffffffffffffULL'


def mte(ins, m, ops):
    rn = lambda k: ins.reg_name(ops[k].reg)
    sx56 = lambda e: f'((u64)((i64)(({e})<<8)>>8))'
    if m == 'irg': return SETR(rn(0), f'({R(rn(1))}&{TAGLESS})')
    if m in ('addg', 'subg'): return SETR(rn(0), f'(({R(rn(1))}{"+" if m == "addg" else "-"}(u64){ops[2].imm})&{TAGLESS})')
    if m == 'gmi': return SETR(rn(0), f'({R(rn(2))}|(1ULL<<(({R(rn(1))}>>56)&15)))')
    if m == 'subp': return SETR(rn(0), f'({sx56(R(rn(1)))}-{sx56(R(rn(2)))})')
    if m in ('subps', 'cmpp'):
        d, x, y = ('xzr', rn(0), rn(1)) if m == 'cmpp' else (rn(0), rn(1), rn(2))
        return SETR(d, f'ADDC64({sx56(R(x))},~{sx56(R(y))},1)')
    if m == 'ldg': return SETR(rn(0), f'({R(rn(0))}&{TAGLESS})')
    if m in ('stg', 'stzg', 'st2g', 'stz2g'):
        mo = ops[1]
        if mo.type != A.ARM64_OP_MEM: raise Unsupported(m)
        b = R(ins.reg_name(mo.mem.base)); post = len(ops) > 2
        z = ''.join(f'ST(u64,a_+{8 * k},0ULL);' for k in range(4 if '2' in m else 2)) if m.startswith('stz') else ''
        wb = f'{b}=a_+(u64){ops[2].imm}LL;' if post else f'{b}=a_;' if ins.writeback else ''
        return f'{{u64 a_={b if post else f"({b}+(u64){mo.mem.disp}LL)"};{z}{wb}}}'
    if m == 'dc' and ins.op_str.startswith('gva,'): return ';'
    if m == 'dc' and ins.op_str.startswith('gzva,'): return f'memset(G+(u32)({R(ins.reg_name(ops[-1].reg))}&~63ULL),0,64);'
    return None


def raw(w, a):
    """STGP (which Capstone 5 does not decode): STP of two X registers, and a tag store that does nothing (mte above)"""
    kind = {0x68800000: 1, 0x69800000: 2, 0x69000000: 0}.get(w & 0xffc00000)  # post, pre, offset
    if kind is None: return None
    imm = sx((w >> 15) & 0x7f, 7) * 16
    t2, n, t = (w >> 10) & 31, (w >> 5) & 31, w & 31
    x = lambda r: '0ULL' if r == 31 else f'X[{r}]'
    b = 'SP' if n == 31 else f'X[{n}]'
    a_ = b if kind == 1 else f'({b}+(u64){imm}LL)'
    wb = {1: f'{b}=a_+(u64){imm}LL;', 2: f'{b}=a_;'}.get(kind, '')
    return f'{{u64 a_={a_};ST(u64,a_,{x(t)});ST(u64,a_+8,{x(t2)});{wb}}}'


def vgen(d, c, es, expr):
    return f'{{u8 r_[16]={{0}};for(int i=0;i<{c};i++){{u64 d_=(u64)({expr});memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{d}],r_,16);}}'

def vlane(rn, n, es, t, expr, idx=-1):
    boff = f'{idx * es}' if idx >= 0 else f'i*{es}'  # by element: the same lane of the second operand for every i
    return (f'{{u8 r_[16]={{0}};for(int i=0;i<{n // es};i++){{{t} a_,b_,d_;memcpy(&a_,VR[{vreg(rn(1))}]+i*{es},{es});memcpy(&b_,VR[{vreg(rn(2))}]+{boff},{es});'
            f'd_=({t})({expr});memcpy(r_+i*{es},&d_,{es});}}memcpy(VR[{vreg(rn(0))}],r_,16);}}')

if __name__ == '__main__':
    main()
