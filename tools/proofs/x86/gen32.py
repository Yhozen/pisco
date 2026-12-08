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
hold there."""
import struct
import sys

sys.dont_write_bytecode = True   # (no __pycache__ beside gen.py)
from gen import CC, alu, g, put, reg, shift, shiftd, unary

BASE = 0x20000000          # the PE's image base: lld-link puts .text a page above it
TEXT = BASE + 0x1000       # where the code is, in both programs and on the CPU (native32.c maps it there)
DOS_SHIFT = 0x100000       # crates/lifter/src/dos.rs: an LE's objects go this far above their link address
W32 = (8, 16, 32)
FORMS = []   # (group, name, asm lines, spec statements, tail)


def form(group, name, asm, spec, tail='flags'):
    FORMS.append((group, name, asm if isinstance(asm, list) else [asm], spec, tail))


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
    ('push_pop32', ['push ecx', 'pop ebx'], put('rbx', 32, g('rcx', 32))),
    ('push_pop16', ['push cx', 'pop bx'], put('rbx', 16, g('rcx', 16))),
    ('pushfd', ['pushfd', 'pop ebx'], put('rbx', 32, EFLAGS)),
    # (the six arithmetic flags only: TF would trap, DF would reach the caller, AC check alignment)
    ('popfd', ['mov esi, ecx', 'and esi, 0x8d5', 'push esi', 'popfd'],
     put('rsi', 32, f'{g("rcx", 32)}&0x8d5') + '{uint64_t v=' + g('rsi', 32) + ';s->cf=v&1;s->pf=(v>>2)&1;s->af=(v>>4)&1;s->zf=(v>>6)&1;s->sf=(v>>7)&1;s->of=(v>>11)&1;s->undef=0;}'),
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
        out += [f'.globl t_{name}', f't_{name}:', ' cmp ebp, 0x80000000', ' sahf'] + [' ' + line for line in lines]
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
    absolute address)."""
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
        out.append(f'static void spec_{name}(X86*s){{x32_before(s);{spec}{end}}}')
    out.append('#ifdef FORM_TABLE')
    out.append('static const struct Form { const char *group, *name, *text; void (*lifted)(Cpu *); void (*spec)(X86 *); uint32_t at; } forms[] = {')
    for group, name, lines, spec, tail in FORMS:
        text = '; '.join(lines) + ('' if tail == 'flags' else f'{tail[1]}' if tail[0] == 'loop' else f'; {tail[0]} {CC[tail[1]]}')
        a = at[f't_{name}']
        out.append(f'  {{"{group}","{name}","{text}",f_{a:x},spec_{name},0x{a:x}u}},')
    out.append('};')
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
