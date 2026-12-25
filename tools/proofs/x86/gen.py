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
    states start from (else 0x1f80); stack=True, a form that pushes and pops (run on the CPU, not proved)"""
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
    for op in ('rol', 'ror', 'rcl', 'rcr'):
        form('rotate', f'{op}{w}_cl', *shift(op, w))
        form('rotate', f'{op}{w}_1', *shift(op, w, 1))
for op, w, n in (('shl', 64, 63), ('shl', 32, 31), ('shr', 16, 15), ('sar', 8, 7), ('sar', 64, 33), ('shr', 32, 4)):
    form('shift', f'{op}{w}_{n}', *shift(op, w, n))
for op, w, n in (('rol', 8, 8), ('ror', 16, 16), ('rol', 32, 31), ('ror', 64, 63), ('rol', 16, 17), ('ror', 8, 9), ('rcl', 64, 63), ('rcr', 32, 2), ('rcr', 16, 17)):
    form('rotate', f'{op}{w}_{n}', *shift(op, w, n))
# RFLAGS through the stack: IF is set in a program, DF clear (the six arithmetic flags only are popped: TF would trap, AC check alignment);
# then ID (bit 21) toggled, which a program does to see whether there is CPUID, and put back
RFLAGS = '(s->cf|2|s->pf<<2|s->af<<4|s->zf<<6|s->sf<<7|0x200|s->of<<11)'
form('rflags', 'pushfq', ['pushfq', 'pop rbx'], put('rbx', 64, RFLAGS), stack=True)
form('rflags', 'popfq', ['mov rsi, rcx', 'and esi, 0x8d5', 'push rsi', 'popfq'],
     put('rsi', 64, f'{g("rcx", 64)}&0x8d5') + 's->cf=s->r[X_RSI]&1;s->pf=(s->r[X_RSI]>>2)&1;s->af=(s->r[X_RSI]>>4)&1;s->zf=(s->r[X_RSI]>>6)&1;s->sf=(s->r[X_RSI]>>7)&1;s->of=(s->r[X_RSI]>>11)&1;', stack=True)
form('rflags', 'popfq_id', ['pushfq', 'pop rsi', 'mov rbx, rsi', 'or rbx, 0x200000', 'push rbx', 'popfq', 'pushfq', 'pop rbx', 'push rsi', 'popfq'],
     put('rsi', 64, RFLAGS) + put('rbx', 64, f'{RFLAGS}|0x200000'), stack=True)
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

# integers, shuffles and the rest: each instruction's Operation lane by lane (x86sse.h: XA the first source, XB the
# second, lane k of n bits of a 128-bit half; XB0 the count of a shift)
W8 = {8: 'b', 16: 'w', 32: 'd', 64: 'q'}


def vlanes(n, expr, a=1, b=2, d=1, halves=1, vex=False, fp=None, pre=''):
    """register d := lanes of n bits, 128 / n per half, each expr (of k and the half h_), all computed before any is
    written; vex: a VEX.128 form, bits 128 and up cleared"""
    per = 128 // n
    s = (f'{{unsigned xa_={a},xb_={b},h_;(void)xa_;(void)xb_;uint64_t t[32];{pre}'
         f'for(h_=0;h_<{halves};h_++)for(unsigned k=0;k<{per};k++)t[h_*{per}+k]={expr};'
         f'for(unsigned k=0;k<{halves * per};k++)x_lane_set(s,{d},{n},k,t[k]);')
    if vex and halves == 1:
        s += f'x_vex128(s,{d});'
    if fp:
        s += f's->xfp[{d}]={fp};'
    return s + '}'


# (mnemonic, lane bits, Operation, ISA extension). A legacy form `op xmm1, xmm2` of each
IOPS = []


def iop(name, n, expr, ext='sse2', fp=None):
    IOPS.append((name, n, expr, ext, fp))


for n in (8, 16, 32, 64):
    iop(f'padd{W8[n]}', n, f'XA({n},k)+XB({n},k)')
    iop(f'psub{W8[n]}', n, f'XA({n},k)-XB({n},k)')
for n in (8, 16):
    w = W8[n]
    iop(f'padds{w}', n, f'x_sat_s(x_sx(XA({n},k),{n})+x_sx(XB({n},k),{n}),{n})')
    iop(f'psubs{w}', n, f'x_sat_s(x_sx(XA({n},k),{n})-x_sx(XB({n},k),{n}),{n})')
    iop(f'paddus{w}', n, f'x_sat_u((int64_t)XA({n},k)+(int64_t)XB({n},k),{n})')
    iop(f'psubus{w}', n, f'x_sat_u((int64_t)XA({n},k)-(int64_t)XB({n},k),{n})')
    iop(f'pavg{w}', n, f'(XA({n},k)+XB({n},k)+1)>>1')
for n in (8, 16, 32, 64):
    w = W8[n]
    iop(f'pcmpeq{w}', n, f'XA({n},k)==XB({n},k)?x_mask({n}):0', 'sse2' if n < 64 else 'sse41')
    iop(f'pcmpgt{w}', n, f'x_sx(XA({n},k),{n})>x_sx(XB({n},k),{n})?x_mask({n}):0', 'sse2' if n < 64 else 'sse42')
iop('pmullw', 16, 'XA(16,k)*XB(16,k)')
iop('pmulhw', 16, '(uint64_t)(x_sx(XA(16,k),16)*x_sx(XB(16,k),16))>>16')
iop('pmulhuw', 16, '(XA(16,k)*XB(16,k))>>16')
iop('pmuludq', 64, 'XA(32,2*k)*XB(32,2*k)')
iop('pmaddwd', 32, '(uint64_t)(x_sx(XA(16,2*k),16)*x_sx(XB(16,2*k),16)+x_sx(XA(16,2*k+1),16)*x_sx(XB(16,2*k+1),16))')
iop('psadbw', 64, 'x_sad(s,xa_,xb_,k+2*h_)')
for name, n, sgn, ext in (('ub', 8, 0, 'sse2'), ('sw', 16, 1, 'sse2'), ('sb', 8, 1, 'sse41'), ('uw', 16, 0, 'sse41'), ('sd', 32, 1, 'sse41'),
                          ('ud', 32, 0, 'sse41')):
    a, b = (f'x_sx(XA({n},k),{n})', f'x_sx(XB({n},k),{n})') if sgn else (f'XA({n},k)', f'XB({n},k)')
    iop(f'pmin{name}', n, f'{a}<{b}?XA({n},k):XB({n},k)', ext)
    iop(f'pmax{name}', n, f'{a}>{b}?XA({n},k):XB({n},k)', ext)
iop('packsswb', 8, 'x_sat_s(x_sx(k<8?XA(16,k):XB(16,k-8),16),8)')
iop('packssdw', 16, 'x_sat_s(x_sx(k<4?XA(32,k):XB(32,k-4),32),16)')
iop('packuswb', 8, 'x_sat_u(x_sx(k<8?XA(16,k):XB(16,k-8),16),8)')
iop('packusdw', 16, 'x_sat_u(x_sx(k<4?XA(32,k):XB(32,k-4),32),16)', 'sse41')
for n in (8, 16, 32, 64):
    w = {8: 'bw', 16: 'wd', 32: 'dq', 64: 'qdq'}[n]
    iop(f'punpckl{w}', n, f'k%2?XB({n},k/2):XA({n},k/2)')
    iop(f'punpckh{w}', n, f'k%2?XB({n},{64 // n}+k/2):XA({n},{64 // n}+k/2)')
for op, n, hi in (('unpcklps', 32, 0), ('unpckhps', 32, 2), ('unpcklpd', 64, 0), ('unpckhpd', 64, 1)):
    iop(op, n, f'k%2?XB({n},{hi}+k/2):XA({n},{hi}+k/2)')
# SSSE3
for n in (8, 16, 32):
    w = W8[n]
    iop(f'pabs{w}', n, f'(uint64_t)(x_sx(XB({n},k),{n})<0?-x_sx(XB({n},k),{n}):x_sx(XB({n},k),{n}))', 'ssse3')
    iop(f'psign{w}', n, f'x_sx(XB({n},k),{n})<0?(uint64_t)-x_sx(XA({n},k),{n}):XB({n},k)?XA({n},k):0', 'ssse3')
for n in (16, 32):
    w, h = W8[n], 64 // n
    iop(f'phadd{w}', n, f'k<{h}?XA({n},2*k)+XA({n},2*k+1):XB({n},2*(k-{h}))+XB({n},2*(k-{h})+1)', 'ssse3')
    iop(f'phsub{w}', n, f'k<{h}?XA({n},2*k)-XA({n},2*k+1):XB({n},2*(k-{h}))-XB({n},2*(k-{h})+1)', 'ssse3')
iop('phaddsw', 16, 'x_sat_s(k<4?x_sx(XA(16,2*k),16)+x_sx(XA(16,2*k+1),16):x_sx(XB(16,2*(k-4)),16)+x_sx(XB(16,2*(k-4)+1),16),16)', 'ssse3')
iop('phsubsw', 16, 'x_sat_s(k<4?x_sx(XA(16,2*k),16)-x_sx(XA(16,2*k+1),16):x_sx(XB(16,2*(k-4)),16)-x_sx(XB(16,2*(k-4)+1),16),16)', 'ssse3')
iop('pmaddubsw', 16, 'x_sat_s((int64_t)XA(8,2*k)*x_sx(XB(8,2*k),8)+(int64_t)XA(8,2*k+1)*x_sx(XB(8,2*k+1),8),16)', 'ssse3')
iop('pmulhrsw', 16, '(uint64_t)((((x_sx(XA(16,k),16)*x_sx(XB(16,k),16))>>14)+1)>>1)', 'ssse3')
iop('pshufb', 8, 'XB(8,k)&0x80?0:XA(8,XB(8,k)&15)', 'ssse3')
# SSE4.1
iop('pmulld', 32, 'XA(32,k)*XB(32,k)', 'sse41')
iop('pmuldq', 64, '(uint64_t)(x_sx(XA(32,2*k),32)*x_sx(XB(32,2*k),32))', 'sse41')
iop('pblendvb', 8, 'XR(0,8,k)>>7?XB(8,k):XA(8,k)', 'sse41')
iop('blendvps', 32, 'XR(0,32,k)>>31?XB(32,k):XA(32,k)', 'sse41')
iop('blendvpd', 64, 'XR(0,64,k)>>63?XB(64,k):XA(64,k)', 'sse41')
# SSE3, floats: the lanes as the manual pairs them, each through x_farith (its NaN rules)
iop('haddps', 32, 'k<2?x_farith(s,X_FADD,32,XA(32,2*k),XA(32,2*k+1)):x_farith(s,X_FADD,32,XB(32,2*k-4),XB(32,2*k-3))', 'sse3', 32)
iop('hsubps', 32, 'k<2?x_farith(s,X_FSUB,32,XA(32,2*k),XA(32,2*k+1)):x_farith(s,X_FSUB,32,XB(32,2*k-4),XB(32,2*k-3))', 'sse3', 32)
iop('haddpd', 64, 'k?x_farith(s,X_FADD,64,XB(64,0),XB(64,1)):x_farith(s,X_FADD,64,XA(64,0),XA(64,1))', 'sse3', 64)
iop('hsubpd', 64, 'k?x_farith(s,X_FSUB,64,XB(64,0),XB(64,1)):x_farith(s,X_FSUB,64,XA(64,0),XA(64,1))', 'sse3', 64)
iop('addsubps', 32, 'x_farith(s,k%2?X_FADD:X_FSUB,32,XA(32,k),XB(32,k))', 'sse3', 32)
iop('addsubpd', 64, 'x_farith(s,k%2?X_FADD:X_FSUB,64,XA(64,k),XB(64,k))', 'sse3', 64)
iop('movddup', 64, 'XB(64,0)', 'sse3')
iop('movshdup', 32, 'XB(32,k|1)', 'sse3')
iop('movsldup', 32, 'XB(32,k&~1u)', 'sse3')

GROUP_OF = {'sse2': 'sseint', 'sse3': 'sse3', 'ssse3': 'ssse3', 'sse41': 'sse41', 'sse42': 'sse41'}
XMM0 = ('pblendvb', 'blendvps', 'blendvpd')   # (XMM0 the mask, named in the assembly)
for name, n, expr, ext, fp in IOPS:
    sse(GROUP_OF[ext], name, f'{name} xmm1, xmm2' + (', xmm0' if name in XMM0 else ''), vlanes(n, expr, fp=fp))
sse('sseint', 'pcmpeqd_same', 'pcmpeqd xmm1, xmm1', vlanes(32, 'x_mask(32)'))
sse('ssse3', 'pshufb_same', 'pshufb xmm1, xmm1', vlanes(8, 'XB(8,k)&0x80?0:XA(8,XB(8,k)&15)', b=1))


# with an immediate: (mnemonic, lane bits, Operation of I, immediates, extension)
IMMOPS = []
for c in (0, 1, 7, 15, 16, 200):
    IMMOPS.append(('pslldq', 8, f'k>={min(c, 16)}?XA(8,k-{min(c, 16)}):0', c, 'sse2'))
    IMMOPS.append(('psrldq', 8, f'k+{min(c, 16)}<16?XA(8,k+{min(c, 16)}):0', c, 'sse2'))
for imm in (0x1b, 0x00, 0xe4, 0x4e, 0xb1):
    IMMOPS.append(('pshufd', 32, f'XB(32,({imm}>>(2*k))&3)', imm, 'sse2'))
    IMMOPS.append(('pshuflw', 16, f'k<4?XB(16,({imm}>>(2*k))&3):XB(16,k)', imm, 'sse2'))
    IMMOPS.append(('pshufhw', 16, f'k<4?XB(16,k):XB(16,4+(({imm}>>(2*(k-4)))&3))', imm, 'sse2'))
    IMMOPS.append(('shufps', 32, f'k<2?XA(32,({imm}>>(2*k))&3):XB(32,({imm}>>(2*k))&3)', imm, 'sse2'))
for imm in range(4):
    IMMOPS.append(('shufpd', 64, f'k?XB(64,({imm}>>1)&1):XA(64,{imm}&1)', imm, 'sse2'))
for imm in (0, 1, 3, 8, 15, 16, 17, 31, 32, 200):
    IMMOPS.append(('palignr', 8, f'k+{imm}<16?XB(8,k+{imm}):k+{imm}<32?XA(8,k+{imm}-16):0', imm, 'ssse3'))
for imm in (0x00, 0xa5, 0x5a, 0xff, 0x0f):
    IMMOPS.append(('pblendw', 16, f'({imm}>>k)&1?XB(16,k):XA(16,k)', imm, 'sse41'))
for imm in (0, 5, 10, 15):
    IMMOPS.append(('blendps', 32, f'({imm}>>k)&1?XB(32,k):XA(32,k)', imm, 'sse41'))
for imm in range(4):
    IMMOPS.append(('blendpd', 64, f'({imm}>>k)&1?XB(64,k):XA(64,k)', imm, 'sse41'))
for imm in (0x00, 0x11, 0x01, 0x10):
    IMMOPS.append(('pclmulqdq', 64, f'x_clmul(XA(64,{imm}&1),XB(64,({imm}>>4)&1),k)', imm, 'sse41'))
for op, n, expr, imm, ext in IMMOPS:
    sse('sseshift' if op in ('pslldq', 'psrldq') else GROUP_OF[ext] if ext != 'sse2' else 'sseshuf', f'{op}_{imm:x}',
        f'{op} xmm1, {"xmm2, " if op not in ("pslldq", "psrldq") else ""}{imm}', vlanes(n, expr))
# shifts: by an immediate (counts at and past the lane's width among them) and by XMM2's low quadword
for n in (16, 32, 64):
    w = W8[n]
    for c in (0, 1, n // 2 - 1, n - 1, n, 200):
        sse('sseshift', f'psll{w}_{c}', f'psll{w} xmm1, {c}', vlanes(n, f'{c}>{n - 1}?0:XA({n},k)<<{c}'))
        sse('sseshift', f'psrl{w}_{c}', f'psrl{w} xmm1, {c}', vlanes(n, f'{c}>{n - 1}?0:XA({n},k)>>{c}'))
        if n < 64:
            sse('sseshift', f'psra{w}_{c}', f'psra{w} xmm1, {c}', vlanes(n, f'(uint64_t)(x_sx(XA({n},k),{n})>>({c}>{n - 1}?{n - 1}:{c}))'))
    sse('sseshift', f'psll{w}_x', f'psll{w} xmm1, xmm2', vlanes(n, f'XB0(64)>{n - 1}?0:XA({n},k)<<XB0(64)'))
    sse('sseshift', f'psrl{w}_x', f'psrl{w} xmm1, xmm2', vlanes(n, f'XB0(64)>{n - 1}?0:XA({n},k)>>XB0(64)'))
    if n < 64:
        sse('sseshift', f'psra{w}_x', f'psra{w} xmm1, xmm2', vlanes(n, f'(uint64_t)(x_sx(XA({n},k),{n})>>(XB0(64)>{n - 1}?{n - 1}:XB0(64)))'))
# to and from general registers
for op, n in (('pmovmskb', 8), ('movmskps', 32), ('movmskpd', 64)):
    sse('sseshuf', op, f'{op} ebx, xmm2', put('rbx', 32, f'x_movmsk(s,2,{n},128)'))
for imm in (0, 3, 7, 13):
    sse('sseshuf', f'pextrw_{imm}', f'pextrw ebx, xmm2, {imm}', put('rbx', 32, f'x_lane(s,2,16,{imm & 7})'))
    sse('sseshuf', f'pinsrw_{imm}', f'pinsrw xmm1, ebx, {imm}', f'x_lane_set(s,1,16,{imm & 7},{g("rbx", 16)});')
for op, n, imms in (('pextrb', 8, (0, 5, 15, 17)), ('pextrd', 32, (0, 3, 6)), ('pextrq', 64, (0, 1, 3))):
    for imm in imms:
        w = 64 if n == 64 else 32
        sse('sse41', f'{op}_{imm}', f'{op} {reg("rbx", w)}, xmm2, {imm}', put('rbx', w, f'x_lane(s,2,{n},{imm % (128 // n)})'))
for op, n, imms in (('pinsrb', 8, (0, 5, 15, 17)), ('pinsrd', 32, (0, 3, 6)), ('pinsrq', 64, (0, 1, 3))):
    for imm in imms:
        sse('sse41', f'{op}_{imm}', f'{op} xmm1, {reg("rbx", 64 if n == 64 else 32)}, {imm}', f'x_lane_set(s,1,{n},{imm % (128 // n)},{g("rbx", n)});')
for imm in (0, 1, 2, 3, 6):
    sse('sse41', f'extractps_{imm}', f'extractps ebx, xmm2, {imm}', put('rbx', 32, f'x_lane(s,2,32,{imm & 3})'))
for imm in (0x00, 0x1c, 0x4e, 0xb0, 0xf3, 0x0f):
    sse('sse41', f'insertps_{imm:x}', f'insertps xmm1, xmm2, {imm}',
        vlanes(32, f'({imm}>>k)&1?0:k==(({imm}>>4)&3)?XB(32,{imm}>>6):XA(32,k)'))
# PMOVSX, PMOVZX: the low lanes of SRC widened
for (frm, to) in ((8, 16), (8, 32), (8, 64), (16, 32), (16, 64), (32, 64)):
    nm = W8[frm] + W8[to]
    sse('sse41', f'pmovsx{nm}', f'pmovsx{nm} xmm1, xmm2', vlanes(to, f'(uint64_t)x_sx(XB({frm},k),{frm})'))
    sse('sse41', f'pmovzx{nm}', f'pmovzx{nm} xmm1, xmm2', vlanes(to, f'XB({frm},k)'))
sse('sse41', 'ptest', 'ptest xmm1, xmm2', 'x_ptest(s,1,2,16);')
sse('sse41', 'ptest_same', 'ptest xmm1, xmm1', 'x_ptest(s,1,1,16);')
sse('sse41', 'phminposuw', 'phminposuw xmm1, xmm2', 'x_phminposuw(s,1,2);')
for imm in (0xff, 0xf1, 0x31, 0x7f, 0x0f, 0xa5):
    sse('sse41', f'dpps_{imm:x}', f'dpps xmm1, xmm2, {imm}', f'x_dpps(s,1,1,2,{imm},0);')
for imm in (0x33, 0x31, 0x13, 0x22):
    sse('sse41', f'dppd_{imm:x}', f'dppd xmm1, xmm2, {imm}', f'x_dppd(s,1,1,2,{imm});')
for n in (8, 16, 32, 64):
    sse('sse42', f'crc32_{n}', f'crc32 {reg("rbx", 64 if n == 64 else 32)}, {reg("rcx", n)}',
        put('rbx', 64 if n == 64 else 32, f'x_crc32c({g("rbx", 32)},{g("rcx", n)},{n})'))
# PCMPxSTRx: each element format, aggregation and polarity, the index's two ends and the mask's two shapes. The
# explicit forms first bring EAX and EDX to -13..18, so the lengths are short, long and negative
def pcmpstr(name, op, imm, explicit, wide=False):
    w = 64 if wide else 32
    pre, spec = [], ''
    if explicit:
        for r in ('rax', 'rdx'):
            pre += [f'and {reg(r, w)}, 31', f'sub {reg(r, w)}, 13']
            spec += put(r, w, f'{g(r, w)}&31') + put(r, w, f'{g(r, w)}-13')
    sse('sse42', name, pre + [f'{op} xmm1, xmm2, {imm}'],
        spec + f'x_pcmpstr(s,{imm},{int(explicit)},{int(wide)},{int(op.endswith(("m", "mq")))});')


for imm in (0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x08, 0x0c, 0x0d, 0x18, 0x1a, 0x38, 0x44, 0x4c, 0x7c):
    pcmpstr(f'pcmpestri_{imm:x}', 'pcmpestri', imm, True)
    pcmpstr(f'pcmpistri_{imm:x}', 'pcmpistri', imm, False)
for imm in (0x00, 0x40, 0x41, 0x46, 0x0c, 0x78, 0x3a):
    pcmpstr(f'pcmpestrm_{imm:x}', 'pcmpestrm', imm, True)
    pcmpstr(f'pcmpistrm_{imm:x}', 'pcmpistrm', imm, False)
pcmpstr('pcmpestriq_c', 'pcmpestriq', 0x0c, True, True)
pcmpstr('pcmpestrmq_40', 'pcmpestrmq', 0x40, True, True)

# ---- AVX, AVX2, FMA: the VEX forms. XMM1/YMM1 the destination, 2 the first source, 3 the second, 4 a fourth (a
# blend's mask). A VEX.128 form clears bits 128 and up of its destination (x_vex128); a VEX.256 one runs the
# Operation on each 128-bit half where the manual's is "in lane" (vlanes' halves=2) ----
def V(w):
    return 'ymm' if w == 256 else 'xmm'


def vexit(w, d=1):
    """the end of a form's specification: VEX.128 clears the upper half"""
    return f'x_vex128(s,{d});' if w == 128 else ''


