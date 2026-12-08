#!/usr/bin/env python3
# rv2c: translate a static riscv64 (RV64GC) Linux ELF ahead of time to one C function, for wasm32-wasi.
# Registers are C locals, direct branches are gotos, indirect jumps go through a dense pc table.
# SPDX-License-Identifier: GPL-2.0-or-later
import struct, sys
from bisect import bisect_left

def sx(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v

def bits(v, hi, lo):
    return (v >> lo) & ((1 << (hi - lo + 1)) - 1)

class Elf:
    def __init__(self, data):
        self.d = data
        assert data[:4] == b'\x7fELF' and data[4] == 2
        (self.type, self.machine, _, self.entry, self.phoff, self.shoff, _, _, self.phentsize, self.phnum,
         self.shentsize, self.shnum, self.shstrndx) = struct.unpack_from('<HHIQQQIHHHHHH', data, 16)
        assert self.machine == 243, 'not riscv'
        self.ph = [struct.unpack_from('<IIQQQQQQ', data, self.phoff + i * self.phentsize) for i in range(self.phnum)]
        self.sh = [struct.unpack_from('<IIQQQQIIQQ', data, self.shoff + i * self.shentsize) for i in range(self.shnum)]
    def symbols(self):
        out = []
        for s in self.sh:
            if s[1] != 2: continue  # SHT_SYMTAB
            off, size, ent = s[4], s[5], s[9]
            for i in range(size // ent):
                name, info, other, shndx, value, sz = struct.unpack_from('<IBBHQQ', self.d, off + i * ent)
                if shndx and value: out.append((value, info & 15, sz))
        return out

# ---------- decoding: each instruction becomes (name, rd, rs1, rs2, rs3, imm, rm) ----------
def dec32(w):
    op = w & 0x7f; rd = bits(w, 11, 7); f3 = bits(w, 14, 12); rs1 = bits(w, 19, 15); rs2 = bits(w, 24, 20)
    f7 = w >> 25; immI = sx(w >> 20, 12); immS = sx((bits(w, 31, 25) << 5) | rd, 12)
    immB = sx((bits(w, 31, 31) << 12) | (bits(w, 7, 7) << 11) | (bits(w, 30, 25) << 5) | (bits(w, 11, 8) << 1), 13)
    immU = sx(w & 0xfffff000, 32)
    immJ = sx((bits(w, 31, 31) << 20) | (bits(w, 19, 12) << 12) | (bits(w, 20, 20) << 11) | (bits(w, 30, 21) << 1), 21)
    D = lambda n, rd=rd, rs1=rs1, rs2=rs2, imm=0, rs3=0, rm=f3: (n, rd, rs1, rs2, rs3, imm, rm)
    if op == 0x37: return D('lui', imm=immU)
    if op == 0x17: return D('auipc', imm=immU)
    if op == 0x6f: return D('jal', imm=immJ)
    if op == 0x67 and f3 == 0: return D('jalr', imm=immI)
    if op == 0x63:
        n = {0: 'beq', 1: 'bne', 4: 'blt', 5: 'bge', 6: 'bltu', 7: 'bgeu'}.get(f3)
        return n and D(n, imm=immB)
    if op == 0x03:
        n = {0: 'lb', 1: 'lh', 2: 'lw', 3: 'ld', 4: 'lbu', 5: 'lhu', 6: 'lwu'}.get(f3)
        return n and D(n, imm=immI)
    if op == 0x23:
        n = {0: 'sb', 1: 'sh', 2: 'sw', 3: 'sd'}.get(f3)
        return n and D(n, imm=immS)
    if op == 0x13:
        if f3 == 1: return D('slli', imm=bits(w, 25, 20)) if bits(w, 31, 26) == 0 else None
        if f3 == 5:
            t = bits(w, 31, 26)
            return D('srli', imm=bits(w, 25, 20)) if t == 0 else D('srai', imm=bits(w, 25, 20)) if t == 0x10 else None
        return D({0: 'addi', 2: 'slti', 3: 'sltiu', 4: 'xori', 6: 'ori', 7: 'andi'}[f3], imm=immI)
    if op == 0x1b:
        if f3 == 0: return D('addiw', imm=immI)
        if f3 == 1 and f7 == 0: return D('slliw', imm=rs2)
        if f3 == 5 and f7 == 0: return D('srliw', imm=rs2)
        if f3 == 5 and f7 == 0x20: return D('sraiw', imm=rs2)
        return None
    if op == 0x33:
        if f7 == 0: return D(['add', 'sll', 'slt', 'sltu', 'xor', 'srl', 'or', 'and'][f3])
        if f7 == 0x20: return D({0: 'sub', 5: 'sra'}.get(f3)) if f3 in (0, 5) else None
        if f7 == 1: return D(['mul', 'mulh', 'mulhsu', 'mulhu', 'div', 'divu', 'rem', 'remu'][f3])
        return None
    if op == 0x3b:
        if f7 == 0: return D({0: 'addw', 1: 'sllw', 5: 'srlw'}[f3]) if f3 in (0, 1, 5) else None
        if f7 == 0x20: return D({0: 'subw', 5: 'sraw'}[f3]) if f3 in (0, 5) else None
        if f7 == 1: return D({0: 'mulw', 4: 'divw', 5: 'divuw', 6: 'remw', 7: 'remuw'}[f3]) if f3 in (0, 4, 5, 6, 7) else None
        return None
    if op == 0x0f: return D('fence')
    if op == 0x73:
        if w == 0x73: return D('ecall')
        if w == 0x100073: return D('ebreak')
        if f3 in (1, 2, 3, 5, 6, 7): return D('csr', imm=w >> 20)
        return None
    if op == 0x2f and f3 in (2, 3):
        f5 = w >> 27; sz = 'w' if f3 == 2 else 'd'
        n = {2: 'lr', 3: 'sc', 1: 'amoswap', 0: 'amoadd', 4: 'amoxor', 12: 'amoand', 8: 'amoor', 16: 'amomin',
             20: 'amomax', 24: 'amominu', 28: 'amomaxu'}.get(f5)
        return n and D(n + '.' + sz)
    if op == 0x07: return D({2: 'flw', 3: 'fld'}.get(f3), imm=immI) if f3 in (2, 3) else None
    if op == 0x27: return D({2: 'fsw', 3: 'fsd'}.get(f3), imm=immS) if f3 in (2, 3) else None
    if op in (0x43, 0x47, 0x4b, 0x4f):
        fmt = bits(w, 26, 25)
        if fmt > 1: return None
        n = {0x43: 'fmadd', 0x47: 'fmsub', 0x4b: 'fnmsub', 0x4f: 'fnmadd'}[op] + ('.s' if fmt == 0 else '.d')
        return D(n, rs3=w >> 27)
    if op == 0x53:
        fmt = f7 & 3; s = '.s' if fmt == 0 else '.d' if fmt == 1 else None
        if s is None: return None
        f5 = f7 >> 2
        if f5 == 0: return D('fadd' + s)
        if f5 == 1: return D('fsub' + s)
        if f5 == 2: return D('fmul' + s)
        if f5 == 3: return D('fdiv' + s)
        if f5 == 11 and rs2 == 0: return D('fsqrt' + s)
        if f5 == 4: return D({0: 'fsgnj', 1: 'fsgnjn', 2: 'fsgnjx'}[f3] + s) if f3 < 3 else None
        if f5 == 5: return D({0: 'fmin', 1: 'fmax'}[f3] + s) if f3 < 2 else None
        if f5 == 8:
            if fmt == 0 and rs2 == 1: return D('fcvt.s.d')
            if fmt == 1 and rs2 == 0: return D('fcvt.d.s')
            return None
        if f5 == 20: return D({0: 'fle', 1: 'flt', 2: 'feq'}[f3] + s) if f3 < 3 else None
        if f5 == 24: return D('fcvt.' + ['w', 'wu', 'l', 'lu'][rs2] + s) if rs2 < 4 else None
        if f5 == 26: return D('fcvt' + s + '.' + ['w', 'wu', 'l', 'lu'][rs2]) if rs2 < 4 else None
        if f5 == 28 and rs2 == 0:
            if f3 == 0: return D('fmv.x' + ('.w' if fmt == 0 else '.d'))
            if f3 == 1: return D('fclass' + s)
            return None
        if f5 == 30 and rs2 == 0 and f3 == 0: return D('fmv' + ('.w' if fmt == 0 else '.d') + '.x')
        return None
    return None

def dec16(h):
    op = h & 3; f3 = h >> 13
    D = lambda n, rd=0, rs1=0, rs2=0, imm=0, rm=7: (n, rd, rs1, rs2, 0, imm, rm)
    r3 = lambda hi: 8 + bits(h, hi, hi - 2)
    if h == 0: return None
    if op == 0:
        rd_, rs1_ = r3(4), r3(9)
        if f3 == 0:
            imm = (bits(h, 12, 11) << 4) | (bits(h, 10, 7) << 6) | (bits(h, 6, 6) << 2) | (bits(h, 5, 5) << 3)
            return D('addi', rd_, 2, imm=imm) if imm else None
        offd = (bits(h, 12, 10) << 3) | (bits(h, 6, 5) << 6)
        offw = (bits(h, 12, 10) << 3) | (bits(h, 6, 6) << 2) | (bits(h, 5, 5) << 6)
        if f3 == 1: return D('fld', rd_, rs1_, imm=offd)
        if f3 == 2: return D('lw', rd_, rs1_, imm=offw)
        if f3 == 3: return D('ld', rd_, rs1_, imm=offd)
        if f3 == 5: return D('fsd', 0, rs1_, rd_, imm=offd)
        if f3 == 6: return D('sw', 0, rs1_, rd_, imm=offw)
        if f3 == 7: return D('sd', 0, rs1_, rd_, imm=offd)
        return None
    if op == 1:
        rd = bits(h, 11, 7); imm6 = sx((bits(h, 12, 12) << 5) | bits(h, 6, 2), 6)
        if f3 == 0: return D('addi', rd, rd, imm=imm6)
        if f3 == 1: return D('addiw', rd, rd, imm=imm6) if rd else None
        if f3 == 2: return D('addi', rd, 0, imm=imm6)
        if f3 == 3:
            if rd == 2:
                imm = sx((bits(h, 12, 12) << 9) | (bits(h, 6, 6) << 4) | (bits(h, 5, 5) << 6) | (bits(h, 4, 3) << 7) | (bits(h, 2, 2) << 5), 10)
                return D('addi', 2, 2, imm=imm) if imm else None
            return D('lui', rd, imm=imm6 << 12) if imm6 else None
        if f3 == 4:
            rd_ = r3(9); f2 = bits(h, 11, 10); sh = (bits(h, 12, 12) << 5) | bits(h, 6, 2)
            if f2 == 0: return D('srli', rd_, rd_, imm=sh)
            if f2 == 1: return D('srai', rd_, rd_, imm=sh)
            if f2 == 2: return D('andi', rd_, rd_, imm=imm6)
            rs2_ = r3(4); k = bits(h, 6, 5)
            if bits(h, 12, 12) == 0: return D(['sub', 'xor', 'or', 'and'][k], rd_, rd_, rs2_)
            return D(['subw', 'addw'][k], rd_, rd_, rs2_) if k < 2 else None
        if f3 == 5:
            imm = sx((bits(h, 12, 12) << 11) | (bits(h, 11, 11) << 4) | (bits(h, 10, 9) << 8) | (bits(h, 8, 8) << 10) |
                     (bits(h, 7, 7) << 6) | (bits(h, 6, 6) << 7) | (bits(h, 5, 3) << 1) | (bits(h, 2, 2) << 5), 12)
            return D('jal', 0, imm=imm)
        imm = sx((bits(h, 12, 12) << 8) | (bits(h, 11, 10) << 3) | (bits(h, 6, 5) << 6) | (bits(h, 4, 3) << 1) | (bits(h, 2, 2) << 5), 9)
        return D('beq' if f3 == 6 else 'bne', 0, r3(9), 0, imm=imm)
    if op == 2:
        rd = bits(h, 11, 7); rs2 = bits(h, 6, 2)
        if f3 == 0: return D('slli', rd, rd, imm=(bits(h, 12, 12) << 5) | bits(h, 6, 2))
        if f3 == 1: return D('fld', rd, 2, imm=(bits(h, 12, 12) << 5) | (bits(h, 6, 5) << 3) | (bits(h, 4, 2) << 6))
        if f3 == 2: return D('lw', rd, 2, imm=(bits(h, 12, 12) << 5) | (bits(h, 6, 4) << 2) | (bits(h, 3, 2) << 6)) if rd else None
        if f3 == 3: return D('ld', rd, 2, imm=(bits(h, 12, 12) << 5) | (bits(h, 6, 5) << 3) | (bits(h, 4, 2) << 6)) if rd else None
        if f3 == 4:
            if bits(h, 12, 12) == 0:
                if rs2 == 0: return D('jalr', 0, rd) if rd else None
                return D('add', rd, 0, rs2)
            if rd == 0 and rs2 == 0: return D('ebreak')
            if rs2 == 0: return D('jalr', 1, rd)
            return D('add', rd, rd, rs2)
        offd = (bits(h, 12, 10) << 3) | (bits(h, 9, 7) << 6)
        if f3 == 5: return D('fsd', 0, 2, rs2, imm=offd)
        if f3 == 6: return D('sw', 0, 2, rs2, imm=(bits(h, 12, 9) << 2) | (bits(h, 8, 7) << 6))
        if f3 == 7: return D('sd', 0, 2, rs2, imm=offd)
    return None

# ---------- C emission ----------
RET_SITES = {}
LOCAL_JT = {}
FUNC_OF = [None]
SREGS = {8, 9} | set(range(18, 28))
FSREGS = {8, 9} | set(range(18, 28))
INLINE = 0
INLINE_SFX_OUT = ''
SFX = ''
INLINE_RET = None
CODE = {}
LEAVES = {}
COPIES = [0]
RET_OVR = None
BACK = set()
def X(r): return '0' if r == 0 else f'x{r}'
def F(r): return f'f{r}'

def emit(pc, ins, size, label, out):
    global RET_OVR, SFX, INLINE_RET
    n, rd, rs1, rs2, rs3, imm, rm = ins
    nxt = pc + size
    def W(expr):
        if rd: out.append(f'x{rd}=(u64)({expr});')
    def Ws(expr):
        if rd: out.append(f'x{rd}=(u64)(i64)(i32)({expr});')
    a, b = X(rs1), X(rs2)
    ea = f'({a}+(u64){imm}LL)'
    def jump(t):
        if label(t) and t in BACK:
            # a loop: now and then leave the chunk, so the engine can swap in optimized code (no OSR in wasm)
            return f'{{if(UNLIKELY(++budget==0)){{pc=0x{t:x}ULL;goto out;}} goto L{t:x};}}'
        return f'goto L{t:x}{SFX};' if label(t) else f'{{pc=0x{t:x}ULL;goto dispatch;}}'
    if n == 'lui': W(f'{imm}LL')
    elif n == 'auipc': W(f'0x{(pc + imm) & (2**64 - 1):x}ULL')
    elif n == 'jalr' and rd == 0 and rs1 == 1 and imm == 0 and INLINE_RET is not None:
        out.append(f'goto L{INLINE_RET:x}{INLINE_SFX_OUT};')
    elif n == 'jal' and rd == 1 and 0 < len(LEAVES.get((pc + imm) & (2**64 - 1), ())) <= INLINE and INLINE_RET is None:
        f = (pc + imm) & (2**64 - 1); body = LEAVES[f]; fl = set(body)
        saved = (SFX, INLINE_RET); globals()['INLINE_SFX_OUT'] = SFX
        INLINE_RET = nxt; SFX = f'_{pc:x}'
        out.append(f'x1=0x{nxt:x}ULL;')
        lab2 = lambda t: t in fl
        for q in body:
            out.append(f'L{q:x}{SFX}:')
            d2, sz2 = CODE[q]
            emit(q, d2, sz2, lab2, out)
        out.append('trap(0,"fell out of an inlined leaf");')
        SFX, INLINE_RET = saved
    elif n == 'jal' and rd == 1 and not (((pc + imm) & (2**64 - 1)) in LEAVES and label((pc + imm) & (2**64 - 1))):
        # a call: a nested run until it returns here, so the return address is no entry of this chunk
        # (an entry inside a loop would make the loop irreducible, and slow)
        out.append(f'x1=0x{nxt:x}ULL; SAVEC; pc=rv_call(0x{(pc + imm) & (2**64 - 1):x}ULL,0x{nxt:x}ULL,x2); LOADC; if(UNLIKELY(exiting)){{pc=0;goto out;}}')
    elif n == 'jal':
        if rd: out.append(f'x{rd}=0x{nxt:x}ULL;')
        out.append(jump((pc + imm) & (2**64 - 1)))
    elif n == 'jalr' and rd == 1:
        out.append(f'{{u64 t=({a}+(u64){imm}LL)&~1ULL; x1=0x{nxt:x}ULL; SAVEC; pc=rv_call(t,0x{nxt:x}ULL,x2); LOADC; if(UNLIKELY(exiting)){{pc=0;goto out;}}}}')
    elif n == 'jalr' and rd == 0 and rs1 == 1 and imm == 0 and RET_OVR is not None:
        # a return in a copy of a leaf function: back to its call sites in this chunk
        out.append('switch(x1){' + ''.join(f'case 0x{r:x}ULL: goto L{r:x};' for r in RET_OVR) + 'default: pc=x1&~1ULL; goto dispatch;}')
    elif n == 'jalr' and rd == 0 and rs1 == 1 and imm == 0 and RET_SITES.get(pc):
        # a return: try the call sites of this function in this chunk before the dispatch
        out.append('switch(x1){' + ''.join(f'case 0x{r:x}ULL: goto L{r:x};' for r in RET_SITES[pc]) + 'default: pc=x1&~1ULL; goto dispatch;}')
    elif n == 'jalr' and rd == 0 and not (rs1 == 1 and imm == 0) and LOCAL_JT.get(FUNC_OF[0](pc)) and all(label(v) for v in LOCAL_JT[FUNC_OF[0](pc)]):
        out.append(f'pc=({a}+(u64){imm}LL)&~1ULL; switch(pc){{' + ''.join(f'case 0x{v:x}ULL: goto L{v:x}{SFX};' for v in sorted(LOCAL_JT[FUNC_OF[0](pc)])) + 'default: goto dispatch;}')
    elif n == 'jalr':
        out.append(f'pc=({a}+(u64){imm}LL)&~1ULL;')
        if rd: out.append(f'x{rd}=0x{nxt:x}ULL;')
        out.append('goto dispatch;')
    elif n in ('beq', 'bne', 'blt', 'bge', 'bltu', 'bgeu'):
        c = {'beq': f'{a}=={b}', 'bne': f'{a}!={b}', 'blt': f'(i64){a}<(i64){b}', 'bge': f'(i64){a}>=(i64){b}',
             'bltu': f'{a}<{b}', 'bgeu': f'{a}>={b}'}[n]
        out.append(f'if({c}) ' + jump((pc + imm) & (2**64 - 1)))
    elif n in ('lb', 'lh', 'lw', 'ld', 'lbu', 'lhu', 'lwu'):
        t = {'lb': 'i8', 'lh': 'i16', 'lw': 'i32', 'ld': 'u64', 'lbu': 'u8', 'lhu': 'u16', 'lwu': 'u32'}[n]
        if rd: out.append(f'x{rd}=(u64)(i64)LD({t},{ea});')
        else: out.append(f'(void)LD({t},{ea});')
    elif n in ('sb', 'sh', 'sw', 'sd'):
        t = {'sb': 'u8', 'sh': 'u16', 'sw': 'u32', 'sd': 'u64'}[n]
        out.append(f'ST({t},{ea},{b});')
    elif n == 'addi': W(f'{a}+(u64){imm}LL')
    elif n == 'slti': W(f'(i64){a}<{imm}LL')
    elif n == 'sltiu': W(f'{a}<(u64){imm}LL')
    elif n == 'xori': W(f'{a}^(u64){imm}LL')
    elif n == 'ori': W(f'{a}|(u64){imm}LL')
    elif n == 'andi': W(f'{a}&(u64){imm}LL')
    elif n == 'slli': W(f'{a}<<{imm}')
    elif n == 'srli': W(f'{a}>>{imm}')
    elif n == 'srai': W(f'(i64){a}>>{imm}')
    elif n == 'addiw': Ws(f'(u32){a}+(u32){imm}')
    elif n == 'slliw': Ws(f'(u32){a}<<{imm}')
    elif n == 'srliw': Ws(f'(u32){a}>>{imm}')
    elif n == 'sraiw': Ws(f'(i32){a}>>{imm}')
    elif n == 'add': W(f'{a}+{b}')
    elif n == 'sub': W(f'{a}-{b}')
    elif n == 'sll': W(f'{a}<<({b}&63)')
    elif n == 'slt': W(f'(i64){a}<(i64){b}')
    elif n == 'sltu': W(f'{a}<{b}')
    elif n == 'xor': W(f'{a}^{b}')
    elif n == 'srl': W(f'{a}>>({b}&63)')
    elif n == 'sra': W(f'(i64){a}>>({b}&63)')
    elif n == 'or': W(f'{a}|{b}')
    elif n == 'and': W(f'{a}&{b}')
    elif n == 'mul': W(f'{a}*{b}')
    elif n == 'mulh': W(f'(u64)(((__int128)(i64){a}*(__int128)(i64){b})>>64)')
    elif n == 'mulhsu': W(f'(u64)(((__int128)(i64){a}*(__int128)(unsigned __int128){b})>>64)')
    elif n == 'mulhu': W(f'(u64)(((unsigned __int128){a}*(unsigned __int128){b})>>64)')
    elif n == 'div': W(f'DIV({a},{b})')
    elif n == 'divu': W(f'({b}?{a}/{b}:~0ULL)')
    elif n == 'rem': W(f'REM({a},{b})')
    elif n == 'remu': W(f'({b}?{a}%{b}:{a})')
    elif n == 'addw': Ws(f'(u32){a}+(u32){b}')
    elif n == 'subw': Ws(f'(u32){a}-(u32){b}')
    elif n == 'sllw': Ws(f'(u32){a}<<({b}&31)')
    elif n == 'srlw': Ws(f'(u32){a}>>({b}&31)')
    elif n == 'sraw': Ws(f'(i32){a}>>({b}&31)')
    elif n == 'mulw': Ws(f'(u32){a}*(u32){b}')
    elif n == 'divw': Ws(f'DIVW({a},{b})')
    elif n == 'divuw': Ws(f'((u32){b}?(u32){a}/(u32){b}:~0U)')
    elif n == 'remw': Ws(f'REMW({a},{b})')
    elif n == 'remuw': Ws(f'((u32){b}?(u32){a}%(u32){b}:(u32){a})')
    elif n == 'fence': pass
    elif n == 'ecall':
        out.append(f'x10=SYS(x17,x10,x11,x12,x13,x14,x15); if(UNLIKELY(exiting)) {{pc=0;goto out;}}')
    elif n == 'ebreak': out.append(f'trap(0x{pc:x}ULL,"ebreak");')
    elif n == 'csr':
        f3 = rm; csr = imm & 0xfff; src = X(rs1) if f3 < 4 else str(rs1)
        out.append(f'{{u64 o=CSR_R({csr}); ' + {1: '', 2: f'if({rs1})', 3: f'if({rs1})'}.get(f3 & 3, '') +
                   f'CSR_W({csr},' + {1: src, 2: f'o|{src}', 3: f'o&~(u64){src}'}[f3 & 3] + '); ' + (f'x{rd}=o;' if rd else '') + '}')
        if csr in (0xc00, 0xc01, 0xc02, 0xb00): pass
    elif n.startswith(('lr.', 'sc.', 'amo')):
        w = n.endswith('.w'); t = 'i32' if w else 'u64'; op = n.split('.')[0]
        ext = '(u64)(i64)' if w else '(u64)'
        if op == 'lr': W(f'{ext}LD({t},{a})')
        elif op == 'sc': out.append(f'ST({t},{a},{b});'); W('0')
        else:
            v = {'amoswap': 'B', 'amoadd': 'O+B', 'amoxor': 'O^B', 'amoand': 'O&B', 'amoor': 'O|B',
                 'amomin': '((S)O<(S)B?O:B)', 'amomax': '((S)O>(S)B?O:B)', 'amominu': '(O<B?O:B)', 'amomaxu': '(O>B?O:B)'}[op]
            U = 'u32' if w else 'u64'; S = 'i32' if w else 'i64'
            out.append(f'{{{U} O=({U})LD({t},{a}), B=({U}){b}; ST({t},{a},(' + v.replace('(S)', f'({S})') + f')); ' + (f'x{rd}={ext}({S})O;' if rd else '') + '}')
    elif n in ('flw', 'fld'):
        out.append(f'{F(rd)}=' + ('BOX(LD(u32,' + ea + '));' if n == 'flw' else f'LD(u64,{ea});'))
    elif n in ('fsw', 'fsd'):
        out.append(f'ST(' + ('u32' if n == 'fsw' else 'u64') + f',{ea},{F(rs2)});')
    else:
        # float ops: .s on singles (NaN-boxed), .d on doubles
        s = n.endswith('.s') or n.endswith('.w') and n.startswith('fmv.x') or n == 'fmv.w.x'
        fa, fb, fc = F(rs1), F(rs2), F(rs3)
        if n[-2:] in ('.s', '.d') and n.split('.')[0] in ('fadd', 'fsub', 'fmul', 'fdiv', 'fsqrt', 'fmin', 'fmax', 'fsgnj', 'fsgnjn', 'fsgnjx', 'fmadd', 'fmsub', 'fnmsub', 'fnmadd'):
            base = n.split('.')[0]; S = n.endswith('.s')
            g = (lambda r: f'FS({r})') if S else (lambda r: f'FD({r})')
            put = (lambda e: f'{F(rd)}=PS({e});') if S else (lambda e: f'{F(rd)}=PD({e});')
            A, B, C = g(fa), g(fb), g(fc)
            sfx = 'f' if S else ''
            x = 'S' if S else 'D'   # (the operations that round take the instruction's rm: rv2c-rt.h)
            e = {'fadd': f'FADD_{x}({A},{B},{rm})', 'fsub': f'FSUB_{x}({A},{B},{rm})', 'fmul': f'FMUL_{x}({A},{B},{rm})',
                 'fdiv': f'FDIV_{x}({A},{B},{rm})', 'fsqrt': f'FSQRT_{x}({A},{rm})',
                 'fmin': f'FMIN{sfx.upper() or "D"}({A},{B})', 'fmax': f'FMAX{sfx.upper() or "D"}({A},{B})',
                 'fmadd': f'FMA_{x}({A},{B},{C},{rm})', 'fmsub': f'FMA_{x}({A},{B},-{C},{rm})',
                 'fnmsub': f'FMA_{x}(-{A},{B},{C},{rm})', 'fnmadd': f'FMA_{x}(-{A},{B},-{C},{rm})'}.get(base)
            if e: out.append(put(e))
            else:
                if S:
                    ua, ub = f'(u32)UNBOX({fa})', f'(u32)UNBOX({fb})'
                    v = {'fsgnj': f'({ua}&0x7fffffffu)|({ub}&0x80000000u)', 'fsgnjn': f'({ua}&0x7fffffffu)|(~{ub}&0x80000000u)',
                         'fsgnjx': f'{ua}^({ub}&0x80000000u)'}[base]
                    out.append(f'{F(rd)}=BOX({v});')
                else:
                    m = '0x8000000000000000ULL'
                    v = {'fsgnj': f'({fa}&~{m})|({fb}&{m})', 'fsgnjn': f'({fa}&~{m})|(~{fb}&{m})', 'fsgnjx': f'{fa}^({fb}&{m})'}[base]
                    out.append(f'{F(rd)}={v};')
        elif n in ('fle.s', 'flt.s', 'feq.s', 'fle.d', 'flt.d', 'feq.d'):
            g = 'FS' if n.endswith('.s') else 'FD'; o = {'fle': '<=', 'flt': '<', 'feq': '=='}[n[:3]]
            W(f'{g}({fa}){o}{g}({fb})')
        elif n.startswith('fcvt.') and n[5] in 'wl' and n[-2:] in ('.s', '.d'):
            kind = n.split('.')[1]; g = 'FS' if n.endswith('.s') else 'FD'
            fn = {'w': 'CVT_W', 'wu': 'CVT_WU', 'l': 'CVT_L', 'lu': 'CVT_LU'}[kind]
            W(f'{fn}((double){g}({fa}),{rm})')
        elif n.startswith(('fcvt.s.', 'fcvt.d.')) and n.split('.')[2] in ('w', 'wu', 'l', 'lu'):
            kind = n.split('.')[2]; S = n.startswith('fcvt.s')
            v = {(True, 'w'): f'PS(CVT_S_L((i64)(i32){a},{rm}))', (True, 'wu'): f'PS(CVT_S_L((i64)(u32){a},{rm}))',
                 (True, 'l'): f'PS(CVT_S_L((i64){a},{rm}))', (True, 'lu'): f'PS(CVT_S_LU((u64){a},{rm}))',
                 (False, 'w'): f'PD((double)(i32){a})', (False, 'wu'): f'PD((double)(u32){a})',
                 (False, 'l'): f'PD(CVT_D_L((i64){a},{rm}))', (False, 'lu'): f'PD(CVT_D_LU((u64){a},{rm}))'}[(S, kind)]
            out.append(f'{F(rd)}={v};')
        elif n == 'fcvt.s.d': out.append(f'{F(rd)}=PS(CVT_S_D(FD({fa}),{rm}));')
        elif n == 'fcvt.d.s': out.append(f'{F(rd)}=PD((double)FS({fa}));')
        elif n == 'fmv.x.w': W(f'(i64)(i32)(u32){fa}')
        elif n == 'fmv.x.d': W(fa)
        elif n == 'fmv.w.x': out.append(f'{F(rd)}=BOX((u32){a});')
        elif n == 'fmv.d.x': out.append(f'{F(rd)}={a};')
        elif n == 'fclass.s': W(f'FCLASS_S(UNBOX({fa}))')
        elif n == 'fclass.d': W(f'FCLASS_D({fa})')
        else: raise Exception('no emitter for ' + n)

def main():
    src, dst = sys.argv[1], sys.argv[2]
    data = open(src, 'rb').read(); e = Elf(data)
    loads = [p for p in e.ph if p[0] == 1]
    tls = [p for p in e.ph if p[0] == 7]
    code = {}  # pc -> (ins, size)
    texts = []
    for p in loads:
        if not (p[1] & 1): continue  # PF_X
        off, va, fsz = p[2], p[3], p[5]
        texts.append((va, va + fsz))
        pc = va
        while pc + 2 <= va + fsz:
            h = struct.unpack_from('<H', data, off + pc - va)[0]
            if h & 3 == 3:
                if pc + 4 > va + fsz: break
                w = struct.unpack_from('<I', data, off + pc - va)[0]
                d = dec32(w); sz = 4
            else:
                d = dec16(h); sz = 2
            code[pc] = (d, sz)
            pc += sz
    lo = min(t[0] for t in texts); hi = max(t[1] for t in texts)
    # auipc r / jalr rd, imm(r): a far call or jump to a known address (the linker did not relax it to jal)
    ps = sorted(code)
    for i in range(len(ps) - 1):
        d, sz = code[ps[i]]; d2, sz2 = code[ps[i + 1]]
        if d and d2 and d[0] == 'auipc' and d[1] and d2[0] == 'jalr' and d2[2] == d[1]:
            t = (ps[i] + d[5] + d2[5]) & ~1 & (2**64 - 1)
            code[ps[i + 1]] = (('jal', d2[1], 0, 0, 0, t - ps[i + 1], 0), sz2)
    # dispatch targets: symbols, the entry, return addresses, and words in data that point into code
    disp = {e.entry}
    STRIPPED = not any(t == 2 for v, t, *_ in e.symbols())
    for v, t, *_ in e.symbols():
        if lo <= v < hi and (t == 2 or STRIPPED): disp.add(v)
    direct = set()
    for pc, (d, sz) in code.items():
        if not d: continue
        n, rd, rs1 = d[0], d[1], d[2]
        if n in ('jal', 'jalr') and rd and rd != 1: disp.add(pc + sz)
        if n == 'jal' or n.startswith('b') and n in ('beq', 'bne', 'blt', 'bge', 'bltu', 'bgeu'):
            direct.add((pc + d[5]) & (2**64 - 1))
    # code addresses in data: function pointers (entries), or jump-table cases inside a function: those only
    # that function's own indirect jumps reach, through a switch of its own (keeps its loops reducible)
    fr = sorted((v, size) for v, t, size in e.symbols() if t == 2 and size and v in code)
    frs = [v for v, _ in fr]
    def func_of(x):
        k = bisect_left(frs, x + 1) - 1
        return fr[k][0] if k >= 0 and fr[k][0] <= x < fr[k][0] + fr[k][1] else None
    found = set()
    for p in loads:
        if p[1] & 1: continue
        off, fsz = p[2], p[5]
        for i in range(0, fsz - 7, 4):
            v = struct.unpack_from('<Q', data, off + i)[0]
            if lo <= v < hi and v in code: found.add(v)
            v = struct.unpack_from('<I', data, off + i)[0]
            if lo <= v < hi and v in code: found.add(v)
    for v in found:
        f = func_of(v)
        if f is not None and f != v and not STRIPPED: LOCAL_JT.setdefault(f, set()).add(v)
        else: disp.add(v)
    FUNC_OF[0] = func_of
    # pairs auipc rX / addi rX,rX (function pointers made in code)
    pcs = sorted(code)
    for i, pc in enumerate(pcs[:-1]):
        d, sz = code[pc]; d2 = code[pcs[i + 1]][0]
        if d and d2 and d[0] in ('auipc', 'lui') and d2[0] in ('addi', 'addiw') and d2[2] == d[1]:
            v = ((pc if d[0] == 'auipc' else 0) + d[5] + d2[5]) & (2**64 - 1)
            if v in code: disp.add(v)
        # stripped binaries: whatever follows an unconditional jump or a return may be a function
        if STRIPPED and d and (d[0] == 'jalr' and d[1] == 0 or d[0] == 'jal' and d[1] == 0):
            disp.add(pcs[i + 1])
    disp = {p for p in disp if p in code}
    labels = disp | {t for t in direct if t in code} | {v for vs in LOCAL_JT.values() for v in vs}
    unknown = sorted({code[p][0] is None and p for p in code} - {False})
    out = []
    W = out.append
    W('#include "rv2c-rt.h"')
    # memory image
    segs = []
    for i, p in enumerate(loads):
        off, va, fsz, msz = p[2], p[3], p[5], p[6]
        W(f'static const unsigned char seg{i}[{max(fsz,1)}] = {{' + ','.join(str(x) for x in data[off:off + fsz]) + '};')
        segs.append(f'{{0x{va:x}ULL,seg{i},{fsz},{msz}}}')
    W(f'const struct rv_seg rv_segs[] = {{{",".join(segs)}}};')
    W(f'const int rv_nsegs = {len(segs)};')
    ph = e.phoff  # phdrs: in the first load if covered
    phva = next((p[3] + ph - p[2] for p in loads if p[2] <= ph < p[2] + p[5]), 0)
    W(f'const u64 rv_entry = 0x{e.entry:x}ULL, rv_phdr = 0x{phva:x}ULL; const int rv_phnum = {e.phnum}, rv_phent = {e.phentsize};')
    # dense dispatch table: (pc - lo) / 2 -> label index
    # chunks: runs of whole functions (split at symbols) of up to CHUNK instructions, each one C function
    # with the registers it uses as locals; leaving a chunk stores them back to R and returns the next pc
    import re, os
    CHUNK = int(os.environ.get('RV2C_CHUNK', '600'))
    # small chunks return to the driver often, which is when the engine swaps in optimized code (wasm has no
    # OSR); RV2C_BUDGET=1 instead leaves long loops now and then, at a cost (loop heads become entries)
    BUDGET = os.environ.get('RV2C_BUDGET') == '1'
    syms = {v for v, t, *_ in e.symbols() if t == 2} | {e.entry}
    for i, pc in enumerate(pcs[1:] if STRIPPED else []):  # stripped: a split may also come after a return or a jump
        d = code[pcs[i]][0]
        if d and d[0] in ('jal', 'jalr') and d[1] == 0: syms.add(pc)
    chunks = [[]]
    for pc in pcs:
        if pc in syms and len(chunks[-1]) >= CHUNK: chunks.append([])
        chunks[-1].append(pc)
    chunk_of = {}
    for ci, c in enumerate(chunks):
        for pc in c: chunk_of[pc] = ci
    # small leaf functions (no calls, branches only inside, returns through ra) are copied into every chunk
    # that calls them, so a call to memcpy and the like does not leave the chunk
    LEAF = int(os.environ.get('RV2C_LEAF', '160'))
    leaves = {}
    for v, t, size in e.symbols():
        if t != 2 or not size or v not in code: continue
        body = [p for p in pcs[bisect_left(pcs, v):bisect_left(pcs, v + size)]]
        ok = 0 < len(body) <= LEAF
        for p in body if ok else []:
            d = code[p][0]
            if d is None or d[0] == 'ecall' or d[0] == 'jal' and d[1] != 0: ok = False; break
            if d[0] == 'jalr' and not (d[1] == 0 and d[2] == 1 and d[5] == 0): ok = False; break
            if d[0] == 'jal' or d[0] in ('beq', 'bne', 'blt', 'bge', 'bltu', 'bgeu'):
                tt = (p + d[5]) & (2**64 - 1)
                if not (v <= tt < v + size): ok = False; break
        if ok: leaves[v] = body
    # returns: the call sites (jal ra) of the function a return is in, when few and in the same chunk
    starts = sorted(syms)
    import bisect
    callers = {}
    for pc, (d, sz) in code.items():
        if d and d[0] == 'jal' and d[1] == 1:
            t = (pc + d[5]) & (2**64 - 1)
            callers.setdefault(t, []).append(pc + sz)
    LEAVES.update(leaves)
    CODE.update(code)
    global INLINE
    INLINE = int(os.environ.get('RV2C_INLINE', '48'))
    for f in leaves:
        labels.update(r for r in callers.get(f, []) if r in code)  # leaf calls return by goto
    for f, body in leaves.items():
        rs = [r for r in callers.get(f, []) if r in code and chunk_of.get(r) == chunk_of[f]]
        for pc in body:
            d = code[pc][0]
            if rs and d[0] == 'jalr' and d[1] == 0 and d[2] == 1 and d[5] == 0:
                RET_SITES[pc] = rs
                labels.update(rs)
    for pc, (d, sz) in code.items():
        if d and (d[0] == 'jal' or d[0] in ('beq', 'bne', 'blt', 'bge', 'bltu', 'bgeu')):
            t = (pc + d[5]) & (2**64 - 1)
            if BUDGET and t <= pc and t in code and chunk_of[t] == chunk_of[pc]: BACK.add(t); disp.add(t)
    if os.environ.get('RV2C_EXPERIMENT_NORET'):
        covered = {r for rs in RET_SITES.values() for r in rs}
        disp -= covered
    # a direct branch into another chunk goes through that chunk's dispatch
    for pc, (d, sz) in code.items():
        if d and (d[0] == 'jal' or d[0] in ('beq', 'bne', 'blt', 'bge', 'bltu', 'bgeu')):
            t = (pc + d[5]) & (2**64 - 1)
            if t in code and chunk_of[t] != chunk_of[pc]: disp.add(t)
    dl = sorted(disp)
    idx = {p: i + 1 for i, p in enumerate(dl)}
    span = (hi - lo) // 2 + 1
    tab = [0] * span
    for p in dl: tab[(p - lo) // 2] = idx[p]
    tab = [0] * span
    ctab = [0] * span
    for p in dl: tab[(p - lo) // 2] = idx[p]
    for p in dl: ctab[(p - lo) // 2] = chunk_of[p] + 1
    ty = 'unsigned short' if len(dl) < 65535 else 'unsigned int'
    W(f'const {ty} rv_tab[{span}] = {{' + ','.join(map(str, tab)) + '};')
    W(f'static const unsigned short rv_ctab[{span}] = {{' + ','.join(map(str, ctab)) + '};')
    W('struct rv_regs R;')
    hdr = ['#include "rv2c-rt.h"', 'struct rv_regs { u64 x[32], f[32]; };', 'extern struct rv_regs R;',
           f'extern const {ty} rv_tab[{span}];', 'u64 rv_call(u64 pc, u64 ret, u64 sp);', f'#define LO 0x{lo:x}ULL', f'#define SPAN {hi - lo}ULL']
    main_out = out
    files = []
    for ci, c in enumerate(chunks):
        out = []; W = out.append; files.append(out)
        body = []
        mine = set(c)
        for pc in c:
            d = code[pc][0]
            if d and d[0] == 'jal' and d[1] == 1:
                t = (pc + d[5]) & (2**64 - 1)
                if t in leaves: mine.add(t)
        lab = lambda t, mine=mine: (t in labels or t in leaves) and t in mine
        for pc in c:
            d, sz = code[pc]
            if pc in labels: body.append(f'L{pc:x}:')
            if d is None:
                body.append(f'trap(0x{pc:x}ULL,"undecoded");')
                continue
            b = []
            emit(pc, d, sz, lab, b)
            body.append(''.join(b))
        body.append(f'pc=0x{c[-1] + code[c[-1]][1]:x}ULL; goto out;')
        calls = {}
        for pc in c:
            d = code[pc][0]
            if d and d[0] == 'jal' and d[1] == 1:
                t = (pc + d[5]) & (2**64 - 1)
                if t in leaves and chunk_of[t] != ci: calls.setdefault(t, []).append(pc + code[pc][1])
        global RET_OVR
        for f, sites in sorted(calls.items()):
            RET_OVR = sites
            fl = set(leaves[f])
            lab2 = lambda t, fl=fl: t in labels and t in fl
            body.append(f'L{f:x}: /* copy of a leaf function */')
            for pc in leaves[f]:
                d, sz = code[pc]
                if pc in labels and pc != f: body.append(f'L{pc:x}:')
                b = []; emit(pc, d, sz, lab2, b); body.append(''.join(b))
            body.append('trap(0,"fell out of a leaf copy");')
        RET_OVR = None
        COPIES[0] += len(calls)
        txt = '\n'.join(body)
        xs = sorted({int(m) for m in re.findall(r'\bx(\d+)\b', txt) if 0 < int(m) < 32})
        fs = sorted({int(m) for m in re.findall(r'\bf(\d+)\b', txt) if int(m) < 32})
        W('#define SAVE ' + ''.join(f'R.x[{i}]=x{i};' for i in xs) + ''.join(f'R.f[{i}]=f{i};' for i in fs) + '(void)0')
        W('#define LOAD ' + ''.join(f'x{i}=R.x[{i}];' for i in xs) + ''.join(f'f{i}=R.f[{i}];' for i in fs) + '(void)0')
        # around a call, by the psABI: the callee reads ra, sp, gp, tp and the argument registers, and
        # gives back a0/a1 and fa0/fa1 (and tp/gp: musl sets tp in a function); it keeps s0-s11 (it stores
        # and restores what it was given)
        cx = [i for i in xs if i in (1, 2, 3, 4) or 10 <= i <= 17]; cf = [i for i in fs if 10 <= i <= 17]
        if os.environ.get('RV2C_CALLX') == 'save': cx = [i for i in xs if i not in SREGS]; cf = [i for i in fs if i not in FSREGS]
        elif os.environ.get('RV2C_CALLX'): cx = [i for i in xs if i not in SREGS]; cf = [i for i in fs if i not in FSREGS]
        W('#define SAVEC ' + ''.join(f'R.x[{i}]=x{i};' for i in cx) + ''.join(f'R.f[{i}]=f{i};' for i in cf) + '(void)0')
        W('#define LOADC ' + ''.join(f'x{i}=R.x[{i}];' for i in xs if (i in (3, 4, 10, 11) if os.environ.get('RV2C_CALLX', 'save') == 'save' else i not in SREGS)) + ''.join(f'f{i}=R.f[{i}];' for i in fs if i in (10, 11)) + '(void)0')
        W(f'u64 c{ci}(u64 pc) {{')
        if xs: W('u64 ' + ','.join(f'x{i}=R.x[{i}]' for i in xs) + ';')
        if fs: W('u64 ' + ','.join(f'f{i}=R.f[{i}]' for i in fs) + ';')
        W('u32 budget=0xfff00000u; (void)budget;')
        W('dispatch:')
        if BUDGET: W('if(UNLIKELY(++budget==0)) goto out;')
        W('{ u64 o=pc-LO; unsigned k = (o < SPAN && !(o & 1)) ? rv_tab[o >> 1] : 0;')
        W('switch(k){')
        for p in dl:
            if p in mine: W(f'case {idx[p]}: goto L{p:x};')
        W('default: goto out; } }')
        W(txt)
        W('out:')
        W('SAVE; return pc; }')
        W('#undef SAVE'); W('#undef LOAD'); W('#undef SAVEC'); W('#undef LOADC')
    out = main_out; W = out.append
    for ci in range(len(chunks)): W(f'u64 c{ci}(u64 pc);')
    W('static u64 (*const rv_chunks[])(u64) = {' + ','.join(f'c{i}' for i in range(len(chunks))) + '};')
    W('u64 rv_call(u64 pc, u64 ret, u64 sp) {')
    W('for (;;) { u64 o = pc - LO; unsigned c = (o < SPAN && !(o & 1)) ? rv_ctab[o >> 1] : 0;')
    W('  if (!c) trap(pc, "no translated code at this address");')
    W('  pc = rv_chunks[c - 1](pc); if (UNLIKELY(exiting)) return 0; if (pc == ret && R.x[2] == sp) return pc; } }')
    W('int rv_run(u64 sp) {')
    W('u64 pc = rv_entry; R.x[2] = sp;')
    W('for (;;) { u64 o = pc - LO; unsigned c = (o < SPAN && !(o & 1)) ? rv_ctab[o >> 1] : 0;')
    W('  if (!c) trap(pc, "no translated code at this address");')
    W('  pc = rv_chunks[c - 1](pc); if (UNLIKELY(exiting)) return (int)R.x[10]; } }')
    print(f'rv2c: {len(chunks)} chunks, {len(leaves)} leaf functions, {COPIES[0]} copies', file=sys.stderr)
    os.makedirs(dst, exist_ok=True)
    open(f'{dst}/prog.h', 'w').write('\n'.join(hdr) + '\n')
    main_out[0] = '#include "prog.h"'
    open(f'{dst}/main.c', 'w').write('\n'.join(main_out) + '\n')
    for ci, f in enumerate(files): open(f'{dst}/c{ci}.c', 'w').write('#include "prog.h"\n' + '\n'.join(f) + '\n')
    print(f'rv2c: {len(code)} instructions ({sum(1 for p in code if code[p][0] is None)} undecoded), {len(dl)} dispatch targets, {len(labels)} labels', file=sys.stderr)

main()
