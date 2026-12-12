#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The A64 instructions tools/proofs/a64 proves, each once: its assembly, and what the Arm ARM says it does, as a
call of a64spec.h. One list, so the bytes that are lifted, the bytes that run in Unicorn and the statement proved
cannot drift apart.

  gen.py asm <out.s>               the forms, one instruction each, 4 bytes apart from BASE (llvm-mc, AArch64)
  gen.py one <text.bin> <out.txt>  `<address> <word>` per form, for `lifter --a64-one`
  gen.py glue <text.bin> <one> <out.h>  each form's specification, the C the lifter wrote for its word, the table
  gen.py list                      the forms, by group
  gen.py units                     the names of the prover's runs (-DPROVE_<unit>; a form alone is -DPROVE_ONE=<name>)

A form is one instruction at its own address, on X3 (the destination), X4, X5, X6, SP and XZR, from any state of
X0-X30, SP and NZCV. A branch is compared by where it goes: `--a64-one` writes `return <target>;` for one taken,
and the form's lifted function returns 1 when it falls through. A branch to a register (the group ibranch: BR, BLR,
RET and arm64e's BRAA, BLRAAZ, RETAB, ...) goes to `dispatch`, or calls a_run for BLR; emu.c runs them in Unicorn,
and the prover leaves them out (a call leaves the form: harness.c)."""
import struct
import sys

BASE = 0x400000
W = (32, 64)
CONDS = ['eq', 'ne', 'hs', 'lo', 'mi', 'pl', 'vs', 'vc', 'hi', 'ls', 'ge', 'lt', 'gt', 'le', 'al', 'nv']
SHIFTS = ['lsl', 'lsr', 'asr', 'ror']
EXTS = ['uxtb', 'uxth', 'uxtw', 'uxtx', 'sxtb', 'sxth', 'sxtw', 'sxtx']
ZR, SP = 31, 32

FORMS = []   # (group, name, assembly, spec statements)
# Where Unicorn 2.1 is wrong or lacks the instruction, emu.c compares the lifted C with the specification (which the
# prover checks it against) in its place
UNICORN_WRONG = set()
# forms that need Unicorn's exclusive monitor armed first: the word of an exclusive load of the same address (x4) into
# x9 (and x10), which emu.c runs before the form and whose registers it puts back
ARM = {}


def form(group, name, asm, spec):
    FORMS.append((group, name, asm, spec))


def r(n, w):
    """a register's name: n 0-30, ZR, SP"""
    if n == SP:
        return 'sp' if w == 64 else 'wsp'
    if n == ZR:
        return 'xzr' if w == 64 else 'wzr'
    return f'{"x" if w == 64 else "w"}{n}'


def g(n, w):
    return f'a_get(s,{n},{w})'


def put(n, w, v):
    return f'a_set(s,{n},{w},{v});'


def u(v):
    return f'0x{v & (2**64 - 1):x}ull'


# ---- add, adds, sub, subs: shifted register, extended register, immediate ----
def addsub(op, w, d, n, b_text, b_spec):
    sub, flags = op.startswith('sub'), op.endswith('s')
    b = f'~({b_spec})' if sub else f'({b_spec})'
    return f'{op} {r(d, w)}, {r(n, w)}, {b_text}', put(d, w, f'a_add(s,{w},{g(n, w)},{b},{int(sub)},{int(flags)})')


for w in W:
    for op in ('add', 'adds', 'sub', 'subs'):
        for k, sh in enumerate(SHIFTS[:3]):
            for amt in (0, 1, 13, w - 1):
                if amt == 0 and sh != 'lsl':
                    continue
                t = f'{r(5, w)}, {sh} #{amt}' if amt else r(5, w)
                form('addsub', f'{op}{w}_{sh}{amt}', *addsub(op, w, 3, 4, t, f'a_shift({g(5, w)},{k},{amt},{w})'))
        for k, ex in enumerate(EXTS):
            for amt in (0, 2, 4):
                m = 5
                mw = 64 if (w == 64 and ex in ('uxtx', 'sxtx')) else 32
                # (Rn and Rd of add and sub, Rn of adds and subs, are SP when 31 in this encoding)
                n = SP if amt == 2 else 4
                d = SP if (amt == 4 and op in ('add', 'sub')) else 3
                t = f'{r(m, mw)}, {ex} #{amt}' if amt else f'{r(m, mw)}, {ex}'
                form('addsub', f'{op}{w}_{ex}{amt}' + ('_sp' if SP in (n, d) else ''), *addsub(op, w, d, n, t, f'a_extend({g(m, mw)},{k},{amt},{w})'))
        for imm, sh in ((0, 0), (1, 0), (4095, 0), (1, 12), (4095, 12)):
            t = f'#{imm}, lsl #12' if sh else f'#{imm}'
            form('addsub', f'{op}{w}_imm{imm}_{sh}', *addsub(op, w, 3, 4, t, u(imm << sh)))
        d = ZR if op.endswith('s') else SP
        form('addsub', f'{op}{w}_imm_sp', *addsub(op, w, d, SP, '#16', '16'))
    form('addsub', f'cmp{w}', f'cmp {r(4, w)}, {r(5, w)}', f'(void)a_add(s,{w},{g(4, w)},~{g(5, w)},1,1);')
    form('addsub', f'cmn{w}_lsl3', f'cmn {r(4, w)}, {r(5, w)}, lsl #3', f'(void)a_add(s,{w},{g(4, w)},a_shift({g(5, w)},0,3,{w}),0,1);')
    form('addsub', f'cmp{w}_imm', f'cmp {r(4, w)}, #4095', f'(void)a_add(s,{w},{g(4, w)},~{u(4095)},1,1);')
    form('addsub', f'cmn{w}_imm', f'cmn {r(4, w)}, #1', f'(void)a_add(s,{w},{g(4, w)},1,0,1);')
    form('addsub', f'cmp{w}_sp', f'cmp {r(SP, w)}, {r(5, w)}' + (', uxtx' if w == 64 else ', uxtw'), f'(void)a_add(s,{w},{g(SP, w)},~{g(5, w)},1,1);')
    form('addsub', f'mov{w}_sp', f'mov {r(3, w)}, {r(SP, w)}', put(3, w, g(SP, w)))
    form('addsub', f'mov{w}_tosp', f'mov {r(SP, w)}, {r(4, w)}', put(SP, w, g(4, w)))
    for op, sub, flags in (('adc', 0, 0), ('adcs', 0, 1), ('sbc', 1, 0), ('sbcs', 1, 1)):
        b = f'~{g(5, w)}' if sub else g(5, w)
        form('addsub', f'{op}{w}', f'{op} {r(3, w)}, {r(4, w)}, {r(5, w)}', put(3, w, f'a_add(s,{w},{g(4, w)},{b},s->c,{flags})'))
    for op, flags in (('ngc', 0), ('ngcs', 1)):
        form('addsub', f'{op}{w}', f'{op} {r(3, w)}, {r(5, w)}', put(3, w, f'a_add(s,{w},0,~{g(5, w)},s->c,{flags})'))
    for op, flags in (('neg', 0), ('negs', 1)):
        form('addsub', f'{op}{w}', f'{op} {r(3, w)}, {r(5, w)}', put(3, w, f'a_add(s,{w},0,~{g(5, w)},1,{flags})'))
        form('addsub', f'{op}{w}_asr3', f'{op} {r(3, w)}, {r(5, w)}, asr #3', put(3, w, f'a_add(s,{w},0,~a_shift({g(5, w)},2,3,{w}),1,{flags})'))