# moves
for op in ('movaps', 'movups', 'movapd', 'movupd', 'movdqa', 'movdqu'):
    for w in (128, 256):
        sse('avxmov', f'v{op}_{w}', f'v{op} {V(w)}1, {V(w)}2', f'x_mov(s,1,2,{w // 8});' + vexit(w))
sse('avxmov', 'vmovss', 'vmovss xmm1, xmm2, xmm3', vlanes(32, 'k?XA(32,k):XB(32,0)', a=2, b=3, vex=True))
sse('avxmov', 'vmovsd', 'vmovsd xmm1, xmm2, xmm3', vlanes(64, 'k?XA(64,k):XB(64,0)', a=2, b=3, vex=True))
sse('avxmov', 'vmovq_x_x', 'vmovq xmm1, xmm2', 'x_movq(s,1,2);x_vex128(s,1);')
sse('avxmov', 'vmovd_x_r32', 'vmovd xmm1, ebx', f'x_movd_to(s,1,{g("rbx", 32)},32);x_vex128(s,1);')
sse('avxmov', 'vmovq_x_r64', 'vmovq xmm1, rbx', f'x_movd_to(s,1,{g("rbx", 64)},64);x_vex128(s,1);')
sse('avxmov', 'vmovd_r32_x', 'vmovd ebx, xmm1', put('rbx', 32, 'x_lane(s,1,32,0)'))
sse('avxmov', 'vmovhlps', 'vmovhlps xmm1, xmm2, xmm3', vlanes(64, 'k?XA(64,1):XB(64,1)', a=2, b=3, vex=True))
sse('avxmov', 'vmovlhps', 'vmovlhps xmm1, xmm2, xmm3', vlanes(64, 'k?XB(64,0):XA(64,0)', a=2, b=3, vex=True))
for w in (128, 256):
    for op, n in (('vmovddup', 64), ('vmovshdup', 32), ('vmovsldup', 32)):
        expr = {'vmovddup': 'XB(64,0)', 'vmovshdup': 'XB(32,k|1)', 'vmovsldup': 'XB(32,k&~1u)'}[op]
        sse('avxmov', f'{op}_{w}', f'{op} {V(w)}1, {V(w)}3', vlanes(n, expr, b=3, halves=w // 128, vex=w == 128))
# VZEROUPPER: bits 128 and up of YMM0-15 := 0; VZEROALL: YMM0-15 := 0
sse('avxmov', 'vzeroupper', 'vzeroupper', 'for(int i=0;i<16;i++)x_vex128(s,i);')
sse('avxmov', 'vzeroall', 'vzeroall', 'for(int i=0;i<16;i++)memset(s->x[i],0,32);')
# the upper half after a VEX.128 write of the register a form reads, and after a legacy write of a VEX.256 result
sse('avxmov', 'vpxor_same_128', 'vpxor xmm1, xmm1, xmm1', 'memset(s->x[1],0,32);')
sse('avxmov', 'vpaddd_then_paddd', ['vpaddd ymm1, ymm2, ymm3', 'paddd xmm1, xmm2'],
    vlanes(32, 'XA(32,k)+XB(32,k)', a=2, b=3, halves=2) + vlanes(32, 'XA(32,k)+XB(32,k)'))

# bitwise
for ops, kind in ((('pand', 'andps', 'andpd'), 'X_AND'), (('pandn', 'andnps', 'andnpd'), 'X_ANDN'), (('por', 'orps', 'orpd'), 'X_OR'),
                  (('pxor', 'xorps', 'xorpd'), 'X_XOR')):
    for op in ops:
        for w in (128, 256):
            sse('avxlogic', f'v{op}_{w}', f'v{op} {V(w)}1, {V(w)}2, {V(w)}3', f'x_logic128(s,{kind},1,2,3,{w // 8});' + vexit(w))

# floating point
for op in ('add', 'sub', 'mul', 'div', 'min', 'max', 'sqrt'):
    for suf, bits, n in FP:
        for w in ((128, 256) if suf[0] == 'p' else (128,)):
            src = f'{V(w)}1, {V(w)}3' if op == 'sqrt' and suf[0] == 'p' else f'{V(w)}1, {V(w)}2, {V(w)}3'
            sse('avxfp', f'v{op}{suf}_{w}', f'v{op}{suf} {src}', f'x_fp2(s,X_F{op.upper()},{bits},{n if w == 128 else 32},1,2,3);' + vexit(w))
for w in (128, 256):
    for suf, bits in (('ps', 32), ('pd', 64)):
        h = 128 // bits
        sse('avxfp', f'vhadd{suf}_{w}', f'vhadd{suf} {V(w)}1, {V(w)}2, {V(w)}3',
            vlanes(bits, f'k<{h // 2}?x_farith(s,X_FADD,{bits},XA({bits},2*k),XA({bits},2*k+1)):x_farith(s,X_FADD,{bits},XB({bits},2*k-{h}),XB({bits},2*k-{h - 1}))',
                   a=2, b=3, halves=w // 128, vex=w == 128, fp=bits))
        sse('avxfp', f'vaddsub{suf}_{w}', f'vaddsub{suf} {V(w)}1, {V(w)}2, {V(w)}3',
            vlanes(bits, f'x_farith(s,k%2?X_FADD:X_FSUB,{bits},XA({bits},k),XB({bits},k))', a=2, b=3, halves=w // 128, vex=w == 128, fp=bits))
    sse('avxfp', f'vhsubpd_{w}', f'vhsubpd {V(w)}1, {V(w)}2, {V(w)}3',
        vlanes(64, 'k?x_farith(s,X_FSUB,64,XB(64,0),XB(64,1)):x_farith(s,X_FSUB,64,XA(64,0),XA(64,1))', a=2, b=3, halves=w // 128, vex=w == 128, fp=64))
    sse('avxfp', f'vhsubps_{w}', f'vhsubps {V(w)}1, {V(w)}2, {V(w)}3',
        vlanes(32, 'k<2?x_farith(s,X_FSUB,32,XA(32,2*k),XA(32,2*k+1)):x_farith(s,X_FSUB,32,XB(32,2*k-4),XB(32,2*k-3))',
               a=2, b=3, halves=w // 128, vex=w == 128, fp=32))
# compares: VCMP's 32 predicates (bit 4: the signalling and quiet twins)
for p in range(32):
    sse('avxcmp', f'vcmpps_128_{p}', f'vcmpps xmm1, xmm2, xmm3, {p}', f'x_fcmp(s,{p},32,16,1,2,3);x_vex128(s,1);')
for p in (0, 1, 2, 3, 4, 13, 14, 17, 21, 30):
    sse('avxcmp', f'vcmppd_128_{p}', f'vcmppd xmm1, xmm2, xmm3, {p}', f'x_fcmp(s,{p},64,16,1,2,3);x_vex128(s,1);')
    sse('avxcmp', f'vcmpps_256_{p}', f'vcmpps ymm1, ymm2, ymm3, {p}', f'x_fcmp(s,{p},32,32,1,2,3);')
    sse('avxcmp', f'vcmppd_256_{p}', f'vcmppd ymm1, ymm2, ymm3, {p}', f'x_fcmp(s,{p},64,32,1,2,3);')
    sse('avxcmp', f'vcmpss_{p}', f'vcmpss xmm1, xmm2, xmm3, {p}', f'x_fcmp(s,{p},32,4,1,2,3);x_vex128(s,1);')
    sse('avxcmp', f'vcmpsd_{p}', f'vcmpsd xmm1, xmm2, xmm3, {p}', f'x_fcmp(s,{p},64,8,1,2,3);x_vex128(s,1);')
for op, bits in (('vucomiss', 32), ('vcomiss', 32), ('vucomisd', 64), ('vcomisd', 64)):
    sse('avxcmp', op, f'{op} xmm1, xmm2', f'x_comis(s,{bits},1,2);')


# conversions: (name, assembly, specification)
def vcvt(out_bits, n_out, expr, fp=None, w=128):
    """DEST (XMM1, YMM1) := n_out lanes of expr (of k); the rest of the register 0 (VEX)"""
    s = f'{{uint64_t t[16];for(int k=0;k<{n_out};k++)t[k]={expr};memset(s->x[1],0,32);'
    s += f'for(int k=0;k<{n_out};k++)x_lane_set(s,1,{out_bits},k,t[k]);'
    if fp:
        s += f's->xfp[1]={fp};'
    return s + '}'


VCVT = []
for w in (128, 256):
    nd, nq = w // 32, w // 64   # dword and qword lanes of the wider side
    VCVT += [
        (f'vcvtdq2ps_{w}', f'vcvtdq2ps {V(w)}1, {V(w)}2', vcvt(32, nd, 'x_i2f(s,32,x_lane(s,2,32,k),32)', 32)),
        (f'vcvtps2dq_{w}', f'vcvtps2dq {V(w)}1, {V(w)}2', vcvt(32, nd, 'x_f2i(s,32,x_lane(s,2,32,k),32,0)')),
        (f'vcvttps2dq_{w}', f'vcvttps2dq {V(w)}1, {V(w)}2', vcvt(32, nd, 'x_f2i(s,32,x_lane(s,2,32,k),32,1)')),
        (f'vcvtps2pd_{w}', f'vcvtps2pd {V(w)}1, xmm2', vcvt(64, nq, 'x_f2f(s,32,64,x_lane(s,2,32,k))', 64)),
        (f'vcvtdq2pd_{w}', f'vcvtdq2pd {V(w)}1, xmm2', vcvt(64, nq, 'x_i2f(s,64,x_lane(s,2,32,k),32)', 64)),
        (f'vcvtpd2ps_{w}', f'vcvtpd2ps xmm1, {V(w)}2', vcvt(32, nq, 'x_f2f(s,64,32,x_lane(s,2,64,k))', 32)),
        (f'vcvtpd2dq_{w}', f'vcvtpd2dq xmm1, {V(w)}2', vcvt(32, nq, 'x_f2i(s,64,x_lane(s,2,64,k),32,0)')),
        (f'vcvttpd2dq_{w}', f'vcvttpd2dq xmm1, {V(w)}2', vcvt(32, nq, 'x_f2i(s,64,x_lane(s,2,64,k),32,1)')),
    ]
    for suf, bits in (('ps', 32), ('pd', 64)):
        for imm in (0, 1, 2, 3, 4, 9):
            VCVT.append((f'vround{suf}_{w}_{imm}', f'vround{suf} {V(w)}1, {V(w)}2, {imm}',
                         vcvt(bits, w // bits, f'x_round(s,{bits},x_lane(s,2,{bits},k),{imm})', bits)))
    for op, rs in (('vrcpps', 0), ('vrsqrtps', 1)):
        VCVT.append((f'{op}_{w}', f'{op} {V(w)}1, {V(w)}2', f'x_rcp(s,{rs},{w // 32},1,2);' + vexit(w)))
VCVT += [
    ('vcvtss2sd', 'vcvtss2sd xmm1, xmm2, xmm3', vlanes(64, 'k?XA(64,k):x_f2f(s,32,64,XB(32,0))', a=2, b=3, vex=True, fp=64)),
    ('vcvtsd2ss', 'vcvtsd2ss xmm1, xmm2, xmm3', vlanes(32, 'k?XA(32,k):x_f2f(s,64,32,XB(64,0))', a=2, b=3, vex=True, fp=32)),
    ('vcvtsi2ss_r32', 'vcvtsi2ss xmm1, xmm2, ebx', vlanes(32, f'k?XA(32,k):x_i2f(s,32,{g("rbx", 32)},32)', a=2, vex=True, fp=32)),
    ('vcvtsi2sd_r64', 'vcvtsi2sd xmm1, xmm2, rbx', vlanes(64, f'k?XA(64,k):x_i2f(s,64,{g("rbx", 64)},64)', a=2, vex=True, fp=64)),
    ('vrcpss', 'vrcpss xmm1, xmm2, xmm3', 'x_mov(s,1,2,16);x_rcp(s,0,1,1,3);x_vex128(s,1);'),
    ('vrsqrtss', 'vrsqrtss xmm1, xmm2, xmm3', 'x_mov(s,1,2,16);x_rcp(s,1,1,1,3);x_vex128(s,1);'),
]
for suf, bits in (('ss', 32), ('sd', 64)):
    for imm in (0, 3, 4):
        VCVT.append((f'vround{suf}_{imm}', f'vround{suf} xmm1, xmm2, xmm3, {imm}',
                     vlanes(bits, f'k?XA({bits},k):x_round(s,{bits},XB({bits},0),{imm})', a=2, b=3, vex=True, fp=bits)))
    for tr in ('', 't'):
        for n in (32, 64):
            VCVT.append((f'vcvt{tr}{suf}2si_r{n}', f'vcvt{tr}{suf}2si {reg("rbx", n)}, xmm2', put('rbx', n, f'x_f2i(s,{bits},x_lane(s,2,{bits},0),{n},{int(bool(tr))})')))
for name, text, spec in VCVT:
    sse('avxcvt', name, text, spec)
by_name = {f[1]: f for f in FORMS}
for names, modes in ((('vcvtps2dq_256', 'vcvtpd2dq_256', 'vroundps_256_4', 'vroundsd_4', 'vcvtss2si_r32', 'vcvtsd2si_r64', 'vaddps_256'), ('rd', 'ru', 'rz')),
                     (('vaddps_256', 'vcvtps2dq_256'), ('ftz', 'daz'))):
    for name in names:
        f = by_name[name]
        for m in modes:
            sse('avxmx', f'{name}_{m}', f[2], f[3], mxcsr=MX[m])

# integers and the rest of IOPS and IMMOPS: VEX.128 and VEX.256 (AVX2; AVX for the floats'), on each half
ONE = ('pabsb', 'pabsw', 'pabsd', 'movddup', 'movshdup', 'movsldup')   # one source, the second operand
for name, n, expr, ext, fp in IOPS:
    if name in ONE or name.startswith(('hadd', 'hsub', 'addsub')):
        continue   # (above)
    for w in (128, 256):
        e = expr.replace('XR(0,', 'XR(4,')
        four = ', xmm4' if name in XMM0 else ''
        four = four.replace('xmm', V(w))
        sse('avxint' if fp is None else 'avxfp', f'v{name}_{w}', f'v{name} {V(w)}1, {V(w)}2, {V(w)}3{four}',
            vlanes(n, e, a=2, b=3, halves=w // 128, vex=w == 128, fp=fp))
for name in ('pabsb', 'pabsw', 'pabsd'):
    n, expr = next((x[1], x[2]) for x in IOPS if x[0] == name)
    for w in (128, 256):
        sse('avxint', f'v{name}_{w}', f'v{name} {V(w)}1, {V(w)}3', vlanes(n, expr, b=3, halves=w // 128, vex=w == 128))
# with an immediate. A VEX.256 blend reads imm bits per lane across both halves, vshufpd two bits per half
AVXIMM = {
    'blendps': lambda imm: f'({imm}>>(k+4*h_))&1?XB(32,k):XA(32,k)',
    'blendpd': lambda imm: f'({imm}>>(k+2*h_))&1?XB(64,k):XA(64,k)',
    'shufpd': lambda imm: f'k?XB(64,({imm}>>(1+2*h_))&1):XA(64,({imm}>>(2*h_))&1)',
}
for op, n, expr, imm, ext in IMMOPS:
    for w in (128, 256):
        if op == 'pclmulqdq' and w == 256:
            continue   # (VPCLMULQDQ, another extension)
        if op in AVXIMM:
            expr_w = AVXIMM[op](imm)
        else:
            expr_w = expr
        if op in ('pslldq', 'psrldq'):
            text, a, b = f'v{op} {V(w)}1, {V(w)}2, {imm}', 2, 2
        elif op in ('pshufd', 'pshuflw', 'pshufhw'):
            text, a, b = f'v{op} {V(w)}1, {V(w)}3, {imm}', 3, 3
        else:
            text, a, b = f'v{op} {V(w)}1, {V(w)}2, {V(w)}3, {imm}', 2, 3
        sse('avxshuf', f'v{op}_{w}_{imm:x}', text, vlanes(n, expr_w, a=a, b=b, halves=w // 128, vex=w == 128))
# shifts by an immediate and by XMM3's low quadword; AVX2's by each lane's own count
for n in (16, 32, 64):
    w8 = W8[n]
    for w in (128, 256):
        hv = dict(halves=w // 128, vex=w == 128)
        for c in (1, n - 1, n, 200):
            sse('avxshift', f'vpsll{w8}_{w}_{c}', f'vpsll{w8} {V(w)}1, {V(w)}2, {c}', vlanes(n, f'{c}>{n - 1}?0:XA({n},k)<<{c}', a=2, **hv))
            sse('avxshift', f'vpsrl{w8}_{w}_{c}', f'vpsrl{w8} {V(w)}1, {V(w)}2, {c}', vlanes(n, f'{c}>{n - 1}?0:XA({n},k)>>{c}', a=2, **hv))
            if n < 64:
                sse('avxshift', f'vpsra{w8}_{w}_{c}', f'vpsra{w8} {V(w)}1, {V(w)}2, {c}',
                    vlanes(n, f'(uint64_t)(x_sx(XA({n},k),{n})>>({c}>{n - 1}?{n - 1}:{c}))', a=2, **hv))
        sse('avxshift', f'vpsll{w8}_{w}_x', f'vpsll{w8} {V(w)}1, {V(w)}2, xmm3', vlanes(n, f'XB0(64)>{n - 1}?0:XA({n},k)<<XB0(64)', a=2, b=3, **hv))
        sse('avxshift', f'vpsrl{w8}_{w}_x', f'vpsrl{w8} {V(w)}1, {V(w)}2, xmm3', vlanes(n, f'XB0(64)>{n - 1}?0:XA({n},k)>>XB0(64)', a=2, b=3, **hv))
        if n < 64:
            sse('avxshift', f'vpsra{w8}_{w}_x', f'vpsra{w8} {V(w)}1, {V(w)}2, xmm3',
                vlanes(n, f'(uint64_t)(x_sx(XA({n},k),{n})>>(XB0(64)>{n - 1}?{n - 1}:XB0(64)))', a=2, b=3, **hv))
        if n > 16:
            sse('avxshift', f'vpsllv{w8}_{w}', f'vpsllv{w8} {V(w)}1, {V(w)}2, {V(w)}3', vlanes(n, f'XB({n},k)>{n - 1}?0:XA({n},k)<<XB({n},k)', a=2, b=3, **hv))
            sse('avxshift', f'vpsrlv{w8}_{w}', f'vpsrlv{w8} {V(w)}1, {V(w)}2, {V(w)}3', vlanes(n, f'XB({n},k)>{n - 1}?0:XA({n},k)>>XB({n},k)', a=2, b=3, **hv))
        if n == 32:
            sse('avxshift', f'vpsravd_{w}', f'vpsravd {V(w)}1, {V(w)}2, {V(w)}3',
                vlanes(32, '(uint64_t)(x_sx(XA(32,k),32)>>(XB(32,k)>31?31:XB(32,k)))', a=2, b=3, **hv))

# permutes, broadcasts, inserts, extracts: across the halves. Lane j of the whole register is k + per * h_
for w in (128, 256):
    hv = dict(halves=w // 128, vex=w == 128)
    for imm in (0x1b, 0xe4, 0x4e, 0xb1):
        sse('avxperm', f'vpermilps_{w}_{imm:x}', f'vpermilps {V(w)}1, {V(w)}2, {imm}', vlanes(32, f'XA(32,({imm}>>(2*k))&3)', a=2, **hv))
    for imm in (0x0, 0x5, 0xa, 0x6):
        sse('avxperm', f'vpermilpd_{w}_{imm:x}', f'vpermilpd {V(w)}1, {V(w)}2, {imm}', vlanes(64, f'XA(64,({imm}>>(k+2*h_))&1)', a=2, **hv))
    sse('avxperm', f'vpermilps_{w}_v', f'vpermilps {V(w)}1, {V(w)}2, {V(w)}3', vlanes(32, 'XA(32,XB(32,k)&3)', a=2, b=3, **hv))
    sse('avxperm', f'vpermilpd_{w}_v', f'vpermilpd {V(w)}1, {V(w)}2, {V(w)}3', vlanes(64, 'XA(64,(XB(64,k)>>1)&1)', a=2, b=3, **hv))
    for op, n in (('vpbroadcastb', 8), ('vpbroadcastw', 16), ('vpbroadcastd', 32), ('vpbroadcastq', 64), ('vbroadcastss', 32)):
        sse('avxperm', f'{op}_{w}', f'{op} {V(w)}1, xmm2', vlanes(n, f'x_lane(s,2,{n},0)', **hv))
    sse('avxperm', f'vpblendd_{w}_a5', f'vpblendd {V(w)}1, {V(w)}2, {V(w)}3, 0xa5', vlanes(32, '(0xa5>>(k+4*h_))&1?XB(32,k):XA(32,k)', a=2, b=3, **hv))
    sse('avxperm', f'vptest_{w}', f'vptest {V(w)}1, {V(w)}2', f'x_ptest(s,1,2,{w // 8});')
    for op, n in (('vtestps', 32), ('vtestpd', 64)):
        sse('avxperm', f'{op}_{w}', f'{op} {V(w)}1, {V(w)}2', f'x_testp(s,1,2,{w // 8},{n});')
    for op, n in (('vpmovmskb', 8), ('vmovmskps', 32), ('vmovmskpd', 64)):
        sse('avxperm', f'{op}_{w}', f'{op} ebx, {V(w)}2', put('rbx', 32, f'x_movmsk(s,2,{n},{w})'))
    # PMOVSX, PMOVZX: the low lanes of SRC widened, across the halves for VEX.256
    for (frm, to) in ((8, 16), (8, 32), (8, 64), (16, 32), (16, 64), (32, 64)):
        nm = W8[frm] + W8[to]
        j = f'k+{128 // to}*h_'
        sse('avxperm', f'vpmovsx{nm}_{w}', f'vpmovsx{nm} {V(w)}1, xmm2', vlanes(to, f'(uint64_t)x_sx(x_lane(s,2,{frm},{j}),{frm})', **hv))
        sse('avxperm', f'vpmovzx{nm}_{w}', f'vpmovzx{nm} {V(w)}1, xmm2', vlanes(to, f'x_lane(s,2,{frm},{j})', **hv))
    for imm in (0xff, 0xf1, 0x3c):
        sse('avxperm', f'vdpps_{w}_{imm:x}', f'vdpps {V(w)}1, {V(w)}2, {V(w)}3, {imm}', f'x_dpps(s,1,2,3,{imm},{1 if w == 128 else 2});')
for op, n in (('vbroadcastsd', 64),):
    sse('avxperm', op, f'{op} ymm1, xmm2', vlanes(n, f'x_lane(s,2,{n},0)', halves=2))
for imm in (0x00, 0x01, 0x10, 0x20, 0x31, 0x13, 0x08, 0x80, 0x28):
    for op in ('vperm2f128', 'vperm2i128'):
        sse('avxperm', f'{op}_{imm:x}', f'{op} ymm1, ymm2, ymm3, {imm}',
            vlanes(64, f'({imm}>>(4*h_+3))&1?0:x_lane(s,({imm}>>(4*h_))&2?3:2,64,k+2*(({imm}>>(4*h_))&1))', a=2, b=3, halves=2))
for op in ('vpermd', 'vpermps'):
    sse('avxperm', op, f'{op} ymm1, ymm2, ymm3', vlanes(32, 'x_lane(s,3,32,x_lane(s,2,32,k+4*h_)&7)', halves=2))
for imm in (0x1b, 0xe4, 0x4e, 0x00, 0xd8):
    for op in ('vpermq', 'vpermpd'):
        sse('avxperm', f'{op}_{imm:x}', f'{op} ymm1, ymm2, {imm}', vlanes(64, f'x_lane(s,2,64,({imm}>>(2*(k+2*h_)))&3)', halves=2))
for imm in (0, 1, 3):
    for op in ('vinsertf128', 'vinserti128'):
        sse('avxperm', f'{op}_{imm}', f'{op} ymm1, ymm2, xmm3, {imm}', vlanes(64, f'h_==({imm}&1)?x_lane(s,3,64,k):XA(64,k)', a=2, halves=2))
    for op in ('vextractf128', 'vextracti128'):
        sse('avxperm', f'{op}_{imm}', f'{op} xmm1, ymm2, {imm}', vlanes(64, f'x_lane(s,2,64,k+2*({imm}&1))', vex=True))
for imm in (0, 5, 15, 17):
    sse('avxperm', f'vpinsrb_{imm}', f'vpinsrb xmm1, xmm2, ebx, {imm}', vlanes(8, f'k=={imm % 16}?{g("rbx", 8)}:XA(8,k)', a=2, vex=True))
    sse('avxperm', f'vpextrb_{imm}', f'vpextrb ebx, xmm2, {imm}', put('rbx', 32, f'x_lane(s,2,8,{imm % 16})'))
for imm in (0, 3, 7):
    sse('avxperm', f'vpinsrw_{imm}', f'vpinsrw xmm1, xmm2, ebx, {imm}', vlanes(16, f'k=={imm}?{g("rbx", 16)}:XA(16,k)', a=2, vex=True))
    sse('avxperm', f'vpextrw_{imm}', f'vpextrw ebx, xmm2, {imm}', put('rbx', 32, f'x_lane(s,2,16,{imm})'))
for imm in (0, 1):
    sse('avxperm', f'vpinsrq_{imm}', f'vpinsrq xmm1, xmm2, rbx, {imm}', vlanes(64, f'k=={imm}?{g("rbx", 64)}:XA(64,k)', a=2, vex=True))
    sse('avxperm', f'vpextrq_{imm}', f'vpextrq rbx, xmm2, {imm}', put('rbx', 64, f'x_lane(s,2,64,{imm})'))
for imm in (0x00, 0x1c, 0x4e, 0xf3):
    sse('avxperm', f'vinsertps_{imm:x}', f'vinsertps xmm1, xmm2, xmm3, {imm}',
        vlanes(32, f'({imm}>>k)&1?0:k==(({imm}>>4)&3)?XB(32,{imm}>>6):XA(32,k)', a=2, b=3, vex=True))
sse('avxperm', 'vextractps_2', 'vextractps ebx, xmm2, 2', put('rbx', 32, 'x_lane(s,2,32,2)'))
sse('avxperm', 'vphminposuw', 'vphminposuw xmm1, xmm2', 'x_phminposuw(s,1,2);x_vex128(s,1);')

# FMA3: the digits name the operands multiplied and the one added (132: 1 * 3 + 2; 213: 2 * 1 + 3; 231: 2 * 3 + 1).
# VFMADD (+ab + c), VFMSUB (+ab - c), VFNMADD (-ab + c), VFNMSUB (-ab - c); VFMADDSUB subtracts c in the even lanes,
# VFMSUBADD in the odd ones. A scalar form keeps DEST's other lanes
ORDER = {'132': (1, 3, 2), '213': (2, 1, 3), '231': (2, 3, 1)}
FMAS = {'fmadd': ('0', '0'), 'fmsub': ('0', '1'), 'fnmadd': ('1', '0'), 'fnmsub': ('1', '1'),
        'fmaddsub': ('0', '(k%2==0)'), 'fmsubadd': ('0', '(k%2==1)')}
for op, (negp, negc) in FMAS.items():
    for dig, (a, b, c) in ORDER.items():
        if op in ('fmaddsub', 'fmsubadd', 'fnmsub') and dig != '213':
            continue
        for suf, bits in (('ps', 32), ('pd', 64), ('ss', 32), ('sd', 64)):
            if suf[0] == 's' and op in ('fmaddsub', 'fmsubadd'):
                continue
            for w in ((128, 256) if suf[0] == 'p' else (128,)):
                e = f'x_ffma(s,{bits},XR({a},{bits},k),XR({b},{bits},k),XR({c},{bits},k),{negp},{negc})'
                if suf[0] == 's':
                    e = f'k?XR(1,{bits},k):{e}'
                sse('avxfma', f'v{op}{dig}{suf}_{w}', f'v{op}{dig}{suf} {V(w)}1, {V(w)}2, {V(w)}3',
                    vlanes(bits, e, halves=w // 128, vex=w == 128, fp=bits) + f'x_fnan_any(s,1,{bits},{w // 8});')
for m in ('rd', 'rz', 'ftz', 'daz'):
    f = by_name['vfmadd213ps_256'] if 'vfmadd213ps_256' in by_name else next(x for x in FORMS if x[1] == 'vfmadd213ps_256')
    sse('avxmx', f'vfmadd213ps_256_{m}', f[2], f[3], mxcsr=MX[m])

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
    names = [f[1] for f in FORMS if f[0] == grp and not (f[5].get('vec') or f[5].get('stack'))]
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
        # (a form on the vector unit is not proved: CBMC reads no x86sse.h; nor one that uses the stack, which harness.c has none of)
        out += ['#ifndef __CPROVER__', line, '#endif'] if opts.get('vec') or opts.get('stack') else [line]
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
