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
# FJCVTZS (FEAT_JSCVT, in arm64e's JavaScriptCore): JavaScript's ToInt32, Z set where exact (Unicorn alone)
form('fp', 'fjcvtzs w3, d4')
form('fpcr', 'mrs x3, fpcr', 'a_setx(s,3,0);')
form('fpcr', 'mrs x3, fpsr')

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
          'tbl v3.16b, {v4.16b}, v5.16b', 'tbl v3.8b, {v4.16b}, v5.8b'):
    form('simd', t)

# ---- loads and stores of the SIMD&FP registers (the memory compared too; x4 the base, x5 an index) ----
for t in ('ldr q3, [x4, #16]', 'ldr q3, [x4, #-16]!', 'ldr q3, [x4], #32', 'str q3, [x4, #-16]!', 'str q3, [x4, #4080]', 'ldr d3, [x4], #8', 'str d3, [x4, #8]',
          'ldr s3, [x4, #4]', 'str s3, [x4, x5, lsl #2]', 'ldr d3, [x4, x5]', 'ldr q3, [x4, x5, lsl #4]', 'ldr h3, [x4, #2]', 'str h3, [x4, #-2]!',
          'ldr b3, [x4, #1]', 'str b3, [x4, #1]', 'ldp q3, q4, [x4, #32]', 'stp q3, q4, [x4, #-32]!', 'stp d3, d4, [x4, #-16]!', 'ldp s3, s4, [x4], #8',
          'ldp d3, d4, [x4]', 'ldur q3, [x4, #-1]', 'stur d3, [x4, #3]', 'stur q3, [x4, #-255]', 'ldur s3, [x4, #255]',
          'ld1r {v3.4s}, [x4]', 'ld1r {v3.16b}, [x4], #1', 'ld1r {v3.2d}, [x4], x5', 'ld1r {v3.8h}, [x4]', 'st1 {v3.s}[1], [x4]', 'st1 {v3.b}[15], [x4], #1',
          'st1 {v3.d}[1], [x4]', 'st1 {v3.h}[6], [x4], #2'):
    form('vmem', t)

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