# ---- logical: shifted register, bitmask immediate ----
LOGIC = {'and': ('&', 0, 0), 'orr': ('|', 0, 0), 'eor': ('^', 0, 0), 'ands': ('&', 0, 1),
         'bic': ('&', 1, 0), 'orn': ('|', 1, 0), 'eon': ('^', 1, 0), 'bics': ('&', 1, 1)}
BITMASKS = {32: (0xff, 0x7ffffff0, 0x55555555, 0xfffffffe, 0x80000001), 64: (0xff, 0x5555555555555555, 0xfffffffffffffffe, 0xffff0000ffff, 0x8000000000000001)}
for w in W:
    for op, (c, inv, flags) in LOGIC.items():
        for k, sh in enumerate(SHIFTS):
            for amt in (0, 1, w - 1):
                if amt == 0 and sh != 'lsl':
                    continue
                t = f'{r(5, w)}, {sh} #{amt}' if amt else r(5, w)
                b = f'a_shift({g(5, w)},{k},{amt},{w})'
                form('logic', f'{op}{w}_{sh}{amt}', f'{op} {r(3, w)}, {r(4, w)}, {t}', put(3, w, f'a_logic(s,{w},{g(4, w)}{c}{"~" if inv else ""}{b},{flags})'))
        if not inv:
            for i, m in enumerate(BITMASKS[w]):
                # (Rd of and, orr, eor with an immediate is SP when 31)
                d = SP if (i == 1 and op != 'ands') else 3
                form('logic', f'{op}{w}_imm{i}' + ('_sp' if d == SP else ''), f'{op} {r(d, w)}, {r(4, w)}, #{m:#x}', put(d, w, f'a_logic(s,{w},{g(4, w)}{c}{u(m)},{flags})'))
    form('logic', f'tst{w}', f'tst {r(4, w)}, {r(5, w)}, ror #7', f'(void)a_logic(s,{w},{g(4, w)}&a_shift({g(5, w)},3,7,{w}),1);')
    form('logic', f'tst{w}_imm', f'tst {r(4, w)}, #{BITMASKS[w][1]:#x}', f'(void)a_logic(s,{w},{g(4, w)}&{u(BITMASKS[w][1])},1);')
    form('logic', f'mvn{w}', f'mvn {r(3, w)}, {r(5, w)}', put(3, w, f'~{g(5, w)}'))
    form('logic', f'mvn{w}_lsr2', f'mvn {r(3, w)}, {r(5, w)}, lsr #2', put(3, w, f'~a_shift({g(5, w)},1,2,{w})'))
    form('logic', f'mov{w}_reg', f'mov {r(3, w)}, {r(5, w)}', put(3, w, g(5, w)))
    form('logic', f'mov{w}_bitmask', f'mov {r(3, w)}, #{BITMASKS[w][1]:#x}', put(3, w, u(BITMASKS[w][1])))

