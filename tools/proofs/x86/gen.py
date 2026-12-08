#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The instructions tools/proofs/x86 proves, each once: its assembly, and what Intel's manual says it does, as a
call of x86spec.h. One list, so the bytes that are lifted, the bytes that run on the CPU and the statement proved
cannot drift apart.

  gen.py asm <out.s>             the test functions, one per instruction form (GNU as, Intel syntax)
  gen.py glue <nm output> <out.h>  for each, its specification and where the lifter put its C (f_<address>)
  gen.py list                    the forms, by group
  gen.py units                   the names of the prover's runs (-DPROVE_<unit>; a form alone is -DPROVE_ONE=<name>)

A test function is:   cmp r8b, r9b ; sahf        every flag state can be asked for (x86spec.h x_before)
                      <the instruction>           on RBX, RCX, RSI, RDI (and RAX, RDX where it says so itself)
                      seto r10b ; mov r11, rax ; lahf ; ret     the flags where a caller reads them (x_after)
or it ends in `setcc r10b`, a `jcc` or a `cmovcc`, to prove the condition the lifter writes after that instruction
(crates/lifter: Lazy::cond, the comparison of operands it writes in place of the flags)."""
import sys

W = (8, 16, 32, 64)
NAMES = {
    'rax': ('al', 'ax', 'eax', 'rax'), 'rcx': ('cl', 'cx', 'ecx', 'rcx'), 'rdx': ('dl', 'dx', 'edx', 'rdx'),
    'rbx': ('bl', 'bx', 'ebx', 'rbx'), 'rsi': ('sil', 'si', 'esi', 'rsi'), 'rdi': ('dil', 'di', 'edi', 'rdi'),
}
CC = ['o', 'no', 'b', 'ae', 'e', 'ne', 'be', 'a', 's', 'ns', 'p', 'np', 'l', 'ge', 'le', 'g']


def reg(r, w):
    return NAMES[r][W.index(w)]


def X(r):
    return 'X_' + r.upper()


FORMS = []   # (group, name, asm lines, spec statements, tail, options)


def form(group, name, asm, spec, tail='flags', **opts):
    """opts: vec=True, a form on the vector unit (x86sse.h; run on the CPU, not proved); mxcsr=<value>, the MXCSR its
    states start from (else 0x1f80)"""
    FORMS.append((group, name, asm if isinstance(asm, list) else [asm], spec, tail, opts))


def g(r, w):
    return f'x_get(s,{X(r)},{w})'


def put(r, w, v):
    return f'x_set(s,{X(r)},{w},{v});'


# what each instruction is, on D (RBX) and S (RCX): its assembly and the manual's operation
def alu(op, w, d='rbx', s_='rcx', src=None):
    """(assembly, specification) of a two-operand arithmetic or logical instruction; src: an immediate instead of S"""
    a, b = g(d, w), (g(s_, w) if src is None else f'(uint64_t){src}ll')
    text = f'{op} {reg(d, w)}, {reg(s_, w) if src is None else src}'
    spec = {
        'add': put(d, w, f'x_add(s,{w},{a},{b},0)'), 'adc': put(d, w, f'x_add(s,{w},{a},{b},s->cf)'),
        'sub': put(d, w, f'x_sub(s,{w},{a},{b},0)'), 'sbb': put(d, w, f'x_sub(s,{w},{a},{b},s->cf)'),
        'cmp': f'(void)x_sub(s,{w},{a},{b},0);',
        'and': put(d, w, f'x_logic(s,{w},{a}&{b})'), 'or': put(d, w, f'x_logic(s,{w},{a}|{b})'),
        'xor': put(d, w, f'x_logic(s,{w},{a}^{b})'), 'test': f'(void)x_logic(s,{w},{a}&{b});',
    }[op]
    return text, spec


def unary(op, w, d='rbx'):
    a = g(d, w)
    spec = {'inc': put(d, w, f'x_inc(s,{w},{a})'), 'dec': put(d, w, f'x_dec(s,{w},{a})'),
            'neg': put(d, w, f'x_neg(s,{w},{a})'), 'not': put(d, w, f'~{a}')}[op]
    return f'{op} {reg(d, w)}', spec


def shift(op, w, count=None, d='rbx'):
    """count None: by CL"""
    kind = {'shl': 'x_shift(s,X_SHL', 'shr': 'x_shift(s,X_SHR', 'sar': 'x_shift(s,X_SAR', 'rol': 'x_rotate(s,X_ROL',
            'ror': 'x_rotate(s,X_ROR', 'rcl': 'x_rotate(s,X_RCL', 'rcr': 'x_rotate(s,X_RCR'}[op]
    n = g('rcx', 8) if count is None else str(count)
    return f'{op} {reg(d, w)}, {"cl" if count is None else count}', put(d, w, f'{kind},{w},{g(d, w)},{n})')


def shiftd(op, w, count=None):
    n = g('rcx', 8) if count is None else str(count)
    left = 1 if op == 'shld' else 0
    return (f'{op} {reg("rbx", w)}, {reg("rsi", w)}, {"cl" if count is None else count}',
            put('rbx', w, f'x_shiftd(s,{left},{w},X_RBX,{g("rbx", w)},{g("rsi", w)},{n})'))


for w in W:
    for op in ('add', 'adc', 'sub', 'sbb', 'cmp', 'and', 'or', 'xor', 'test'):
        form('alu', f'{op}{w}', *alu(op, w))
    for op in ('inc', 'dec', 'neg', 'not'):
        form('alu', f'{op}{w}', *unary(op, w))
# immediates: a byte sign-extended to the operand, a full one, and 64-bit code's 32 bits sign-extended
for op in ('add', 'adc', 'sub', 'sbb', 'cmp', 'and', 'or', 'xor'):
    form('alu', f'{op}64_imm8', *alu(op, 64, src=-5))
    form('alu', f'{op}32_imm32', *alu(op, 32, src=0x12345678))
    form('alu', f'{op}64_imm32', *alu(op, 64, src=-0x12345678))
    form('alu', f'{op}16_imm8', *alu(op, 16, src=-128))
form('alu', 'test64_imm32', *alu('test', 64, src=-0x80000000))
form('alu', 'test8_imm8', *alu('test', 8, src=0x80))
# the second byte of a register (AH, BH, CH, DH)
form('alu', 'add_bh_cl', 'add bh, cl', 'x_seth(s,X_RBX,x_add(s,8,x_geth(s,X_RBX),x_get(s,X_RCX,8),0));')
form('alu', 'cmp_ch_bl', 'cmp ch, bl', '(void)x_sub(s,8,x_geth(s,X_RCX),x_get(s,X_RBX,8),0);')
form('alu', 'xor_dh_dh', 'xor dh, dh', 'x_seth(s,X_RDX,x_logic(s,8,0));')

for w in W:
    for op in ('shl', 'shr', 'sar'):
        form('shift', f'{op}{w}_cl', *shift(op, w))
        form('shift', f'{op}{w}_1', *shift(op, w, 1))
    # (RCL and RCR are not here: the lifter does not lift them in 64-bit code, and says so in its report)
    for op in ('rol', 'ror'):
        form('rotate', f'{op}{w}_cl', *shift(op, w))
        form('rotate', f'{op}{w}_1', *shift(op, w, 1))
for op, w, n in (('shl', 64, 63), ('shl', 32, 31), ('shr', 16, 15), ('sar', 8, 7), ('sar', 64, 33), ('shr', 32, 4)):
    form('shift', f'{op}{w}_{n}', *shift(op, w, n))
for op, w, n in (('rol', 8, 8), ('ror', 16, 16), ('rol', 32, 31), ('ror', 64, 63), ('rol', 16, 17), ('ror', 8, 9)):
    form('rotate', f'{op}{w}_{n}', *shift(op, w, n))
for w in (16, 32, 64):
    for op in ('shld', 'shrd'):
        form('shiftd', f'{op}{w}_cl', *shiftd(op, w))
        form('shiftd', f'{op}{w}_1', *shiftd(op, w, 1))
        form('shiftd', f'{op}{w}_7', *shiftd(op, w, 7))

for w in W:
    for op in ('mul', 'imul', 'div', 'idiv'):
        fn = {'mul': 'x_mul1', 'imul': 'x_imul1', 'div': 'x_div', 'idiv': 'x_idiv'}[op]
        form('muldiv64' if w == 64 else 'muldiv', f'{op}{w}', f'{op} {reg("rbx", w)}', f'{fn}(s,{w},{g("rbx", w)});')
for w in (16, 32, 64):
    grp = 'muldiv64' if w == 64 else 'muldiv'
    form(grp, f'imul{w}_rr', f'imul {reg("rbx", w)}, {reg("rcx", w)}', put('rbx', w, f'x_imul2(s,{w},{g("rbx", w)},{g("rcx", w)})'))
    form(grp, f'imul{w}_rri', f'imul {reg("rbx", w)}, {reg("rcx", w)}, -77', put('rbx', w, f'x_imul2(s,{w},{g("rcx", w)},(uint64_t)-77ll)'))

for w in (16, 32, 64):
    form('bits', f'bsf{w}', f'bsf {reg("rbx", w)}, {reg("rcx", w)}', f'x_bitscan(s,0,{w},X_RBX,{g("rcx", w)});')
    form('bits', f'bsr{w}', f'bsr {reg("rbx", w)}, {reg("rcx", w)}', f'x_bitscan(s,1,{w},X_RBX,{g("rcx", w)});')
    form('bits', f'popcnt{w}', f'popcnt {reg("rbx", w)}, {reg("rcx", w)}', put('rbx', w, f'x_popcnt(s,{w},{g("rcx", w)})'))
    form('bits', f'bt{w}', f'bt {reg("rbx", w)}, {reg("rcx", w)}', f'x_bt(s,{w},{g("rbx", w)},{g("rcx", w)});')
    form('bits', f'bt{w}_imm', f'bt {reg("rbx", w)}, 77', f'x_bt(s,{w},{g("rbx", w)},77);')
for w in (32, 64):
    form('bits', f'bswap{w}', f'bswap {reg("rbx", w)}', put('rbx', w, f'x_bswap({w},{g("rbx", w)})'))
for name, text, spec in (
    ('movzx32_8', 'movzx ebx, cl', put('rbx', 32, g('rcx', 8))),
    ('movzx64_16', 'movzx rbx, cx', put('rbx', 64, g('rcx', 16))),
    ('movzx16_8', 'movzx bx, cl', put('rbx', 16, g('rcx', 8))),
    ('movzx32_8h', 'movzx ebx, ch', put('rbx', 32, 'x_geth(s,X_RCX)')),
    ('movsx32_8', 'movsx ebx, cl', put('rbx', 32, f'(uint64_t)x_signed({g("rcx", 8)},8)')),
    ('movsx64_16', 'movsx rbx, cx', put('rbx', 64, f'(uint64_t)x_signed({g("rcx", 16)},16)')),
    ('movsx16_8', 'movsx bx, cl', put('rbx', 16, f'(uint64_t)x_signed({g("rcx", 8)},8)')),
    ('movsxd', 'movsxd rbx, ecx', put('rbx', 64, f'(uint64_t)x_signed({g("rcx", 32)},32)')),
    ('mov32', 'mov ebx, ecx', put('rbx', 32, g('rcx', 32))),
    ('mov16', 'mov bx, cx', put('rbx', 16, g('rcx', 16))),
    ('mov8', 'mov bl, cl', put('rbx', 8, g('rcx', 8))),
    ('mov8h', 'mov bh, cl', f'x_seth(s,X_RBX,{g("rcx", 8)});'),
    ('mov64_imm32', 'mov rbx, -2', put('rbx', 64, '(uint64_t)-2ll')),
    ('mov32_imm', 'mov ebx, 0x80000000', put('rbx', 32, '0x80000000ull')),
    ('xchg64', 'xchg rbx, rcx', '{uint64_t t=' + g('rbx', 64) + ';' + put('rbx', 64, g('rcx', 64)) + put('rcx', 64, 't') + '}'),
    ('xchg32', 'xchg ebx, ecx', '{uint64_t t=' + g('rbx', 32) + ';' + put('rbx', 32, g('rcx', 32)) + put('rcx', 32, 't') + '}'),
    ('xchg8', 'xchg bl, cl', '{uint64_t t=' + g('rbx', 8) + ';' + put('rbx', 8, g('rcx', 8)) + put('rcx', 8, 't') + '}'),
    ('cbw', 'cbw', put('rax', 16, f'(uint64_t)x_signed({g("rax", 8)},8)')),
    ('cwde', 'cwde', put('rax', 32, f'(uint64_t)x_signed({g("rax", 16)},16)')),
    ('cdqe', 'cdqe', put('rax', 64, f'(uint64_t)x_signed({g("rax", 32)},32)')),
    ('cwd', 'cwd', put('rdx', 16, f'x_msb({g("rax", 16)},16)?0xffff:0')),
    ('cdq', 'cdq', put('rdx', 32, f'x_msb({g("rax", 32)},32)?0xffffffffull:0')),
    ('cqo', 'cqo', put('rdx', 64, f'x_msb({g("rax", 64)},64)?~(uint64_t)0:0')),
    ('lea_scaled', 'lea rbx, [rcx+rsi*4-9]', put('rbx', 64, f'{g("rcx", 64)}+{g("rsi", 64)}*4-9')),
    ('lea32', 'lea ebx, [rcx+rsi*8+0x7fffffff]', put('rbx', 32, f'{g("rcx", 64)}+{g("rsi", 64)}*8+0x7fffffff')),
    ('clc', 'clc', 's->cf=0;'), ('stc', 'stc', 's->cf=1;'), ('cmc', 'cmc', 's->cf=!s->cf;'),
):
    form('bits', name, text, spec)

# ---- the conditions: after each instruction the lifter knows a condition of (Lazy), every one of the sixteen ----
LAZY = ('cmp', 'sub', 'add', 'test', 'and', 'or', 'xor', 'inc', 'dec')
for w in W:
    for op in LAZY:
        text, spec = alu(op, w) if op not in ('inc', 'dec') else unary(op, w)
        for k, cc in enumerate(CC):
            form(f'cond{w}', f'{op}{w}_set{cc}', text, spec, ('setcc', k))
# an immediate as the second operand (how compilers write most compares)
for op, w, imm in (('cmp', 64, -1), ('cmp', 32, 0x7fffffff), ('cmp', 8, -128), ('sub', 16, 1), ('add', 64, -0x80000000), ('test', 32, 0x80000000), ('and', 8, 0x7f)):
    text, spec = alu(op, w, src=imm)
    for k, cc in enumerate(CC):
        form('condimm', f'{op}{w}_i_set{cc}', text, spec, ('setcc', k))
# the same conditions where a branch and a conditional move read them
for w in (32, 64):
    for op in ('cmp', 'add', 'test', 'dec'):
        text, spec = alu(op, w) if op != 'dec' else unary(op, w)
        for k, cc in enumerate(CC):
            form('branch', f'{op}{w}_j{cc}', text, spec, ('jcc', k))
            form('branch', f'{op}{w}_cmov{cc}', text, spec, ('cmov', k, w))
# a compare, then another instruction that writes flags, then the condition: it must be read from the flags as they
# are then, not from the compare's operands
STALE = [shift('shl', 64, d='rsi'), shift('shr', 32, d='rsi'), shift('sar', 16, d='rsi'), shift('rol', 8, d='rsi'),
         shift('ror', 64, d='rsi'), shift('shl', 64, 1, d='rsi'),
         unary('neg', 64, 'rsi'), unary('not', 64, 'rsi'), unary('inc', 32, 'rsi'), alu('adc', 64, 'rsi', 'rdi'), alu('sbb', 32, 'rsi', 'rdi'),
         ('imul esi, edi, -77', put('rsi', 32, f'x_imul2(s,32,{g("rdi", 32)},(uint64_t)-77ll)')),   # (by a number: the solver finishes it)
         ('popcnt rsi, rdi', put('rsi', 64, f'x_popcnt(s,64,{g("rdi", 64)})')),
         ('bsf rsi, rdi', f'x_bitscan(s,0,64,X_RSI,{g("rdi", 64)});'),
         ('bt rsi, rdi', f'x_bt(s,64,{g("rsi", 64)},{g("rdi", 64)});'),
         ('stc', 's->cf=1;'), ('clc', 's->cf=0;'), ('cmc', 's->cf=!s->cf;'),
         ('sahf', '{unsigned ah=(unsigned)(s->r[X_RAX]>>8)&0xff;s->cf=ah&1;s->pf=(ah>>2)&1;s->af=(ah>>4)&1;s->zf=(ah>>6)&1;s->sf=(ah>>7)&1;s->undef&=X_OF;}'),
         ('mov rsi, rdi', put('rsi', 64, g('rdi', 64))), ('lea rsi, [rdi+rsi]', put('rsi', 64, f'{g("rdi", 64)}+{g("rsi", 64)}'))]
for n, (text, spec) in enumerate(STALE):
    first, fspec = alu('cmp', 64) if n % 2 == 0 else alu('add', 32)
    for k, cc in enumerate(CC):
        form('stale', f'stale{n}_set{cc}', [first, text], fspec + spec, ('setcc', k))

# ---- the vector unit (x86sse.h): run on the CPU from states with random XMM, YMM and the form's MXCSR; not proved.
# Operands: XMM1 the destination (and first source), XMM2 the source, XMM3 a VEX form's second source, XMM0 where the
# instruction names it itself; RBX for a general register ----
def sse(group, name, asm, spec, **opts):
    form(group, name, asm, spec, vec=True, **opts)


for op in ('movaps', 'movups', 'movapd', 'movupd', 'movdqa', 'movdqu'):
    sse('ssemov', op, f'{op} xmm1, xmm2', 'x_mov(s,1,2,16);')
sse('ssemov', 'movaps_same', 'movaps xmm3, xmm3', 'x_mov(s,3,3,16);')
sse('ssemov', 'movd_x_r32', 'movd xmm1, ebx', f'x_movd_to(s,1,{g("rbx", 32)},32);')
sse('ssemov', 'movd_r32_x', 'movd ebx, xmm1', put('rbx', 32, 'x_lane(s,1,32,0)'))
sse('ssemov', 'movq_x_r64', 'movq xmm1, rbx', f'x_movd_to(s,1,{g("rbx", 64)},64);')
sse('ssemov', 'movq_r64_x', 'movq rbx, xmm1', put('rbx', 64, 'x_lane(s,1,64,0)'))
sse('ssemov', 'movq_x_x', 'movq xmm1, xmm2', 'x_movq(s,1,2);')
sse('ssemov', 'movss_x_x', 'movss xmm1, xmm2', 'x_movs(s,1,2,32);')
sse('ssemov', 'movsd_x_x', 'movsd xmm1, xmm2', 'x_movs(s,1,2,64);')
sse('ssemov', 'movhlps', 'movhlps xmm1, xmm2', 'x_movhlps(s,1,2);')
sse('ssemov', 'movlhps', 'movlhps xmm1, xmm2', 'x_movlhps(s,1,2);')
for ops, kind in ((('pand', 'andps', 'andpd'), 'X_AND'), (('pandn', 'andnps', 'andnpd'), 'X_ANDN'), (('por', 'orps', 'orpd'), 'X_OR'),
                  (('pxor', 'xorps', 'xorpd'), 'X_XOR')):
    for op in ops:
        sse('sselogic', op, f'{op} xmm1, xmm2', f'x_logic128(s,{kind},1,1,2,16);')
sse('sselogic', 'pxor_same', 'pxor xmm1, xmm1', 'x_logic128(s,X_XOR,1,1,1,16);')
sse('sselogic', 'xorps_same', 'xorps xmm4, xmm4', 'x_logic128(s,X_XOR,4,4,4,16);')

# floating point: (suffix, lane bits, bytes written)
FP = (('ps', 32, 16), ('pd', 64, 16), ('ss', 32, 4), ('sd', 64, 8))
for op in ('add', 'sub', 'mul', 'div', 'min', 'max', 'sqrt'):
    for suf, bits, n in FP:
        sse('ssefp', f'{op}{suf}', f'{op}{suf} xmm1, xmm2', f'x_fp2(s,X_F{op.upper()},{bits},{n},1,1,2);')
for suf, bits, n in (('ps', 32, 16), ('sd', 64, 8)):
    sse('ssefp', f'add{suf}_same', f'add{suf} xmm1, xmm1', f'x_fp2(s,X_FADD,{bits},{n},1,1,1);')
for suf, bits, n in FP:
    for p in range(8):
        sse('ssecmp', f'cmp{suf}_{p}', f'cmp{suf} xmm1, xmm2, {p}', f'x_fcmp(s,{p},{bits},{n},1,1,2);')
for op, bits in (('ucomiss', 32), ('comiss', 32), ('ucomisd', 64), ('comisd', 64)):
    sse('ssecmp', op, f'{op} xmm1, xmm2', f'x_comis(s,{bits},1,2);')


def lanes(out_bits, n_out, expr, zero_hi=False, fp=None):
    """DEST (XMM1) lanes 0..n_out-1 of out_bits := expr (C, of k), all computed before any is written; zero_hi: the
    rest of the low 128 bits := 0"""
    s = f'{{uint64_t t[16];for(int k=0;k<{n_out};k++)t[k]={expr};'
    if zero_hi:
        s += f'memset(s->x[1]+{n_out * out_bits // 8},0,{16 - n_out * out_bits // 8});'
    s += f'for(int k=0;k<{n_out};k++)x_lane_set(s,1,{out_bits},k,t[k]);'
    if fp:
        s += f's->xfp[1]={fp};'
    return s + '}'


CVT = [
    ('cvtsi2ss_r32', 'cvtsi2ss xmm1, ebx', lanes(32, 1, f'x_i2f(s,32,{g("rbx", 32)},32)', fp=32)),
    ('cvtsi2ss_r64', 'cvtsi2ss xmm1, rbx', lanes(32, 1, f'x_i2f(s,32,{g("rbx", 64)},64)', fp=32)),
    ('cvtsi2sd_r32', 'cvtsi2sd xmm1, ebx', lanes(64, 1, f'x_i2f(s,64,{g("rbx", 32)},32)', fp=64)),
    ('cvtsi2sd_r64', 'cvtsi2sd xmm1, rbx', lanes(64, 1, f'x_i2f(s,64,{g("rbx", 64)},64)', fp=64)),
    ('cvtss2sd', 'cvtss2sd xmm1, xmm2', lanes(64, 1, 'x_f2f(s,32,64,x_lane(s,2,32,k))', fp=64)),
    ('cvtsd2ss', 'cvtsd2ss xmm1, xmm2', lanes(32, 1, 'x_f2f(s,64,32,x_lane(s,2,64,k))', fp=32)),
    ('cvtps2pd', 'cvtps2pd xmm1, xmm2', lanes(64, 2, 'x_f2f(s,32,64,x_lane(s,2,32,k))', fp=64)),
    ('cvtpd2ps', 'cvtpd2ps xmm1, xmm2', lanes(32, 2, 'x_f2f(s,64,32,x_lane(s,2,64,k))', zero_hi=True, fp=32)),
    ('cvtdq2ps', 'cvtdq2ps xmm1, xmm2', lanes(32, 4, 'x_i2f(s,32,x_lane(s,2,32,k),32)', fp=32)),
    ('cvtdq2pd', 'cvtdq2pd xmm1, xmm2', lanes(64, 2, 'x_i2f(s,64,x_lane(s,2,32,k),32)', fp=64)),
    ('cvtps2dq', 'cvtps2dq xmm1, xmm2', lanes(32, 4, 'x_f2i(s,32,x_lane(s,2,32,k),32,0)')),
    ('cvttps2dq', 'cvttps2dq xmm1, xmm2', lanes(32, 4, 'x_f2i(s,32,x_lane(s,2,32,k),32,1)')),
    ('cvtpd2dq', 'cvtpd2dq xmm1, xmm2', lanes(32, 2, 'x_f2i(s,64,x_lane(s,2,64,k),32,0)', zero_hi=True)),
    ('cvttpd2dq', 'cvttpd2dq xmm1, xmm2', lanes(32, 2, 'x_f2i(s,64,x_lane(s,2,64,k),32,1)', zero_hi=True)),
]
for t, bits in (('ss', 32), ('sd', 64)):
    for tr in ('', 't'):
        for n in (32, 64):
            CVT.append((f'cvt{tr}{t}2si_r{n}', f'cvt{tr}{t}2si {reg("rbx", n)}, xmm2', put('rbx', n, f'x_f2i(s,{bits},x_lane(s,2,{bits},0),{n},{int(bool(tr))})')))
for name, text, spec in CVT:
    sse('ssecvt', name, text, spec)
for op, rs, n in (('rcpps', 0, 4), ('rcpss', 0, 1), ('rsqrtps', 1, 4), ('rsqrtss', 1, 1)):
    sse('ssecvt', op, f'{op} xmm1, xmm2', f'x_rcp(s,{rs},{n},1,2);')
for suf, bits, n in FP:
    for imm in (0, 1, 2, 3, 4, 9):
        sse('ssecvt', f'round{suf}_{imm}', f'round{suf} xmm1, xmm2, {imm}', lanes(bits, n * 8 // bits, f'x_round(s,{bits},x_lane(s,2,{bits},k),{imm})', fp=bits))

# MXCSR other than at reset: rounding down, up, toward zero (RC), flush to zero (FTZ), denormals are zeros (DAZ)
MX = {'rd': 0x3f80, 'ru': 0x5f80, 'rz': 0x7f80, 'ftz': 0x9f80, 'daz': 0x1fc0}
by_name = {f[1]: f for f in FORMS}
for names, modes in (
    (('addps', 'mulss', 'divsd', 'sqrtps', 'cvtsi2ss_r32', 'cvtsi2sd_r64', 'cvtss2si_r32', 'cvtsd2si_r64', 'cvtps2dq', 'cvtpd2dq',
      'cvtsd2ss', 'cvtdq2ps', 'roundps_4', 'roundsd_4', 'cvttss2si_r32'), ('rd', 'ru', 'rz')),
    (('addps', 'mulps', 'divss', 'subsd', 'cvtsd2ss', 'cvtpd2ps'), ('ftz',)),
    (('addps', 'minps', 'maxss', 'ucomiss', 'cmpps_1', 'cvtss2sd', 'sqrtss', 'cvtss2si_r32', 'roundps_0'), ('daz',)),
):
    for name in names:
        f = by_name[name]
        for m in modes:
            sse(f[0] + 'mx', f'{name}_{m}', f[2], f[3], mxcsr=MX[m])

# integers: each instruction's Operation lane by lane (x86sse.h: XA is XMM1, XB XMM2, lane k of n bits)
W8 = {8: 'b', 16: 'w', 32: 'd', 64: 'q'}


def ilanes(group, name, text, n, expr, count=None):
    """XMM1 := its 128 / n lanes of n bits, each expr (of k)"""
    sse(group, name, text, lanes(n, count or 128 // n, expr))


for n in (8, 16, 32, 64):
    ilanes('sseint', f'padd{W8[n]}', f'padd{W8[n]} xmm1, xmm2', n, f'XA({n},k)+XB({n},k)')
    ilanes('sseint', f'psub{W8[n]}', f'psub{W8[n]} xmm1, xmm2', n, f'XA({n},k)-XB({n},k)')
for n in (8, 16):
    w = W8[n]
    ilanes('sseint', f'padds{w}', f'padds{w} xmm1, xmm2', n, f'x_sat_s(x_sx(XA({n},k),{n})+x_sx(XB({n},k),{n}),{n})')
    ilanes('sseint', f'psubs{w}', f'psubs{w} xmm1, xmm2', n, f'x_sat_s(x_sx(XA({n},k),{n})-x_sx(XB({n},k),{n}),{n})')
    ilanes('sseint', f'paddus{w}', f'paddus{w} xmm1, xmm2', n, f'x_sat_u((int64_t)XA({n},k)+(int64_t)XB({n},k),{n})')
    ilanes('sseint', f'psubus{w}', f'psubus{w} xmm1, xmm2', n, f'x_sat_u((int64_t)XA({n},k)-(int64_t)XB({n},k),{n})')
    ilanes('sseint', f'pavg{w}', f'pavg{w} xmm1, xmm2', n, f'(XA({n},k)+XB({n},k)+1)>>1')
    ilanes('sseint', f'pcmpeq{w}', f'pcmpeq{w} xmm1, xmm2', n, f'XA({n},k)==XB({n},k)?x_mask({n}):0')
    ilanes('sseint', f'pcmpgt{w}', f'pcmpgt{w} xmm1, xmm2', n, f'x_sx(XA({n},k),{n})>x_sx(XB({n},k),{n})?x_mask({n}):0')
ilanes('sseint', 'pcmpeqd', 'pcmpeqd xmm1, xmm2', 32, 'XA(32,k)==XB(32,k)?x_mask(32):0')
ilanes('sseint', 'pcmpgtd', 'pcmpgtd xmm1, xmm2', 32, 'x_sx(XA(32,k),32)>x_sx(XB(32,k),32)?x_mask(32):0')
ilanes('sseint', 'pcmpeqd_same', 'pcmpeqd xmm1, xmm1', 32, 'x_mask(32)')
ilanes('sseint', 'pmullw', 'pmullw xmm1, xmm2', 16, 'XA(16,k)*XB(16,k)')
ilanes('sseint', 'pmulhw', 'pmulhw xmm1, xmm2', 16, '(uint64_t)(x_sx(XA(16,k),16)*x_sx(XB(16,k),16))>>16')
ilanes('sseint', 'pmulhuw', 'pmulhuw xmm1, xmm2', 16, '(XA(16,k)*XB(16,k))>>16')
ilanes('sseint', 'pmuludq', 'pmuludq xmm1, xmm2', 64, 'XA(32,2*k)*XB(32,2*k)')
ilanes('sseint', 'pmaddwd', 'pmaddwd xmm1, xmm2', 32, '(uint64_t)(x_sx(XA(16,2*k),16)*x_sx(XB(16,2*k),16)+x_sx(XA(16,2*k+1),16)*x_sx(XB(16,2*k+1),16))')
ilanes('sseint', 'psadbw', 'psadbw xmm1, xmm2', 64, 'x_sad(s,k)')
ilanes('sseint', 'pminub', 'pminub xmm1, xmm2', 8, 'XA(8,k)<XB(8,k)?XA(8,k):XB(8,k)')
ilanes('sseint', 'pmaxub', 'pmaxub xmm1, xmm2', 8, 'XA(8,k)>XB(8,k)?XA(8,k):XB(8,k)')
ilanes('sseint', 'pminsw', 'pminsw xmm1, xmm2', 16, 'x_sx(XA(16,k),16)<x_sx(XB(16,k),16)?XA(16,k):XB(16,k)')
ilanes('sseint', 'pmaxsw', 'pmaxsw xmm1, xmm2', 16, 'x_sx(XA(16,k),16)>x_sx(XB(16,k),16)?XA(16,k):XB(16,k)')
# shifts: by an immediate (counts at and past the lane's width among them) and by XMM2's low quadword
for n in (16, 32, 64):
    w = W8[n]
    for c in (0, 1, n // 2 - 1, n - 1, n, 200):
        ilanes('sseshift', f'psll{w}_{c}', f'psll{w} xmm1, {c}', n, f'{c}>{n - 1}?0:XA({n},k)<<{c}')
        ilanes('sseshift', f'psrl{w}_{c}', f'psrl{w} xmm1, {c}', n, f'{c}>{n - 1}?0:XA({n},k)>>{c}')
        if n < 64:
            ilanes('sseshift', f'psra{w}_{c}', f'psra{w} xmm1, {c}', n, f'(uint64_t)(x_sx(XA({n},k),{n})>>({c}>{n - 1}?{n - 1}:{c}))')
    ilanes('sseshift', f'psll{w}_x', f'psll{w} xmm1, xmm2', n, f'XB(64,0)>{n - 1}?0:XA({n},k)<<XB(64,0)')
    ilanes('sseshift', f'psrl{w}_x', f'psrl{w} xmm1, xmm2', n, f'XB(64,0)>{n - 1}?0:XA({n},k)>>XB(64,0)')
    if n < 64:
        ilanes('sseshift', f'psra{w}_x', f'psra{w} xmm1, xmm2', n, f'(uint64_t)(x_sx(XA({n},k),{n})>>(XB(64,0)>{n - 1}?{n - 1}:XB(64,0)))')
for c in (0, 1, 7, 15, 16, 200):
    ilanes('sseshift', f'pslldq_{c}', f'pslldq xmm1, {c}', 8, f'k>={min(c, 16)}?XA(8,k-{min(c, 16)}):0')
    ilanes('sseshift', f'psrldq_{c}', f'psrldq xmm1, {c}', 8, f'k+{min(c, 16)}<16?XA(8,k+{min(c, 16)}):0')
# packs, unpacks, shuffles
ilanes('sseshuf', 'packsswb', 'packsswb xmm1, xmm2', 8, 'x_sat_s(x_sx(k<8?XA(16,k):XB(16,k-8),16),8)')
ilanes('sseshuf', 'packssdw', 'packssdw xmm1, xmm2', 16, 'x_sat_s(x_sx(k<4?XA(32,k):XB(32,k-4),32),16)')
ilanes('sseshuf', 'packuswb', 'packuswb xmm1, xmm2', 8, 'x_sat_u(x_sx(k<8?XA(16,k):XB(16,k-8),16),8)')
for n in (8, 16, 32, 64):
    w = {8: 'bw', 16: 'wd', 32: 'dq', 64: 'qdq'}[n]
    half = 64 // n
    ilanes('sseshuf', f'punpckl{w}', f'punpckl{w} xmm1, xmm2', n, f'k%2?XB({n},k/2):XA({n},k/2)')
    ilanes('sseshuf', f'punpckh{w}', f'punpckh{w} xmm1, xmm2', n, f'k%2?XB({n},{half}+k/2):XA({n},{half}+k/2)')
for op, n, hi in (('unpcklps', 32, 0), ('unpckhps', 32, 2), ('unpcklpd', 64, 0), ('unpckhpd', 64, 1)):
    ilanes('sseshuf', op, f'{op} xmm1, xmm2', n, f'k%2?XB({n},{hi}+k/2):XA({n},{hi}+k/2)')
for imm in (0x1b, 0x00, 0xe4, 0x4e, 0xb1):
    ilanes('sseshuf', f'pshufd_{imm:x}', f'pshufd xmm1, xmm2, {imm}', 32, f'XB(32,({imm}>>(2*k))&3)')
    ilanes('sseshuf', f'pshuflw_{imm:x}', f'pshuflw xmm1, xmm2, {imm}', 16, f'k<4?XB(16,({imm}>>(2*k))&3):XB(16,k)')
    ilanes('sseshuf', f'pshufhw_{imm:x}', f'pshufhw xmm1, xmm2, {imm}', 16, f'k<4?XB(16,k):XB(16,4+(({imm}>>(2*(k-4)))&3))')
    ilanes('sseshuf', f'shufps_{imm:x}', f'shufps xmm1, xmm2, {imm}', 32, f'k<2?XA(32,({imm}>>(2*k))&3):XB(32,({imm}>>(2*k))&3)')
for imm in range(4):
    ilanes('sseshuf', f'shufpd_{imm}', f'shufpd xmm1, xmm2, {imm}', 64, f'k?XB(64,({imm}>>1)&1):XA(64,{imm}&1)')
for op, n in (('pmovmskb', 8), ('movmskps', 32), ('movmskpd', 64)):
    sse('sseshuf', op, f'{op} ebx, xmm2', put('rbx', 32, f'x_movmsk(s,2,{n})'))
for imm in (0, 3, 7, 13):
    sse('sseshuf', f'pextrw_{imm}', f'pextrw ebx, xmm2, {imm}', put('rbx', 32, f'XB(16,{imm & 7})'))
    sse('sseshuf', f'pinsrw_{imm}', f'pinsrw xmm1, ebx, {imm}', f'x_lane_set(s,1,16,{imm & 7},{g("rbx", 16)});')

GROUPS = []
for f in FORMS:
    if f[0] not in GROUPS:
        GROUPS.append(f[0])
assert len({f[1] for f in FORMS}) == len(FORMS), 'two forms with one name'

# A unit is what one run of the prover takes: a group's forms, 40 at a time (a run's memory grows with its forms:
# 144 of them at 64 bits are over 2 GB). A multiplication or a division is a unit of its own: the solver does not
# finish some of them, and the run is stopped by the clock (prove.py).
HARD = ('muldiv', 'muldiv64')
UNITS = []
for grp in GROUPS:
    names = [f[1] for f in FORMS if f[0] == grp and not f[5].get('vec')]
    if grp in HARD:
        UNITS += [(f'{grp}_{n}', [n]) for n in names]
    else:
        UNITS += [(f'{grp}_{k // 40}' if len(names) > 40 else grp, names[k:k + 40]) for k in range(0, len(names), 40)]


def asm(path):
    out = ['# generated by tools/proofs/x86/gen.py: the test functions', '.intel_syntax noprefix', '.text', '.globl _start', '_start: ret']
    for group, name, lines, spec, tail, opts in FORMS:
        out += [f'.globl t_{name}', f't_{name}:', ' cmp r8b, r9b', ' sahf'] + [' ' + line for line in lines]
        if tail == 'flags':
            out += [' seto r10b', ' mov r11, rax', ' lahf', ' ret']
        elif tail[0] == 'setcc':
            out += [f' set{CC[tail[1]]} r10b', ' ret']
        elif tail[0] == 'jcc':
            out += [f' j{CC[tail[1]]} 1f', ' mov r10d, 0x1111', ' ret', '1: mov r10d, 0x2222', ' ret']
        elif tail[0] == 'cmov':
            out += [f' cmov{CC[tail[1]]} {reg("rsi", tail[2])}, {reg("rdi", tail[2])}', ' ret']
    open(path, 'w').write('\n'.join(out) + '\n')


def glue(nm, path):
    at = {}
    for line in open(nm):
        p = line.split()
        if len(p) == 3 and p[2].startswith('t_'):
            at[p[2][2:]] = int(p[0], 16)
    out = ['// generated by tools/proofs/x86/gen.py: each form\'s specification, and the C the lifter wrote for its bytes']
    out.append('#ifndef FORM_LIFTED')
    for group, name, lines, spec, tail, opts in FORMS:
        if tail == 'flags':
            end = 'x_after(s);'
        elif tail[0] == 'setcc':
            end = f'x_after_setcc(s,{tail[1]});'
        elif tail[0] == 'jcc':
            end = f'{{uint8_t m;unsigned v=x_cc(s,{tail[1]},&m);x_set(s,X_R10,32,v?0x2222:0x1111);if(s->undef&m)s->any[X_R10]=~(uint64_t)0;s->r[X_RSP]+=8;}}'
        else:
            w = tail[2]
            end = f'{{uint8_t m;unsigned v=x_cc(s,{tail[1]},&m);x_set(s,X_RSI,{w},v?{g("rdi", w)}:{g("rsi", w)});if(s->undef&m)s->any[X_RSI]=~(uint64_t)0;s->r[X_RSP]+=8;}}'
        line = f'static void spec_{name}(X86*s){{x_before(s);{spec}{end}}}'
        # (a form on the vector unit is not proved: CBMC reads no x86sse.h)
        out += ['#ifndef __CPROVER__', line, '#endif'] if opts.get('vec') else [line]
    out.append('#endif')
    out.append('#ifdef FORM_TABLE')
    out.append('extern void ' + ','.join(f't_{f[1]}(void)' for f in FORMS) + ';')
    out.append('static const struct Form { const char *group, *name, *text; void (*lifted)(Cpu *); void (*spec)(X86 *); void (*native)(void); unsigned mxcsr; int vec; } forms[] = {')
    for group, name, lines, spec, tail, opts in FORMS:
        text = '; '.join(lines) + ('' if tail == 'flags' else f'; {tail[0]} {CC[tail[1]]}')
        out.append(f'  {{"{group}","{name}","{text}",f_{at[name]:x},spec_{name},t_{name},{opts.get("mxcsr", 0)},{int(bool(opts.get("vec")))}}},')
    out.append('};')
    out.append('#endif')
    # the lifted C alone, in the same order (wasm.c: no native bytes there)
    out.append('#ifdef FORM_LIFTED')
    out.append('static void (*const lifted_forms[])(Cpu *) = {' + ','.join(f'f_{at[f[1]]:x}' for f in FORMS) + '};')
    out.append('#endif')
    # a proof's entry point for one form (-DPROVE_ONE=<name>), to ask the prover for the registers it fails from
    out += [f'#define lifted_{f[1]} f_{at[f[1]]:x}' for f in FORMS]
    out += ['#ifdef PROVE_ONE', '#define ONE_(a, b) a##b', '#define ONE(a, b) ONE_(a, b)',
            'void prove(void) { PROVE(ONE(lifted_, PROVE_ONE), ONE(spec_, PROVE_ONE), "the form"); }', '#endif']
    # a proof's entry point per unit: every form of the unit, each from a state of its own
    for unit, names in UNITS:
        out.append(f'#ifdef PROVE_{unit}')
        out.append('void prove(void) {')
        for name in names:
            out.append(f'  PROVE(f_{at[name]:x}, spec_{name}, "{name}");')
        out.append('}')
        out.append('#endif')
    open(path, 'w').write('\n'.join(out) + '\n')


if __name__ == '__main__':
    if sys.argv[1:2] == ['asm']:
        asm(sys.argv[2])
    elif sys.argv[1:2] == ['glue']:
        glue(sys.argv[2], sys.argv[3])
    elif sys.argv[1:2] == ['list']:
        for grp in GROUPS:
            print(grp, sum(1 for f in FORMS if f[0] == grp))
        print('total', len(FORMS))
    elif sys.argv[1:2] == ['units']:
        print(' '.join(u for u, names in UNITS))
    else:
        sys.exit(__doc__)
