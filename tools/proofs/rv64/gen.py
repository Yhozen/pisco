#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The RV64 instructions tools/proofs/rv64 proves, each once: its assembly, and what the RISC-V manual says it does,
as statements over rvspec.h. One list, so the bytes that are lifted, the bytes Unicorn runs and the statement proved
cannot drift apart. The x86 leg's gen.py, for crates/lifter/src/rv64.rs.

  gen.py words <dir>            assembles each form (llvm-mc; compressed forms with +c, the others without, so that
                                no instruction is compressed behind the list's back): <dir>/words.txt, one
                                `<hex address> <hex instruction>` line per instruction, what `lifter --rv64-one` reads
  gen.py glue <dir>             <dir>/one.txt (the lifter's C, one line per instruction) to <dir>/glue.h: per form
                                its lifted function, its specification, and the prover's units
  gen.py list                   the forms, by group
  gen.py units                  the names of the prover's runs (-DPROVE_<unit>; a form alone is -DPROVE_ONE=<name>)

A form is one to three instructions at its own address (0x80000000 + 0x40 * its index). The registers are a0-a5
(x10-x15) and, where a form says so, x0, ra and sp. A form of loads and stores names the bytes it touches (MEM):
the statement assumes they lie below 4 GiB, as the lifter's memory (G, a wasm memory) does, and, for the atomic
instructions, that they are aligned (the manual: a misaligned AMO raises an exception, which the lifted C does not
model). The F and D forms (group fp) are run in Unicorn and as wasm, not proved; the CSRs other than frm are
not here."""
import os
import re
import subprocess
import sys

BASE = 0x80000000
STEP = 0x40
FORMS = []   # (group, name, [asm lines], rvc, spec, mem) mem: (base register, offset, bytes, aligned) or None
HARD = 'hard_'   # a unit of one form: 64-bit multiplication and division


def form(group, name, asm, spec, rvc=False, mem=None):
    FORMS.append((group, name, asm if isinstance(asm, list) else [asm], rvc, spec, mem))


A = {f'a{i}': 10 + i for i in range(8)}
A.update(zero=0, ra=1, sp=2)


def r(n):
    return f's->x[{A[n]}]'


def put(rd, v):
    return f'rv_wr(s,{A[rd]},{v});'


# ---- RV64I and M, register and immediate forms ----
RR = {  # name: the manual's operation on a (rs1) and b (rs2), unsigned 64-bit values
    'add': 'a+b', 'sub': 'a-b', 'sll': 'a<<(b&63)', 'slt': 'rv_s(a)<rv_s(b)', 'sltu': 'a<b', 'xor': 'a^b',
    'srl': 'a>>(b&63)', 'sra': 'rv_sra(a,b&63)', 'or': 'a|b', 'and': 'a&b',
    'mul': 'rv_mul(a,b,0)', 'mulh': 'rv_mul(a,b,3)', 'mulhsu': 'rv_mul(a,b,1)', 'mulhu': 'rv_mul(a,b,2)',
    'div': 'rv_div(a,b,1,64)', 'divu': 'rv_div(a,b,0,64)', 'rem': 'rv_rem(a,b,1,64)', 'remu': 'rv_rem(a,b,0,64)',
    'addw': 'rv_w(a+b)', 'subw': 'rv_w(a-b)', 'sllw': 'rv_w(a<<(b&31))', 'srlw': 'rv_w((a&0xffffffffu)>>(b&31))',
    'sraw': 'rv_w(rv_sra(rv_w(a),b&31))', 'mulw': 'rv_w(rv_mul(a,b,0))',
    'divw': 'rv_w(rv_div(a,b,1,32))', 'divuw': 'rv_w(rv_div(a,b,0,32))', 'remw': 'rv_w(rv_rem(a,b,1,32))',
    'remuw': 'rv_w(rv_rem(a,b,0,32))',
}
MULDIV64 = ('mulh', 'mulhsu', 'mulhu', 'div', 'divu', 'rem', 'remu', 'divw', 'remuw')   # (and mul, mulw, the 32-bit divisions: the solver's limit)


def rr(op, rd='a0', rs1='a1', rs2='a2'):
    return f'{op} {rd}, {rs1}, {rs2}', '{uint64_t a=' + r(rs1) + ',b=' + r(rs2) + ';' + put(rd, RR[op]) + '}'


for op in RR:
    text, spec = rr(op)
    form('hard' if op in MULDIV64 or op in ('divw', 'divuw', 'remw', 'remuw') or op.startswith('mul') else 'alu', op, text, spec)
# the same register more than once, and x0 as a source and as the destination
for op in ('sub', 'sll', 'sra', 'div', 'remw', 'mulhu', 'sltu', 'srlw'):
    text, spec = rr(op, 'a1', 'a1', 'a1')
    form('hard' if op in MULDIV64 else 'alias', f'{op}_same', text, spec)
for op, rd, rs1, rs2 in (('add', 'zero', 'a1', 'a2'), ('sub', 'a0', 'zero', 'a2'), ('sltu', 'a0', 'zero', 'a2'),
                         ('div', 'a0', 'a1', 'zero'), ('remu', 'a0', 'a1', 'zero'), ('sraw', 'a0', 'a1', 'zero'),
                         ('divw', 'a0', 'a1', 'zero'), ('remuw', 'a0', 'a1', 'zero'), ('add', 'a0', 'a1', 'a0')):
    text, spec = rr(op, rd, rs1, rs2)
    form('hard' if op in MULDIV64 else 'alias', f'{op}_{rd}_{rs1}_{rs2}', text, spec)

RI = {  # name: the operation on a (rs1) and the immediate i (sign-extended to 64 bits)
    'addi': 'a+i', 'slti': 'rv_s(a)<rv_s(i)', 'sltiu': 'a<i', 'xori': 'a^i', 'ori': 'a|i', 'andi': 'a&i',
    'slli': 'a<<i', 'srli': 'a>>i', 'srai': 'rv_sra(a,i)',
    'addiw': 'rv_w(a+i)', 'slliw': 'rv_w(a<<i)', 'srliw': 'rv_w((a&0xffffffffu)>>i)', 'sraiw': 'rv_w(rv_sra(rv_w(a),i))',
}
IMMS = {'addi': (0, 1, -1, 2047, -2048), 'slti': (-1, 2047, -2048, 0), 'sltiu': (-1, 1, 0, 2047), 'xori': (-1, 0x555, -2048),
        'ori': (-2048, 0x7ff), 'andi': (-1, 0xff, -2048, 0x7ff), 'slli': (0, 1, 31, 32, 63), 'srli': (0, 1, 31, 32, 63),
        'srai': (0, 1, 31, 32, 63), 'addiw': (0, -1, 2047, -2048), 'slliw': (0, 1, 31), 'srliw': (0, 1, 31), 'sraiw': (0, 1, 31)}


def ri(op, i, rd='a0', rs1='a1'):
    spec = re.sub(r'\bi\b', f'(uint64_t)({i}ll)', RI[op])
    return f'{op} {rd}, {rs1}, {i}', '{uint64_t a=' + r(rs1) + ';' + put(rd, spec) + '}'


for op, imms in IMMS.items():
    for i in imms:
        form('imm', f'{op}_{i}'.replace('-', 'm'), *ri(op, i))
form('alias', 'addi_same', *ri('addi', -7, 'a1', 'a1'))
form('alias', 'addi_zero_src', *ri('addi', -2048, 'a0', 'zero'))
form('alias', 'srai_zero_dst', *ri('srai', 3, 'zero', 'a1'))
for i in (0, 1, 0x7ffff, 0x80000, 0xfffff):
    form('imm', f'lui_{i:x}', f'lui a0, {i}', put('a0', f'rv_sext((uint64_t){i}u<<12,32)'))
    form('imm', f'auipc_{i:x}', f'auipc a0, {i}', put('a0', f's->pc+rv_sext((uint64_t){i}u<<12,32)'))

# ---- control transfers: the next pc (and the link register) ----
BR = {'beq': 'a==b', 'bne': 'a!=b', 'blt': 'rv_s(a)<rv_s(b)', 'bge': 'rv_s(a)>=rv_s(b)', 'bltu': 'a<b', 'bgeu': 'a>=b'}
for op, c in BR.items():
    for off in (8, -4094, 4094):
        form('branch', f'{op}_{off}'.replace('-', 'm'), f'{op} a1, a2, {off}',
             '{uint64_t a=' + r('a1') + ',b=' + r('a2') + f';if({c}) s->next=s->pc+(uint64_t)({off}ll);}}')
    form('branch', f'{op}_same', f'{op} a1, a1, 16', '{uint64_t a=' + r('a1') + ',b=a;' + f'if({c}) s->next=s->pc+16;}}')
    form('branch', f'{op}_zero', f'{op} zero, a2, 16', '{uint64_t a=0,b=' + r('a2') + f';if({c}) s->next=s->pc+16;}}')
for off in (4, -1048576, 1048574):
    form('jump', f'jal_zero_{off}'.replace('-', 'm'), f'jal zero, {off}', f's->next=s->pc+(uint64_t)({off}ll);')
    form('jump', f'jal_a0_{off}'.replace('-', 'm'), f'jal a0, {off}', f's->next=s->pc+(uint64_t)({off}ll);' + put('a0', 's->pc+4'))
    form('jump', f'jal_ra_{off}'.replace('-', 'm'), f'jal ra, {off}', f's->next=s->pc+(uint64_t)({off}ll);s->call=1;' + put('ra', 's->pc+4'))
for rd, rs1, i in (('zero', 'a1', 0), ('zero', 'a1', -2048), ('a0', 'a1', 2047), ('a1', 'a1', 3), ('ra', 'a1', -1), ('ra', 'ra', 5)):
    spec = '{uint64_t t=(' + r(rs1) + f'+(uint64_t)({i}ll))&~(uint64_t)1;s->next=t;' + ('s->call=1;' if rd == 'ra' else '') + put(rd, 's->pc+4') + '}'
    form('jump', f'jalr_{rd}_{rs1}_{i}'.replace('-', 'm'), f'jalr {rd}, {i}({rs1})', spec)
form('jump', 'ret', 'jalr zero, 0(ra)', 's->next=' + r('ra') + '&~(uint64_t)1;')

# ---- loads, stores and atomics (memory: rvspec.h rv_ld, rv_st) ----
LOADS = {'lb': (1, 1), 'lh': (2, 1), 'lw': (4, 1), 'ld': (8, 1), 'lbu': (1, 0), 'lhu': (2, 0), 'lwu': (4, 0)}
for op, (n, signed) in LOADS.items():
    for i in (0, -2048, 2047):
        v = f'rv_ld(s,{r("a1")}+(uint64_t)({i}ll),{n})'
        form('mem', f'{op}_{i}'.replace('-', 'm'), f'{op} a0, {i}(a1)', put('a0', f'rv_sext({v},{8 * n})' if signed else v), mem=('a1', i, n, False))
    form('mem', f'{op}_same', f'{op} a1, 8(a1)', put('a1', f'rv_sext(rv_ld(s,{r("a1")}+8,{n}),{8 * n})' if signed else f'rv_ld(s,{r("a1")}+8,{n})'),
         mem=('a1', 8, n, False))
for op, n in {'sb': 1, 'sh': 2, 'sw': 4, 'sd': 8}.items():
    for i in (0, -2048, 2047):
        form('mem', f'{op}_{i}'.replace('-', 'm'), f'{op} a2, {i}(a1)', f'rv_st(s,{r("a1")}+(uint64_t)({i}ll),{n},{r("a2")});', mem=('a1', i, n, False))
    form('mem', f'{op}_same', f'{op} a1, 0(a1)', f'rv_st(s,{r("a1")},{n},{r("a1")});', mem=('a1', 0, n, False))
    form('mem', f'{op}_zero', f'{op} zero, 0(a1)', f'rv_st(s,{r("a1")},{n},0);', mem=('a1', 0, n, False))
AMO = {'amoswap': 'b', 'amoadd': 'o+b', 'amoxor': 'o^b', 'amoand': 'o&b', 'amoor': 'o|b',
       'amomin': 'rv_s(o)<rv_s(b)?o:b', 'amomax': 'rv_s(o)>rv_s(b)?o:b', 'amominu': 'o<b?o:b', 'amomaxu': 'o>b?o:b'}
for sz, n in (('w', 4), ('d', 8)):
    for op, v in AMO.items():
        # the manual: the loaded word sign-extended into rd; the operation on the low 32 bits (.w) of rs2
        load = f'rv_sext(rv_ld(s,{r("a1")},{n}),{8 * n})'
        bsrc = f'rv_sext({r("a2")}&0xffffffffu,32)' if n == 4 else r('a2')
        spec = '{uint64_t o=' + load + ',b=' + bsrc + ';rv_st(s,' + r('a1') + f',{n},{v});' + put('a0', 'o') + '}'
        form('amo', f'{op}.{sz}', f'{op}.{sz} a0, a2, (a1)', spec, mem=('a1', 0, n, True))
    # rd the same as rs2: the old value goes to rd after rs2 was read
    form('amo', f'amoadd.{sz}_rd_rs2', f'amoadd.{sz} a2, a2, (a1)',
         '{uint64_t o=' + f'rv_sext(rv_ld(s,{r("a1")},{n}),{8 * n})' + ',b=' + (f'rv_sext({r("a2")}&0xffffffffu,32)' if n == 4 else r('a2'))
         + ';rv_st(s,' + r('a1') + f',{n},o+b);' + put('a2', 'o') + '}', mem=('a1', 0, n, True))
    # lr then sc of the same address, nothing between: sc succeeds (rd = 0) and stores
    form('amo', f'lr_sc.{sz}', [f'lr.{sz} a0, (a1)', f'sc.{sz} a3, a2, (a1)'],
         put('a0', f'rv_sext(rv_ld(s,{r("a1")},{n}),{8 * n})') + f'rv_st(s,{r("a1")},{n},{r("a2")});' + put('a3', '0'), mem=('a1', 0, n, True))
form('alu', 'fence', 'fence rw, rw', '')

# ---- the compressed forms (rv64.rs dec16): the decoder is the lifter's own, so every field at its edges ----
C = [
    ('c.addi', 'c.addi a0, -32', put('a0', f'{r("a0")}+(uint64_t)-32ll')), ('c.addi_31', 'c.addi a0, 31', put('a0', f'{r("a0")}+31')),
    ('c.addiw', 'c.addiw a0, -32', put('a0', f'rv_w({r("a0")}-32)')), ('c.addiw_0', 'c.addiw a0, 0', put('a0', f'rv_w({r("a0")})')),
    ('c.li', 'c.li a0, -32', put('a0', '(uint64_t)-32ll')), ('c.li_31', 'c.li a0, 31', put('a0', '31')),
    ('c.lui', 'c.lui a0, 1', put('a0', '0x1000')), ('c.lui_31', 'c.lui a0, 31', put('a0', '0x1f000')),
    ('c.lui_neg', 'c.lui a0, 0xfffe0', put('a0', 'rv_sext(0xfffe0000u,32)')), ('c.lui_m1', 'c.lui a0, 0xfffff', put('a0', 'rv_sext(0xfffff000u,32)')),
    ('c.addi16sp', 'c.addi16sp sp, -512', put('sp', f'{r("sp")}+(uint64_t)-512ll')), ('c.addi16sp_496', 'c.addi16sp sp, 496', put('sp', f'{r("sp")}+496')),
    ('c.addi16sp_16', 'c.addi16sp sp, 16', put('sp', f'{r("sp")}+16')),
    ('c.addi4spn', 'c.addi4spn a0, sp, 4', put('a0', f'{r("sp")}+4')), ('c.addi4spn_1020', 'c.addi4spn a0, sp, 1020', put('a0', f'{r("sp")}+1020')),
    ('c.addi4spn_a5', 'c.addi4spn a5, sp, 520', put('a5', f'{r("sp")}+520')),
    ('c.srli_1', 'c.srli a0, 1', put('a0', f'{r("a0")}>>1')), ('c.srli_63', 'c.srli a0, 63', put('a0', f'{r("a0")}>>63')),
    ('c.srli_32', 'c.srli a5, 32', put('a5', f'{r("a5")}>>32')),
    ('c.srai_1', 'c.srai a0, 1', put('a0', f'rv_sra({r("a0")},1)')), ('c.srai_63', 'c.srai a0, 63', put('a0', f'rv_sra({r("a0")},63)')),
    ('c.srai_33', 'c.srai a1, 33', put('a1', f'rv_sra({r("a1")},33)')),
    ('c.andi', 'c.andi a0, -32', put('a0', f'{r("a0")}&(uint64_t)-32ll')), ('c.andi_31', 'c.andi a0, 31', put('a0', f'{r("a0")}&31')),
    ('c.andi_0', 'c.andi a0, 0', put('a0', '0')),
    ('c.sub', 'c.sub a0, a1', put('a0', f'{r("a0")}-{r("a1")}')), ('c.xor', 'c.xor a0, a5', put('a0', f'{r("a0")}^{r("a5")}')),
    ('c.or', 'c.or a5, a1', put('a5', f'{r("a5")}|{r("a1")}')), ('c.and', 'c.and a0, a1', put('a0', f'{r("a0")}&{r("a1")}')),
    ('c.subw', 'c.subw a0, a1', put('a0', f'rv_w({r("a0")}-{r("a1")})')), ('c.addw', 'c.addw a0, a1', put('a0', f'rv_w({r("a0")}+{r("a1")})')),
    ('c.slli_1', 'c.slli a0, 1', put('a0', f'{r("a0")}<<1')), ('c.slli_63', 'c.slli a0, 63', put('a0', f'{r("a0")}<<63')),
    ('c.slli_32', 'c.slli ra, 32', put('ra', f'{r("ra")}<<32')),
    ('c.mv', 'c.mv a0, a1', put('a0', r('a1'))), ('c.add', 'c.add a0, a1', put('a0', f'{r("a0")}+{r("a1")}')),
    ('c.mv_ra', 'c.mv ra, a5', put('ra', r('a5'))),
]
for name, text, spec in C:
    form('rvc', name, text, spec, rvc=True)
for name, text, n, signed, base, off, rd in (
        ('c.lw', 'c.lw a0, 124(a1)', 4, 1, 'a1', 124, 'a0'), ('c.lw_0', 'c.lw a5, 0(a1)', 4, 1, 'a1', 0, 'a5'),
        ('c.ld', 'c.ld a0, 248(a1)', 8, 0, 'a1', 248, 'a0'), ('c.ld_8', 'c.ld a0, 8(a5)', 8, 0, 'a5', 8, 'a0'),
        ('c.lwsp', 'c.lwsp a0, 252(sp)', 4, 1, 'sp', 252, 'a0'), ('c.lwsp_4', 'c.lwsp ra, 4(sp)', 4, 1, 'sp', 4, 'ra'),
        ('c.ldsp', 'c.ldsp a0, 504(sp)', 8, 0, 'sp', 504, 'a0'), ('c.ldsp_8', 'c.ldsp ra, 8(sp)', 8, 0, 'sp', 8, 'ra')):
    v = f'rv_ld(s,{r(base)}+{off},{n})'
    form('rvc', name, text, put(rd, f'rv_sext({v},32)' if signed else v), rvc=True, mem=(base, off, n, False))
for name, text, n, base, off, src in (
        ('c.sw', 'c.sw a2, 124(a1)', 4, 'a1', 124, 'a2'), ('c.sd', 'c.sd a2, 248(a1)', 8, 'a1', 248, 'a2'),
        ('c.sd_8', 'c.sd a5, 8(a5)', 8, 'a5', 8, 'a5'),
        ('c.swsp', 'c.swsp a2, 252(sp)', 4, 'sp', 252, 'a2'), ('c.sdsp', 'c.sdsp a2, 504(sp)', 8, 'sp', 504, 'a2'),
        ('c.sdsp_ra', 'c.sdsp ra, 8(sp)', 8, 'sp', 8, 'ra')):
    form('rvc', name, text, f'rv_st(s,{r(base)}+{off},{n},{r(src)});', rvc=True, mem=(base, off, n, False))
for off in (2, -2048, 2046, -2, 1024):
    form('rvc', f'c.j_{off}'.replace('-', 'm'), f'c.j {off}', f's->next=s->pc+(uint64_t)({off}ll);', rvc=True)
for op, c in (('c.beqz', '=='), ('c.bnez', '!=')):
    for off in (2, -256, 254, 128, -2):
        form('rvc', f'{op}_{off}'.replace('-', 'm'), f'{op} a0, {off}', f'if({r("a0")}{c}0) s->next=s->pc+(uint64_t)({off}ll);', rvc=True)
    form('rvc', f'{op}_a5', f'{op} a5, 32', f'if({r("a5")}{c}0) s->next=s->pc+32;', rvc=True)
form('rvc', 'c.jr', 'c.jr a1', 's->next=' + r('a1') + '&~(uint64_t)1;', rvc=True)
form('rvc', 'c.jr_ra', 'c.jr ra', 's->next=' + r('ra') + '&~(uint64_t)1;', rvc=True)
form('rvc', 'c.jalr', 'c.jalr a1', '{uint64_t t=' + r('a1') + '&~(uint64_t)1;s->next=t;s->call=1;' + put('ra', 's->pc+2') + '}', rvc=True)
form('rvc', 'c.jalr_ra', 'c.jalr ra', '{uint64_t t=' + r('ra') + '&~(uint64_t)1;s->next=t;s->call=1;' + put('ra', 's->pc+2') + '}', rvc=True)
form('rvc', 'c.nop', 'c.nop', '', rvc=True)

# ---- floating point (F and D): run in Unicorn against rvfspec.h and the lifted C (check.sh), not proved ----
# fa0-fa3 are f10-f13. The rounding mode is the form's: dyn reads frm, which the check sets at random (0 to 3) for a
# form whose name ends in _frm and to 0 (to nearest) for the others.
RM = {'rne': 0, 'rtz': 1, 'rdn': 2, 'rup': 3, 'rmm': 4, 'dyn': 7}
FOPS = {'fadd': 0, 'fsub': 1, 'fmul': 2, 'fdiv': 3}


FP = {}   # name: (the precision of its f inputs: 'S', 'D' or '', a single-precision f result, frm at random)


def fpform(name, asm, spec, mem=None, ins='', outs=False):
    form('fp', name, asm, spec, mem=mem)
    FP[name] = (ins, outs, name.endswith('_frm'))


for p in ('s', 'd'):
    P = p.upper()
    for op, k in FOPS.items():
        fpform(f'{op}.{p}', f'{op}.{p} fa0, fa1, fa2', f'rv_wf{P}(s,10,rv_arith{P}(s,{k},rv_f{P}(s,11),rv_f{P}(s,12),0,7));', ins=P, outs=p == 's')
        fpform(f'{op}.{p}_frm', f'{op}.{p} fa0, fa1, fa2', f'rv_wf{P}(s,10,rv_arith{P}(s,{k},rv_f{P}(s,11),rv_f{P}(s,12),0,7));', ins=P, outs=p == 's')
        fpform(f'{op}.{p}_rtz', f'{op}.{p} fa0, fa1, fa2, rtz', f'rv_wf{P}(s,10,rv_arith{P}(s,{k},rv_f{P}(s,11),rv_f{P}(s,12),0,1));', ins=P, outs=p == 's')
    fpform(f'fsqrt.{p}', f'fsqrt.{p} fa0, fa1', f'rv_wf{P}(s,10,rv_arith{P}(s,4,rv_f{P}(s,11),0,0,7));', ins=P, outs=p == 's')
    for op, k in (('fmadd', 5), ('fmsub', 6), ('fnmsub', 7), ('fnmadd', 8)):
        fpform(f'{op}.{p}', f'{op}.{p} fa0, fa1, fa2, fa3', f'rv_wf{P}(s,10,rv_arith{P}(s,{k},rv_f{P}(s,11),rv_f{P}(s,12),rv_f{P}(s,13),7));', ins=P, outs=p == 's')
    fpform(f'fmadd.{p}_rdn', f'fmadd.{p} fa0, fa1, fa2, fa3, rdn', f'rv_wf{P}(s,10,rv_arith{P}(s,5,rv_f{P}(s,11),rv_f{P}(s,12),rv_f{P}(s,13),2));', ins=P, outs=p == 's')
    for op, k in (('fmin', 0), ('fmax', 1)):
        fpform(f'{op}.{p}', f'{op}.{p} fa0, fa1, fa2', f'rv_wf{P}(s,10,rv_minmax{P}({k},rv_f{P}(s,11),rv_f{P}(s,12)));', ins=P, outs=p == 's')
    for op, k in (('fsgnj', 0), ('fsgnjn', 1), ('fsgnjx', 2)):
        fpform(f'{op}.{p}', f'{op}.{p} fa0, fa1, fa2', f'rv_wf{P}(s,10,rv_sgnj{P}({k},rv_f{P}(s,11),rv_f{P}(s,12)));', ins=P, outs=p == 's')
        fpform(f'{op}.{p}_same', f'{op}.{p} fa0, fa1, fa1', f'rv_wf{P}(s,10,rv_sgnj{P}({k},rv_f{P}(s,11),rv_f{P}(s,11)));', ins=P, outs=p == 's')
    for op, k in (('feq', 0), ('flt', 1), ('fle', 2)):
        fpform(f'{op}.{p}', f'{op}.{p} a0, fa1, fa2', put('a0', f'rv_cmp{P}({k},rv_f{P}(s,11),rv_f{P}(s,12))'), ins=P)
    fpform(f'fclass.{p}', f'fclass.{p} a0, fa1', put('a0', f'rv_class{P}(rv_f{P}(s,11))'), ins=P)
    for t, k in (('w', 0), ('wu', 1), ('l', 2), ('lu', 3)):
        for rm in ('dyn', 'rtz', 'rne', 'rdn', 'rup', 'rmm'):
            fpform(f'fcvt.{t}.{p}_{rm}', f'fcvt.{t}.{p} a0, fa1' + ('' if rm == 'dyn' else f', {rm}'),
                   put('a0', f'rv_toint(s,{k},rv_val{P}(rv_f{P}(s,11)),{RM[rm]})'), ins=P)
        for rm in ('dyn', 'rtz', 'rup') if p == 's' or k >= 2 else ('dyn',):   # (a 32-bit integer to a double is exact)
            fpform(f'fcvt.{p}.{t}_{rm}', f'fcvt.{p}.{t} fa0, a1' + ('' if rm == 'dyn' else f', {rm}'),
                   f'rv_wf{P}(s,10,rv_from{P}(s,{k},{r("a1")},{RM[rm]}));', outs=p == 's')
fpform('fcvt.s.d', 'fcvt.s.d fa0, fa1', 'rv_wfS(s,10,rv_narrow(s,rv_fD(s,11),7));', ins='D', outs=True)
fpform('fcvt.s.d_frm', 'fcvt.s.d fa0, fa1', 'rv_wfS(s,10,rv_narrow(s,rv_fD(s,11),7));', ins='D', outs=True)
fpform('fcvt.s.d_rtz', 'fcvt.s.d fa0, fa1, rtz', 'rv_wfS(s,10,rv_narrow(s,rv_fD(s,11),1));', ins='D', outs=True)
fpform('fcvt.d.s', 'fcvt.d.s fa0, fa1', 'rv_wfD(s,10,rv_widen(rv_fS(s,11)));', ins='S')
fpform('fmv.x.w', 'fmv.x.w a0, fa1', put('a0', 'rv_sext(s->f[11],32)'), ins='S')
fpform('fmv.w.x', 'fmv.w.x fa0, a1', 's->f[10]=0xffffffff00000000ull|(' + r('a1') + '&0xffffffffu);', outs=True)
fpform('fmv.x.d', 'fmv.x.d a0, fa1', put('a0', 's->f[11]'), ins='D')
fpform('fmv.d.x', 'fmv.d.x fa0, a1', 's->f[10]=' + r('a1') + ';')
for i in (0, -2048, 2047):
    fpform(f'flw_{i}'.replace('-', 'm'), f'flw fa0, {i}(a1)', f's->f[10]=0xffffffff00000000ull|rv_ld(s,{r("a1")}+(uint64_t)({i}ll),4);', mem=('a1', i, 4, False), outs=True)
    fpform(f'fld_{i}'.replace('-', 'm'), f'fld fa0, {i}(a1)', f's->f[10]=rv_ld(s,{r("a1")}+(uint64_t)({i}ll),8);', mem=('a1', i, 8, False))
    fpform(f'fsw_{i}'.replace('-', 'm'), f'fsw fa2, {i}(a1)', f'rv_st(s,{r("a1")}+(uint64_t)({i}ll),4,s->f[12]);', mem=('a1', i, 4, False), ins='S')
    fpform(f'fsd_{i}'.replace('-', 'm'), f'fsd fa2, {i}(a1)', f'rv_st(s,{r("a1")}+(uint64_t)({i}ll),8,s->f[12]);', mem=('a1', i, 8, False), ins='D')
for name, text, n, off, single in (('c.fld', 'c.fld fa0, 248(a1)', 8, 248, 0), ('c.fsd', 'c.fsd fa2, 248(a1)', 8, 248, 0)):
    spec = f's->f[10]=rv_ld(s,{r("a1")}+{off},8);' if 'ld' in name else f'rv_st(s,{r("a1")}+{off},8,s->f[12]);'
    form('fp', name, text, spec, rvc=True, mem=('a1', off, n, False))
    FP[name] = ('D', False, False)
form('fp', 'c.fldsp', 'c.fldsp fa0, 504(sp)', f's->f[10]=rv_ld(s,{r("sp")}+504,8);', rvc=True, mem=('sp', 504, 8, False))
form('fp', 'c.fsdsp', 'c.fsdsp fa2, 504(sp)', f'rv_st(s,{r("sp")}+504,8,s->f[12]);', rvc=True, mem=('sp', 504, 8, False))
FP['c.fldsp'] = FP['c.fsdsp'] = ('D', False, False)

NAMES = [f[1] for f in FORMS]
assert len(NAMES) == len(set(NAMES)), 'a form name twice'
CNAME = {n: re.sub(r'[^A-Za-z0-9_]', '_', n) for n in NAMES}


def units():
    """The prover's runs: each 64-bit multiplication or division alone, the rest by group in runs of up to 24."""
    out, groups = [], {}
    for g, name, *_ in FORMS:
        if g == 'fp':
            continue   # (run by check.sh only)
        if g == 'hard':
            out.append((HARD + CNAME[name], [name]))
        else:
            groups.setdefault(g, []).append(name)
    for g, names in groups.items():
        for k in range(0, len(names), 24):
            out.append((f'{g}{k // 24}', names[k:k + 24]))
    return out


UNITS = units()


def addr(k):
    return BASE + STEP * k


def words(d):
    """llvm-mc's encodings for each form, in order"""
    lines = []
    for k, (g, name, asm, rvc, spec, mem) in enumerate(FORMS):
        attrs = '+m,+a,+f,+d' + (',+c' if rvc else '')
        enc = subprocess.run(['llvm-mc', '--triple=riscv64', f'-mattr={attrs}', '-show-encoding'], input='\n'.join(asm) + '\n',
                             capture_output=True, text=True)
        got = re.findall(r'encoding: \[([^\]]*)\]', enc.stdout)
        if enc.returncode or len(got) != len(asm):
            sys.exit(f'gen.py: llvm-mc did not assemble {name}: {enc.stderr.strip()}')
        a = addr(k)
        for e in got:
            b = [int(x, 16) for x in e.split(',')]
            if (len(b) == 2) != rvc:
                sys.exit(f'gen.py: {name}: {len(b)} bytes, and the form says {"compressed" if rvc else "not compressed"}')
            lines.append((name, a, int.from_bytes(bytes(b), 'little'), len(b)))
            a += len(b)
    with open(os.path.join(d, 'words.txt'), 'w') as f:
        f.write(''.join(f'{a:x} {w:x}\n' for _, a, w, _ in lines))
    with open(os.path.join(d, 'forms.txt'), 'w') as f:   # (which form each line is, and its size: for emu.py and glue)
        f.write(''.join(f'{n} {a:x} {w:x} {s}\n' for n, a, w, s in lines))


def glue(d):
    rows = [l.split() for l in open(os.path.join(d, 'forms.txt'))]
    one = open(os.path.join(d, 'one.txt')).read().split('\n')
    by = {}
    for (name, a, w, size), line in zip(rows, one):
        op, _, c = line.partition('\t')
        if op == 'UNSUP':
            sys.exit(f'gen.py: the lifter does not decode {name} ({w})')
        by.setdefault(name, []).append((int(a, 16), int(size), c))
    xs = ','.join(f'x{i}=X[{i}]' for i in range(1, 32)) + ',' + ','.join(f'f{i}=F[{i}]' for i in range(32))
    back = ''.join(f'X[{i}]=x{i};' for i in range(1, 32)) + ''.join(f'F[{i}]=f{i};' for i in range(32))
    out = ['// written by tools/proofs/rv64/gen.py glue: for each form, the C the lifter wrote (lifter --rv64-one) and the specification']
    for k, (g, name, asm, rvc, spec, mem) in enumerate(FORMS):
        c, ins = CNAME[name], by[name]
        size = sum(s for _, s, _ in ins)
        body = ' '.join(x for _, _, x in ins)
        out.append(f'static void lifted_{c}(u64 *X, u64 *F, u64 *PC) {{ u64 {xs}; u64 pc=1; (void)pc; {{ {body} }} goto end_; dispatch: ; out: ; end_: {back} *PC=pc; }}')
        # (no specification where it is not wanted: the lifted code alone for wasm, no floating point for the prover)
        out.append('#if defined(RV_NO_SPEC)' + (' || defined(RV_NO_FP)' if g == 'fp' else ''))
        out.append(f'static void spec_{c}(RV *s) {{ (void)s; }}')
        out.append('#else')
        out.append(f'static void spec_{c}(RV *s) {{ {spec} }}')
        out.append('#endif')
        m = 'RV_NOMEM' if mem is None else f'{A[mem[0]]},{mem[1]}ll,{mem[2]},{int(mem[3])}'
        out.append(f'#define FORM_{c} lifted_{c}, spec_{c}, 0x{addr(k):x}ull, {size}, {m}')
    out.append('#ifdef FORM_TABLE')
    out.append('static const struct Form forms[] = {')
    for g, name, asm, rvc, spec, mem in FORMS:
        text = '; '.join(asm).replace('"', '')
        out.append(f'  {{"{name}", "{text}", FORM_{CNAME[name]}}},')
    out.append('};')
    # for emu.c: each form's instruction count, and every instruction's address and bytes, for Unicorn
    out.append('static const unsigned form_ins[] = {' + ','.join(str(len(by[n])) for n in NAMES) + '};')
    # (a form that cannot jump is run to its end address: Unicorn runs a count of instructions much slower)
    out.append('static const unsigned char form_jumps[] = {' + ','.join(str(int(g in ('branch', 'jump') or n.startswith(('c.j', 'c.b'))))
                                                                     for g, n, *_ in FORMS) + '};')
    # and for a floating-point form: bits 0-1 its f inputs (1 single, 2 double), bit 2 a single-precision f result,
    # bit 3 frm at random, bit 4 a floating-point form, bit 5 FMIN or FMAX
    out.append('static const unsigned char form_fp[] = {' + ','.join(
        str(({'S': 1, 'D': 2}.get(FP[n][0], 0) | 4 * FP[n][1] | 8 * FP[n][2] | 16 | 32 * n.startswith(('fmin', 'fmax'))) if n in FP else 0)
        for n in NAMES) + '};')
    first, at = [], 0
    for n in NAMES:
        first.append(at)
        at += len(by[n])
    out.append('static const unsigned form_first[] = {' + ','.join(map(str, first)) + '};')   # (its first word in words[])
    out.append('static const struct { u64 addr; u32 word; unsigned size; } words[] = {')
    out += [f'  {{0x{a}ull, 0x{w}u, {sz}}},' for _, a, w, sz in rows]
    out.append('};')
    out.append('#endif')
    out += ['#ifdef PROVE_ONE', '#define ONE_(a) FORM_##a', '#define ONE(a) ONE_(a)', 'void prove(void) { PROVE(ONE(PROVE_ONE), "one"); }', '#endif']
    for unit, names in UNITS:
        out.append(f'#ifdef PROVE_{unit}')
        out.append('void prove(void) {')
        out += [f'  PROVE(FORM_{CNAME[n]}, "{n}");' for n in names]
        out.append('}')
        out.append('#endif')
    open(os.path.join(d, 'glue.h'), 'w').write('\n'.join(out) + '\n')


if __name__ == '__main__':
    if sys.argv[1:2] == ['words']:
        words(sys.argv[2])
    elif sys.argv[1:2] == ['glue']:
        glue(sys.argv[2])
    elif sys.argv[1:2] == ['list']:
        for g, name, asm, *_ in FORMS:
            print(f'{g:8} {name:24} {"; ".join(asm)}')
        print(f'{len(FORMS)} forms')
    elif sys.argv[1:2] == ['units']:
        print(' '.join(u for u, _ in UNITS))
    else:
        sys.exit(__doc__)
