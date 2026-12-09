#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The instruction forms of 32-bit code that tools/proofs/x86 tests: gen.py's process for the lifter's 32-bit path (a
Windows program's, PE32, and a DOS program's, LE). Each form is assembled once as 32-bit code; the same bytes are
lifted twice, as a PE32 and as an LE, at the same addresses; native32.c runs them on this machine's CPU in 32-bit
mode, through x86spec.h and through both lifted C files.

  gen32.py asm <out.s>                      the test functions (Intel syntax, for clang --target=i686-pc-windows-msvc)
  gen32.py le <text.bin> <out.exe> <map>    the same bytes as a DOS extender's program (LE), its code at TEXT
  gen32.py glue <map> <out.h>               for each form, its specification and where the lifter put its C (lld-link's map)
  gen32.py list                             the forms, by group

A test function is:   cmp ebp, 0x80000000 ; sahf    every flag state can be asked for (x86spec32.h x32_before)
                      <the instruction>             on EBX, ECX, ESI, EDI (and EAX, EDX where it says so itself)
                      mov ebp, eax ; lahf ; seto al ; ret     the flags where a caller reads them (x32_after)
or it ends in `setcc al`, a `jcc` or a `cmovcc`, as gen.py's. 32-bit code has no R8 to R11: EBP holds what they
hold there. A form on memory reaches run32.h's window, at the same address on every side: SET names the registers
that hold an address in it (or a count, a bit offset), and native32.c fills them so."""
import re
import struct
import sys

sys.dont_write_bytecode = True   # (no __pycache__ beside gen.py)
from gen import CC, alu, g, put, reg, shift, shiftd, unary

BASE = 0x20000000          # the PE's image base: lld-link puts .text a page above it
TEXT = BASE + 0x1000       # where the code is, in both programs and on the CPU (native32.c maps it there)
DOS_SHIFT = 0x100000       # crates/lifter/src/dos.rs: an LE's objects go this far above their link address
W32 = (8, 16, 32)
FORMS = []   # (group, name, asm lines, spec statements, tail)
SET = {}     # name: what native32.c puts in each of EAX..EDI before a run (run32.h's kinds; '.' a random value)


def form(group, name, asm, spec, tail='flags', regs=None):
    FORMS.append((group, name, asm if isinstance(asm, list) else [asm], spec, tail))
    if regs:
        k = ['.'] * 8
        for r, kind in regs.items():
            k[['rax', 'rcx', 'rdx', 'rbx', 'rsp', 'rbp', 'rsi', 'rdi'].index(r)] = kind
        SET[name] = ''.join(k)


for w in W32:
    for op in ('add', 'adc', 'sub', 'sbb', 'cmp', 'and', 'or', 'xor', 'test'):
        form('alu', f'{op}{w}', *alu(op, w))
    for op in ('inc', 'dec', 'neg', 'not'):   # (inc and dec of 16 and 32 bits are one byte here, 40h to 4Fh)
        form('alu', f'{op}{w}', *unary(op, w))
for op in ('add', 'adc', 'sub', 'sbb', 'cmp', 'and', 'or', 'xor'):
    form('alu', f'{op}32_imm8', *alu(op, 32, src=-5))
    form('alu', f'{op}32_imm32', *alu(op, 32, src=0x12345678))
    form('alu', f'{op}16_imm8', *alu(op, 16, src=-128))
    form('alu', f'{op}8_imm', *alu(op, 8, src=0x81))
    form('alu', f'{op}_eax_imm32', *alu(op, 32, d='rax', src=-0x7ffffff0))   # (the short form on EAX)
form('alu', 'test32_imm32', *alu('test', 32, src=-0x80000000))
form('alu', 'test8_imm8', *alu('test', 8, src=0x80))
form('alu', 'add_bh_cl', 'add bh, cl', 'x_seth(s,X_RBX,x_add(s,8,x_geth(s,X_RBX),x_get(s,X_RCX,8),0));')
form('alu', 'sbb_ch_bh', 'sbb ch, bh', 'x_seth(s,X_RCX,x_sub(s,8,x_geth(s,X_RCX),x_geth(s,X_RBX),s->cf));')
form('alu', 'cmp_ch_bl', 'cmp ch, bl', '(void)x_sub(s,8,x_geth(s,X_RCX),x_get(s,X_RBX,8),0);')
form('alu', 'xor_dh_dh', 'xor dh, dh', 'x_seth(s,X_RDX,x_logic(s,8,0));')

for w in W32:
    for op in ('shl', 'shr', 'sar'):
        form('shift', f'{op}{w}_cl', *shift(op, w))
        form('shift', f'{op}{w}_1', *shift(op, w, 1))
    # RCL and RCR are lifted in 32-bit code only (gen.py leaves them out)
    for op in ('rol', 'ror', 'rcl', 'rcr'):
        form('rotate', f'{op}{w}_cl', *shift(op, w))
        form('rotate', f'{op}{w}_1', *shift(op, w, 1))
for op, w, n in (('shl', 32, 31), ('shr', 16, 15), ('sar', 8, 7), ('shr', 32, 4), ('shl', 8, 9), ('sar', 16, 20)):
    form('shift', f'{op}{w}_{n}', *shift(op, w, n))
for op, w, n in (('rol', 8, 8), ('ror', 16, 16), ('rol', 32, 31), ('rol', 16, 17), ('ror', 8, 9),
                 ('rcl', 8, 9), ('rcr', 8, 10), ('rcl', 16, 17), ('rcr', 16, 18), ('rcl', 32, 31), ('rcr', 32, 2), ('rcl', 8, 2)):
    form('rotate', f'{op}{w}_{n}', *shift(op, w, n))
for w in (16, 32):
    for op in ('shld', 'shrd'):
        form('shiftd', f'{op}{w}_cl', *shiftd(op, w))
        form('shiftd', f'{op}{w}_1', *shiftd(op, w, 1))
        form('shiftd', f'{op}{w}_7', *shiftd(op, w, 7))
        form('shiftd', f'{op}{w}_0', *shiftd(op, w, 0))
for op in ('shld', 'shrd'):
    form('shiftd', f'{op}16_20', *shiftd(op, 16, 20))   # (past 16: the result and the flags undefined)

for w in W32:
    for op in ('mul', 'imul', 'div', 'idiv'):
        fn = {'mul': 'x_mul1', 'imul': 'x_imul1', 'div': 'x_div', 'idiv': 'x_idiv'}[op]
        form('muldiv', f'{op}{w}', f'{op} {reg("rbx", w)}', f'{fn}(s,{w},{g("rbx", w)});')
for w in (16, 32):
    form('muldiv', f'imul{w}_rr', f'imul {reg("rbx", w)}, {reg("rcx", w)}', put('rbx', w, f'x_imul2(s,{w},{g("rbx", w)},{g("rcx", w)})'))
    form('muldiv', f'imul{w}_rri', f'imul {reg("rbx", w)}, {reg("rcx", w)}, -77', put('rbx', w, f'x_imul2(s,{w},{g("rcx", w)},(uint64_t)-77ll)'))
    form('muldiv', f'imul{w}_rri32', f'imul {reg("rbx", w)}, {reg("rcx", w)}, 0x1234', put('rbx', w, f'x_imul2(s,{w},{g("rcx", w)},0x1234)'))
# a division the way a compiler writes one: the high half made first (zero, or the dividend's sign), so most of the
# states divide rather than fault
form('muldiv', 'xor_div32', ['xor edx, edx', 'div ebx'], put('rdx', 32, 'x_logic(s,32,0)') + f'x_div(s,32,{g("rbx", 32)});')
form('muldiv', 'cdq_idiv32', ['cdq', 'idiv ebx'], put('rdx', 32, f'x_msb({g("rax", 32)},32)?0xffffffffull:0') + f'x_idiv(s,32,{g("rbx", 32)});')
form('muldiv', 'xor_div16', ['xor dx, dx', 'div bx'], put('rdx', 16, 'x_logic(s,16,0)') + f'x_div(s,16,{g("rbx", 16)});')
form('muldiv', 'cwd_idiv16', ['cwd', 'idiv bx'], put('rdx', 16, f'x_msb({g("rax", 16)},16)?0xffff:0') + f'x_idiv(s,16,{g("rbx", 16)});')
form('muldiv', 'cbw_idiv8', ['cbw', 'idiv bl'], put('rax', 16, f'(uint64_t)x_signed({g("rax", 8)},8)') + f'x_idiv(s,8,{g("rbx", 8)});')
form('muldiv', 'movzx_div8', ['movzx eax, al', 'div bl'], put('rax', 32, g('rax', 8)) + f'x_div(s,8,{g("rbx", 8)});')

for w in (16, 32):
    form('bits', f'bsf{w}', f'bsf {reg("rbx", w)}, {reg("rcx", w)}', f'x_bitscan(s,0,{w},X_RBX,{g("rcx", w)});')
    form('bits', f'bsr{w}', f'bsr {reg("rbx", w)}, {reg("rcx", w)}', f'x_bitscan(s,1,{w},X_RBX,{g("rcx", w)});')
    form('bits', f'popcnt{w}', f'popcnt {reg("rbx", w)}, {reg("rcx", w)}', put('rbx', w, f'x_popcnt(s,{w},{g("rcx", w)})'))
    form('bits', f'bt{w}', f'bt {reg("rbx", w)}, {reg("rcx", w)}', f'x_bt(s,{w},{g("rbx", w)},{g("rcx", w)});')
    form('bits', f'bt{w}_imm', f'bt {reg("rbx", w)}, 77', f'x_bt(s,{w},{g("rbx", w)},77);')
    for k, op in enumerate(('bts', 'btr', 'btc')):
        form('bits', f'{op}{w}', f'{op} {reg("rbx", w)}, {reg("rcx", w)}', put('rbx', w, f'x_btx(s,{k},{w},{g("rbx", w)},{g("rcx", w)})'))
        form('bits', f'{op}{w}_imm', f'{op} {reg("rbx", w)}, 45', put('rbx', w, f'x_btx(s,{k},{w},{g("rbx", w)},45)'))
    form('bits', f'xadd{w}', f'xadd {reg("rbx", w)}, {reg("rcx", w)}',
         '{uint64_t d=' + g('rbx', w) + ',t=x_add(s,' + str(w) + ',d,' + g('rcx', w) + ',0);' + put('rcx', w, 'd') + put('rbx', w, 't') + '}')
for w in W32:
    form('bits', f'cmpxchg{w}', f'cmpxchg {reg("rbx", w)}, {reg("rcx", w)}',
         '{uint64_t d=' + g('rbx', w) + ';(void)x_sub(s,' + str(w) + ',' + g('rax', w) + ',d,0);if(s->zf)' + put('rbx', w, g('rcx', w)) + 'else ' + put('rax', w, 'd') + '}')
form('bits', 'bswap32', 'bswap ebx', put('rbx', 32, f'x_bswap(32,{g("rbx", 32)})'))
for name, text, spec in (
    ('movzx32_8', 'movzx ebx, cl', put('rbx', 32, g('rcx', 8))),
    ('movzx32_16', 'movzx ebx, cx', put('rbx', 32, g('rcx', 16))),
    ('movzx16_8', 'movzx bx, cl', put('rbx', 16, g('rcx', 8))),
    ('movzx32_8h', 'movzx ebx, ch', put('rbx', 32, 'x_geth(s,X_RCX)')),
    ('movsx32_8', 'movsx ebx, cl', put('rbx', 32, f'(uint64_t)x_signed({g("rcx", 8)},8)')),
    ('movsx32_16', 'movsx ebx, cx', put('rbx', 32, f'(uint64_t)x_signed({g("rcx", 16)},16)')),
    ('movsx16_8', 'movsx bx, cl', put('rbx', 16, f'(uint64_t)x_signed({g("rcx", 8)},8)')),
    ('movsx32_8h', 'movsx ebx, ch', put('rbx', 32, '(uint64_t)x_signed(x_geth(s,X_RCX),8)')),
    ('mov32', 'mov ebx, ecx', put('rbx', 32, g('rcx', 32))),
    ('mov16', 'mov bx, cx', put('rbx', 16, g('rcx', 16))),
    ('mov8', 'mov bl, cl', put('rbx', 8, g('rcx', 8))),
    ('mov8h', 'mov bh, cl', f'x_seth(s,X_RBX,{g("rcx", 8)});'),
    ('mov32_imm', 'mov ebx, 0x80000000', put('rbx', 32, '0x80000000ull')),
    ('mov16_imm', 'mov bx, 0x8001', put('rbx', 16, '0x8001')),
    ('xchg32', 'xchg ebx, ecx', '{uint64_t t=' + g('rbx', 32) + ';' + put('rbx', 32, g('rcx', 32)) + put('rcx', 32, 't') + '}'),
    ('xchg_eax32', 'xchg eax, esi', '{uint64_t t=' + g('rax', 32) + ';' + put('rax', 32, g('rsi', 32)) + put('rsi', 32, 't') + '}'),
    ('xchg16', 'xchg bx, cx', '{uint64_t t=' + g('rbx', 16) + ';' + put('rbx', 16, g('rcx', 16)) + put('rcx', 16, 't') + '}'),
    ('xchg8', 'xchg bl, ch', '{uint64_t t=' + g('rbx', 8) + ';' + put('rbx', 8, 'x_geth(s,X_RCX)') + 'x_seth(s,X_RCX,t);}'),
    ('cbw', 'cbw', put('rax', 16, f'(uint64_t)x_signed({g("rax", 8)},8)')),
    ('cwde', 'cwde', put('rax', 32, f'(uint64_t)x_signed({g("rax", 16)},16)')),
    ('cwd', 'cwd', put('rdx', 16, f'x_msb({g("rax", 16)},16)?0xffff:0')),
    ('cdq', 'cdq', put('rdx', 32, f'x_msb({g("rax", 32)},32)?0xffffffffull:0')),
    # 32-bit addresses wrap at 4 GiB
    ('lea_scaled', 'lea ebx, [ecx+esi*4-9]', put('rbx', 32, f'{g("rcx", 32)}+{g("rsi", 32)}*4-9')),
    ('lea_wrap', 'lea ebx, [ecx+esi*8+0x7fffffff]', put('rbx', 32, f'{g("rcx", 32)}+{g("rsi", 32)}*8+0x7fffffff')),
    ('lea16', 'lea bx, [ecx+edi*2+0x1234]', put('rbx', 16, f'{g("rcx", 32)}+{g("rdi", 32)}*2+0x1234')),
    ('clc', 'clc', 's->cf=0;'), ('stc', 'stc', 's->cf=1;'), ('cmc', 'cmc', 's->cf=!s->cf;'),
):
    form('bits', name, text, spec)

# ---- 32-bit code's own: 4-byte stack slots, EFLAGS through the stack, the loops on ECX ----
EFLAGS = '(s->cf|2|s->pf<<2|s->af<<4|s->zf<<6|s->sf<<7|0x200|s->of<<11)'   # (IF is set in a program; DF clear)
for name, text, spec in (
    ('push_pop32', ['push ecx', 'pop ebx'], f'x_push(s,32,{g("rcx", 32)});' + put('rbx', 32, 'x_pop(s,32)')),
    ('push_pop16', ['push cx', 'pop bx'], f'x_push(s,16,{g("rcx", 16)});' + put('rbx', 16, 'x_pop(s,16)')),
    ('pushfd', ['pushfd', 'pop ebx'], f'x_push(s,32,{EFLAGS});' + put('rbx', 32, 'x_pop(s,32)')),
    # (the six arithmetic flags only: TF would trap, DF would reach the caller, AC check alignment)
    ('popfd', ['mov esi, ecx', 'and esi, 0x8d5', 'push esi', 'popfd'],
     put('rsi', 32, f'{g("rcx", 32)}&0x8d5') + f'x_push(s,32,{g("rsi", 32)});' + '{uint64_t v=x_pop(s,32);s->cf=v&1;s->pf=(v>>2)&1;s->af=(v>>4)&1;s->zf=(v>>6)&1;s->sf=(v>>7)&1;s->of=(v>>11)&1;s->undef=0;}'),
):
    form('stack', name, text, spec)
for mn in ('loop', 'loope', 'loopne', 'jecxz'):
    form('loop', mn, [], '', ('loop', mn))

# ---- the conditions after each instruction the lifter knows a condition of (Lazy), every one of the sixteen ----
LAZY = ('cmp', 'sub', 'add', 'test', 'and', 'or', 'xor', 'inc', 'dec')
for w in W32:
    for op in LAZY:
        text, spec = alu(op, w) if op not in ('inc', 'dec') else unary(op, w)
        for k, cc in enumerate(CC):
            form(f'cond{w}', f'{op}{w}_set{cc}', text, spec, ('setcc', k))
for op, w, imm in (('cmp', 32, -1), ('cmp', 32, 0x7fffffff), ('cmp', 8, -128), ('sub', 16, 1), ('add', 32, -0x80000000), ('test', 32, 0x80000000), ('and', 8, 0x7f)):
    text, spec = alu(op, w, src=imm)
    for k, cc in enumerate(CC):
        form('condimm', f'{op}{w}_{imm & 0xffffffff:x}_set{cc}', text, spec, ('setcc', k))
for w in (16, 32):
    for op in ('cmp', 'add', 'test', 'dec'):
        text, spec = alu(op, w) if op != 'dec' else unary(op, w)
        for k, cc in enumerate(CC):
            form('branch', f'{op}{w}_j{cc}', text, spec, ('jcc', k))
            form('branch', f'{op}{w}_cmov{cc}', text, spec, ('cmov', k, w))
# a compare, then another instruction that writes flags, then the condition: read from the flags as they are then
STALE = [shift('shl', 32, d='rsi'), shift('shr', 16, d='rsi'), shift('sar', 8, d='rdx'), shift('rol', 8, d='rdx'),
         shift('ror', 32, d='rsi'), shift('rcl', 32, d='rsi'), shift('rcr', 16, 1, d='rsi'), shift('shl', 32, 1, d='rsi'),
         unary('neg', 32, 'rsi'), unary('not', 32, 'rsi'), unary('inc', 16, 'rsi'), alu('adc', 32, 'rsi', 'rdi'), alu('sbb', 16, 'rsi', 'rdi'),
         shiftd('shld', 32, 3),
         ('imul esi, edi, -77', put('rsi', 32, f'x_imul2(s,32,{g("rdi", 32)},(uint64_t)-77ll)')),
         ('bsf esi, edi', f'x_bitscan(s,0,32,X_RSI,{g("rdi", 32)});'),
         ('bt esi, edi', f'x_bt(s,32,{g("rsi", 32)},{g("rdi", 32)});'),
         ('stc', 's->cf=1;'), ('clc', 's->cf=0;'), ('cmc', 's->cf=!s->cf;'),
         ('sahf', '{unsigned ah=(unsigned)(s->r[X_RAX]>>8)&0xff;s->cf=ah&1;s->pf=(ah>>2)&1;s->af=(ah>>4)&1;s->zf=(ah>>6)&1;s->sf=(ah>>7)&1;s->undef&=X_OF;}'),
         ('mov esi, edi', put('rsi', 32, g('rdi', 32))), ('lea esi, [edi+esi]', put('rsi', 32, f'{g("rdi", 32)}+{g("rsi", 32)}'))]
for n, (text, spec) in enumerate(STALE):
    first, fspec = alu('cmp', 32) if n % 2 == 0 else alu('add', 16)
    for k, cc in enumerate(CC):
        form('stale', f'stale{n}_set{cc}', [first, text], fspec + spec, ('setcc', k))

# ---- memory: a window of bytes at WIN_AT (run32.h), the same address on the CPU, in the lifted C built for this
# machine and as wasm. Its stack part holds ESP; the registers a form names point into its data part (SET's kinds) ----
WIN_AT = 0x100000
ABS = WIN_AT + 0x800       # an address written in the instruction (no base): the window's zero bytes
SZ = {8: 'byte', 16: 'word', 32: 'dword'}
P, A = {'rsi': 'p'}, {'rsi': 'a'}   # ESI any byte of the data, or a multiple of 4 (a lock's operand)


def ea(text, c, regs):
    """an address: its assembly, its C (32 bits: the sum wraps at 4 GiB) and the kinds of the registers it reads"""
    return text, f'(uint32_t)({c})', regs


def r32(r):
    return g(r, 32)


ESI8 = ea('[esi+8]', f'{r32("rsi")}+8', P)
MODES = [
    ('base', ea('[esi]', r32('rsi'), P)),
    ('disp8', ea('[esi+0x7f]', f'{r32("rsi")}+0x7f', P)),
    ('disp8n', ea('[esi-0x80]', f'{r32("rsi")}-0x80', P)),
    ('disp32', ea('[esi+0x1f0]', f'{r32("rsi")}+0x1f0', P)),
    ('disp32n', ea('[esi-0x234]', f'{r32("rsi")}-0x234', P)),
    ('index1', ea('[esi+edi]', f'{r32("rsi")}+{r32("rdi")}', {'rsi': 'p', 'rdi': 'i'})),
    ('index2', ea('[esi+edi*2+3]', f'{r32("rsi")}+{r32("rdi")}*2+3', {'rsi': 'p', 'rdi': 'i'})),
    ('index4', ea('[esi+edi*4-0x40]', f'{r32("rsi")}+{r32("rdi")}*4-0x40', {'rsi': 'p', 'rdi': 'i'})),
    ('index8', ea('[esi+edi*8+0x100]', f'{r32("rsi")}+{r32("rdi")}*8+0x100', {'rsi': 'p', 'rdi': 'i'})),
    ('noindex', ea(f'[edi*4+{ABS:#x}]', f'{r32("rdi")}*4+{ABS:#x}', {'rdi': 'i'})),
    ('nobase', ea(f'[{ABS + 0x234:#x}]', f'{ABS + 0x234:#x}', {})),
    ('ebp', ea('[ebp+0x10]', f'{r32("rbp")}+0x10', {'rbp': 'p'})),
    ('esp', ea('[esp-0x10]', f'{r32("rsp")}-0x10', {})),
    # past 4 GiB and back: a base and a displacement, a base and an index times 4
    ('wrap_disp', ea('[ecx+0x80000000]', f'{r32("rcx")}+0x80000000', {'rcx': 'h'})),
    ('wrap_index', ea('[ecx+esi*4]', f'{r32("rcx")}+{r32("rsi")}*4', {'rcx': 'p', 'rsi': 'q'})),
]


def mem(w, m):
    return f'{SZ[w]} ptr {m[0]}'


for tag, m in MODES:
    form('addr', f'load32_{tag}', f'mov ebx, {mem(32, m)}', put('rbx', 32, f'x_ld({m[1]},32)'), regs=m[2])
    form('addr', f'store32_{tag}', f'mov {mem(32, m)}, ebx', f'x_st({m[1]},32,{r32("rbx")});', regs=m[2])
for w in W32:
    form('addr', f'load{w}', f'mov {reg("rbx", w)}, {mem(w, ESI8)}', put('rbx', w, f'x_ld({ESI8[1]},{w})'), regs=P)
    form('addr', f'store{w}', f'mov {mem(w, ESI8)}, {reg("rcx", w)}', f'x_st({ESI8[1]},{w},{g("rcx", w)});', regs=P)
    imm = {8: 0x81, 16: 0x8001, 32: 0x12345678}[w]
    form('addr', f'store{w}_imm', f'mov {mem(w, ESI8)}, {imm:#x}', f'x_st({ESI8[1]},{w},{imm:#x});', regs=P)
form('addr', 'store8h', f'mov {mem(8, ESI8)}, ch', f'x_st({ESI8[1]},8,x_geth(s,X_RCX));', regs=P)
form('addr', 'load8h', f'mov bh, {mem(8, ESI8)}', f'x_seth(s,X_RBX,x_ld({ESI8[1]},8));', regs=P)
# (the short forms on EAX with a 32-bit address: A0, A1, A2, A3)
form('addr', 'load_moffs32', f'mov eax, dword ptr [{ABS + 0x123:#x}]', put('rax', 32, f'x_ld({ABS + 0x123:#x},32)'))
form('addr', 'load_moffs8', f'mov al, byte ptr [{ABS + 0x7:#x}]', put('rax', 8, f'x_ld({ABS + 0x7:#x},8)'))
form('addr', 'store_moffs32', f'mov dword ptr [{ABS + 0x41:#x}], eax', f'x_st({ABS + 0x41:#x},32,{r32("rax")});')
form('addr', 'store_moffs16', f'mov word ptr [{ABS + 0x81:#x}], ax', f'x_st({ABS + 0x81:#x},16,{g("rax", 16)});')
for name, text, spec in (
    ('movzx32_m8', 'movzx ebx, byte ptr [esi+8]', put('rbx', 32, f'x_ld({ESI8[1]},8)')),
    ('movzx32_m16', 'movzx ebx, word ptr [esi+8]', put('rbx', 32, f'x_ld({ESI8[1]},16)')),
    ('movzx16_m8', 'movzx bx, byte ptr [esi+8]', put('rbx', 16, f'x_ld({ESI8[1]},8)')),
    ('movsx32_m8', 'movsx ebx, byte ptr [esi+8]', put('rbx', 32, f'(uint64_t)x_signed(x_ld({ESI8[1]},8),8)')),
    ('movsx32_m16', 'movsx ebx, word ptr [esi+8]', put('rbx', 32, f'(uint64_t)x_signed(x_ld({ESI8[1]},16),16)')),
    ('movsx16_m8', 'movsx bx, byte ptr [esi+8]', put('rbx', 16, f'(uint64_t)x_signed(x_ld({ESI8[1]},8),8)')),
    ('xlatb', 'xlatb', put('rax', 8, f'x_ld((uint32_t)({r32("rbx")}+{g("rax", 8)}),8)')),
):
    form('addr', name, text, spec, regs={'rbx': 'p'} if name == 'xlatb' else P)

# ---- the integer groups on a memory operand ----
ALU = {'add': 'x_add(s,{w},{a},{b},0)', 'adc': 'x_add(s,{w},{a},{b},s->cf)', 'sub': 'x_sub(s,{w},{a},{b},0)',
       'sbb': 'x_sub(s,{w},{a},{b},s->cf)', 'cmp': 'x_sub(s,{w},{a},{b},0)', 'and': 'x_logic(s,{w},{a}&{b})',
       'or': 'x_logic(s,{w},{a}|{b})', 'xor': 'x_logic(s,{w},{a}^{b})', 'test': 'x_logic(s,{w},{a}&{b})'}


def rmw(w, m, op):
    """a read-modify-write of the operand at m: op, the C of the new value from v (the old one)"""
    return f'{{uint32_t a={m[1]};uint64_t v=x_ld(a,{w});x_st(a,{w},{op});}}'


for w in W32:
    for op, f in ALU.items():
        e = f.replace('{w}', str(w))
        keep = op in ('cmp', 'test')
        b = g('rcx', w)
        form('malu', f'{op}{w}_mr', f'{op} {mem(w, ESI8)}, {reg("rcx", w)}',
             f'(void){e.format(a=f"x_ld({ESI8[1]},{w})", b=b)};' if keep else rmw(w, ESI8, e.format(a='v', b=b)), regs=P)
        if op != 'test':   # (test has no form with the memory second)
            r = e.format(a=g('rbx', w), b=f'x_ld({ESI8[1]},{w})')
            form('malu', f'{op}{w}_rm', f'{op} {reg("rbx", w)}, {mem(w, ESI8)}', f'(void){r};' if keep else put('rbx', w, r), regs=P)
        imm = {8: 0x81, 16: -5, 32: -5}[w]
        b = f'(uint64_t){imm}ll'
        form('malu', f'{op}{w}_mi', f'{op} {mem(w, ESI8)}, {imm}',
             f'(void){e.format(a=f"x_ld({ESI8[1]},{w})", b=b)};' if keep else rmw(w, ESI8, e.format(a='v', b=b)), regs=P)
    for op, e in (('inc', 'x_inc(s,{w},v)'), ('dec', 'x_dec(s,{w},v)'), ('neg', 'x_neg(s,{w},v)'), ('not', '~v')):
        form('malu', f'{op}{w}_m', f'{op} {mem(w, ESI8)}', rmw(w, ESI8, e.replace('{w}', str(w))), regs=P)
for op in ('add', 'sub', 'and', 'cmp'):
    e = ALU[op].format(w=32, a='v' if op != 'cmp' else f'x_ld({ESI8[1]},32)', b='(uint64_t)0x12345678ll')
    form('malu', f'{op}32_mi32', f'{op} {mem(32, ESI8)}, 0x12345678', f'(void){e};' if op == 'cmp' else rmw(32, ESI8, e), regs=P)

SHIFT = {'shl': 'x_shift(s,X_SHL', 'shr': 'x_shift(s,X_SHR', 'sar': 'x_shift(s,X_SAR', 'rol': 'x_rotate(s,X_ROL',
         'ror': 'x_rotate(s,X_ROR', 'rcl': 'x_rotate(s,X_RCL', 'rcr': 'x_rotate(s,X_RCR'}
for w in W32:
    for op, k in SHIFT.items():
        for cnt, n in (('cl', g('rcx', 8)), ('1', '1'), ('3', '3')):
            form('mshift', f'{op}{w}_m_{cnt}', f'{op} {mem(w, ESI8)}, {cnt}', rmw(w, ESI8, f'{k},{w},v,{n})'), regs=P)
for w in (16, 32):
    for op in ('shld', 'shrd'):
        left = int(op == 'shld')
        # (a count past 16 leaves a 16-bit result undefined: ECX's kind k keeps CL at 16 or below)
        for cnt, n in (('cl', g('rcx', 8)), ('7', '7')):
            form('mshift', f'{op}{w}_m_{cnt}', f'{op} {mem(w, ESI8)}, {reg("rbx", w)}, {cnt}',
                 rmw(w, ESI8, f'x_shiftd(s,{left},{w},X_R15,v,{g("rbx", w)},{n})'), regs={'rsi': 'p', 'rcx': 'k'})

for w in W32:
    for op in ('mul', 'imul', 'div', 'idiv'):
        fn = {'mul': 'x_mul1', 'imul': 'x_imul1', 'div': 'x_div', 'idiv': 'x_idiv'}[op]
        form('mmuldiv', f'{op}{w}_m', f'{op} {mem(w, ESI8)}', f'{fn}(s,{w},x_ld({ESI8[1]},{w}));', regs=P)
for w in (16, 32):
    form('mmuldiv', f'imul{w}_rm', f'imul {reg("rbx", w)}, {mem(w, ESI8)}', put('rbx', w, f'x_imul2(s,{w},{g("rbx", w)},x_ld({ESI8[1]},{w}))'), regs=P)
    form('mmuldiv', f'imul{w}_rmi', f'imul {reg("rbx", w)}, {mem(w, ESI8)}, -77', put('rbx', w, f'x_imul2(s,{w},x_ld({ESI8[1]},{w}),(uint64_t)-77ll)'), regs=P)
form('mmuldiv', 'xor_div32_m', ['xor edx, edx', f'div {mem(32, ESI8)}'], put('rdx', 32, 'x_logic(s,32,0)') + f'x_div(s,32,x_ld({ESI8[1]},32));', regs=P)
form('mmuldiv', 'cdq_idiv32_m', ['cdq', f'idiv {mem(32, ESI8)}'], put('rdx', 32, f'x_msb({g("rax", 32)},32)?0xffffffffull:0') + f'x_idiv(s,32,x_ld({ESI8[1]},32));', regs=P)

BITS = {'bt': -1, 'bts': 0, 'btr': 1, 'btc': 2}
for w in (16, 32):
    for op, k in BITS.items():
        # a register bit offset reaches past the operand, up or down (ECX's kind b)
        form('mbits', f'{op}{w}_m', f'{op} {mem(w, ESI8)}, {reg("rcx", w)}', f'x_btm(s,{k},{w},{ESI8[1]},x_signed({g("rcx", w)},{w}));', regs={'rsi': 'p', 'rcx': 'b'})
        form('mbits', f'{op}{w}_mi', f'{op} {mem(w, ESI8)}, 45', f'x_btm(s,{k},{w},{ESI8[1]},45%{w});', regs=P)
    form('mbits', f'bsf{w}_m', f'bsf {reg("rbx", w)}, {mem(w, ESI8)}', f'x_bitscan(s,0,{w},X_RBX,x_ld({ESI8[1]},{w}));', regs=P)
    form('mbits', f'bsr{w}_m', f'bsr {reg("rbx", w)}, {mem(w, ESI8)}', f'x_bitscan(s,1,{w},X_RBX,x_ld({ESI8[1]},{w}));', regs=P)
    form('mbits', f'popcnt{w}_m', f'popcnt {reg("rbx", w)}, {mem(w, ESI8)}', put('rbx', w, f'x_popcnt(s,{w},x_ld({ESI8[1]},{w}))'), regs=P)
    for cc in ('b', 'ne'):
        k = CC.index(cc)
        form('mbits', f'cmov{cc}{w}_m', f'cmov{cc} {reg("rbx", w)}, {mem(w, ESI8)}',
             f'{{uint64_t v=x_ld({ESI8[1]},{w});if(x_cc(s,{k},0))' + put('rbx', w, 'v') + '}', regs=P)
for cc in ('b', 'e', 'l', 'a'):
    form('mbits', f'set{cc}_m', f'set{cc} {mem(8, ESI8)}', f'x_st({ESI8[1]},8,x_cc(s,{CC.index(cc)},0));', regs=P)

# ---- exchanges and the lock forms: the lifter writes them as C11 atomics, which wasm runs only on an aligned
# operand (ESI a multiple of 4: kind a) ----
ESI0 = ea('[esi]', r32('rsi'), A)
for w in W32:
    for lock in ('', 'lock '):
        n = 'lock_' if lock else ''
        form('atomic', f'{n}xadd{w}_m', f'{lock}xadd {mem(w, ESI0)}, {reg("rcx", w)}',
             f'{{uint32_t a={ESI0[1]};uint64_t d=x_ld(a,{w}),t=x_add(s,{w},d,{g("rcx", w)},0);x_st(a,{w},t);' + put('rcx', w, 'd') + '}', regs=A)
        # (EAX's kind e: half the time it holds what is at ESI, so that the exchange happens)
        form('atomic', f'{n}cmpxchg{w}_m', f'{lock}cmpxchg {mem(w, ESI0)}, {reg("rcx", w)}',
             f'{{uint32_t a={ESI0[1]};uint64_t d=x_ld(a,{w});(void)x_sub(s,{w},{g("rax", w)},d,0);if(s->zf)x_st(a,{w},{g("rcx", w)});else ' + put('rax', w, 'd') + '}',
             regs={'rsi': 'a', 'rax': 'e'})
    form('atomic', f'xchg{w}_m', f'xchg {mem(w, ESI0)}, {reg("rcx", w)}',
         f'{{uint32_t a={ESI0[1]};uint64_t d=x_ld(a,{w});x_st(a,{w},{g("rcx", w)});' + put('rcx', w, 'd') + '}', regs=A)
    for op in ('add', 'sub', 'and', 'or', 'xor', 'adc', 'sbb'):
        if w != 32 and op not in ('add', 'sub'):
            continue
        form('atomic', f'lock_{op}{w}_m', f'lock {op} {mem(w, ESI0)}, {reg("rcx", w)}', rmw(w, ESI0, ALU[op].format(w=w, a='v', b=g('rcx', w))), regs=A)
for op, e in (('inc', 'x_inc(s,32,v)'), ('dec', 'x_dec(s,32,v)'), ('neg', 'x_neg(s,32,v)'), ('not', '~v')):
    form('atomic', f'lock_{op}32_m', f'lock {op} {mem(32, ESI0)}', rmw(32, ESI0, e), regs=A)
form('atomic', 'lock_add32_mi', f'lock add {mem(32, ESI0)}, -5', rmw(32, ESI0, ALU['add'].format(w=32, a='v', b='(uint64_t)-5ll')), regs=A)
for op, k in BITS.items():
    if op != 'bt':
        form('atomic', f'lock_{op}32_m', f'lock {op} {mem(32, ESI0)}, ecx', f'x_btm(s,{k},32,{ESI0[1]},x_signed({r32("rcx")},32));', regs={'rsi': 'a', 'rcx': 'b'})
        form('atomic', f'lock_{op}32_mi', f'lock {op} {mem(32, ESI0)}, 13', f'x_btm(s,{k},32,{ESI0[1]},13);', regs=A)
# the same on an operand at any byte (ESI's kind p): the CPU does them; known32.txt says what wasm does
for w in (16, 32):
    form('atomic', f'xchg{w}_mu', f'xchg {mem(w, ESI0)}, {reg("rcx", w)}',
         f'{{uint32_t a={ESI0[1]};uint64_t d=x_ld(a,{w});x_st(a,{w},{g("rcx", w)});' + put('rcx', w, 'd') + '}', regs=P)
form('atomic', 'xadd32_mu', f'xadd {mem(32, ESI0)}, ecx',
     f'{{uint32_t a={ESI0[1]};uint64_t d=x_ld(a,32),t=x_add(s,32,d,{r32("rcx")},0);x_st(a,32,t);' + put('rcx', 32, 'd') + '}', regs=P)
form('atomic', 'cmpxchg32_mu', f'cmpxchg {mem(32, ESI0)}, ecx',
     f'{{uint32_t a={ESI0[1]};uint64_t d=x_ld(a,32);(void)x_sub(s,32,{r32("rax")},d,0);if(s->zf)x_st(a,32,{r32("rcx")});else ' + put('rax', 32, 'd') + '}',
     regs={'rsi': 'p', 'rax': 'e'})
form('atomic', 'lock_add32_mu', f'lock add {mem(32, ESI0)}, ecx', rmw(32, ESI0, ALU['add'].format(w=32, a='v', b=r32('rcx'))), regs=P)
form('atomic', 'lock_bts32_mu', f'lock bts {mem(32, ESI0)}, ecx', f'x_btm(s,0,32,{ESI0[1]},x_signed({r32("rcx")},32));', regs={'rsi': 'p', 'rcx': 'b'})

# ---- the stack: what is pushed is compared (the window's stack part). [ESP] holds the return address; below it the
# CPU's run32 left the test function's address ----
SP = r32('rsp')
for name, text, spec, regs in (
    ('push_m32', ['push dword ptr [esi+4]', 'pop ebx'], f'x_push(s,32,x_ld((uint32_t)({r32("rsi")}+4),32));' + put('rbx', 32, 'x_pop(s,32)'), P),
    ('push_m16', ['push word ptr [esi+4]', 'pop bx'], f'x_push(s,16,x_ld((uint32_t)({r32("rsi")}+4),16));' + put('rbx', 16, 'x_pop(s,16)'), P),
    ('pop_m32', ['push ecx', 'pop dword ptr [esi+4]'], f'x_push(s,32,{r32("rcx")});x_st((uint32_t)({r32("rsi")}+4),32,x_pop(s,32));', P),
    ('pop_m16', ['push cx', 'pop word ptr [esi+2]'], f'x_push(s,16,{g("rcx", 16)});x_st((uint32_t)({r32("rsi")}+2),16,x_pop(s,16));', P),
    # POP's address is taken after ESP went up
    ('pop_m_esp', ['sub esp, 8', 'push esi', 'pop dword ptr [esp+4]', 'pop ebx', 'add esp, 4'],
     put('rsp', 32, f'x_sub(s,32,{SP},8,0)') + f'x_push(s,32,{r32("rsi")});' + f'{{uint64_t v=x_pop(s,32);x_st((uint32_t)({SP}+4),32,v);}}'
     + put('rbx', 32, 'x_pop(s,32)') + put('rsp', 32, f'x_add(s,32,{SP},4,0)'), None),
    ('push_esp', ['push esp', 'pop ebx'], f'x_push(s,32,{SP});' + put('rbx', 32, 'x_pop(s,32)'), None),
    ('push_imm8', ['push -5', 'pop ebx'], 'x_push(s,32,0xfffffffbu);' + put('rbx', 32, 'x_pop(s,32)'), None),
    ('push_imm32', ['push 0x12345678', 'pop ebx'], 'x_push(s,32,0x12345678u);' + put('rbx', 32, 'x_pop(s,32)'), None),
    # (clang's Intel syntax makes `push word ptr <n>` a push of 4 bytes: the AT&T one has the operand-size prefix)
    ('push_imm16', ['.att_syntax', 'pushw $0x1234', '.intel_syntax noprefix', 'pop bx'], 'x_push(s,16,0x1234u);' + put('rbx', 16, 'x_pop(s,16)'), None),
    ('pushfd_m', ['pushfd', 'pop dword ptr [esi]'], f'x_push(s,32,{EFLAGS});x_st({r32("rsi")},32,x_pop(s,32));', P),
    ('pushad', ['pushad', 'mov ebx, dword ptr [esp+12]', 'add esp, 32'],
     'x_pushad(s);' + put('rbx', 32, f'x_ld((uint32_t)({SP}+12),32)') + put('rsp', 32, f'x_add(s,32,{SP},32,0)'), None),
    ('popad', ['sub esp, 32', 'popad'], put('rsp', 32, f'x_sub(s,32,{SP},32,0)') + 'x_popad(s);', None),
    ('pushad_popad', ['pushad', 'mov dword ptr [esp+28], ecx', 'mov dword ptr [esp+12], 0', 'popad'],
     f'x_pushad(s);x_st((uint32_t)({SP}+28),32,{r32("rcx")});x_st((uint32_t)({SP}+12),32,0);x_popad(s);', None),
    # a frame made and left: LEAVE gives ESP and EBP back
    ('leave', ['push ebp', 'mov ebp, esp', 'sub esp, 12', 'mov dword ptr [ebp-8], ecx', 'mov esi, ebp', 'leave'],
     f'x_push(s,32,{r32("rbp")});' + put('rbp', 32, SP) + put('rsp', 32, f'x_sub(s,32,{SP},12,0)')
     + f'x_st((uint32_t)({r32("rbp")}-8),32,{r32("rcx")});' + put('rsi', 32, r32('rbp')) + 'x_leave(s);', None),
    ('enter0', ['enter 12, 0', 'mov dword ptr [ebp-4], ecx', 'mov esi, ebp', 'mov edi, esp', 'leave'],
     f'x_enter(s,12,0);x_st((uint32_t)({r32("rbp")}-4),32,{r32("rcx")});' + put('rsi', 32, r32('rbp')) + put('rdi', 32, SP) + 'x_leave(s);', None),
    ('enter1', ['enter 8, 1', 'mov esi, ebp', 'mov edi, esp', 'leave'], 'x_enter(s,8,1);' + put('rsi', 32, r32('rbp')) + put('rdi', 32, SP) + 'x_leave(s);', None),
    # (a level above 1 copies frame pointers from below EBP: EBP points into the data)
    ('enter3', ['enter 16, 3', 'mov esi, ebp', 'mov edi, esp', 'leave'], 'x_enter(s,16,3);' + put('rsi', 32, r32('rbp')) + put('rdi', 32, SP) + 'x_leave(s);', {'rbp': 'a'}),
    ('enter2_0', ['enter 0, 2', 'mov esi, ebp', 'mov edi, esp', 'leave'], 'x_enter(s,0,2);' + put('rsi', 32, r32('rbp')) + put('rdi', 32, SP) + 'x_leave(s);', {'rbp': 'p'}),
):
    form('mstack', name, text, spec, regs=regs)
# a call to a label of the function, and its return (gen32.py glue puts a label's address where the spec has @label)
form('mstack', 'call_ret', ['call t_call_ret_c', 't_call_ret_r: jmp t_call_ret_e', 't_call_ret_c: mov ebx, dword ptr [esp]', 'ret', 't_call_ret_e:'],
     'x_push(s,32,@t_call_ret_r);' + put('rbx', 32, f'x_ld({SP},32)') + '(void)x_pop(s,32);')
form('mstack', 'call_ret_imm', ['push ecx', 'push esi', 'call t_call_ret_imm_c', 't_call_ret_imm_r: jmp t_call_ret_imm_e',
                                't_call_ret_imm_c: mov ebx, dword ptr [esp+4]', 'ret 8', 't_call_ret_imm_e:'],
     f'x_push(s,32,{r32("rcx")});x_push(s,32,{r32("rsi")});x_push(s,32,@t_call_ret_imm_r);' + put('rbx', 32, f'x_ld((uint32_t)({SP}+4),32)')
     + put('rsp', 32, f'{SP}+12'))

# ---- string instructions: ECX elements (kind n: 0 one time in eight), DF clear and set (cleared again before the
# end, as a program's code does), ESI and EDI into the data, which has a run of zeros and one of 0x5a ----
STR = {'movs': 0, 'stos': 1, 'lods': 2, 'cmps': 3, 'scas': 4}
for kind, k in STR.items():
    for w, suf in ((8, 'b'), (16, 'w'), (32, 'd')):
        reps = ['', 'rep '] if kind in ('movs', 'stos', 'lods') else ['', 'repe ', 'repne ']
        for rep_i, rep in enumerate(reps):
            for df in (0, 1):
                name = f'{rep.strip() + "_" if rep else ""}{kind}{suf}{"_std" if df else ""}'
                text = (['std'] if df else []) + [f'{rep}{kind}{suf}'] + (['cld'] if df else [])
                regs = {'rsi': 'p', 'rdi': 'p'}
                if rep:
                    regs['rcx'] = 'n'
                if kind == 'scas':
                    regs['rax'] = 'z'
                form('string', name, text, f'x_string(s,{k},{w},{rep_i},{df});', regs=regs)
# a copy onto itself: EDI a few bytes from ESI, up and down
for w, suf in ((8, 'b'), (16, 'w'), (32, 'd')):
    for df in (0, 1):
        form('string', f'rep_movs{suf}_overlap{"_std" if df else ""}', (['std'] if df else []) + [f'rep movs{suf}'] + (['cld'] if df else []),
             f'x_string(s,0,{w},1,{df});', regs={'rsi': 'p', 'rdi': 'o', 'rcx': 'n'})

GROUPS = []
for f in FORMS:
    if f[0] not in GROUPS:
        GROUPS.append(f[0])
assert len({f[1] for f in FORMS}) == len(FORMS), 'two forms with one name'


def asm(path):
    # the entry calls every test function: each is a call target, so a function of its own in both lifts
    out = ['# generated by tools/proofs/x86/gen32.py: the test functions', '.intel_syntax noprefix', '.text', '.globl _start', '_start:']
    out += [f' call t_{f[1]}' for f in FORMS] + [' ret']
    for group, name, lines, spec, tail in FORMS:
        out += [f'.globl t_{name}', f't_{name}:', ' cmp ebp, 0x80000000', ' sahf']
        for line in lines:   # (a form's own label, `t_<...>:`, is global: the map gives the spec its address)
            label, colon, rest = line.partition(':')
            if colon and label.startswith('t_') and ' ' not in label:
                out += [f'.globl {label}', f'{label}:'] + ([' ' + rest.strip()] if rest.strip() else [])
            else:
                out.append(' ' + line)
        if tail == 'flags':
            out += [' mov ebp, eax', ' lahf', ' seto al', ' ret']
        elif tail[0] == 'setcc':
            out += [f' set{CC[tail[1]]} al', ' ret']
        elif tail[0] == 'jcc':
            out += [f' j{CC[tail[1]]} 1f', ' mov ebp, 0x1111', ' ret', '1: mov ebp, 0x2222', ' ret']
        elif tail[0] == 'cmov':
            out += [f' cmov{CC[tail[1]]} {reg("rsi", tail[2])}, {reg("rdi", tail[2])}', ' ret']
        elif tail[0] == 'loop':
            out += [f' {tail[1]} 1f', ' mov ebp, 0x1111', ' ret', '1: mov ebp, 0x2222', ' ret']
    open(path, 'w').write('\n'.join(out) + '\n')


def le(text_bin, path, entry):
    """A DOS extender's program (as tests/dos.sh writes one): an MZ stub, the LE header, one object of code, readable,
    writable and executable, linked DOS_SHIFT below TEXT so that the lifter puts it at TEXT; no fixups (the code has no
    absolute address of its own: those it has are the data window's, which stays where it is)."""
    code = open(text_bin, 'rb').read()
    page = 0x1000
    pages = (len(code) + page - 1) // page
    stack = 0x1000
    header, obj_tab = 0x40, 0xB0
    page_tab = obj_tab + 24
    fix_pages = page_tab + 4 * pages
    fix_recs = fix_pages + 4 * (pages + 1)
    data = (header + fix_recs + 0x1FF) & ~0x1FF
    image = bytearray(data)
    image[:2] = b'MZ'
    struct.pack_into('<I', image, 0x3C, header)
    image[header:header + 4] = b'LE\0\0'
    struct.pack_into('<H', image, header + 8, 2)   # an 80386
    last = len(code) - (pages - 1) * page
    for offset, value in {0x14: pages, 0x18: 1, 0x1C: entry - TEXT, 0x20: 1, 0x24: pages * page + stack, 0x28: page, 0x2C: last,
                          0x40: obj_tab, 0x44: 1, 0x48: page_tab, 0x68: fix_pages, 0x6C: fix_recs, 0x80: data}.items():
        struct.pack_into('<I', image, header + offset, value)
    struct.pack_into('<6I', image, header + obj_tab, pages * page + stack, TEXT - DOS_SHIFT, 7, 1, pages, 0)
    for k in range(pages):
        n = k + 1
        image[header + page_tab + 4 * k:header + page_tab + 4 * k + 4] = bytes((n >> 16 & 0xFF, n >> 8 & 0xFF, n & 0xFF, 0))
    open(path, 'wb').write(bytes(image) + code)


def addresses(map_path):
    """lld-link's map: `0001:0000000b       t_a      000000002000100b     forms.obj`"""
    at = {}
    for line in open(map_path):
        p = line.split()
        if len(p) >= 3 and p[1].startswith(('t_', '_start')):
            at[p[1]] = int(p[2], 16)
    return at


def glue(map_path, path):
    at = addresses(map_path)
    out = ['// generated by tools/proofs/x86/gen32.py: each form\'s specification, and the C the lifter wrote for its bytes']
    out.append('#ifndef FORM_LIFTED')
    for group, name, lines, spec, tail in FORMS:
        if tail == 'flags':
            end = 'x32_after(s);'
        elif tail[0] == 'setcc':
            end = f'x32_after_setcc(s,{tail[1]});'
        elif tail[0] == 'jcc':
            end = f'{{uint8_t m;unsigned v=x_cc(s,{tail[1]},&m);x_set(s,X_RBP,32,v?0x2222:0x1111);if(s->undef&m)s->any[X_RBP]=0xffffffff;s->r[X_RSP]+=4;}}'
        elif tail[0] == 'loop':
            # LOOP: ECX := ECX - 1, then the jump if it is not 0 (and ZF is set, LOOPE; clear, LOOPNE). JECXZ: if ECX is 0
            taken = {'loop': 'e!=0', 'loope': 'e!=0&&s->zf', 'loopne': 'e!=0&&!s->zf', 'jecxz': 'e==0'}[tail[1]]
            dec = '' if tail[1] == 'jecxz' else 'e=(e-1)&0xffffffff;x_set(s,X_RCX,32,e);'
            end = f'{{uint64_t e={g("rcx", 32)};{dec}x_set(s,X_RBP,32,{taken}?0x2222:0x1111);s->r[X_RSP]+=4;}}'
        else:
            w = tail[2]
            end = f'{{uint8_t m;unsigned v=x_cc(s,{tail[1]},&m);x_set(s,X_RSI,{w},v?{g("rdi", w)}:{g("rsi", w)});if(s->undef&m)s->any[X_RSI]|=x_mask({w});s->r[X_RSP]+=4;}}'
        spec = re.sub(r'@(t_\w+)', lambda m: f'0x{at[m.group(1)]:x}u', spec)
        out.append(f'static void spec_{name}(X86*s){{x32_before(s);{spec}{end}}}')
    out.append('#endif')
    out.append('#ifdef FORM_TABLE')
    out.append('static const struct Form { const char *group, *name, *text; void (*lifted)(Cpu *); void (*spec)(X86 *); uint32_t at; const char *set; } forms[] = {')
    for group, name, lines, spec, tail in FORMS:
        text = '; '.join(lines) + ('' if tail == 'flags' else f'{tail[1]}' if tail[0] == 'loop' else f'; {tail[0]} {CC[tail[1]]}')
        a = at[f't_{name}']
        out.append(f'  {{"{group}","{name}","{text}",f_{a:x},spec_{name},0x{a:x}u,"{SET.get(name, "........")}"}},')
    out.append('};')
    out.append('#endif')
    # the lifted C alone, in the same order, and where each form is (wasm32.c: no specification there)
    out.append('#ifdef FORM_LIFTED')
    out.append('void ' + ','.join(f'f_{at["t_" + f[1]]:x}(Cpu *)' for f in FORMS) + ';')
    out.append('static void (*const lifted_forms[])(Cpu *) = {' + ','.join(f'f_{at["t_" + f[1]]:x}' for f in FORMS) + '};')
    out.append('static const uint32_t lifted_at[] = {' + ','.join(f'0x{at["t_" + f[1]]:x}u' for f in FORMS) + '};')
    out.append('#endif')
    open(path, 'w').write('\n'.join(out) + '\n')


if __name__ == '__main__':
    if sys.argv[1:2] == ['asm']:
        asm(sys.argv[2])
    elif sys.argv[1:2] == ['le'] and len(sys.argv) == 5:
        le(sys.argv[2], sys.argv[3], addresses(sys.argv[4])['_start'])
    elif sys.argv[1:2] == ['glue']:
        glue(sys.argv[2], sys.argv[3])
    elif sys.argv[1:2] == ['list']:
        for grp in GROUPS:
            print(grp, sum(1 for f in FORMS if f[0] == grp))
        print('total', len(FORMS))
    else:
        sys.exit(__doc__)