# ---- move wide ----
for w in W:
    for hw in range(w // 16):
        sh = 16 * hw
        form('move', f'movz{w}_{sh}', f'movz {r(3, w)}, #0x8765, lsl #{sh}', put(3, w, u(0x8765 << sh)))
        form('move', f'movn{w}_{sh}', f'movn {r(3, w)}, #0x8765, lsl #{sh}', put(3, w, f'~{u(0x8765 << sh)}'))
        form('move', f'movk{w}_{sh}', f'movk {r(3, w)}, #0x8765, lsl #{sh}', put(3, w, f'({g(3, w)}&~{u(0xffff << sh)})|{u(0x8765 << sh)}'))
    form('move', f'mov{w}_m2', f'mov {r(3, w)}, #-2', put(3, w, u(-2)))
    for sh in range(16, w, 16):   # (#0 with a shift: Capstone shows these as MOVZ and MOVN, not MOV)
        form('move', f'movz{w}_0_{sh}', f'movz {r(3, w)}, #0, lsl #{sh}', put(3, w, u(0)))
        form('move', f'movn{w}_0_{sh}', f'movn {r(3, w)}, #0, lsl #{sh}', put(3, w, f'~{u(0)}'))

# ---- bitfield: every alias of SBFM, BFM, UBFM, and the raw encodings on a grid of immr, imms ----
BFM = {'sbfm': (1, 1), 'bfm': (0, 0), 'ubfm': (1, 0)}   # inzero, extend


def bfm(op, w, immr, imms, d=3, n=4):
    z, e = BFM[op]
    return f'a_bfm(s,{w},{d},{n},{immr},{imms},{z},{e});'


for w in W:
    for a in (1, 13, w - 1):
        form('bitfield', f'lsl{w}_{a}', f'lsl {r(3, w)}, {r(4, w)}, #{a}', bfm('ubfm', w, (-a) % w, w - 1 - a))
        form('bitfield', f'lsr{w}_{a}', f'lsr {r(3, w)}, {r(4, w)}, #{a}', bfm('ubfm', w, a, w - 1))
        form('bitfield', f'asr{w}_{a}', f'asr {r(3, w)}, {r(4, w)}, #{a}', bfm('sbfm', w, a, w - 1))
    for lsb, width in ((0, 1), (3, 7), (0, w), (w - 1, 1), (5, w - 5), (8, 16)):
        form('bitfield', f'ubfx{w}_{lsb}_{width}', f'ubfx {r(3, w)}, {r(4, w)}, #{lsb}, #{width}', bfm('ubfm', w, lsb, lsb + width - 1))
        form('bitfield', f'sbfx{w}_{lsb}_{width}', f'sbfx {r(3, w)}, {r(4, w)}, #{lsb}, #{width}', bfm('sbfm', w, lsb, lsb + width - 1))
        form('bitfield', f'bfxil{w}_{lsb}_{width}', f'bfxil {r(3, w)}, {r(4, w)}, #{lsb}, #{width}', bfm('bfm', w, lsb, lsb + width - 1))
        if lsb + width <= w and not (lsb == 0 and width == w):
            form('bitfield', f'ubfiz{w}_{lsb}_{width}', f'ubfiz {r(3, w)}, {r(4, w)}, #{lsb}, #{width}', bfm('ubfm', w, (-lsb) % w, width - 1))
            form('bitfield', f'sbfiz{w}_{lsb}_{width}', f'sbfiz {r(3, w)}, {r(4, w)}, #{lsb}, #{width}', bfm('sbfm', w, (-lsb) % w, width - 1))
            form('bitfield', f'bfi{w}_{lsb}_{width}', f'bfi {r(3, w)}, {r(4, w)}, #{lsb}, #{width}', bfm('bfm', w, (-lsb) % w, width - 1))
    form('bitfield', f'bfc{w}', f'bfc {r(3, w)}, #4, #9', bfm('bfm', w, (-4) % w, 8, 3, ZR))
    for op in BFM:
        for immr in (0, 1, 7, w // 2, w - 1):
            for imms in (0, 1, 7, w // 2, w - 1):
                form('bitfield', f'{op}{w}_{immr}_{imms}', f'{op} {r(3, w)}, {r(4, w)}, #{immr}, #{imms}', bfm(op, w, immr, imms))
    for ext, bits in (('sxtb', 8), ('sxth', 16)):
        form('bitfield', f'{ext}{w}', f'{ext} {r(3, w)}, {r(4, 32)}', put(3, w, f'a_sext({g(4, w)},{bits},{w})'))
form('bitfield', 'sxtw64', 'sxtw x3, w4', put(3, 64, f'a_sext({g(4, 64)},32,64)'))
form('bitfield', 'uxtb32', 'uxtb w3, w4', put(3, 32, f'{g(4, 32)}&0xff'))
form('bitfield', 'uxth32', 'uxth w3, w4', put(3, 32, f'{g(4, 32)}&0xffff'))

# ---- extract, shifts by register, one-source ----
for w in W:
    for lsb in (0, 1, w - 1):
        # EXTR: (Rn:Rm)<lsb+w-1:lsb>
        form('extract', f'extr{w}_{lsb}', f'extr {r(3, w)}, {r(4, w)}, {r(5, w)}, #{lsb}',
             put(3, w, f'(uint64_t)((((a_nat){g(4, w)}<<{w})|{g(5, w)})>>{lsb})'))
    for a in (1, w - 1):
        form('extract', f'ror{w}_{a}', f'ror {r(3, w)}, {r(4, w)}, #{a}', put(3, w, f'a_ror({g(4, w)},{a},{w})'))
    for k, op in enumerate(('lslv', 'lsrv', 'asrv', 'rorv')):
        # the shift is Rm modulo the width (ShiftReg with UInt(X[m]) MOD datasize)
        form('shiftv', f'{op}{w}', f'{op} {r(3, w)}, {r(4, w)}, {r(5, w)}', put(3, w, f'a_shift({g(4, w)},{k},(unsigned)({g(5, w)}%{w}),{w})'))
    form('one', f'clz{w}', f'clz {r(3, w)}, {r(4, w)}', put(3, w, f'a_clz({g(4, w)},{w})'))
    form('one', f'cls{w}', f'cls {r(3, w)}, {r(4, w)}', put(3, w, f'a_cls({g(4, w)},{w})'))
    form('one', f'rbit{w}', f'rbit {r(3, w)}, {r(4, w)}', put(3, w, f'a_rbit({g(4, w)},{w})'))
    form('one', f'rev{w}', f'rev {r(3, w)}, {r(4, w)}', put(3, w, f'a_rev({g(4, w)},{w},{w})'))
    form('one', f'rev16_{w}', f'rev16 {r(3, w)}, {r(4, w)}', put(3, w, f'a_rev({g(4, w)},16,{w})'))
form('one', 'rev32_64', 'rev32 x3, x4', put(3, 64, f'a_rev({g(4, 64)},32,64)'))

# ---- multiply, divide ----
for w in W:
    form('mul', f'madd{w}', f'madd {r(3, w)}, {r(4, w)}, {r(5, w)}, {r(6, w)}', put(3, w, f'(uint64_t)((a_nat){g(6, w)}+(a_nat){g(4, w)}*{g(5, w)})'))
    form('mul', f'msub{w}', f'msub {r(3, w)}, {r(4, w)}, {r(5, w)}, {r(6, w)}', put(3, w, f'(uint64_t)((a_nat){g(6, w)}-(a_nat){g(4, w)}*{g(5, w)})'))
    form('mul', f'mul{w}', f'mul {r(3, w)}, {r(4, w)}, {r(5, w)}', put(3, w, f'(uint64_t)((a_nat){g(4, w)}*{g(5, w)})'))
    form('mul', f'mneg{w}', f'mneg {r(3, w)}, {r(4, w)}, {r(5, w)}', put(3, w, f'(uint64_t)(0-(a_nat){g(4, w)}*{g(5, w)})'))
    form('div', f'udiv{w}', f'udiv {r(3, w)}, {r(4, w)}, {r(5, w)}', put(3, w, f'a_udiv({g(4, w)},{g(5, w)},{w})'))
    form('div', f'sdiv{w}', f'sdiv {r(3, w)}, {r(4, w)}, {r(5, w)}', put(3, w, f'a_sdiv({g(4, w)},{g(5, w)},{w})'))
for sg in ('s', 'u'):
    a = (lambda n: f'(a_int)a_sint({g(n, 32)},32)') if sg == 's' else (lambda n: f'(a_int){g(n, 32)}')
    p = f'{a(4)}*{a(5)}'
    form('mul', f'{sg}maddl', f'{sg}maddl x3, w4, w5, x6', put(3, 64, f'(uint64_t)((a_int){g(6, 64)}+{p})'))
    form('mul', f'{sg}msubl', f'{sg}msubl x3, w4, w5, x6', put(3, 64, f'(uint64_t)((a_int){g(6, 64)}-{p})'))
    form('mul', f'{sg}mull', f'{sg}mull x3, w4, w5', put(3, 64, f'(uint64_t)({p})'))
    form('mul', f'{sg}mnegl', f'{sg}mnegl x3, w4, w5', put(3, 64, f'(uint64_t)(-({p}))'))
    form('mul', f'{sg}mulh', f'{sg}mulh x3, x4, x5', put(3, 64, f'a_mulh({g(4, 64)},{g(5, 64)},{int(sg == "s")})'))

# ---- conditional select and compare ----
for w in W:
    for c, cn in enumerate(CONDS):
        form('csel', f'csel{w}_{cn}', f'csel {r(3, w)}, {r(4, w)}, {r(5, w)}, {cn}', put(3, w, f'a_cond(s,{c})?{g(4, w)}:{g(5, w)}'))
        form('ccmp', f'ccmp{w}_{cn}', f'ccmp {r(4, w)}, {r(5, w)}, #{c % 16:d}, {cn}',
             f'if(a_cond(s,{c}))(void)a_add(s,{w},{g(4, w)},~{g(5, w)},1,1);else{{s->n={c >> 3 & 1};s->z={c >> 2 & 1};s->c={c >> 1 & 1};s->v={c & 1};}}')
    for c, cn in enumerate(CONDS):
        if c % 4 != 1 and cn not in ('al', 'nv'):
            continue
        form('csel', f'csinc{w}_{cn}', f'csinc {r(3, w)}, {r(4, w)}, {r(5, w)}, {cn}', put(3, w, f'a_cond(s,{c})?{g(4, w)}:{g(5, w)}+1'))
        form('csel', f'csinv{w}_{cn}', f'csinv {r(3, w)}, {r(4, w)}, {r(5, w)}, {cn}', put(3, w, f'a_cond(s,{c})?{g(4, w)}:~{g(5, w)}'))
        form('csel', f'csneg{w}_{cn}', f'csneg {r(3, w)}, {r(4, w)}, {r(5, w)}, {cn}', put(3, w, f'a_cond(s,{c})?{g(4, w)}:0-{g(5, w)}'))
    for c, cn in enumerate(CONDS[:14]):
        if c % 3:
            continue
        form('csel', f'cset{w}_{cn}', f'cset {r(3, w)}, {cn}', put(3, w, f'a_cond(s,{c})?1:0'))
        form('csel', f'csetm{w}_{cn}', f'csetm {r(3, w)}, {cn}', put(3, w, f'a_cond(s,{c})?~0ull:0'))
        form('csel', f'cinc{w}_{cn}', f'cinc {r(3, w)}, {r(4, w)}, {cn}', put(3, w, f'a_cond(s,{c})?{g(4, w)}+1:{g(4, w)}'))
        form('csel', f'cinv{w}_{cn}', f'cinv {r(3, w)}, {r(4, w)}, {cn}', put(3, w, f'a_cond(s,{c})?~{g(4, w)}:{g(4, w)}'))
        form('csel', f'cneg{w}_{cn}', f'cneg {r(3, w)}, {r(4, w)}, {cn}', put(3, w, f'a_cond(s,{c})?0-{g(4, w)}:{g(4, w)}'))
    for c, cn in enumerate(CONDS):
        if c % 5 and cn != 'nv':
            continue
        nzcv = (c * 7) % 16
        form('ccmp', f'ccmn{w}_{cn}', f'ccmn {r(4, w)}, {r(5, w)}, #{nzcv}, {cn}',
             f'if(a_cond(s,{c}))(void)a_add(s,{w},{g(4, w)},{g(5, w)},0,1);else{{s->n={nzcv >> 3 & 1};s->z={nzcv >> 2 & 1};s->c={nzcv >> 1 & 1};s->v={nzcv & 1};}}')
        form('ccmp', f'ccmp{w}_imm_{cn}', f'ccmp {r(4, w)}, #31, #{nzcv}, {cn}',
             f'if(a_cond(s,{c}))(void)a_add(s,{w},{g(4, w)},~31ull,1,1);else{{s->n={nzcv >> 3 & 1};s->z={nzcv >> 2 & 1};s->c={nzcv >> 1 & 1};s->v={nzcv & 1};}}')
        form('ccmp', f'ccmn{w}_imm_{cn}', f'ccmn {r(4, w)}, #5, #{nzcv}, {cn}',
             f'if(a_cond(s,{c}))(void)a_add(s,{w},{g(4, w)},5,0,1);else{{s->n={nzcv >> 3 & 1};s->z={nzcv >> 2 & 1};s->c={nzcv >> 1 & 1};s->v={nzcv & 1};}}')

# ---- branches and addresses: where the next instruction is ----
for c, cn in enumerate(CONDS):
    form('branch', f'b_{cn}', f'b.{cn} .+0x40', f'if(a_cond(s,{c}))s->next=s->pc+0x40;')
form('branch', 'b_ne_back', 'b.ne .-0x100', 'if(a_cond(s,1))s->next=s->pc-0x100;')
for w in W:
    form('branch', f'cbz{w}', f'cbz {r(4, w)}, .+0x80', f'if({g(4, w)}==0)s->next=s->pc+0x80;')
    form('branch', f'cbnz{w}', f'cbnz {r(4, w)}, .-0x80', f'if({g(4, w)}!=0)s->next=s->pc-0x80;')
for bit in (0, 5, 31, 32, 63):
    rg = r(4, 64 if bit >= 32 else 32)
    form('branch', f'tbz{bit}', f'tbz {rg}, #{bit}, .+0x20', f'if(!({g(4, 64)}>>{bit}&1))s->next=s->pc+0x20;')
    form('branch', f'tbnz{bit}', f'tbnz {rg}, #{bit}, .-0x20', f'if({g(4, 64)}>>{bit}&1)s->next=s->pc-0x20;')
form('branch', 'b', 'b .+0x1000', 's->next=s->pc+0x1000;')
form('address', 'adr', 'adr x3, .-0x1234', put(3, 64, 's->pc-0x1234'))
form('address', 'adr_fwd', 'adr x3, .+0xfffff', put(3, 64, 's->pc+0xfffff'))
form('address', 'adrp', 'adrp x3, #0x5000', put(3, 64, '(s->pc&~0xfffull)+0x5000'))
form('address', 'adrp_back', 'adrp x3, #-0x100000000', put(3, 64, '(s->pc&~0xfffull)-0x100000000ull'))

# ---- loads and stores: an address from X4 (or SP), an offset, an index in X5; X3 and X6 the data ----
def ea(kind, n, off):
    """the address: kind 'imm' (offset), 'pre', 'post' (the base, written back with base + offset), or an index
    register's text with its ExtendReg operands ('x5', 'w5, uxtw #2', ...) in off: (text, type, shift, width)"""
    b = g(n, 64)
    if kind == 'reg':
        text, typ, sh, mw = off
        return f'[{r(n, 64)}, {text}]', f'{b}+a_extend({g(5, mw)},{typ},{sh},64)', ''
    if kind == 'imm':
        return (f'[{r(n, 64)}, #{off}]' if off else f'[{r(n, 64)}]'), f'{b}+{u(off)}', ''
    if kind == 'pre':
        return f'[{r(n, 64)}, #{off}]!', f'{b}+{u(off)}', put(n, 64, 'a_')
    return f'[{r(n, 64)}], #{off}', b, put(n, 64, f'a_+{u(off)}')


def mem(name, op, kind, off, t=3, n=4, t2=None):
    """op: the mnemonic; its size, sign and destination width come from the table below"""
    size, sign, w = MEMOPS[op]
    text, addr, wb = ea(kind, n, off)
    if op.startswith(('ldar', 'ldxr', 'ldaxr', 'stlr')):
        addr = f'a_aligned(s,{addr},{size})'
    regs = r(t, w) + (f', {r(t2, w)}' if t2 is not None else '')
    if op.startswith('ld'):
        def ld(rt, a):
            v = f'a_load(s,{a},{size})'
            return put(rt, w, f'a_sext({v},{8 * size},{w})' if sign else v)
        body = ld(t, 'a_') + (ld(t2, f'a_+{size}') if t2 is not None else '')
    else:
        body = f'a_store(s,a_,{size},{g(t, w)});' + (f'a_store(s,a_+{size},{size},{g(t2, w)});' if t2 is not None else '')
    form('mem', name, f'{op} {regs}, {text}', f'{{uint64_t a_={addr};{body}{wb}}}')


MEMOPS = {'ldr': (8, 0, 64), 'ldrw': (4, 0, 32), 'ldrb': (1, 0, 32), 'ldrh': (2, 0, 32), 'ldrsbw': (1, 1, 32), 'ldrsbx': (1, 1, 64),
          'ldrshw': (2, 1, 32), 'ldrshx': (2, 1, 64), 'ldrsw': (4, 1, 64), 'str': (8, 0, 64), 'strw': (4, 0, 32), 'strb': (1, 0, 32),
          'strh': (2, 0, 32), 'ldp': (8, 0, 64), 'ldpw': (4, 0, 32), 'ldpsw': (4, 1, 64), 'stp': (8, 0, 64), 'stpw': (4, 0, 32),
          'ldur': (8, 0, 64), 'ldurw': (4, 0, 32), 'ldursbx': (1, 1, 64), 'stur': (8, 0, 64), 'sturh': (2, 0, 32),
          'ldar': (8, 0, 64), 'ldarw': (4, 0, 32), 'ldxr': (8, 0, 64), 'ldaxrb': (1, 0, 32), 'stlr': (8, 0, 64), 'stlrw': (4, 0, 32)}
_mem = mem


def mem(name, op, kind, off, t=3, n=4, t2=None):   # (one mnemonic per assembly: ldrw is ldr on a W register)
    real = {'ldrw': 'ldr', 'strw': 'str', 'ldrsbw': 'ldrsb', 'ldrsbx': 'ldrsb', 'ldrshw': 'ldrsh', 'ldrshx': 'ldrsh', 'ldpw': 'ldp',
            'stpw': 'stp', 'ldurw': 'ldur', 'ldursbx': 'ldursb', 'ldarw': 'ldar', 'stlrw': 'stlr'}.get(op, op)
    n0 = len(FORMS)
    _mem(name, op, kind, off, t, n, t2)
    g_, nm, text, spec = FORMS[n0]
    FORMS[n0] = (g_, nm, real + text[len(op):], spec)


for op, offs in (('ldr', (0, 8, 32760)), ('ldrw', (4, 16380)), ('ldrb', (0, 4095)), ('ldrh', (2, 8190)), ('ldrsbw', (1,)), ('ldrsbx', (4095,)),
                 ('ldrshw', (6,)), ('ldrshx', (8190,)), ('ldrsw', (4, 16380)), ('str', (0, 32760)), ('strw', (4,)), ('strb', (4095,)), ('strh', (2,))):
    for off in offs:
        mem(f'{op}_imm{off}', op, 'imm', off)
for op, off in (('ldur', -1), ('ldur', 255), ('ldurw', -256), ('ldursbx', -3), ('stur', -8), ('sturh', 7)):
    mem(f'{op}_{"m" if off < 0 else ""}{abs(off)}', op, 'imm', off)
for op in ('ldr', 'ldrw', 'ldrb', 'ldrsbx', 'ldrsw', 'str', 'strw', 'strb', 'strh'):
    mem(f'{op}_pre', op, 'pre', -16)
    mem(f'{op}_post', op, 'post', 24)
mem('ldrb_post_m1', 'ldrb', 'post', -1)
mem('ldr_pre_255', 'ldr', 'pre', 255)
for op, idx in (('ldr', ('x5', 3, 0, 64)), ('ldr', ('x5, lsl #3', 3, 3, 64)), ('ldrw', ('w5, uxtw #2', 2, 2, 32)), ('ldr', ('w5, sxtw', 6, 0, 32)),
                ('ldrb', ('x5', 3, 0, 64)), ('ldrb', ('w5, sxtw', 6, 0, 32)), ('ldrshx', ('x5, lsl #1', 3, 1, 64)), ('ldrsw', ('x5, sxtx #2', 7, 2, 64)),
                ('str', ('w5, sxtw #3', 6, 3, 32)), ('strh', ('x5', 3, 0, 64)), ('strb', ('w5, uxtw', 2, 0, 32))):
    mem(f'{op}_reg_' + idx[0].replace(', ', '_').replace(' #', ''), op, 'reg', idx)
mem('ldr_sp', 'ldr', 'imm', 8, n=SP)
mem('str_sp_pre', 'str', 'pre', -16, n=SP)
mem('str_zr', 'str', 'imm', 0, t=ZR)
mem('ldr_zr', 'ldr', 'imm', 8, t=ZR)
for op, kind, off in (('ldp', 'imm', 16), ('ldp', 'pre', -16), ('ldp', 'post', 504), ('ldpw', 'imm', -8), ('ldpsw', 'imm', 0), ('ldpsw', 'post', 8),
                      ('stp', 'imm', 504), ('stp', 'pre', -32), ('stp', 'post', 16), ('stpw', 'imm', 4), ('stpw', 'post', 8)):
    mem(f'{op}_{kind}{"m" if off < 0 else ""}{abs(off)}', op, kind, off, t2=6)
mem('ldp_fp_lr_sp_post', 'ldp', 'post', 16, t=29, n=SP, t2=30)
mem('stp_fp_lr_sp_pre', 'stp', 'pre', -32, t=29, n=SP, t2=30)
mem('stp_zr', 'stp', 'imm', 0, t=ZR, t2=ZR)
for op in ('ldar', 'ldarw', 'ldxr', 'ldaxrb', 'stlr', 'stlrw'):
    mem(op, op, 'imm', 0)

# ---- arm64e and FEAT_LRCPC: what an iOS arm64e program has (llvm-mc -mattr=+v8.3a,+rcpc,+rcpc-immo,+jsconv). With
# the pointer authentication keys off, as kwemu runs arm64e (Unicorn's max CPU, its keys not enabled, is the same):
# PAC* and AUT* change nothing, LDRAA/LDRAB are LDR with a scaled offset; LDAPR is LDAR, LDAPUR/STLUR LDUR/STUR ----
for op in ('pacia', 'pacib', 'pacda', 'pacdb', 'autia', 'autib', 'autda', 'autdb'):
    form('pauth', op, f'{op} x3, x4', '')
    form('pauth', f'{op}_sp', f'{op} x3, sp', '')
for op in ('paciza', 'pacizb', 'pacdza', 'pacdzb', 'autiza', 'autizb', 'autdza', 'autdzb'):
    form('pauth', op, f'{op} x3', '')
MEMOPS.update({'ldraa': (8, 0, 64), 'ldrab': (8, 0, 64), 'ldapr': (8, 0, 64), 'ldaprw': (4, 0, 32), 'ldaprb': (1, 0, 32), 'ldaprh': (2, 0, 32),
               'ldapur': (8, 0, 64), 'ldapurw': (4, 0, 32), 'ldapurb': (1, 0, 32), 'ldapurh': (2, 0, 32), 'ldapursbw': (1, 1, 32),
               'ldapursbx': (1, 1, 64), 'ldapurshw': (2, 1, 32), 'ldapurshx': (2, 1, 64), 'ldapursw': (4, 1, 64), 'stlur': (8, 0, 64),
               'stlurw': (4, 0, 32), 'stlurb': (1, 0, 32), 'stlurh': (2, 0, 32), 'ldarh': (2, 0, 32), 'stlrh': (2, 0, 32),
               'ldaxrh': (2, 0, 32), 'ldxrh': (2, 0, 32)})
_mem2 = mem


def mem(name, op, kind, off, t=3, n=4, t2=None):
    real = {'ldaprw': 'ldapr', 'ldapurw': 'ldapur', 'ldapursbw': 'ldapursb', 'ldapursbx': 'ldapursb', 'ldapurshw': 'ldapursh',
            'ldapurshx': 'ldapursh', 'stlurw': 'stlur'}.get(op, op)
    n0 = len(FORMS)
    _mem2(name, op, kind, off, t, n, t2)
    g_, nm, text, spec = FORMS[n0]
    if op.startswith(('ldap', 'stlur')):   # (the alignment LDAR has: Unicorn faults on an unaligned one)
        spec = spec.replace('{uint64_t a_=', f'{{uint64_t a_=a_aligned(s,', 1).replace(';', f',{MEMOPS[op][0]});', 1)
    FORMS[n0] = (g_, nm, real + text[len(op):], spec)


for kind, off in (('imm', 0), ('imm', 8), ('imm', -4096), ('imm', 4088), ('pre', -16), ('pre', 8)):
    for op in ('ldraa', 'ldrab'):
        mem(f'{op}_{kind}{"m" if off < 0 else ""}{abs(off)}', op, kind, off)
for op in ('ldapr', 'ldaprw', 'ldaprb', 'ldaprh', 'ldarh', 'stlrh', 'ldaxrh', 'ldxrh'):
    mem(op, op, 'imm', 0)
for op, off in (('ldapur', -8), ('ldapur', 248), ('ldapurw', -4), ('ldapurb', 3), ('ldapurh', -2), ('ldapursbw', -1), ('ldapursbx', 5),
                ('ldapurshw', 6), ('ldapurshx', -6), ('ldapursw', 12), ('stlur', -16), ('stlurw', 4), ('stlurb', 7), ('stlurh', -2)):
    mem(f'{op}_{"m" if off < 0 else ""}{abs(off)}', op, 'imm', off)
# LDTR*, STTR*: the unprivileged loads and stores, which at EL0 are the program's own LDUR* and STUR*
MEMOPS.update({'ldtr': (8, 0, 64), 'ldtrw': (4, 0, 32), 'ldtrb': (1, 0, 32), 'ldtrh': (2, 0, 32), 'ldtrsbw': (1, 1, 32), 'ldtrsbx': (1, 1, 64),
               'ldtrshw': (2, 1, 32), 'ldtrshx': (2, 1, 64), 'ldtrsw': (4, 1, 64), 'sttr': (8, 0, 64), 'sttrw': (4, 0, 32), 'sttrb': (1, 0, 32),
               'sttrh': (2, 0, 32)})
for op, off in (('ldtr', 8), ('ldtr', -256), ('ldtrw', 255), ('ldtrb', -1), ('ldtrh', 2), ('ldtrsbw', 0), ('ldtrsbx', -7), ('ldtrshw', 6),
                ('ldtrshx', -2), ('ldtrsw', 4), ('sttr', -8), ('sttrw', 0), ('sttrb', 1), ('sttrh', -2)):
    n0 = len(FORMS)
    mem(f'{op}_{"m" if off < 0 else ""}{abs(off)}', op, 'imm', off)
    real = {'ldtrw': 'ldtr', 'ldtrsbw': 'ldtrsb', 'ldtrsbx': 'ldtrsb', 'ldtrshw': 'ldtrsh', 'ldtrshx': 'ldtrsh', 'sttrw': 'sttr'}.get(op, op)
    g_, nm, text, spec = FORMS[n0]
    FORMS[n0] = (g_, nm, real + text[len(op):], spec)

# ---- LSE atomics (FEAT_LSE, in all arm64e code), exclusive pairs, CRC32, barriers. The atomics' base in X4 is
# 16-byte aligned (emu.c: the forms named lse_*), as the manual faults on an unaligned one ----
def lse(name, text, size, w, body):
    mask = u(2 ** (8 * size) - 1)
    form('atomic', 'lse_' + name, text, f'{{uint64_t a_=a_aligned(s,{g(4, 64)},{size});uint64_t o_=a_load(s,a_,{size});uint64_t v_={g(3, w)}&{mask};'
         + body.replace('MASK', mask) + '}')


LSEOPS = {'add': 'o_+v_', 'clr': 'o_&~v_', 'eor': 'o_^v_', 'set': 'o_|v_',
          'smax': '(int64_t)a_sext(v_,B,64)>(int64_t)a_sext(o_,B,64)?v_:o_', 'smin': '(int64_t)a_sext(v_,B,64)<(int64_t)a_sext(o_,B,64)?v_:o_',
          'umax': 'v_>o_?v_:o_', 'umin': 'v_<o_?v_:o_'}
# A compare-and-swap whose compare fails stores nothing; here it stores the old value back, which leaves the same
# memory (one thread) and keeps the number of stores fixed: with a store only on a match, CBMC took 90 s and 5 GB a form.
for k, (size, sfx, w) in enumerate(((8, '', 64), (4, '', 32), (2, 'h', 32), (1, 'b', 32))):
    ord_ = ('', 'a', 'l', 'al')
    o = lambda j: ord_[(j + k) % 4]
    lse(f'cas{o(0)}{sfx}{w}', f'cas{o(0)}{sfx} {r(3, w)}, {r(6, w)}, [x4]', size, w,
        f'a_store(s,a_,{size},o_==v_?{g(6, w)}:o_);{put(3, w, "o_")}')
    lse(f'swp{o(1)}{sfx}{w}', f'swp{o(1)}{sfx} {r(3, w)}, {r(6, w)}, [x4]', size, w, f'a_store(s,a_,{size},v_);{put(6, w, "o_")}')
    for j, (op, e) in enumerate(LSEOPS.items()):
        if op in ('smax', 'smin') and size < 8:   # (Unicorn, QEMU 5.0, compares a narrower one unsigned: it keeps -16 in
            UNICORN_WRONG.add(f'lse_ld{op}{o(j)}{sfx}{w}')   # memory for ldsmax w of 5)
        e = e.replace('B', str(8 * size))
        lse(f'ld{op}{o(j)}{sfx}{w}', f'ld{op}{o(j)}{sfx} {r(3, w)}, {r(6, w)}, [x4]', size, w, f'a_store(s,a_,{size},({e})&MASK);{put(6, w, "o_")}')
    for op in ('add', 'umax'):
        e = LSEOPS[op].replace('B', str(8 * size))
        so = ('', 'l')[k % 2]   # (ST<op> has no acquire form)
        lse(f'st{op}{so}{sfx}{w}', f'st{op}{so}{sfx} {r(3, w)}, [x4]', size, w, f'a_store(s,a_,{size},({e})&MASK);')
for w, size in ((64, 8), (32, 4)):
    form('atomic', f'lse_caspal{w}', f'caspal {r(2, w)}, {r(3, w)}, {r(6, w)}, {r(7, w)}, [x4]',
         f'{{uint64_t a_=a_aligned(s,{g(4, 64)},{2 * size});uint64_t o0_=a_load(s,a_,{size}),o1_=a_load(s,a_+{size},{size});'
         f'{{int e_=o0_=={g(2, w)}&&o1_=={g(3, w)};a_store(s,a_,{size},e_?{g(6, w)}:o0_);a_store(s,a_+{size},{size},e_?{g(7, w)}:o1_);}}'
         f'{put(2, w, "o0_")}{put(3, w, "o1_")}}}')
    for op in ('ldaxp', 'ldxp'):
        form('atomic', f'lse_{op}{w}', f'{op} {r(3, w)}, {r(6, w)}, [x4]',
             f'{{uint64_t a_=a_aligned(s,{g(4, 64)},{2 * size});{put(3, w, f"a_load(s,a_,{size})")}{put(6, w, f"a_load(s,a_+{size},{size})")}}}')
# The exclusive stores in the lifter's one-thread model, not the Arm ARM's: a store always happens and its status is 0.
# That is the Arm ARM's store after an exclusive load of the same address with nothing between, so emu.c runs one
# first in Unicorn (ARM: LDXR, LDXRB, LDXRH or LDXP into x9 and x10, put back after), and Unicorn's monitor checks the
# store's data and status. A store with no exclusive load before it fails on hardware (status 1, nothing stored):
# the lifter does not model that, and nothing here checks it.
def ldxr(size):   # LDXR{B,H} x9/w9, [x4]: size 31:30, 001000 0 L=1 0 Rs=11111 o0=0 Rt2=11111 Rn Rt
    return {1: 0, 2: 1, 4: 2, 8: 3}[size] << 30 | 0x085F7C00 | 4 << 5 | 9
def ldxp(size):   # LDXP x9, x10, [x4] (w9, w10 for 4): 1 sz 001000 0 L=1 1 Rs=11111 o0=0 Rt2 Rn Rt
    return 1 << 31 | (size == 8) << 30 | 0x087F0000 | 10 << 10 | 4 << 5 | 9
for op, size, w in (('stxr', 8, 64), ('stlxr', 4, 32), ('stxrb', 1, 32), ('stlxrb', 1, 32), ('stxrh', 2, 32), ('stlxrh', 2, 32)):
    form('atomic', f'lse_{op}{w}', f'{op} w5, {r(3, w)}, [x4]',
         f'{{uint64_t a_=a_aligned(s,{g(4, 64)},{size});a_store(s,a_,{size},{g(3, w)}&{u(2 ** (8 * size) - 1)});{put(5, 32, "0")}}}')
    ARM[f'lse_{op}{w}'] = ldxr(size)
for op, size, w in (('stxp', 8, 64), ('stlxp', 4, 32)):
    form('atomic', f'lse_{op}{w}', f'{op} w5, {r(3, w)}, {r(6, w)}, [x4]',
         f'{{uint64_t a_=a_aligned(s,{g(4, 64)},{2 * size});a_store(s,a_,{size},{g(3, w)});a_store(s,a_+{size},{size},{g(6, w)});{put(5, 32, "0")}}}')
    ARM[f'lse_{op}{w}'] = ldxp(size)
for c, poly in (('', 0xedb88320), ('c', 0x82f63b78)):
    for sfx, n, w in (('b', 1, 32), ('h', 2, 32), ('w', 4, 32), ('x', 8, 64)):
        form('crc', f'crc32{c}{sfx}', f'crc32{c}{sfx} w3, w4, {r(5, w)}',
             f'{{uint32_t c_={g(4, 32)};uint64_t v_={g(5, w)};for(int i_=0;i_<{8 * n};i_++)c_=(c_>>1)^(((c_^(uint32_t)(v_>>i_))&1)?0x{poly:x}u:0);{put(3, 32, "c_")}}}')
form('flagm', 'cfinv', 'cfinv', 's->c^=1;')
form('flagm', 'axflag', 'axflag', '{unsigned v_=s->v;s->z|=v_;s->c&=!v_;s->n=0;s->v=0;}')
form('flagm', 'xaflag', 'xaflag', '{unsigned c_=s->c,z_=s->z;s->n=!(c_|z_);s->z=z_&c_;s->c=c_|z_;s->v=!c_&z_;}')
for b, nm in ((8, 'setf8'), (16, 'setf16')):
    form('flagm', nm, f'{nm} w4', f'{{uint64_t t_={g(4, 32)};s->n=(t_>>{b - 1})&1;s->z=(t_&a_mask({b}))==0;s->v=((t_>>{b})^(t_>>{b - 1}))&1;}}')
for sh, mk in ((0, 15), (1, 8), (5, 6), (31, 1), (63, 15), (40, 9)):
    form('flagm', f'rmif_{sh}_{mk}', f'rmif x4, #{sh}, #{mk}',
         f'{{uint64_t t_=a_ror({g(4, 64)},{sh},64);' + ''.join(f's->{f}=(t_>>{k})&1;' for k, f in ((3, 'n'), (2, 'z'), (1, 'c'), (0, 'v')) if mk >> k & 1) + '}')
for t in ('isb', 'dsb ish', 'dsb sy', 'dsb ishst'):
    form('barrier', t.replace(' ', '_'), t, '')


# ---- pointer authentication's other forms with the keys off: XPACI and XPACD strip a code, bits 54:48 set to bit 55
# (the Arm ARM's Strip, with Linux's 48-bit addresses and top byte ignored; emu.c draws X3 and X30 with bits 63:48 all
# bit 55, as Unicorn strips without the top byte ignored), and the HINT-space ones change nothing ----
for op in ('xpaci', 'xpacd'):
    form('pauth', op, f'{op} x3', f'{{uint64_t x_={g(3, 64)};a_set(s,3,64,(x_&~(0x7fULL<<48))|((0ULL-((x_>>55)&1))&(0x7fULL<<48)));}}')
for op in ('paciasp', 'autiasp', 'pacibsp', 'autibsp', 'paciaz', 'autibz', 'pacia1716', 'autib1716', 'xpaclri'):
    form('pauth', op, op, '')

# ---- branches to a register, arm64e's too: BRAA and the rest branch to the register itself with the keys off ----
for op, z in (('br', 0), ('braa', 0), ('brab', 0), ('braaz', 1), ('brabz', 1)):
    t = f'{op} x4' + ('' if op == 'br' or z else (', x5' if op == 'braa' else ', sp'))
    form('ibranch', op, t, f's->next={g(4, 64)};')
for op, z in (('blr', 0), ('blraa', 0), ('blrab', 0), ('blraaz', 1), ('blrabz', 1)):
    t = f'{op} x4' + ('' if op == 'blr' or z else (', x5' if op == 'blraa' else ', sp'))
    form('ibranch', op, t, f'{{uint64_t t_={g(4, 64)};{put(30, 64, "s->pc+4")}s->next=t_;}}')
form('ibranch', 'blr_x30', 'blr x30', f'{{uint64_t t_={g(30, 64)};{put(30, 64, "s->pc+4")}s->next=t_;}}')
form('ibranch', 'blraaz_x30', 'blraaz x30', f'{{uint64_t t_={g(30, 64)};{put(30, 64, "s->pc+4")}s->next=t_;}}')
for op in ('ret', 'retaa', 'retab'):
    form('ibranch', op, op, f's->next={g(30, 64)};')
form('ibranch', 'ret_x4', 'ret x4', f's->next={g(4, 64)};')

# ---- TPIDRRO_EL0: Darwin's thread pointer; 0 when a form starts, as in Unicorn (the runtime's SVC80 sets it from xnu's
# platform call, tests/a64svc) ----
form('sysreg', 'mrs_tpidrro', 'mrs x3, tpidrro_el0', put(3, 64, '0'))
form('sysreg', 'mrs_cntfrq', 'mrs x3, cntfrq_el0', put(3, 64, '24000000'))   # (Apple's 24 MHz, as the runtimes' CNTVCT; QEMU has its own)
UNICORN_WRONG.add('mrs_cntfrq')   # (not wrong: a platform's value, QEMU's in Unicorn)
# PSTATE's DIT and SSBS: 0 when a form starts, as Unicorn's; MSR changes no register
form('sysreg', 'mrs_dit', 'mrs x3, dit', put(3, 64, '0'))
form('sysreg', 'mrs_ssbs', 'mrs x3, ssbs', put(3, 64, '0'))
for t, n in (('msr dit, #1', 'msr_dit_1'), ('msr dit, x4', 'msr_dit_x4'), ('msr ssbs, #0', 'msr_ssbs_0'), ('msr ssbs, x4', 'msr_ssbs_x4'),
             ('dc cvau, x4', 'dc_cvau'), ('dc civac, x4', 'dc_civac'), ('dc cvac, x4', 'dc_cvac'), ('ic ivau, x4', 'ic_ivau'), ('sb', 'sb')):
    form('sysreg', n, t, '')
# Apple's SPRR/TPRO register and TPIDR2_EL0: read 0, writes ignored, as iDroid's kernel emulates them; DC CVADP
form('sysreg', 'mrs_sprr', 'mrs x3, s3_6_c15_c1_5', put(3, 64, '0'))
form('sysreg', 'msr_sprr', 'msr s3_6_c15_c1_5, x4', '')
form('sysreg', 'mrs_tpidr2', 'mrs x3, s3_3_c13_c0_5', put(3, 64, '0'))
form('sysreg', 'msr_tpidr2', 'msr s3_3_c13_c0_5, x4', '')
form('sysreg', 'dc_cvadp', 'dc cvadp, x4', '')
# (Unicorn 2.1's CPU has no DIT, SSBS, Apple's registers or TPIDR2_EL0: it faults; these too are compared with the
# specification)
UNICORN_WRONG |= {'mrs_dit', 'mrs_ssbs', 'msr_dit_1', 'msr_dit_x4', 'msr_ssbs_0', 'msr_ssbs_x4', 'mrs_sprr', 'msr_sprr', 'mrs_tpidr2', 'msr_tpidr2'}

# ---- MTE as on a CPU whose tag access is off (SCTLR_EL1.ATA0 0): tags read and are generated as 0, a tag store does
# nothing, the zeroing ones zero their granules; SUBP, SUBPS and GMI ----
TL = '0xf0ffffffffffffffull'
form('mte', 'irg', 'irg x3, x4', put(3, 64, f'{g(4, 64)}&{TL}'))
form('mte', 'irg_sp', 'irg x3, sp, x5', put(3, 64, f'{g(SP, 64)}&{TL}'))
form('mte', 'addg', 'addg x3, x4, #32, #3', put(3, 64, f'({g(4, 64)}+32)&{TL}'))
form('mte', 'subg_sp', 'subg sp, x4, #1008, #15', put(SP, 64, f'({g(4, 64)}-1008)&{TL}'))
form('mte', 'gmi', 'gmi x3, x4, x5', put(3, 64, f'{g(5, 64)}|(1ull<<(({g(4, 64)}>>56)&15))'))
form('mte', 'subp', 'subp x3, x4, x5', put(3, 64, f'(uint64_t)(a_sint({g(4, 64)},56)-a_sint({g(5, 64)},56))'))
form('mte', 'subps', 'subps x3, x4, x5', '{uint64_t r_=a_add(s,64,' + f'a_sext({g(4, 64)},56,64),~a_sext({g(5, 64)},56,64),1,1);' + put(3, 64, 'r_') + '}')
form('mte', 'cmpp', 'cmpp x4, x5', f'(void)a_add(s,64,a_sext({g(4, 64)},56,64),~a_sext({g(5, 64)},56,64),1,1);')
form('mem', 'ldg', 'ldg x3, [x4, #-16]', put(3, 64, f'{g(3, 64)}&{TL}'))
for op, nz in (('stg', 0), ('stzg', 2), ('st2g', 0), ('stz2g', 4)):
    for kind, off in (('imm', 16), ('pre', -32), ('post', 4080)):
        text, addr, wb = ea(kind, 4, off)
        body = ''.join(f'a_store(s,a_+{8 * k},8,0);' for k in range(nz))
        form('mem', f'{op}_{kind}', f'{op} x3, {text}', f'{{uint64_t a_=a_aligned(s,{addr},16);{body}{wb}}}')
text, addr, wb = ea('imm', SP, 0)
form('mem', 'stzg_sp', f'stzg x3, {text}', f'{{uint64_t a_=a_aligned(s,{addr},16);a_store(s,a_,8,0);a_store(s,a_+8,8,0);{wb}}}')
for kind, off in (('imm', 64), ('pre', -1024), ('post', 16)):
    text, addr, wb = ea(kind, 4, off)
    form('mem', f'stgp_{kind}', f'stgp x5, x6, {text}', f'{{uint64_t a_=a_aligned(s,{addr},16);a_store(s,a_,8,{g(5, 64)});a_store(s,a_+8,8,{g(6, 64)});{wb}}}')
form('mte', 'dc_gva', 'dc gva, x4', '')
form('mte', 'mrs_tco', 'mrs x3, tco', put(3, 64, '0'))
form('mte', 'msr_tco_1', 'msr tco, #1', '')
form('mte', 'msr_tco_x4', 'msr tco, x4', '')
# the ID registers Linux answers for a program: what this lifter runs (a64.h), not Unicorn's CPU's
for n, v in (('id_aa64isar0_el1', '0x1021111110212120ull'), ('id_aa64isar1_el1', '0x10001110211102ull'), ('id_aa64pfr0_el1', '0x1000000110011ull'),
             ('id_aa64pfr1_el1', '0x120ull'), ('id_aa64mmfr2_el1', '0x100000000ull'), ('id_aa64zfr0_el1', '0'), ('id_aa64mmfr0_el1', '0'), ('mpidr_el1', '0x80000000ull'),
             ('s3_0_c0_c7_7', '0')):
    form('sysreg', f'mrs_{n}', f'mrs x3, {n}', put(3, 64, v))
UNICORN_WRONG |= {f'mrs_{n}' for n in ('id_aa64isar0_el1', 'id_aa64isar1_el1', 'id_aa64pfr0_el1', 'id_aa64pfr1_el1', 'id_aa64mmfr2_el1', 'id_aa64zfr0_el1',
                                         'id_aa64mmfr0_el1', 'mpidr_el1', 's3_0_c0_c7_7')}

# (Unicorn 2.1's CPU has no MTE: it faults; the stores and LDG are in the group mem, for emu.c's memory)
UNICORN_WRONG |= {f[1] for f in FORMS if f[0] == 'mte' or f[1].startswith(('stg', 'stzg', 'st2g', 'stz2g', 'ldg'))}

GROUPS = []
for f in FORMS:
    if f[0] not in GROUPS:
        GROUPS.append(f[0])
assert len({f[1] for f in FORMS}) == len(FORMS), 'two forms with one name'

# A unit is what one run of the prover takes: a group's forms, 40 at a time (an atomic, 10: 40 took CBMC 433 s, more
# than twice any other unit). A multiplication or a division is a unit of its own: the solver may not finish it, and the
# run is stopped by the clock (prove.py).
HARD = ('mul', 'div', 'crc')
PER = {'atomic': 10}
UNPROVED = ('ibranch',)   # (a call leaves the form: emu.c runs them in Unicorn)
UNITS = []
for grp in GROUPS:
    if grp in UNPROVED:
        continue
    names = [f[1] for f in FORMS if f[0] == grp]
    if grp in HARD:
        UNITS += [(f'{grp}_{n}', [n]) for n in names]
    else:
        n = PER.get(grp, 40)
        UNITS += [(f'{grp}_{k // n}' if len(names) > n else grp, names[k:k + n]) for k in range(0, len(names), n)]


def addr(k):
    return BASE + 4 * k


def words(binfile):
    b = open(binfile, 'rb').read()
    assert len(b) == 4 * len(FORMS), f'{binfile}: {len(b)} bytes for {len(FORMS)} forms'
    return [struct.unpack_from('<I', b, 4 * k)[0] for k in range(len(FORMS))]


def asm(path):
    out = ['// generated by tools/proofs/a64/gen.py: one instruction per form, the k-th at BASE + 4k', '.text']
    out += [f'  {f[2]}' for f in FORMS]
    open(path, 'w').write('\n'.join(out) + '\n')


def one(binfile, path):
    open(path, 'w').write(''.join(f'{addr(k):x} {w:08x}\n' for k, w in enumerate(words(binfile))))


def glue(binfile, onefile, path):
    ws = words(binfile)
    lines = open(onefile).read().split('\n')
    out = ['// generated by tools/proofs/a64/gen.py: each form\'s specification, and the C the lifter wrote for its word']
    unsup = []
    for k, (group, name, text, spec) in enumerate(FORMS):
        c = lines[k]
        if c == 'UNSUP':
            unsup.append(name)
            c = 'trap(0,"UNSUP");'
        # the lifted C of one instruction: `return <target>;` where a branch is taken, 1 where it falls through
        if group == 'ibranch':   # (its C goes to dispatch with pc)
            out.append(f'static u64 lifted_{name}(void){{ u64 pc; {c} return 1; dispatch: return pc; }}')
        else:
            out.append(f'static u64 lifted_{name}(void){{ {c} return 1; }}')
        out.append(f'static void spec_{name}(A64*s){{s->next=s->pc+4;{spec}}}')
    out.append('#ifdef FORM_TABLE')
    out.append('static const struct Form { const char *group, *name, *text; u32 word; u64 addr; u64 (*lifted)(void); void (*spec)(A64 *); int unicorn_wrong; u32 arm; } forms[] = {')
    for k, (group, name, text, spec) in enumerate(FORMS):
        out.append(f'  {{"{group}","{name}","{text}",0x{ws[k]:08x},0x{addr(k):x},lifted_{name},spec_{name},{int(name in UNICORN_WRONG)},0x{ARM.get(name, 0):08x}}},')
    out.append('};')
    out.append('#endif')
    out += [f'#define addr_{f[1]} 0x{addr(k):x}ull' for k, f in enumerate(FORMS)]
    out += ['#ifdef PROVE_ONE', '#define ONE_(a, b) a##b', '#define ONE(a, b) ONE_(a, b)',
            'void prove(void) { PROVE(ONE(lifted_, PROVE_ONE), ONE(spec_, PROVE_ONE), ONE(addr_, PROVE_ONE), "the form"); }', '#endif']
    for unit, names in UNITS:
        out.append(f'#ifdef PROVE_{unit}')
        out.append('void prove(void) {')
        for name in names:
            out.append(f'  PROVE(lifted_{name}, spec_{name}, addr_{name}, "{name}");')
        out.append('}')
        out.append('#endif')
    open(path, 'w').write('\n'.join(out) + '\n')
    if unsup:
        print(f'a64: the lifter does not lift {len(unsup)} forms: {" ".join(unsup)}')


if __name__ == '__main__':
    if sys.argv[1:2] == ['asm']:
        asm(sys.argv[2])
    elif sys.argv[1:2] == ['one']:
        one(sys.argv[2], sys.argv[3])
    elif sys.argv[1:2] == ['glue']:
        glue(sys.argv[2], sys.argv[3], sys.argv[4])
    elif sys.argv[1:2] == ['list']:
        for grp in GROUPS:
            print(grp, sum(1 for f in FORMS if f[0] == grp))
        print('total', len(FORMS))
    elif sys.argv[1:2] == ['units']:
        print(' '.join(u for u, names in UNITS))
    else:
        sys.exit(__doc__)
