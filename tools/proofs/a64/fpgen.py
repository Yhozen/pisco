#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The A64 floating-point and SIMD forms tools/proofs/a64 checks in Unicorn (fpemu.c): gen.py's process for the
instructions on the SIMD&FP registers V0-V31. Each form is one instruction, on V3 (the destination), V4, V5, V6 and
X3-X6, from any state of X0-X30, SP, NZCV and V0-V31, with FPCR 0 (round to nearest, no flush to zero, NaNs
propagated: what Linux starts a process with). A scalar floating-point form also has its statement in a64fspec.h
(the Arm ARM's FP pseudocode: FPProcessNaNs, FPDefaultNaN, FPToFixed, FPMulAdd); a vector or a move is compared
with Unicorn alone. Not proved: CBMC's floating point is not the issue here, the spec of the lanes would be.

  fpgen.py asm <out.s>               the forms, one instruction each, 4 bytes apart from BASE
  fpgen.py one <text.bin> <out.txt>  `<address> <word>` per form, for `lifter --a64-one`
  fpgen.py glue <text.bin> <one> <out.h>  each form's lifted C, its statement (or none), the table
  fpgen.py list                      the forms, by group"""
import re
import struct
import sys

BASE = 0x600000
FORMS = []   # (group, name, assembly, spec statements or '')
NAMES = set()


def form(group, asm, spec=''):
    name = re.sub(r'[^0-9a-z]+', '_', asm.replace('#-', 'm').replace('.', '')).strip('_')
    while name in NAMES:
        name += '_'
    NAMES.add(name)
    FORMS.append((group, name, asm, spec))


P = {'s': 32, 'd': 64}
COND = {'eq': 0, 'ne': 1, 'lt': 11, 'gt': 12, 'vs': 6, 'hi': 8}
# ---- scalar floating point (the statements: a64fspec.h) ----
for p, w in P.items():
    for k, op in enumerate(('fadd', 'fsub', 'fmul', 'fdiv')):
        form('fp', f'{op} {p}3, {p}4, {p}5', f'f_arith(s,{k},{w},3,4,5);')
    form('fp', f'fabs {p}3, {p}4', f'f_set(s,{w},3,f_get(s,{w},4)&~f_sign({w}));')
    form('fp', f'fneg {p}3, {p}4', f'f_set(s,{w},3,f_get(s,{w},4)^f_sign({w}));')
    form('fp', f'fsqrt {p}3, {p}4', f'f_sqrt(s,{w},3,4);')
    form('fp', f'fmov {p}3, {p}4', f'f_set(s,{w},3,f_get(s,{w},4));')
    for k, op in enumerate(('frintn', 'frintp', 'frintm', 'frintz', 'frinta', 'frintx', 'frinti')):
        form('fp', f'{op} {p}3, {p}4', f'f_rint(s,{w},3,4,{k});')
    for k, op in enumerate(('fmadd', 'fmsub', 'fnmadd', 'fnmsub')):
        form('fp', f'{op} {p}3, {p}4, {p}5, {p}6', f'f_fma(s,{w},3,4,5,6,{k});')
    form('fp', f'fcmp {p}4, {p}5', f'f_cmp(s,{w},f_get(s,{w},4),f_get(s,{w},5));')
    form('fp', f'fcmp {p}4, #0.0', f'f_cmp(s,{w},f_get(s,{w},4),0);')
    form('fp', f'fcmpe {p}4, {p}5', f'f_cmp(s,{w},f_get(s,{w},4),f_get(s,{w},5));')
    for c, n in COND.items():
        form('fp', f'fcsel {p}3, {p}4, {p}5, {c}', f'f_set(s,{w},3,f_cond(s,{n})?f_get(s,{w},4):f_get(s,{w},5));')
    for v in ('1.5', '-0.125', '31.0'):
        b = struct.unpack('<I', struct.pack('<f', float(v)))[0] if w == 32 else struct.unpack('<Q', struct.pack('<d', float(v)))[0]
        form('fp', f'fmov {p}3, #{v}', f'f_set(s,{w},3,0x{b:x}ull);')
    for gw, g in ((32, 'w'), (64, 'x')):
        for k, op in enumerate(('fcvtzs', 'fcvtzu')):
            form('fp', f'{op} {g}3, {p}4', f'f_toint(s,{w},4,3,{gw},{k},0,0);')
            form('fp', f'{op} {g}3, {p}4, #3', f'f_toint(s,{w},4,3,{gw},{k},3,0);')
            form('fp', f'{op} {g}3, {p}4, #{gw}', f'f_toint(s,{w},4,3,{gw},{k},{gw},0);')
        for k, op in enumerate(('scvtf', 'ucvtf')):
            form('fp', f'{op} {p}3, {g}4', f'f_fromint(s,{w},3,a_x(s,4,{gw}),{gw},{k},0);')
            form('fp', f'{op} {p}3, {g}4, #5', f'f_fromint(s,{w},3,a_x(s,4,{gw}),{gw},{k},5);')
    for k, op in enumerate(('scvtf', 'ucvtf')):
        form('fp', f'{op} {p}3, {p}4', f'f_fromint(s,{w},3,f_get(s,{w},4),{w},{k},0);')
        form('fp', f'{op} {p}3, {p}4, #4', f'f_fromint(s,{w},3,f_get(s,{w},4),{w},{k},4);')
    for k, op in enumerate(('fcvtzs', 'fcvtzu')):
        form('fp', f'{op} {p}3, {p}4', f'f_toint(s,{w},4,3,{w},{k},0,1);')
        form('fp', f'{op} {p}3, {p}4, #4', f'f_toint(s,{w},4,3,{w},{k},4,1);')
form('fp', 'fcvt d3, s4', 'f_cvt(s,64,3,4);')
form('fp', 'fcvt s3, d4', 'f_cvt(s,32,3,4);')
for a, b, spec in (('d3', 'x4', 'f_set(s,64,3,a_x(s,4,64));'), ('x3', 'd4', 'a_setx(s,3,f_get(s,64,4));'), ('s3', 'w4', 'f_set(s,32,3,a_x(s,4,32));'),
                   ('w3', 's4', 'a_setx(s,3,f_get(s,32,4));'), ('v3.d[1]', 'x4', 'memcpy(s->vr[3]+8,&s->x[4],8);'), ('x3', 'v4.d[1]', 'memcpy(&s->x[3],s->vr[4]+8,8);')):
    form('fp', f'fmov {a}, {b}', spec)
form('fpcr', 'mrs x3, fpcr', 'a_setx(s,3,0);')
form('fpcr', 'mrs x3, fpsr')

# ---- half precision: FEAT_FP16's scalar forms, FCVT and FMOV to and from a half (Unicorn alone; fpemu.c draws the
# halves near their edges) ----
for v in ('1.0', '-0.125', '31.0'):
    form('half', f'fmov h3, #{v}')
for t in ('fmov h3, h4', 'fmov h3, w4', 'fmov w3, h4', 'fmov h3, x4', 'fmov x3, h4', 'fabs h3, h4', 'fneg h3, h4', 'fsqrt h3, h4',
          'fcmp h4, h5', 'fcmp h4, #0.0', 'fcmpe h4, h5', 'fcvt s3, h4', 'fcvt d3, h4', 'fcvt h3, s4', 'fcvt h3, d4'):
    form('half', t)
for op in ('fadd', 'fsub', 'fmul', 'fdiv'):
    form('half', f'{op} h3, h4, h5')
for op in ('frintn', 'frintp', 'frintm', 'frintz', 'frinta', 'frintx', 'frinti'):
    form('half', f'{op} h3, h4')
for op in ('fmadd', 'fmsub', 'fnmadd', 'fnmsub'):
    form('half', f'{op} h3, h4, h5, h6')
for c in ('eq', 'lt', 'vs'):
    form('half', f'fcsel h3, h4, h5, {c}')
for op in ('fmax', 'fmin', 'fmaxnm', 'fminnm', 'fnmul', 'fabd'):
    form('half', f'{op} h3, h4, h5')
form('half', 'fccmp h4, h5, #8, ls')
form('half', 'fccmpe h4, h5, #3, eq')
for g in ('w', 'x'):
    for op in ('fcvtns', 'fcvtnu', 'fcvtps', 'fcvtpu', 'fcvtms', 'fcvtmu', 'fcvtas', 'fcvtau'):
        form('half', f'{op} {g}3, h4')
    for op in ('fcvtzs', 'fcvtzu'):
        form('half', f'{op} {g}3, h4')
        form('half', f'{op} {g}3, h4, #3')
    for op in ('scvtf', 'ucvtf'):
        form('half', f'{op} h3, {g}4')
        form('half', f'{op} h3, {g}4, #5')
    form('half', f'ucvtf h3, {g}4, #{32 if g == "w" else 64}')
# FEAT_FP16's AdvSIMD forms: .4h and .8h lanes, and the scalar forms of a half only AdvSIMD has
for t in open(__file__.replace('fpgen.py', 'fp16v.txt')).read().split('\n'):
    if t: form('half', t)
# ---- FJCVTZS (FEAT_JSCVT, in arm64e's JavaScriptCore): JavaScript's ToInt32, Z set where exact (Unicorn alone;
# fpemu.c draws doubles near its edges) ----
form('js', 'fjcvtzs w3, d4')
form('js', 'fjcvtzs w3, d31')

# ---- vectors and moves (Unicorn alone) ----
INT = ['8b', '16b', '4h', '8h', '2s', '4s', '2d']
EL = {'8b': 'b', '16b': 'b', '4h': 'h', '8h': 'h', '2s': 's', '4s': 's', '2d': 'd'}
BYTES = ('and', 'orr', 'eor', 'bic', 'bsl', 'bit', 'bif', 'not', 'cnt', 'rev16')   # (on 8b and 16b only)
NO2D = ('mul', 'mla', 'mls', 'smin', 'smax', 'umin', 'umax', 'umaxp', 'uminp', 'cls', 'clz', 'rev64')
for a in INT:
    ok = lambda op: (a in ('8b', '16b') or op not in BYTES) and (a != '2d' or op not in NO2D) and (op != 'rev32' or a in ('8b', '16b', '4h', '8h'))
    for op in ('add', 'sub', 'mul', 'mla', 'mls', 'and', 'orr', 'eor', 'bic', 'cmeq', 'cmhi', 'cmhs', 'cmgt', 'cmge', 'cmtst', 'smin', 'smax', 'umin',
               'umax', 'uqadd', 'uqsub', 'addp', 'umaxp', 'uminp', 'ushl', 'zip1', 'zip2', 'uzp1', 'uzp2', 'bsl', 'bit', 'bif'):
        if ok(op):
            form('simd', f'{op} v3.{a}, v4.{a}, v5.{a}')
    for op in ('neg', 'abs', 'not', 'cnt', 'rev16', 'rev32', 'rev64', 'cls', 'clz'):
        if ok(op):
            form('simd', f'{op} v3.{a}, v4.{a}')
    for op in ('cmeq', 'cmgt', 'cmge', 'cmle', 'cmlt'):
        form('simd', f'{op} v3.{a}, v4.{a}, #0')
    for op in ('shl', 'sshr', 'ushr', 'ssra', 'usra'):
        for k in (1, 3, {'b': 7, 'h': 15, 's': 31, 'd': 63}[EL[a]]):
            if op == 'shl' or k:
                form('simd', f'{op} v3.{a}, v4.{a}, #{k}')
    for op in ('addv', 'umaxv', 'uminv', 'smaxv', 'sminv'):
        if a not in ('2s', '2d'):
            form('simd', f'{op} {EL[a]}3, v4.{a}')
    form('simd', f'dup v3.{a}, v4.{EL[a]}[1]')
    form('simd', f'dup v3.{a}, {"x" if a == "2d" else "w"}4')
    b = '16b' if a in ('16b', '8h', '4s', '2d') else '8b'
    form('simd', f'ext v3.{b}, v4.{b}, v5.{b}, #3')
    form('simd', f'movi v3.{a}, #0x7f' if a != '2d' else 'movi v3.2d, #0xff00ff00ff00ff00')
for a, b, b2 in (('8h', '8b', '16b'), ('4s', '4h', '8h'), ('2d', '2s', '4s')):
    for op in ('smull', 'umull', 'smlal', 'umlal'):
        form('simd', f'{op} v3.{a}, v4.{b}, v5.{b}')
        form('simd', f'{op}2 v3.{a}, v4.{b2}, v5.{b2}')
    for op in ('sshll', 'ushll'):
        form('simd', f'{op} v3.{a}, v4.{b}, #2')
        form('simd', f'{op}2 v3.{a}, v4.{b2}, #1')
    form('simd', f'sxtl v3.{a}, v4.{b}')
    form('simd', f'uxtl v3.{a}, v4.{b}')
    form('simd', f'xtn v3.{b}, v4.{a}')
for a in ('2s', '4s', '2d'):
    form('simd', f'fneg v3.{a}, v4.{a}')
    form('simd', f'fabs v3.{a}, v4.{a}')
    form('simd', f'fmov v3.{a}, #2.0')
for t in ('mul v3.4s, v4.4s, v5.s[2]', 'mla v3.8h, v4.8h, v5.h[3]', 'mls v3.4s, v4.4s, v5.s[0]', 'smull v3.2d, v4.2s, v5.s[1]', 'umlal v3.4s, v4.4h, v5.h[2]',
          'mov v3.16b, v4.16b', 'mov v3.8b, v4.8b', 'mov v3.s[1], v4.s[3]', 'mov v3.d[1], x4', 'mov v3.b[5], w4', 'umov w3, v4.h[3]', 'umov w3, v4.b[15]',
          'mov x3, v4.d[1]', 'mov w3, v4.s[2]', 'mov s3, v4.s[2]', 'mov d3, v4.d[1]', 'mov h3, v4.h[7]', 'mov b3, v4.b[9]', 'ins v3.h[2], w4',
          'movi d3, #0xff0000ff00ff00ff', 'movi v3.4s, #0x7f, lsl #8', 'movi v3.8h, #0x3, lsl #8', 'mvni v3.4s, #0x12', 'mvni v3.8h, #0x3, lsl #8',
          'orr v3.4s, #0x40, lsl #16', 'bic v3.8h, #0xff', 'orr v3.2s, #0x1', 'bic v3.4h, #0x1, lsl #8', 'movi v3.2s, #0x5a, msl #8',
          'add d3, d4, d5', 'sub d3, d4, d5', 'shl d3, d4, #5', 'ushr d3, d4, #63', 'ushr d3, d4, #64', 'sshr d3, d4, #64', 'sshr d3, d4, #1',
          'addp d3, v4.2d', 'uqadd b3, b4, b5', 'uqadd h3, h4, h5', 'uqadd s3, s4, s5', 'uqadd d3, d4, d5', 'uqsub b3, b4, b5', 'uqsub d3, d4, d5',
          'tbl v3.16b, {v4.16b}, v5.16b', 'tbl v3.8b, {v4.16b}, v5.8b',
          'sdot v3.4s, v4.16b, v5.16b', 'udot v3.4s, v4.16b, v5.16b', 'sdot v3.2s, v4.8b, v5.8b', 'udot v3.2s, v4.8b, v5.4b[3]', 'sdot v3.4s, v4.16b, v5.4b[0]'):
    form('simd', t)

# ---- loads and stores of the SIMD&FP registers (the memory compared too; x4 the base, x5 an index) ----
for t in ('ldr q3, [x4, #16]', 'ldr q3, [x4, #-16]!', 'ldr q3, [x4], #32', 'str q3, [x4, #-16]!', 'str q3, [x4, #4080]', 'ldr d3, [x4], #8', 'str d3, [x4, #8]',
          'ldr s3, [x4, #4]', 'str s3, [x4, x5, lsl #2]', 'ldr d3, [x4, x5]', 'ldr q3, [x4, x5, lsl #4]', 'ldr h3, [x4, #2]', 'str h3, [x4, #-2]!',
          'ldr b3, [x4, #1]', 'str b3, [x4, #1]', 'ldp q3, q4, [x4, #32]', 'stp q3, q4, [x4, #-32]!', 'stp d3, d4, [x4, #-16]!', 'ldp s3, s4, [x4], #8',
          'ldp d3, d4, [x4]', 'ldur q3, [x4, #-1]', 'stur d3, [x4, #3]', 'stur q3, [x4, #-255]', 'ldur s3, [x4, #255]',
          'ld1r {v3.4s}, [x4]', 'ld1r {v3.16b}, [x4], #1', 'ld1r {v3.2d}, [x4], x5', 'ld1r {v3.8h}, [x4]', 'st1 {v3.s}[1], [x4]', 'st1 {v3.b}[15], [x4], #1',
          'st1 {v3.d}[1], [x4]', 'st1 {v3.h}[6], [x4], #2'):
    form('vmem', t)

# ---- what Apple's compilers emit beyond the forms above (found by lifting Homebrew's arm64 macOS bottles: the code
# closest to iOS's that is free to read) ----
for t in ('ld1 {v3.16b}, [x4]', 'ld1 {v3.2d, v4.2d}, [x4], #32', 'ld1 {v3.4s, v4.4s, v5.4s}, [x4]', 'ld1 {v3.2d, v4.2d, v5.2d, v6.2d}, [x4], x5',
          'ld1 {v3.8b, v4.8b}, [x4]', 'st1 {v3.16b}, [x4]', 'st1 {v3.2d, v4.2d, v5.2d, v6.2d}, [x4]', 'st1 {v3.4h, v4.4h, v5.4h}, [x4], #24',
          'ld2 {v3.16b, v4.16b}, [x4]', 'ld2 {v3.4h, v4.4h}, [x4], #16', 'st2 {v3.16b, v4.16b}, [x4]', 'st2 {v3.2s, v4.2s}, [x4], x5',
          'ld3 {v3.16b, v4.16b, v5.16b}, [x4], #48', 'ld3 {v3.4s, v4.4s, v5.4s}, [x4]', 'st3 {v3.8b, v4.8b, v5.8b}, [x4]', 'ld4 {v3.2s, v4.2s, v5.2s, v6.2s}, [x4]',
          'ld4 {v3.8h, v4.8h, v5.8h, v6.8h}, [x4], #64', 'st4 {v3.4s, v4.4s, v5.4s, v6.4s}, [x4]', 'st4 {v3.16b, v4.16b, v5.16b, v6.16b}, [x4], #64',
          'ld4 {v30.4s, v31.4s, v0.4s, v1.4s}, [x4]', 'ld3r {v3.8b, v4.8b, v5.8b}, [x4]', 'ld2r {v3.4s, v4.4s}, [x4], #8', 'ld4r {v3.2d, v4.2d, v5.2d, v6.2d}, [x4]',
          'ld1 {v3.s}[1], [x4]', 'ld1 {v3.b}[9], [x4], #1', 'ld2 {v3.h, v4.h}[5], [x4]', 'st2 {v3.d, v4.d}[1], [x4], #16', 'ld3 {v3.s, v4.s, v5.s}[3], [x4]',
          'st4 {v3.b, v4.b, v5.b, v6.b}[15], [x4]', 'st1 {v3.s}[1], [x4], x5'):
    form('vmem', t)
for t in ('shrn v3.4h, v4.4s, #1', 'shrn2 v3.16b, v4.8h, #7', 'rshrn v3.2s, v4.2d, #32', 'rshrn2 v3.8h, v4.4s, #3', 'sri v3.16b, v4.16b, #1',
          'sri v3.2d, v4.2d, #64', 'sri v3.4s, v4.4s, #17', 'sli v3.2s, v4.2s, #8', 'sli v3.8h, v4.8h, #0', 'sli v3.2d, v4.2d, #63',
          'uaddw v3.2d, v4.2d, v5.2s', 'uaddw2 v3.2d, v4.2d, v5.4s', 'saddw v3.8h, v4.8h, v5.8b', 'uaddl v3.8h, v4.8b, v5.8b', 'saddl2 v3.4s, v4.8h, v5.8h',
          'usubl v3.2d, v4.2s, v5.2s', 'usubl2 v3.2d, v4.4s, v5.4s', 'ssubl v3.4s, v4.4h, v5.4h', 'usubw v3.8h, v4.8h, v5.8b', 'ssubw2 v3.2d, v4.2d, v5.4s',
          'uabd v3.8b, v4.8b, v5.8b', 'sabd v3.4s, v4.4s, v5.4s', 'sabd v3.16b, v4.16b, v5.16b', 'uabdl v3.8h, v4.8b, v5.8b', 'sabdl2 v3.2d, v4.4s, v5.4s',
          'uaba v3.16b, v4.16b, v5.16b', 'uabal v3.4s, v4.4h, v5.4h', 'uhadd v3.8b, v4.8b, v5.8b', 'shadd v3.4s, v4.4s, v5.4s', 'urhadd v3.16b, v4.16b, v5.16b',
          'srhadd v3.8h, v4.8h, v5.8h', 'uhsub v3.4h, v4.4h, v5.4h', 'trn1 v3.4s, v4.4s, v5.4s', 'trn2 v3.4s, v4.4s, v5.4s', 'trn1 v3.16b, v4.16b, v5.16b',
          'trn2 v3.2d, v4.2d, v5.2d', 'trn2 v3.8b, v4.8b, v5.8b', 'addhn v3.4h, v4.4s, v5.4s', 'addhn2 v3.16b, v4.8h, v5.8h', 'subhn v3.2s, v4.2d, v5.2d',
          'raddhn v3.8b, v4.8h, v5.8h', 'rsubhn2 v3.4s, v4.2d, v5.2d', 'orn v3.16b, v4.16b, v5.16b', 'orn v3.8b, v4.8b, v5.8b',
          'tbl v3.16b, {v4.16b, v5.16b, v6.16b, v7.16b}, v8.16b', 'tbl v3.8b, {v4.16b, v5.16b}, v6.8b', 'tbl v3.16b, {v31.16b, v0.16b, v1.16b}, v8.16b',
          'tbx v3.16b, {v4.16b, v5.16b, v6.16b}, v7.16b', 'tbx v3.8b, {v4.16b}, v5.8b', 'cmhi d3, d4, d5', 'cmeq d3, d4, d5', 'cmge d3, d4, d5', 'cmtst d3, d4, d5',
          'fmul v3.2d, v4.2d, v5.d[1]', 'fmla v3.4s, v4.4s, v5.s[3]', 'fmls v3.2s, v4.2s, v5.s[0]', 'fcvtl v3.2d, v4.2s', 'fcvtl2 v3.2d, v4.4s',
          'fcvtn v3.2s, v4.2d', 'fcvtn2 v3.4s, v4.2d'):
    form('simd', t)
for a in ('2s', '4s', '2d'):
    for op in ('fadd', 'fsub', 'fmul', 'fdiv', 'fmax', 'fmin', 'fmaxnm', 'fminnm', 'fabd', 'fmla', 'fmls', 'fcmeq', 'fcmge', 'fcmgt'):
        form('simd', f'{op} v3.{a}, v4.{a}, v5.{a}')
    for op in ('fcmeq', 'fcmge', 'fcmgt', 'fcmle', 'fcmlt'):
        form('simd', f'{op} v3.{a}, v4.{a}, #0.0')
    for op in ('frintn', 'frintp', 'frintm', 'frintz', 'frinta', 'frintx', 'frinti', 'fcvtzs', 'fcvtzu', 'scvtf', 'ucvtf'):
        form('simd', f'{op} v3.{a}, v4.{a}')
for p, w in P.items():
    for op in ('fmax', 'fmin', 'fmaxnm', 'fminnm', 'fabd', 'fnmul'):
        form('fp', f'{op} {p}3, {p}4, {p}5')
    form('fp', f'fccmp {p}4, {p}5, #8, ls')
    form('fp', f'fccmpe {p}4, {p}5, #3, eq')
    for g in ('w', 'x'):
        for op in ('fcvtns', 'fcvtnu', 'fcvtps', 'fcvtpu', 'fcvtms', 'fcvtmu', 'fcvtas', 'fcvtau'):
            form('fp', f'{op} {g}3, {p}4')
for t in ('fmul d3, d4, v5.d[1]', 'fmul s3, s4, v5.s[2]', 'fmla d3, d4, v5.d[0]', 'fmls s3, s4, v5.s[3]', 'fmov x30, d4', 'fmov d3, x30', 'fmov x29, d4',
          'crc32b w3, w4, w5', 'crc32h w3, w4, w5', 'crc32w w3, w4, w5', 'crc32x w3, w4, x5', 'crc32cb w3, w4, w5', 'crc32cx w3, w4, x5', 'mrs x3, nzcv', 'msr nzcv, x4'):
    form('fp', t)

# crypto (AES, PMULL, SHA-1, SHA-256, SHA-512, SHA-3), what the A15 has
for t in ('aese v3.16b, v4.16b', 'aesd v3.16b, v4.16b', 'aesmc v3.16b, v4.16b', 'aesimc v3.16b, v4.16b', 'aesmc v3.16b, v3.16b',
          'pmull v3.1q, v4.1d, v5.1d', 'pmull2 v3.1q, v4.2d, v5.2d', 'pmull v3.8h, v4.8b, v5.8b', 'pmull2 v3.8h, v4.16b, v5.16b', 'pmul v3.16b, v4.16b, v5.16b',
          'sha1c q3, s4, v5.4s', 'sha1p q3, s4, v5.4s', 'sha1m q3, s4, v5.4s', 'sha1h s3, s4', 'sha1su0 v3.4s, v4.4s, v5.4s', 'sha1su1 v3.4s, v4.4s',
          'sha256h q3, q4, v5.4s', 'sha256h2 q3, q4, v5.4s', 'sha256su0 v3.4s, v4.4s', 'sha256su1 v3.4s, v4.4s, v5.4s',
          'sha512h q3, q4, v5.2d', 'sha512h2 q3, q4, v5.2d', 'sha512su0 v3.2d, v4.2d', 'sha512su1 v3.2d, v4.2d, v5.2d',
          'eor3 v3.16b, v4.16b, v5.16b, v6.16b', 'bcax v3.16b, v4.16b, v5.16b, v6.16b', 'rax1 v3.2d, v4.2d, v5.2d', 'xar v3.2d, v4.2d, v5.2d, #13',
          'xar v3.2d, v4.2d, v5.2d, #0', 'sm3ss1 v3.4s, v4.4s, v5.4s, v6.4s', 'sm3tt1a v3.4s, v4.4s, v5.s[0]', 'sm3tt1b v3.4s, v4.4s, v5.s[3]',
          'sm3tt2a v3.4s, v4.4s, v5.s[1]', 'sm3tt2b v3.4s, v4.4s, v5.s[2]', 'sm3partw1 v3.4s, v4.4s, v5.4s', 'sm3partw2 v3.4s, v4.4s, v5.4s',
          'sm4e v3.4s, v4.4s', 'sm4ekey v3.4s, v4.4s, v5.4s', 'sm4e v3.4s, v3.4s', 'sm3tt1a v3.4s, v3.4s, v3.s[2]'):
    form('crypto', t)
# saturating and rounding integer lanes, pairwise and across lanes, lane moves
for t in ('sqadd v3.16b, v4.16b, v5.16b', 'sqadd v3.4s, v4.4s, v5.4s', 'sqadd s3, s4, s5', 'sqadd d3, d4, d5', 'sqadd b3, b4, b5', 'uqadd v3.8h, v4.8h, v5.8h',
          'uqadd d3, d4, d5', 'sqsub v3.8h, v4.8h, v5.8h', 'sqsub d3, d4, d5', 'uqsub v3.2d, v4.2d, v5.2d', 'uqsub h3, h4, h5',
          'sshl v3.4s, v4.4s, v5.4s', 'sshl d3, d4, d5', 'ushl v3.8h, v4.8h, v5.8h', 'srshl v3.16b, v4.16b, v5.16b', 'urshl v3.2d, v4.2d, v5.2d', 'srshl d3, d4, d5',
          'sqshl v3.4s, v4.4s, v5.4s', 'uqshl v3.8b, v4.8b, v5.8b', 'sqrshl v3.8h, v4.8h, v5.8h', 'uqrshl v3.2d, v4.2d, v5.2d',
          'srshr v3.4s, v4.4s, #7', 'srshr v3.2d, v4.2d, #64', 'urshr v3.16b, v4.16b, #8', 'urshr d3, d4, #1', 'srsra v3.8h, v4.8h, #3', 'ursra v3.4s, v4.4s, #32',
          'sqshl v3.4s, v4.4s, #5', 'uqshl v3.16b, v4.16b, #7', 'sqshlu v3.8h, v4.8h, #3', 'sqshlu d3, d4, #63', 'sqshl b3, b4, #1',
          'sqxtn v3.8b, v4.8h', 'sqxtn2 v3.8h, v4.4s', 'sqxtun v3.4h, v4.4s', 'sqxtun2 v3.16b, v4.8h', 'uqxtn v3.2s, v4.2d', 'uqxtn2 v3.4s, v4.2d',
          'sqxtn s3, d4', 'sqxtun b3, h4', 'uqxtn h3, s4', 'xtn2 v3.16b, v4.8h', 'xtn2 v3.4s, v4.2d',
          'sqshrn v3.8b, v4.8h, #3', 'sqrshrn v3.4h, v4.4s, #16', 'sqrshrn2 v3.8h, v4.4s, #1', 'sqshrun v3.2s, v4.2d, #20', 'sqrshrun v3.8b, v4.8h, #6',
          'sqrshrun2 v3.16b, v4.8h, #8', 'uqshrn v3.4h, v4.4s, #9', 'uqrshrn2 v3.4s, v4.2d, #31', 'sqrshrn s3, d4, #12', 'uqrshrn b3, h4, #2',
          'sqdmulh v3.8h, v4.8h, v5.8h', 'sqdmulh v3.4s, v4.4s, v5.4s', 'sqrdmulh v3.8h, v4.8h, v5.8h', 'sqrdmulh v3.2s, v4.2s, v5.2s',
          'sqrdmulh v3.8h, v4.8h, v5.h[7]', 'sqdmulh v3.4s, v4.4s, v5.s[1]', 'sqrdmulh s3, s4, s5', 'sqdmulh h3, h4, h5',
          'sqrdmlah v3.8h, v4.8h, v5.8h', 'sqrdmlsh v3.4s, v4.4s, v5.4s', 'sqrdmlah v3.4s, v4.4s, v5.s[2]',
          'smlsl v3.4s, v4.4h, v5.4h', 'smlsl2 v3.2d, v4.4s, v5.4s', 'umlsl v3.8h, v4.8b, v5.8b', 'umlsl2 v3.4s, v4.8h, v5.8h', 'smlsl v3.4s, v4.4h, v5.h[3]',
          'uaddlp v3.8h, v4.16b', 'saddlp v3.2d, v4.4s', 'uadalp v3.4s, v4.8h', 'sadalp v3.4h, v4.8b', 'uaddlv h3, v4.16b', 'uaddlv s3, v4.8h',
          'saddlv d3, v4.4s', 'saddlv h3, v4.8b', 'rbit v3.16b, v4.16b', 'rbit v3.8b, v4.8b', 'smov x3, v4.b[13]', 'smov w3, v4.h[2]', 'smov x3, v4.s[3]'):
    form('sat', t)
# I8MM: Unicorn 2.1.4 stops on these in every vector, so fpemu.c compares the lifted C with the statements
for t, spec in (('usdot v3.4s, v4.16b, v5.16b', 'v_dot8(s,3,4,5,4,1,0,-1);'), ('usdot v3.2s, v4.8b, v5.4b[1]', 'v_dot8(s,3,4,5,2,1,0,1);'),
                ('sudot v3.4s, v4.16b, v5.4b[3]', 'v_dot8(s,3,4,5,4,0,1,3);'), ('smmla v3.4s, v4.16b, v5.16b', 'v_mmla(s,3,4,5,0,0);'),
                ('ummla v3.4s, v4.16b, v5.16b', 'v_mmla(s,3,4,5,1,1);'), ('usmmla v3.4s, v4.16b, v5.16b', 'v_mmla(s,3,4,5,1,0);')):
    form('sat', t, spec)
# FP lanes: pairwise, across, square root, estimates and steps, conversions
for a in ('2s', '4s', '2d'):
    for op in ('faddp', 'fmaxp', 'fminp', 'fmaxnmp', 'fminnmp', 'frecps', 'frsqrts'):
        form('simd', f'{op} v3.{a}, v4.{a}, v5.{a}')
    for op in ('fsqrt', 'frecpe', 'frsqrte', 'fcvtns', 'fcvtnu', 'fcvtps', 'fcvtpu', 'fcvtms', 'fcvtmu', 'fcvtas', 'fcvtau'):
        form('simd', f'{op} v3.{a}, v4.{a}')
    form('simd', f'fcvtzs v3.{a}, v4.{a}, #3')
    form('simd', f'fcvtzu v3.{a}, v4.{a}, #1')
    form('simd', f'scvtf v3.{a}, v4.{a}, #5')
    form('simd', f'ucvtf v3.{a}, v4.{a}, #2')
for t in ('fmaxv s3, v4.4s', 'fminv s3, v4.4s', 'fmaxnmv s3, v4.4s', 'fminnmv s3, v4.4s', 'faddp s3, v4.2s', 'faddp d3, v4.2d', 'fmaxp d3, v4.2d',
          'fminnmp s3, v4.2s', 'frecpe s3, s4', 'frecpe d3, d4', 'frsqrte s3, s4', 'frecps d3, d4, d5', 'frsqrts s3, s4, s5'):
    form('simd', t)

# FEAT_FCMA, FEAT_FHM, FEAT_FRINTTS (iDroid passes the host's on to iOS: kernel/commpage.cpp)
for g_ in ('simd', 'half'):
    for t in ('fcmla v3.4s, v4.4s, v5.4s, #0', 'fcmla v3.4s, v4.4s, v5.4s, #90', 'fcmla v3.2d, v4.2d, v5.2d, #180', 'fcmla v3.2s, v4.2s, v5.2s, #270',
              'fcmla v3.8h, v4.8h, v5.8h, #90', 'fcmla v3.4h, v4.4h, v5.4h, #180', 'fcmla v3.4s, v4.4s, v5.s[1], #270', 'fcmla v3.8h, v4.8h, v5.h[2], #0',
              'fcmla v3.4h, v4.4h, v5.h[1], #90', 'fcadd v3.4s, v4.4s, v5.4s, #90', 'fcadd v3.2d, v4.2d, v5.2d, #270', 'fcadd v3.8h, v4.8h, v5.8h, #270',
              'fcadd v3.2s, v4.2s, v5.2s, #90', 'fmlal v3.4s, v4.4h, v5.4h', 'fmlal2 v3.4s, v4.4h, v5.4h', 'fmlsl v3.2s, v4.2h, v5.2h',
              'fmlsl2 v3.2s, v4.2h, v5.2h', 'fmlal v3.4s, v4.4h, v5.h[7]', 'fmlsl2 v3.4s, v4.4h, v5.h[3]'):
        form(g_, t)
for t in ('frint32z v3.4s, v4.4s', 'frint32x v3.2s, v4.2s', 'frint64z v3.2d, v4.2d', 'frint64x v3.4s, v4.4s', 'frint32z d3, d4', 'frint32x s3, s4',
          'frint64z s3, s4', 'frint64x d3, d4'):
    form('simd', t)
# what iOS 27's code has beyond the above: the scalar compares, FACGE and FACGT, FMULX, FRECPX, FCVTXN (round to odd),
# the conversions of halves on lanes, the saturating doubling multiplies, USQADD and the rest, SMAXP, scalar USHL
for t in ('fcmeq s3, s4, s5', 'fcmeq d3, d4, d5', 'fcmge s3, s4, s5', 'fcmge d3, d4, d5', 'fcmgt s3, s4, s5', 'fcmgt d3, d4, d5',
          'fcmeq s3, s4, #0.0', 'fcmge d3, d4, #0.0', 'fcmgt s3, s4, #0.0', 'fcmle d3, d4, #0.0', 'fcmlt s3, s4, #0.0', 'fcmlt d3, d4, #0.0',
          'facge s3, s4, s5', 'facge d3, d4, d5', 'facgt s3, s4, s5', 'facgt d3, d4, d5', 'facge v3.2s, v4.2s, v5.2s', 'facge v3.4s, v4.4s, v5.4s',
          'facgt v3.4s, v4.4s, v5.4s', 'facgt v3.2d, v4.2d, v5.2d', 'fmulx s3, s4, s5', 'fmulx d3, d4, d5', 'fmulx v3.2s, v4.2s, v5.2s',
          'fmulx v3.4s, v4.4s, v5.4s', 'fmulx v3.2d, v4.2d, v5.2d', 'fmulx v3.4s, v4.4s, v5.s[3]', 'fmulx v3.2d, v4.2d, v5.d[1]',
          'fmulx s3, s4, v5.s[1]', 'fmulx d3, d4, v5.d[0]', 'frecpx s3, s4', 'frecpx d3, d4', 'fcvtxn s3, d4', 'fcvtxn v3.2s, v4.2d',
          'fcvtxn2 v3.4s, v4.2d', 'fcvtn v3.4h, v4.4s', 'fcvtn2 v3.8h, v4.4s', 'fcvtms s3, s4', 'fcvtps d3, d4', 'fcvtns s3, s4',
          'fcvtas d3, d4', 'fcvtmu d3, d4', 'fcvtzs s3, s4', 'fcvtzu d3, d4', 'fcvtzs d3, d4, #7', 'fcvtau s3, s4'):
    form('simd', t)
for t in ('fcvtl v3.4s, v4.4h', 'fcvtl2 v3.4s, v4.8h'):
    form('half', t)
for t in ('sqdmull v3.4s, v4.4h, v5.4h', 'sqdmull v3.2d, v4.2s, v5.2s', 'sqdmull2 v3.4s, v4.8h, v5.8h', 'sqdmull2 v3.2d, v4.4s, v5.4s',
          'sqdmlal v3.4s, v4.4h, v5.4h', 'sqdmlal2 v3.2d, v4.4s, v5.4s', 'sqdmlsl v3.2d, v4.2s, v5.2s', 'sqdmlsl2 v3.4s, v4.8h, v5.8h',
          'sqdmull v3.4s, v4.4h, v5.h[7]', 'sqdmull2 v3.2d, v4.4s, v5.s[2]', 'sqdmlal v3.2d, v4.2s, v5.s[1]', 'sqdmlsl2 v3.4s, v4.8h, v5.h[0]',
          'sqdmull s3, h4, h5', 'sqdmull d3, s4, s5', 'sqdmlal s3, h4, h5', 'sqdmlsl d3, s4, s5', 'sqdmlal d3, s4, v5.s[3]', 'sqdmull s3, h4, v5.h[2]',
          'usqadd v3.16b, v4.16b', 'usqadd v3.4h, v4.4h', 'usqadd v3.2d, v4.2d', 'suqadd v3.8b, v4.8b', 'suqadd v3.4s, v4.4s', 'suqadd v3.2d, v4.2d',
          'usqadd b3, b4', 'usqadd d3, d4', 'suqadd h3, h4', 'suqadd s3, s4', 'sqneg v3.16b, v4.16b', 'sqneg v3.8h, v4.8h', 'sqneg v3.2d, v4.2d',
          'sqabs v3.8b, v4.8b', 'sqabs v3.4s, v4.4s', 'sqabs v3.2d, v4.2d', 'sqneg b3, b4', 'sqneg d3, d4', 'sqabs h3, h4', 'sqabs s3, s4',
          'smaxp v3.8b, v4.8b, v5.8b', 'smaxp v3.8h, v4.8h, v5.8h', 'smaxp v3.4s, v4.4s, v5.4s', 'sminp v3.16b, v4.16b, v5.16b',
          'sminp v3.4h, v4.4h, v5.4h', 'sminp v3.2s, v4.2s, v5.2s', 'ushl d3, d4, d5', 'urshl d3, d4, d5', 'uqshl d3, d4, d5', 'sqrshl d3, d4, d5'):
    form('sat', t)
GROUPS = []
for f in FORMS:
    if f[0] not in GROUPS:
        GROUPS.append(f[0])


def addr(k):
    return BASE + 4 * k


def words(binfile):
    b = open(binfile, 'rb').read()
    assert len(b) == 4 * len(FORMS), f'{binfile}: {len(b)} bytes for {len(FORMS)} forms'
    return [struct.unpack_from('<I', b, 4 * k)[0] for k in range(len(FORMS))]


if __name__ == '__main__':
    if sys.argv[1:2] == ['asm']:
        open(sys.argv[2], 'w').write('// generated by tools/proofs/a64/fpgen.py\n.text\n' + ''.join(f'  {f[2]}\n' for f in FORMS))
    elif sys.argv[1:2] == ['one']:
        open(sys.argv[3], 'w').write(''.join(f'{addr(k):x} {w:08x}\n' for k, w in enumerate(words(sys.argv[2]))))
    elif sys.argv[1:2] == ['glue']:
        ws, lines = words(sys.argv[2]), open(sys.argv[3]).read().split('\n')
        out = ['// generated by tools/proofs/a64/fpgen.py: each form\'s lifted C and its statement (a64fspec.h), or none']
        for k, (group, name, text, spec) in enumerate(FORMS):
            c = 'trap(0,"UNSUP");' if lines[k] == 'UNSUP' else lines[k]
            out.append(f'static u64 lifted_{name}(void){{ {c} return 1; }}')
            if spec:
                out.append(f'static void spec_{name}(F64*s){{s->next=s->pc+4;{spec}}}')
        out.append('static const struct Form { const char *group, *name, *text; u32 word; u64 addr; u64 (*lifted)(void); void (*spec)(F64 *); } forms[] = {')
        for k, (group, name, text, spec) in enumerate(FORMS):
            out.append(f'  {{"{group}","{name}","{text}",0x{ws[k]:08x},0x{addr(k):x},lifted_{name},{"spec_" + name if spec else "0"}}},')
        out.append('};')
        open(sys.argv[4], 'w').write('\n'.join(out) + '\n')
        unsup = [f[1] for k, f in enumerate(FORMS) if lines[k] == 'UNSUP']
        if unsup:
            print(f'a64 fp: the lifter does not lift {len(unsup)} forms: {" ".join(unsup)}')
    elif sys.argv[1:2] == ['list']:
        for grp in GROUPS:
            print(grp, sum(1 for f in FORMS if f[0] == grp), sum(1 for f in FORMS if f[0] == grp and f[3]))
        print('total', len(FORMS))
    else:
        sys.exit(__doc__)
