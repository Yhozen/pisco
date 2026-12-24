#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Random 32-bit functions for seq32.c to run on the CPU in 32-bit mode and as the lifted C of a PE32 and an LE
(seq32.sh): seq.py's process for 32-bit code, with the x87 the games compute with. Built from gen32.py's integer forms
(their registers renamed, their memory operands put into run32.h's data by guards) and x87 code shaped like the
games' hot functions (docs/speed.md, fixtures/perf32): loads from a table of floats, doubles and integers, chains of
fmul, fadd, faddp, fsubrp and fxch, fstp and fistp stores, fcomp or fucomp with fnstsw ax and test ah, imm or sahf
before a jcc, fcomi, fcmov, _ftol and _ftol2, the control word set to truncate around a loop, ffree in place of pops.
Now and then integer code between a compare and its fnstsw (the lazy flags of a cmp must not reach the jcc after
sahf). Half of the loops start with a reader of the flags the last round left, summed into ACC each round: where a
loop that counts its rounds enters its function again (AGAIN_F), those flags come back once, and the sum shows them.

  seq32.py asm <seed> <count> <out.s> [cases]   the fixed cases (CASES, or a file of them), then <count> random
                                                functions, and <out.s>.meta for glue
  seq32.py glue <meta> <map> <out.h>            seq32.c's table (lld-link's map: where each function is)
  seq32.py show <seed> <count> <name>           one function's text, and what its end leaves undefined
  seq32.py index <name>                         where the function is in the table (seq32.c's PROOFS_SEQ_K)
  seq32.py min <lines file>                     seq32.sh min's delta debugging (SEQ_SH, SEQ_OUT, SEQ_ENV, SEQ_WASM)
  seq32.py check                                the pool's forms each through the analysis (a test of this file)

A function is a list of lines: a label, a jump, or a unit (one or more instructions joined by ' ; ', taken out
whole by min). It ends `mov dword ptr [EAX_AT], eax ; lahf ; seto al ; ret`: EAX in memory, the flags in AH and AL.

What keeps the comparison exact. One analysis (State, step, analyse) reads any function's lines: the generator keeps
a unit only when the analysis takes it, and min keeps a cut only when the whole function still passes it. It
follows, on every path to a fixed point:
- EFLAGS: each instruction defines some flags, leaves some undefined and keeps the rest (seq.py's table, with the
  32-bit forms' and the x87's); no reader reads an undefined flag. A call leaves them all undefined (the lifter's
  rule for a Windows program). The flags undefined at the end are not compared.
- the x87's condition codes: a compare defines C0, C2, C3 (C1 is not modelled by the lifted C, so it is undefined
  but after fxam), fcomi keeps them, every other x87 instruction leaves them undefined. AX after fnstsw holds the
  exception flags and C1, which the lifted C does not keep: in the same unit AX must be read only for its defined
  bits (test ah, I; sahf; and ah, I; and eax, M) and then cleaned (mov eax, imm; movzx eax, ah; and eax, M).
- the x87 stack: a register is read only when it holds a value and pushed only onto an empty one (the tag word is
  not modelled: no overflow, no underflow); the depth is the same on the ways into a label.
- the x87's values: for each register and each slot of scratch memory, bounds of its magnitude (nonzero |v| >= 2^lo,
  |v| <= 2^hi), whether it may be zero, its sign when known, and how many significant bits it has. A division only
  by a value that cannot be zero, a square root only of one that is not negative, every result within 2^-125 to
  2^126 at 24 bits and 2^-1000 to 2^1000 at 53: no NaN, no infinity, no denormal, no overflow past a float's or a
  double's range, on any path, from any of the states seq32.c makes (its tables' values are the bounds below).
  At 24 bits (Direct3D 9's control word, 0x07F) an operation whose result is rounded takes operands of at most 24
  significant bits: then the lifted C's double, rounded again to a float, is the one rounding the CPU makes
  (Figueroa, "When is double rounding innocuous?", 1995: +, -, *, / and sqrt of p-bit operands rounded to 2p+2 bits
  or more, then to p, round once; 53 >= 50). An operation whose exact result fits the precision is not rounded at
  all, and may take any operands. With the rounding control other than to nearest only such exact operations run
  (fist, fistp and frndint honour RC; fst m32 only of a value of 24 bits or fewer): rt/cpu.h's arithmetic rounds to
  nearest whatever RC says (known32.txt's class), and here it never has to round. Rounding down, no sum or
  difference that may be zero: an exact zero sum is -0 in that mode alone (seed 4's s_257: `fsub st(1), st(0)` of
  1 and 1 at 0x67F, -0 on the CPU, +0 lifted), the same class. So the classes known32.txt
  accepts for the x87 (RC ignored, double rounding at 24 bits, the exponent's range, NaN payloads, 80 and 64-bit
  values through a double) cannot occur, and every bit of every register is compared.
seq32.c checks on the CPU that no run leaves the model: the exception flags but PE stay clear (no invalid operation,
denormal, division by zero, overflow, underflow or stack fault), the stack's depth at the end is the analysis's."""
import heapq
import os
import random
import re
import sys
from collections import namedtuple
from functools import reduce

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True   # (no __pycache__ beside gen.py)
import gen32  # noqa: E402
from gen import CC  # noqa: E402
from seq import ALL, CCF  # noqa: E402

# ---- the memory (seq32.c's window, 8 KiB at WIN; run32.h's layout below 0x1000, and the x87's tables above) ----
WIN = 0x100000
ESP_IN = WIN + 0x300
DATA_LO, DATA_SPAN = WIN + 0x600, 0x800          # what the integer forms' addresses point into (as native32.c's)
XD = WIN + 0x1000                                 # the x87's tables: seq32.c writes them for each state
F_NZ, F_Z, D24, D53, I32, I16, CWS = XD, XD + 0x30, XD + 0x40, XD + 0x80, XD + 0xc0, XD + 0xe0, XD + 0xf0
SCR, NSCR = XD + 0x100, 16                        # scratch: 16 slots of 16 bytes, stored before they are loaded
EAX_AT = XD + 0x200                               # where the end puts EAX
ACC = XD + 0x210                                  # 8 dwords: sums of the flags loops read at their top, each round
CW_LIST = [0x27f, 0x07f, 0xe7f, 0xc7f, 0x67f, 0x47f, 0xa7f, 0x87f]   # CWS: 53 and 24 bits, each RC (seq32.c's)

# an x87 value: nonzero |v| >= 2^lo, |v| <= 2^hi, z: it may be zero, bits: significant bits at most, sign: '+' not
# negative nonzero, '-' not positive nonzero, '?' either
Val = namedtuple('Val', 'lo hi z bits sign')
ONE, ZERO = Val(0, 0, False, 1, '+'), Val(0, 0, True, 1, '+')
# the tables (seq32.c make_xd): floats with |v| in [2^-6, 2^6) (the second four zero a third of the time), doubles of
# 24 and of 53 bits, integers of 32 bits within 2^20 and of 16 bits within 2^14, none zero
DATA = [(F_NZ, 12, 4, 'f32', Val(-6, 6, False, 24, '?')), (F_Z, 4, 4, 'f32', Val(-6, 6, True, 24, '?')),
        (D24, 8, 8, 'f64', Val(-6, 6, False, 24, '?')), (D53, 8, 8, 'f64', Val(-6, 6, False, 53, '?')),
        (I32, 8, 4, 'i32', Val(0, 20, False, 21, '?')), (I16, 8, 2, 'i16', Val(0, 14, False, 15, '?'))]
SIZE_OF = {'f32': 'dword', 'f64': 'qword', 'f80': 'tbyte', 'i16': 'word', 'i32': 'dword', 'i64': 'qword', 'cw': 'word'}
LIMIT = {24: (-125, 126), 53: (-1000, 1000)}      # the results' exponents (a float's and a double's normal range)
CCS = frozenset('0123')                           # C0..C3 (C1 '1')
CCBIT = {'0': 0x100, '1': 0x200, '2': 0x400, '3': 0x4000}


def prec(cw):
    return 24 if (cw >> 8) & 3 == 0 else 53


def init_val(cw):
    """what seq32.c puts in ST(0) .. ST(depth-1) at the start: a float, or a double at 53 bits"""
    return Val(-6, 6, False, prec(cw), '?')


def vjoin(a, b):
    return Val(min(a.lo, b.lo), max(a.hi, b.hi), a.z or b.z, max(a.bits, b.bits), a.sign if a.sign == b.sign else '?')


# ---- registers ----
NAME = {}   # name -> (family, width; 'h' for AH .. DH)
for f, n8, n16, h in (('eax', 'al', 'ax', 'ah'), ('ecx', 'cl', 'cx', 'ch'), ('edx', 'dl', 'dx', 'dh'), ('ebx', 'bl', 'bx', 'bh')):
    NAME.update({n8: (f, 8), n16: (f, 16), f: (f, 32), h: (f, 'h')})
for f, n16 in (('esp', 'sp'), ('ebp', 'bp'), ('esi', 'si'), ('edi', 'di')):
    NAME.update({n16: (f, 16), f: (f, 32)})
BYNAME = {v: k for k, v in NAME.items()}
FAMS = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi']
FREE = ['eax', 'ecx', 'edx', 'ebx', 'ebp', 'esi', 'edi']
LEGACY = ('eax', 'ecx', 'edx', 'ebx')
COUNTERS = ['ebx', 'ebp', 'esi', 'edi', 'ecx', 'edx']
REG_RE = re.compile(r'(?<![\w.])(' + '|'.join(sorted(NAME, key=len, reverse=True)) + r')(?![\w(])')


def rname(fam, w):
    return BYNAME[(fam, w)]


def regs_in(text):
    return {NAME[t][0] for t in REG_RE.findall(text)}


# ---- one instruction ----
PREFIX = ('lock', 'rep', 'repe', 'repne', 'repz', 'repnz')
HELPERS = ('s32_ftol2', 's32_ftol')


def parse(ins):
    """(prefix, mnemonic, operands) of one instruction; a label before it (`x: ins`) left out"""
    ins = ins.strip()
    m = re.match(r'^[.\w]+:\s*', ins)
    if m and not ins.startswith(('st(',)):
        ins = ins[m.end():]
    if not ins:
        return None, '', []
    p = ins.split(None, 1)
    pre = None
    if p[0] in PREFIX:
        pre, p = p[0], p[1].split(None, 1)
    ops = [o.strip() for o in p[1].split(',')] if len(p) > 1 else []
    return pre, p[0], ops


def width(op):
    if op in NAME:
        w = NAME[op][1]
        return 8 if w == 'h' else w
    m = re.match(r'(byte|word|dword|qword|tbyte) ptr', op)
    return {'byte': 8, 'word': 16, 'dword': 32, 'qword': 64, 'tbyte': 80}[m.group(1)] if m else None


def num(t):
    return int(t, 0)


STRING = {'movs': ('esi', 'edi'), 'cmps': ('esi', 'edi'), 'stos': ('edi', 'eax'), 'lods': ('esi', 'eax'), 'scas': ('edi', 'eax')}
IMPL = {'mul': ('eax', 'edx'), 'div': ('eax', 'edx'), 'idiv': ('eax', 'edx'), 'cdq': ('eax', 'edx'), 'cwd': ('eax', 'edx'),
        'cbw': ('eax',), 'cwde': ('eax',), 'lahf': ('eax',), 'sahf': ('eax',), 'xlatb': ('eax', 'ebx'), 'cmpxchg': ('eax',),
        'enter': ('ebp',), 'leave': ('ebp',), 'pushad': tuple(FREE), 'popad': tuple(FREE)}


def implicit(pre, m, ops):
    """the registers an instruction names without naming them (ESP aside)"""
    s = set(IMPL.get(m, ()))
    if m == 'imul' and len(ops) == 1:
        s |= {'eax', 'edx'}
    if m[:4] in STRING and len(m) == 5 and m[4] in 'bwd':
        s |= set(STRING[m[:4]])
        if pre and pre.startswith('rep'):
            s.add('ecx')
    if m == 'call' and ops and ops[0] == 's32_ftol2':
        s |= {'eax', 'ecx', 'edx'}
    if m == 'call' and ops and ops[0] == 's32_ftol':
        s |= {'eax', 'edx'}   # (its frame's EBP put back)
    if m == 'fnstsw' and ops == ['ax']:
        s.add('eax')
    return s


def written(pre, m, ops):
    """the registers an instruction may write (more than it does: a register operand first, both of an exchange)"""
    s = implicit(pre, m, ops) | {'esp'}
    if ops and ops[0] in NAME:
        s.add(NAME[ops[0]][0])
    if m in ('xchg', 'xadd', 'cmpxchg') and len(ops) > 1 and ops[1] in NAME:
        s.add(NAME[ops[1]][0])
    if m in ('call', 'ret', 'jmp', 'pushad', 'popad'):
        s |= set(FAMS)
    return s


def clobbers(line):
    """the registers a unit leaves changed (ESP aside, which every form puts back): those it writes, but EBP that a
    frame's `leave` puts back; a helper's EAX, ECX and EDX"""
    s = set()
    for ins in line.split(' ; '):
        pre, m, ops = parse(ins)
        if not m or m in ('cmp', 'test', 'bt', 'ret', 'jmp', 'push', 'sahf') or (m == 'call' and ops and ops[0] not in HELPERS):
            continue
        s |= implicit(pre, m, ops)
        if ops and ops[0] in NAME:
            s.add(NAME[ops[0]][0])
        if m in ('xchg', 'xadd', 'cmpxchg') and len(ops) > 1 and ops[1] in NAME:
            s.add(NAME[ops[1]][0])
    if 'leave' in line:
        s.discard('ebp')
    return s - {'esp'}


# ---- EFLAGS: (reads, defines, undefined) of an instruction (seq.py effect, with the 32-bit forms') ----
NOFLAGS = {'mov', 'movzx', 'movsx', 'lea', 'xchg', 'bswap', 'not', 'cbw', 'cwde', 'cwd', 'cdq', 'nop', 'push', 'pop', 'pushad',
           'popad', 'enter', 'leave', 'ret', 'xlatb', 'std', 'cld', 'wait', 'jmp', 'call'}
FCMOV = {'b': 'C', 'e': 'Z', 'be': 'CZ', 'u': 'P', 'nb': 'C', 'ne': 'Z', 'nbe': 'CZ', 'nu': 'P'}


def effect(pre, m, ops):
    e = frozenset()
    if m == 'call':
        # the flags a call leaves are undefined: the lifter's rule for a Windows program (crates/lifter flags_live_at:
        # no compiler reads them; a DOS program's are the callee's)
        return e, e, ALL
    if m.startswith('f'):
        if m in ('fcomi', 'fcomip', 'fucomi', 'fucomip'):
            return e, ALL, e
        if m.startswith('fcmov'):
            return frozenset(FCMOV[m[5:]]), e, e
        return e, e, e
    if m.startswith('set') and m[3:] in CCF:
        return frozenset(CCF[m[3:]]), e, e
    if m.startswith('cmov') and m[4:] in CCF:
        return frozenset(CCF[m[4:]]), e, e
    if m.startswith('j') and m[1:] in CCF:
        return frozenset(CCF[m[1:]]), e, e
    if m[:4] in STRING and len(m) == 5:
        if m[:4] in ('cmps', 'scas'):
            # (repeated: none when ECX is 0, else all; defined after when defined before)
            return (e, e, e) if pre in ('repe', 'repne', 'repz', 'repnz') else (e, ALL, e)
        return e, e, e
    if m in NOFLAGS:
        return e, e, e
    if m in ('add', 'sub', 'cmp', 'neg', 'xadd', 'cmpxchg'):
        return e, ALL, e
    if m in ('adc', 'sbb'):
        return frozenset('C'), ALL, e
    if m in ('and', 'or', 'xor', 'test'):
        return e, frozenset('CPZSO'), frozenset('A')
    if m in ('inc', 'dec'):
        return e, frozenset('PAZSO'), e
    if m in ('shl', 'sal', 'shr', 'sar', 'rol', 'ror'):
        w = width(ops[0])
        rot = m in ('rol', 'ror')
        if ops[1] == 'cl':
            u = {'O'} | (set() if rot else {'A'}) | ({'C'} if w in (8, 16) and not rot else set())
            return e, e, frozenset(u)
        n = num(ops[1]) & 31
        if n == 0:
            return e, e, e
        if rot:
            return e, frozenset('CO' if n == 1 else 'C'), frozenset('' if n == 1 else 'O')
        d, u = set('CPZS'), {'A'}
        (d if n == 1 else u).add('O')
        if w in (8, 16) and n >= w:
            d.discard('C')
            u.add('C')
        return e, frozenset(d), frozenset(u)
    if m in ('rcl', 'rcr'):
        # (through CF: read when the count is not 0, defined after; OF for a count of 1)
        if ops[1] == 'cl':
            return frozenset('C'), frozenset('C'), frozenset('O')
        n = num(ops[1]) & 31
        if n == 0:
            return e, e, e
        return frozenset('C'), frozenset('CO' if n == 1 else 'C'), frozenset('' if n == 1 else 'O')
    if m in ('shld', 'shrd'):
        w = width(ops[0])
        if ops[2] == 'cl':
            return e, e, frozenset('OA')
        n = num(ops[2]) & 31
        if n == 0:
            return e, e, e
        return e, frozenset('CPZSO' if n == 1 else 'CPZS'), frozenset('A' if n == 1 else 'AO')
    if m in ('mul', 'imul'):
        return e, frozenset('CO'), frozenset('PAZS')
    if m in ('div', 'idiv'):
        return e, e, ALL
    if m in ('bsf', 'bsr'):
        return e, frozenset('Z'), frozenset('CPASO')
    if m == 'popcnt':
        return e, ALL, e
    if m in ('bt', 'bts', 'btr', 'btc'):
        return e, frozenset('C'), frozenset('PASO')
    if m in ('clc', 'stc'):
        return e, frozenset('C'), e
    if m == 'cmc':
        return frozenset('C'), frozenset('C'), e
    if m == 'sahf':
        return e, frozenset('CPAZS'), e
    if m == 'lahf':
        return frozenset('CPAZS'), e, e
    if m in ('pushfd', 'pushf'):
        return ALL, e, e
    if m in ('popfd', 'popf'):
        return e, ALL, e
    raise ValueError(f'seq32.py: no flags known for {m} {ops}')


# ---- the state the analysis follows ----
class Bad(Exception):
    pass


def bad(why):
    raise Bad(why)


class State:
    """flags: EFLAGS undefined; cw: the control word; st: ST(0) .. as Vals; cc: C0..C3 undefined; scr: scratch slot ->
    (kind, Val or a control word)"""
    __slots__ = ('flags', 'cw', 'st', 'cc', 'scr')

    def __init__(self, flags, cw, st, cc, scr):
        self.flags, self.cw, self.st, self.cc, self.scr = flags, cw, st, cc, scr

    def copy(self):
        return State(self.flags, self.cw, list(self.st), self.cc, dict(self.scr))

    def key(self):
        return (self.flags, self.cw, tuple(self.st), self.cc, tuple(sorted(self.scr.items())))


def join(a, b):
    if a.cw != b.cw:
        bad('two control words meet')
    if len(a.st) != len(b.st):
        bad('two depths of the x87 stack meet')
    scr = {}
    for k in a.scr.keys() & b.scr.keys():
        (ka, va), (kb, vb) = a.scr[k], b.scr[k]
        if ka == kb and ka == 'cw':
            if va == vb:
                scr[k] = (ka, va)
        elif ka == kb and ka not in ('raw',):
            scr[k] = (ka, vjoin(va, vb))
    return State(a.flags | b.flags, a.cw, [vjoin(x, y) for x, y in zip(a.st, b.st)], a.cc | b.cc, scr)


class Unit:
    """what one unit knows of itself: registers holding a constant or masked to 0..m, memory by its operand's text
    (a frame on the stack), the bits of EAX and of such memory that fnstsw left undefined"""
    def __init__(self):
        self.const, self.mask, self.mem, self.taint, self.mtaint = {}, {}, {}, 0, {}


def sw_undef(cc):
    return 0x7f | sum(CCBIT[c] for c in cc)


def maddr(U, expr):
    """an operand's address: ('abs', a), ('range', base, n, scale) or ('key', text)"""
    e = expr.replace(' ', '')
    if re.fullmatch(r'0x[0-9a-f]+|\d+', e):
        return ('abs', num(e))
    m = re.fullmatch(r'([a-z]+)\*([1248])\+(0x[0-9a-f]+|\d+)', e)
    if m and m.group(1) in NAME:
        f, sc, base = NAME[m.group(1)][0], int(m.group(2)), num(m.group(3))
        if f in U.const:
            return ('abs', base + sc * U.const[f])
        if f in U.mask:
            return ('range', base, U.mask[f] + 1, sc)
        return ('key', e)
    m = re.fullmatch(r'([a-z]+)(([+-])(0x[0-9a-f]+|\d+))?', e)
    if m and m.group(1) in NAME and NAME[m.group(1)][0] in U.const:
        d = num(m.group(4)) if m.group(2) else 0
        return ('abs', (U.const[NAME[m.group(1)][0]] + (-d if m.group(3) == '-' else d)) & 0xffffffff)
    return ('key', e)


def mem_of(op):
    m = re.fullmatch(r'(byte|word|dword|qword|tbyte) ptr \[(.+)\]', op)
    return (m.group(1), m.group(2)) if m else None


def at_abs(S, kind, a):
    for base, n, sz, k, v in DATA:
        if base <= a < base + n * sz:
            if (a - base) % sz or k != kind:
                bad(f'a load of {kind} from {a:#x}')
            return v
    if CWS <= a < CWS + 16:
        if kind != 'cw' or (a - CWS) % 2:
            bad(f'a load of {kind} from {a:#x}')
        return CW_LIST[(a - CWS) // 2]
    if SCR <= a < SCR + 16 * NSCR and not (a - SCR) % 16:
        s = S.scr.get((a - SCR) // 16)
        if not s or s[0] != kind:
            bad(f'a load of {kind} from scratch slot {(a - SCR) // 16}, which holds {s}')
        return s[1]
    bad(f'a load of {kind} from {a:#x}')


def mload(S, U, kind, expr):
    a = maddr(U, expr)
    if a[0] == 'abs':
        return at_abs(S, kind, a[1])
    if a[0] == 'range':
        return reduce(vjoin, [at_abs(S, kind, a[1] + a[3] * i) for i in range(a[2])])
    s = U.mem.get(a[1])
    if not s or s[0] != kind:
        bad(f'a load of {kind} from [{expr}], unknown')
    return s[1]


def mstore(S, U, kind, expr, v):
    a = maddr(U, expr)
    if a[0] == 'abs' and SCR <= a[1] < SCR + 16 * NSCR and not (a[1] - SCR) % 16:
        S.scr[(a[1] - SCR) // 16] = (kind, v)
    elif a[0] == 'key':
        U.mem[a[1]] = (kind, v)
    else:
        bad(f'a store to [{expr}]')


def int_store(S, U, op, ins_text, value=None):
    """an integer instruction writes memory: scratch and frames by what they then hold"""
    mo = mem_of(op)
    if not mo:
        return
    a = maddr(U, mo[1])
    w = width(op)
    if a[0] == 'abs':
        if XD <= a[1] < XD + 0x100:
            bad('the x87 tables written')
        if SCR <= a[1] < SCR + 16 * NSCR:
            k = (a[1] - SCR) // 16
            if (a[1] - SCR) % 16:
                S.scr.pop(k, None)
            elif value is not None:
                S.scr[k] = value
            else:
                S.scr.pop(k, None)
    elif a[0] == 'key':
        if value is not None:
            U.mem[a[1]] = value
        else:
            U.mem.pop(a[1], None)
    if a[0] == 'range':
        bad('an indexed integer store')


def smul(a, b):
    return '?' if '?' in (a, b) else '+' if a == b else '-'


def sadd(op, d, s):
    if op == 'subr':
        d, s, op = s, d, 'sub'
    if op == 'add':
        return d if d == s else '?'
    return '+' if (d, s) == ('+', '-') else '-' if (d, s) == ('-', '+') else '?'


def arith(S, op, d, s):
    """ST(d) := d op s (Intel's order: sub d - s, subr s - d, div d / s, divr s / d), as the analysis bounds it"""
    p, rc = prec(S.cw), (S.cw >> 10) & 3
    if op in ('div', 'divr'):
        n, q = (d, s) if op == 'div' else (s, d)
        if q.z:
            bad('a division by a value that may be zero')
        r, exact = Val(n.lo - q.hi, n.hi - q.lo, n.z, p, smul(n.sign, q.sign)), None
    elif op == 'mul':
        r, exact = Val(d.lo + s.lo, d.hi + s.hi, d.z or s.z, p, smul(d.sign, s.sign)), d.bits + s.bits
    else:
        g = min(d.lo - d.bits + 1, s.lo - s.bits + 1)
        hi = max(d.hi, s.hi) + 1
        r, exact = Val(g, hi, True, p, sadd(op, d.sign, s.sign)), hi - g + 1
    rounded = exact is None or exact > p
    if rounded and rc:
        bad('a rounded result with RC not to nearest')
    if rc == 1 and op not in ('mul', 'div', 'divr') and r.z:
        # (an exact sum of zero is -0 when rounding down, +0 in the other modes: the lifted C's, to nearest, +0)
        bad('a sum that may be 0 with RC down')
    if rounded and p == 24 and (d.bits > 24 or s.bits > 24) and (exact is None or exact > 53):
        # (rounded once to 24 bits on both sides when the double holds the exact result; else two roundings, the
        # second of a result already rounded, are one only for operands of 24 bits)
        bad('a rounded result at 24 bits of an operand of more')
    if not rounded:
        r = r._replace(bits=exact)
    lo, hi = LIMIT[p]
    if r.hi > hi or r.lo < lo:
        bad(f'a result past 2^{lo} .. 2^{hi}')
    return r


ARITH = {'add', 'sub', 'subr', 'mul', 'div', 'divr'}
COMPARE = {'fcom', 'fcomp', 'fcompp', 'fucom', 'fucomp', 'fucompp', 'ficom', 'ficomp', 'ftst'}


def sti(op):
    if op == 'st':
        return 0
    m = re.fullmatch(r'st\((\d)\)', op)
    return int(m.group(1)) if m else None


def x87(S, U, m, ops):
    st = S.st
    p, rc = prec(S.cw), (S.cw >> 10) & 3

    def get(i):
        if i >= len(st):
            bad(f'{m} reads ST({i}), empty')
        return st[i]

    def put(i, v):
        if i >= len(st):
            bad(f'{m} writes ST({i}), empty')
        st[i] = v

    def push(v):
        if len(st) >= 8:
            bad(f'{m} pushes onto a full stack')
        st.insert(0, v)

    def pop():
        if not st:
            bad(f'{m} pops an empty stack')
        st.pop(0)

    cc = CCS
    if m in ('fld', 'fild'):
        if sti(ops[0]) is not None:
            push(get(sti(ops[0])))
        else:
            size, expr = mem_of(ops[0])
            kind = {('fld', 'dword'): 'f32', ('fld', 'qword'): 'f64', ('fld', 'tbyte'): 'f80', ('fild', 'word'): 'i16',
                    ('fild', 'dword'): 'i32', ('fild', 'qword'): 'i64'}[(m, size)]
            v = mload(S, U, kind, expr)
            if kind == 'i64' and v.bits > 53:
                bad('fild m64 of more than 53 bits (known32.txt)')
            push(v)
    elif m in ('fld1', 'fldz'):
        push(ONE if m == 'fld1' else ZERO)
    elif m in ('fst', 'fstp'):
        if sti(ops[0]) is not None:
            put(sti(ops[0]), get(0))
        else:
            size, expr = mem_of(ops[0])
            v = get(0)
            kind = {'dword': 'f32', 'qword': 'f64', 'tbyte': 'f80'}[size]
            if kind == 'f32':
                if v.bits > 24 and rc:
                    bad('fst m32 rounded with RC not to nearest')
                if v.lo < -125 or v.hi > 126:
                    bad('fst m32 past a float\'s normal range')
                v = v._replace(bits=min(v.bits, 24))
            mstore(S, U, kind, expr, v)
        if m == 'fstp':
            pop()
    elif m in ('fist', 'fistp', 'fisttp'):
        size, expr = mem_of(ops[0])
        w = {'word': 16, 'dword': 32, 'qword': 64}[size]
        v = get(0)
        if v.hi > w - 2:
            bad(f'{m} m{w} of a value that may be past 2^{w - 2}')
        hi = max(v.hi, 0)
        mstore(S, U, {16: 'i16', 32: 'i32', 64: 'i64'}[w], expr, Val(0, hi, True, hi + 1, v.sign if v.hi < w - 1 else '?'))
        if m != 'fist':
            pop()
    elif m.lstrip('f').lstrip('i').rstrip('p') in ARITH and m not in ('fild',):
        op = m[1:]
        intm = op.startswith('i')
        op = op[1:] if intm else op
        popf = op.endswith('p') and op[:-1] in ARITH
        op = op[:-1] if popf else op
        if len(ops) == 1:
            size, expr = mem_of(ops[0])
            kind = ({'word': 'i16', 'dword': 'i32'} if intm else {'dword': 'f32', 'qword': 'f64'})[size]
            put(0, arith(S, op, get(0), mload(S, U, kind, expr)))
        else:
            d, s = (sti(ops[0]), sti(ops[1])) if ops else (1, 0)
            put(d, arith(S, op, get(d), get(s)))
            if popf:
                pop()
    elif m == 'fchs':
        v = get(0)
        put(0, v._replace(sign={'+': '-', '-': '+', '?': '?'}[v.sign]))
    elif m == 'fabs':
        put(0, get(0)._replace(sign='+'))
    elif m == 'fsqrt':
        v = get(0)
        if v.sign != '+':
            bad('fsqrt of a value that may be negative')
        if rc:
            bad('fsqrt with RC not to nearest')
        if p == 24 and v.bits > 24:
            bad('fsqrt at 24 bits of more')
        put(0, Val(v.lo // 2, (v.hi + 1) // 2, v.z, p, '+'))
    elif m == 'frndint':
        v = get(0)
        hi = max(v.hi, 0)
        put(0, Val(0, hi, True, min(v.bits, hi + 1), v.sign))
    elif m == 'fxch':
        i = sti(ops[-1]) if ops else 1
        a, b = get(0), get(i)
        put(0, b)
        put(i, a)
    elif m in COMPARE:
        cc = frozenset('1')
        if m == 'ftst':
            get(0)
        elif m in ('fcompp', 'fucompp') or not ops:
            get(0), get(1)
        elif sti(ops[-1]) is not None:
            get(0), get(sti(ops[-1]))
        else:
            size, expr = mem_of(ops[0])
            kind = ({'word': 'i16', 'dword': 'i32'} if m.startswith('fi') else {'dword': 'f32', 'qword': 'f64'})[size]
            get(0), mload(S, U, kind, expr)
        for _ in range(2 if m in ('fcompp', 'fucompp') else 1 if m in ('fcomp', 'fucomp', 'ficomp') else 0):
            pop()
    elif m == 'fxam':
        get(0)
        cc = frozenset()
    elif m in ('fcomi', 'fcomip', 'fucomi', 'fucomip'):
        get(0), get(sti(ops[-1]))
        if m.endswith('p'):
            pop()
        cc = S.cc | {'1'}
    elif m.startswith('fcmov'):
        i = sti(ops[-1])
        put(0, vjoin(get(0), get(i)))
    elif m == 'fnstsw':
        cc = S.cc
        if ops[0] == 'ax':
            U.taint = (U.taint & ~0xffff) | sw_undef(S.cc)
        else:
            a = maddr(U, mem_of(ops[0])[1])
            U.mtaint[a] = sw_undef(S.cc)
            if a[0] == 'abs' and SCR <= a[1] < SCR + 16 * NSCR:
                S.scr.pop((a[1] - SCR) // 16, None)
    elif m == 'fnstcw':
        mstore(S, U, 'cw', mem_of(ops[0])[1], S.cw)
    elif m == 'fldcw':
        v = mload(S, U, 'cw', mem_of(ops[0])[1])
        if v is None or (v & 0x3f) != 0x3f or (v >> 8) & 3 not in (0, 2) or v & ~0x0f7f:
            bad(f'fldcw of {v}')
        S.cw = v
    elif m == 'ffree':
        i = sti(ops[0])
        if i < len(st):
            if i != len(st) - 1:
                bad('ffree of a register above another that holds a value')
            st.pop()
    elif m == 'ffreep':
        pop()
    elif m in ('fincstp', 'fdecstp'):
        if st:
            bad(f'{m} with values on the stack')
    elif m == 'fwait':
        cc = S.cc
    else:
        bad(f'{m} is not modelled')
    S.cc = cc


def helper(S, name):
    """call s32_ftol2 (the C runtime's, rounded to nearest and corrected) or s32_ftol (Visual C++ 6's, RC set to
    truncate around fistp): ST(0) to EDX:EAX, popped"""
    if not S.st:
        bad(f'{name} of an empty stack')
    v = S.st[0]
    if name == 's32_ftol2':
        if (S.cw >> 10) & 3:
            bad('_ftol2 with RC not to nearest')
        if len(S.st) == 8:
            bad('_ftol2 of a full stack (its fld st(0))')
        if v.hi > 52:
            bad('_ftol2 of more than 2^52 (its fild of the integer)')
        if v.lo - v.bits + 1 < -125:
            bad('_ftol2 of a value whose fraction may be below a float\'s normals (its fst m32 of the fraction)')
    elif v.hi > 62:
        bad('_ftol of more than 2^62 (its fistp m64)')
    S.st.pop(0)
    S.cc = CCS


def step(S, U, ins):
    """one instruction of a unit"""
    pre, m, ops = parse(ins)
    if not m:
        return
    names = regs_in(','.join(ops)) | implicit(pre, m, ops)
    # AX after fnstsw: only its defined bits read, then cleaned
    t = U.taint
    if t and 'eax' in names:
        imm = num(ops[1]) if len(ops) == 2 and re.fullmatch(r'-?(0x[0-9a-f]+|\d+)', ops[1]) else None
        if m == 'test' and ops[0] == 'ah' and imm is not None:
            if (imm << 8) & t:
                bad('test ah of an undefined bit')
        elif m == 'sahf':
            if 0xd500 & t:
                bad('sahf of an undefined bit')
        elif m == 'and' and ops[0] == 'ah' and imm is not None:
            if (imm << 8) & t:
                bad('and ah keeps an undefined bit')
            U.taint &= ~0xff00
        elif m in ('cmp', 'xor', 'or', 'test') and ops[0] == 'ah' and imm is not None:
            if t & 0xff00:
                bad('AH read with undefined bits')
        elif m == 'and' and ops[0] == 'eax' and imm is not None:
            if imm & t:
                bad('and eax keeps an undefined bit')
            U.taint = 0
        elif m == 'movzx' and ops == ['eax', 'ah']:
            U.taint = (t >> 8) & 0xff
        elif m == 'mov' and ops[0] == 'eax' and imm is not None:
            U.taint = 0
        else:
            bad(f'{ins!r} reads AX after fnstsw')
    for op in ops:
        mo = mem_of(op)
        if mo and U.mtaint:
            a = maddr(U, mo[1])
            if a in U.mtaint:
                if m == 'and' and op == ops[0] and len(ops) == 2:
                    if num(ops[1]) & U.mtaint[a]:
                        bad('and keeps an undefined bit of the status word')
                    del U.mtaint[a]
                else:
                    bad('the status word in memory read with undefined bits')
    if m == 'call' and ops[0] in HELPERS:
        helper(S, ops[0])
    elif m.startswith('f') and m not in ('fake',):
        x87(S, U, m, ops)
    # the flags
    r, d, u = effect(pre, m, ops)
    if r & S.flags:
        bad(f'{ins!r} reads {"".join(sorted(r & S.flags))}, undefined')
    S.flags = (S.flags - d) | u
    if m.startswith('f') or m == 'call':
        for f in implicit(pre, m, ops):
            U.const.pop(f, None)
            U.mask.pop(f, None)
        return
    # what the unit knows of its registers and its frames
    imm = num(ops[1]) if len(ops) == 2 and re.fullmatch(r'-?(0x[0-9a-f]+|\d+)', ops[1]) else None
    track = None
    if m == 'mov' and len(ops) == 2 and ops[0] in NAME and NAME[ops[0]][1] == 32 and imm is not None:
        track = ('const', NAME[ops[0]][0], imm & 0xffffffff)
    elif m == 'mov' and len(ops) == 2 and ops[0] in ('ax',) and mem_of(ops[1]):
        mo = mem_of(ops[1])
        a = maddr(U, mo[1])
        v = None
        if a[0] == 'key' and U.mem.get(a[1], ('',))[0] == 'cw':
            v = U.mem[a[1]][1]
        elif a[0] == 'abs' and SCR <= a[1] < SCR + 16 * NSCR and S.scr.get((a[1] - SCR) // 16, ('',))[0] == 'cw':
            v = S.scr[(a[1] - SCR) // 16][1]
        track = ('const', 'eax', v) if v is not None else None
    elif m == 'or' and ops[0] == 'ah' and imm is not None and 'eax' in U.const:
        track = ('const', 'eax', U.const['eax'] | (imm & 0xff) << 8)
    elif m == 'and' and len(ops) == 2 and ops[0] in NAME and NAME[ops[0]][1] == 32 and imm is not None:
        f = NAME[ops[0]][0]
        track = ('const', f, U.const[f] & imm) if f in U.const else ('mask', f, imm & 0xffffffff)
    # a store to memory
    if ops and mem_of(ops[0]) and m not in ('cmp', 'test', 'bt') and not m.startswith('set') or (m == 'pop' and ops and mem_of(ops[0])):
        val = None
        if m == 'mov' and ops[1] == 'ax' and 'eax' in U.const:
            val = ('cw', U.const['eax'] & 0xffff)
        elif m == 'mov' and width(ops[0]) in (16, 32) and ops[1] in NAME:
            f, w = NAME[ops[1]][0], width(ops[0])
            if f in U.mask and U.mask[f] < (1 << (w - 1)):
                b = U.mask[f].bit_length()
                val = ('i16' if w == 16 else 'i32', Val(0, b, True, max(b, 1), '+'))
            else:
                val = ('i16' if w == 16 else 'i32', Val(0, w - 1, True, w, '?'))
        int_store(S, U, ops[0], ins, val)
    elif m.startswith('set') and ops and mem_of(ops[0]):
        int_store(S, U, ops[0], ins, None)
    for f in written(pre, m, ops):
        U.const.pop(f, None)
        U.mask.pop(f, None)
    if track:
        (U.const if track[0] == 'const' else U.mask)[track[1]] = track[2]


def is_label(l):
    return l.endswith(':') and ' ' not in l


def is_jump(l):
    p = l.split()
    return len(p) == 2 and ' ; ' not in l and (p[0] == 'jmp' or (p[0][0] == 'j' and p[0][1:] in CCF))


def apply_unit(S, line):
    """one line (a unit, a label or a jump) on S; raises Bad"""
    if is_label(line):
        return
    U = Unit()
    for ins in line.split(' ; '):
        step(S, U, ins)
    if U.taint:
        bad('AX left with undefined bits')
    if U.mtaint:
        bad('the status word left in memory with undefined bits')


def initial(cw, depth0):
    return State(ALL, cw, [init_val(cw)] * depth0, frozenset(), {})


def analyse(lines, cw, depth0):
    """the state at the end of the function, after checking every path (a fixed point; Bad when a line is not
    within the model on some path, or when a loop's values do not settle)"""
    at = {l[:-1]: i for i, l in enumerate(lines) if is_label(l)}
    n = len(lines)
    succ = []
    for i, l in enumerate(lines):
        if is_jump(l):
            mn, t = l.split()
            if t not in at:
                bad(f'no label {t}')
            succ.append([at[t]] if mn == 'jmp' else [i + 1, at[t]])
        else:
            succ.append([i + 1])
    # lines in order, the first waiting one next: a loop settles before the lines after it run; only a loop's top
    # (a backward jump's target) counts its changes
    heads = {j for i, ss in enumerate(succ) for j in ss if j <= i}
    inn = [None] * (n + 1)
    inn[0] = initial(cw, depth0)
    changes = [0] * (n + 1)
    work, waiting = [0], {0}
    while work:
        i = heapq.heappop(work)
        waiting.discard(i)
        if i >= n:
            continue
        S = inn[i].copy()
        apply_unit(S, lines[i])
        for j in succ[i]:
            new = S if inn[j] is None else join(inn[j], S)
            if inn[j] is None or new.key() != inn[j].key():
                if j in heads:
                    changes[j] += 1
                    if changes[j] > 40:
                        bad(f'line {j}: the values in a loop do not settle')
                inn[j] = new.copy()
                if j not in waiting:
                    waiting.add(j)
                    heapq.heappush(work, j)
    if inn[n] is None:
        bad('the end is not reached')
    return inn[n]


# ---- the integer forms: gen32.py's ----
INT_GROUPS = ('alu', 'shift', 'rotate', 'shiftd', 'muldiv', 'bits', 'stack', 'addr', 'malu', 'mshift', 'mmuldiv', 'mbits', 'atomic', 'mstack', 'string')


def known32():
    out = set()
    for line in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'known32.txt')):
        p = line.split('#')[0].split()
        if len(p) >= 4:
            out.add(p[2])
    return out


def pool():
    """gen32.py's integer forms, but those known32.txt lists, those whose result is undefined (shld and shrd of 16
    bits by 20) and those written in AT&T syntax (push_imm16, pushfw, popfw, pushaw, popaw), whose lines this file does not read"""
    known = known32()
    out = []
    for group, name, lines, spec, tail in gen32.FORMS:
        if group in INT_GROUPS and tail == 'flags' and name not in known and name not in ('shld16_20', 'shrd16_20') \
                and '.att_syntax' not in lines:
            out.append((name, lines))
    return out


def kind_guard(r, kind, rnd, esi):
    """lines that put register r (32 bits) into run32.h's kind (native32.c state_regs)"""
    a = DATA_LO + rnd.randrange(DATA_SPAN)
    alts = {'p': [[f'mov {r}, {a:#x}'], [f'and {r}, 0x7ff', f'add {r}, {DATA_LO:#x}']],
            'a': [[f'mov {r}, {a & ~3:#x}'], [f'and {r}, 0x7fc', f'add {r}, {DATA_LO:#x}']],
            'h': [[f'mov {r}, {a + 0x80000000:#x}'], [f'and {r}, 0x7ff', f'add {r}, {DATA_LO + 0x80000000:#x}']],
            'q': [[f'mov {r}, {0x40000000 + rnd.randrange(32):#x}'], [f'and {r}, 31', f'add {r}, 0x40000000']],
            'i': [[f'mov {r}, {rnd.randrange(32)}'], [f'and {r}, 31']],
            'n': [[f'mov {r}, {rnd.choice((0, rnd.randrange(41)))}'], [f'and {r}, 31']],
            'b': [[f'mov {r}, {rnd.randrange(-600, 600) & 0xffffffff:#x}'], [f'and {r}, 0x3ff', f'sub {r}, 0x200']],
            'k': [[f'mov {r}, {rnd.randrange(16)}'], [f'and {r}, 15']],
            'o': [[f'lea {r}, [{esi}{rnd.randrange(-8, 9):+d}]']],
            'z': [[], [f'mov {r}, 0x5a5a5a5a'], [f'xor {r}, {r}']],
            'e': [[], [f'mov {r}, dword ptr [{esi}]']]}
    return rnd.choice(alts[kind])


def value_guard(name, lines, rnd):
    """lines in the form's own registers that keep its result defined and keep it from faulting (seq.py guard)"""
    pre = []
    for l in lines:
        _, m, ops = parse(l)
        if m in ('div', 'idiv'):
            d = ops[0]
            w = width(d)
            mo = mem_of(d)
            sz = f'{mo[0]} ptr [{mo[1]}]' if mo else d
            if m == 'div':
                pre += [f'or {sz}, 1']
                if not any(parse(x)[1] in ('xor', 'movzx', 'cwd', 'cdq', 'cbw') for x in lines):
                    pre += ['movzx eax, al'] if w == 8 else ['xor edx, edx']
            else:
                pre += [f'shr {sz}, 1', f'or {sz}, 2']
                if not any(parse(x)[1] in ('cwd', 'cdq', 'cbw') for x in lines):
                    pre += [{8: 'cbw', 16: 'cwd', 32: 'cdq'}[w]]
        elif m in ('bsf', 'bsr'):
            s = ops[1]
            w = width(s)
            mo = mem_of(s)
            pre += [f'or {mo[0]} ptr [{mo[1]}], {1 << rnd.randrange(w):#x}'] if mo else [f'bts {s}, {rnd.randrange(w)}']
        elif m in ('shld', 'shrd') and ops[2] == 'cl' and width(ops[0]) == 16 and not mem_of(ops[0]):
            pre += ['and cl, 15']
    return pre


# ---- the generator ----
SAHF_BITS = 0xd5        # the bits of AH sahf takes (B, C3, TOP's middle bit, C2, C0)
TEST_IMMS = (0x41, 0x01, 0x40, 0x05, 0x44, 0x45, 0x04, 0x01, 0x41, 0x05)


def ah_ok(S):
    """the bits of AH after fnstsw that the analysis calls defined (C3 C2 C0, TOP, B; C1 after fxam)"""
    return ~(sw_undef(S.cc) >> 8) & 0xff


class Gen:
    def __init__(self, seed, k):
        self.r = random.Random(seed * 1000003 + k + 0x32000)
        self.k = k
        self.labels = 0
        self.ints = POOL

    def label(self, what):
        self.labels += 1
        return f'.L{self.k}_{what}{self.labels}'

    def take(self, S, make, tries=24, free=None):
        """the first unit of make() the analysis takes from S and that writes no register but free: (line, state
        after), or (None, S)"""
        for _ in range(tries):
            line = make()
            if not line or (free is not None and not clobbers(line) <= set(free)):
                continue
            T = S.copy()
            try:
                apply_unit(T, line)
            except Bad:
                continue
            return line, T
        return None, S

    # ---- integer units ----
    def instance(self, name, lines, free):
        """a form of gen32.py with its registers renamed into free, its guards before it; None when it does not fit"""
        r = self.r
        tag = self.label('f')
        text = [re.sub(r'\bt_(\w+)', lambda mt: f'{tag}_{mt.group(1)}', l) for l in lines]
        kept = {'esp'}
        for l in text:
            pre, m, ops = parse(l)
            kept |= implicit(pre, m, ops)
            if m in ('shl', 'shr', 'sar', 'rol', 'ror', 'rcl', 'rcr', 'shld', 'shrd') and ops[-1] == 'cl':
                kept.add('ecx')
        fams, small = [], set()
        for l in text:
            for t in REG_RE.findall(l):
                f, w = NAME[t]
                if f not in fams:
                    fams.append(f)
                if w in (8, 'h'):
                    small.add(f)
        kinds = dict(zip(FAMS, gen32.SET.get(name, '........')))
        # (two of the form's registers become one only where nothing reads memory through them)
        memory = any('ptr' in l or '[' in l for l in text) or any(k != '.' for k in kinds.values())
        to, used = {}, set()
        for f in fams:
            if f in kept:
                to[f] = f
                continue
            cand = [c for c in free if c not in kept and (c not in used or not memory) and (f not in small or c in LEGACY)]
            if not cand:
                return None
            to[f] = r.choice(cand)
            used.add(to[f])
        for f in kept - {'esp'}:
            to.setdefault(f, f)
        ren = lambda l: REG_RE.sub(lambda mt: rname(to.get(NAME[mt.group(1)][0], NAME[mt.group(1)][0]), NAME[mt.group(1)][1]), l)
        body = [ren(l) for l in text]
        touched = set(to.values()) | kept
        if not touched - {'esp'} <= set(free):
            return None
        guards = []
        # (the kinds of the families the form uses; an index or a pointer before what is made from it)
        order = sorted((f for f, k in kinds.items() if k != '.' and f in to), key=lambda f: 'pahqinbkzoe'.index(kinds[f]))
        for f in order:
            guards += kind_guard(to[f], kinds[f], r, to.get('esi', 'esi'))
        guards += [ren(l) for l in value_guard(name, text, r)]
        return ' ; '.join(guards + body)

    def int_unit(self, S, free):
        def make():
            name, lines = self.r.choice(self.ints)
            return self.instance(name, lines, free)
        return self.take(S, make, 40, free)

    def reader(self, S, free):
        r = self.r
        ok = [cc for cc in CC if not (set(CCF[cc]) & S.flags)]
        leg = [f for f in free if f in LEGACY]
        kinds = []
        if ok and leg:
            kinds += ['set', 'set']
        if ok:
            kinds += ['cmov', 'cmov']
        if 'C' not in S.flags and free:
            kinds += ['adc', 'cmc']
        if not (set('CPAZS') & S.flags) and 'eax' in free:
            kinds.append('lahf')
        if not S.flags and free:
            kinds.append('pushfd')
        if not kinds:
            return None
        k = r.choice(kinds)
        if k == 'set':
            f = r.choice(leg)
            return f'set{r.choice(ok)} {rname(f, r.choice((8, 8, "h")))}'
        if k == 'cmov':
            w = r.choice((32, 32, 16))
            return f'cmov{r.choice(ok)} {rname(r.choice(free), w)}, {rname(r.choice(FREE), w)}'
        if k == 'adc':
            w = r.choice((8, 16, 32, 32))
            fr = [f for f in free if w != 8 or f in LEGACY]
            if not fr:
                return 'cmc'
            src = r.choice([rname(r.choice([f for f in FREE if w != 8 or f in LEGACY]), w)] * 3 + ['-5', '0'])
            return f'{r.choice(("adc", "sbb"))} {rname(r.choice(fr), w)}, {src}'
        if k == 'pushfd':
            return f'pushfd ; pop {r.choice(free)}'
        return 'cmc' if k == 'cmc' else 'lahf'

    def summer(self, S, free):
        """a reader whose every round counts: the flags it reads added into ACC (a loop's top, where AGAIN_F's flags
        come back once in 256 rounds and a set or a cmov into a register would be dead by the end)"""
        r = self.r
        ok = [cc for cc in CC if not (set(CCF[cc]) & S.flags)]
        leg = [f for f in free if f in LEGACY]
        kinds = []
        if ok and leg:
            kinds += ['set', 'set']
        if ok and free:
            kinds.append('cmov')
        if 'C' not in S.flags:
            kinds += ['adc', 'adc']
        if not (set('CPAZS') & S.flags) and 'eax' in free:
            kinds.append('lahf')
        if not S.flags and free:
            kinds.append('pushfd')
        if not kinds:
            return None
        k = r.choice(kinds)
        a = ACC + 4 * r.randrange(8)
        if k == 'set':
            x = rname(r.choice(leg), r.choice((8, 'h')))
            return f'set{r.choice(ok)} {x} ; add byte ptr [{a:#x}], {x}'
        if k == 'cmov':
            f = r.choice(free)
            return f'cmov{r.choice(ok)} {f}, {r.choice(FREE)} ; add dword ptr [{a:#x}], {f}'
        if k == 'adc':
            return f'{r.choice(("adc", "sbb"))} dword ptr [{a:#x}], {r.choice(("0", "1", "0x100"))}'
        if k == 'lahf':
            return f'lahf ; add byte ptr [{a:#x}], ah'
        f = r.choice(free)
        return f'pushfd ; pop {f} ; xor dword ptr [{a:#x}], {f}'

    # ---- x87 units ----
    def operand(self, S, kind, free, bits=None, nonzero=False):
        """(lines before, the operand) for a load of kind: a table's element, by its address, a base register or an
        index masked into the table; or a scratch slot that holds one"""
        r = self.r
        cands = [('d', base, n, sz, v) for base, n, sz, k, v in DATA if k == kind and (bits is None or v.bits <= bits) and not (nonzero and v.z)]
        cands += [('s', SCR + 16 * k, 1, 16, v) for k, (kk, v) in S.scr.items() if kk == kind and (bits is None or v.bits <= bits) and not (nonzero and v.z)]
        if not cands:
            return None
        src, base, n, sz, v = r.choice(cands)
        size = SIZE_OF[kind]
        x = r.random()
        fr = [f for f in free]
        if src == 'd' and x < 0.2 and fr:
            reg = r.choice(fr)
            mask = (1 << r.randrange(n.bit_length() - (0 if n & (n - 1) == 0 else 0))) - 1
            while mask + 1 > n:
                mask >>= 1
            pre = [f'mov {reg}, {r.choice(FREE)}', f'and {reg}, {mask}'] if r.random() < 0.6 else [f'and {reg}, {mask}']
            return pre, f'{size} ptr [{reg}*{sz}+{base:#x}]'
        e = base + sz * r.randrange(n)
        if x < 0.35 and fr:
            reg = r.choice(fr)
            off = r.randrange(0, 0x40) & ~(sz - 1) if src == 'd' else 0
            return [f'mov {reg}, {e - off:#x}'], f'{size} ptr [{reg}+{off:#x}]' if off else f'{size} ptr [{reg}]'
        return [], f'{size} ptr [{e:#x}]'

    def slot(self):
        return f'[{SCR + 16 * self.r.randrange(NSCR):#x}]'

    def x87_unit(self, S, free, floor, top):
        r = self.r
        n = len(S.st)
        local = n - floor
        p = prec(S.cw)
        w = []
        if n < 8:
            w += [('load', 6 if n < 3 else 2), ('copy', 1), ('int', 0.4)]
        if n < 7:
            w += [('dot', 2)]
        if local >= 1:
            w += [('marith', 5), ('unary', 1.5), ('store', 2.5), ('compare', 3), ('ftol', 1), ('pop', 0.6)]
        if local >= 2:
            w += [('rarith', 5), ('fxch', 1.5), ('fcmov', 0.7)]
        if n >= 1:
            w += [('peek', 0.6)]
        if top and floor == 0:
            w += [('cw', 0.4)]
        if n == 0:
            w += [('stp', 0.2)]
        if floor == 0 and n >= 1:
            w += [('freeall', 0.3 if n < 3 else 1.0)]
        kind = r.choices([k for k, _ in w], [x for _, x in w])[0]
        return self.take(S, lambda: self.x87_make(kind, S, free, floor, p), 12, free)

    def x87_make(self, kind, S, free, floor, p):
        r = self.r
        n = len(S.st)
        sto = lambda i: f'st({i})'
        if kind == 'load':
            k = r.choice(('f32', 'f32', 'f32', 'f64', 'f64', 'i32', 'i16', 'f80', 'i64'))
            o = self.operand(S, k, free)
            if not o:
                return None
            if k in ('f32', 'f64', 'f80'):
                return ' ; '.join(o[0] + [f'fld {o[1]}'])
            return ' ; '.join(o[0] + [f'fild {o[1]}'])
        if kind == 'dot':
            # (fixtures/perf32's and the games' dot products: each product pushed, summed into the one before)
            out = []
            for j in range(r.randint(2, 4)):
                a, b = self.operand(S, 'f32', free), self.operand(S, r.choice(('f32', 'f32', 'f64')), free, bits=24 if p == 24 else None)
                if not a or not b:
                    return None
                out += a[0] + [f'fld {a[1]}'] + b[0] + [f'fmul {b[1]}']
                if j:
                    out.append(r.choice(('faddp st(1), st(0)', 'faddp st(1), st(0)', 'fsubrp st(1), st(0)', 'fsubp st(1), st(0)', 'fxch st(1) ; faddp st(1), st(0)')))
            return ' ; '.join(out)
        if kind == 'copy':
            return f'fld st({r.randrange(n)})' if n else r.choice(('fld1', 'fldz'))
        if kind == 'int':
            reg = r.choice(FREE)
            s = self.slot()
            if r.random() < 0.5 and reg in free:
                return f'and {reg}, {r.choice((0xff, 0xfff, 0xffff, 0x7fff))} ; mov dword ptr {s}, {reg} ; fild dword ptr {s}'
            return f'mov dword ptr {s}, {reg} ; fild dword ptr {s}'
        if kind == 'marith':
            op = r.choice(('add', 'add', 'sub', 'subr', 'mul', 'mul', 'mul', 'div', 'divr'))
            if r.random() < 0.3:
                k = r.choice(('i16', 'i32'))
                o = self.operand(S, k, free, nonzero=op == 'div')
                return o and ' ; '.join(o[0] + [f'fi{op} {o[1]}'])
            k = r.choice(('f32', 'f32', 'f64'))
            o = self.operand(S, k, free, bits=24 if p == 24 else None, nonzero=op == 'div')
            return o and ' ; '.join(o[0] + [f'f{op} {o[1]}'])
        if kind == 'rarith':
            op = r.choice(('add', 'add', 'sub', 'subr', 'mul', 'mul', 'mul', 'div', 'divr'))
            i = r.randrange(1, n)
            form = r.random()
            if form < 0.35:
                return f'f{op} st(0), {sto(i)}'
            if form < 0.6 and i < n - floor:
                return f'f{op} {sto(i)}, st(0)'
            if i < n - floor:
                return f'f{op}p {sto(i)}, st(0)'
            return f'f{op} st(0), {sto(i)}'
        if kind == 'unary':
            return r.choice(('fchs', 'fabs', 'fabs ; fsqrt', 'fsqrt', 'frndint', 'fabs ; fsqrt'))
        if kind == 'fxch':
            return f'fxch {sto(r.randrange(1, n - floor))}'
        if kind == 'fcmov':
            ok = [c for c, fl in FCMOV.items() if not (set(fl) & S.flags)]
            if not ok:
                return None
            return f'fcmov{r.choice(ok)} st(0), {sto(r.randrange(1, n))}'
        if kind == 'pop':
            return r.choice(('fstp st(0)', 'ffreep st(0)', 'ffree st(0) ; fincstp', f'fstp {sto(r.randrange(1, max(2, n - floor)))}' if n - floor >= 2 else 'fstp st(0)'))
        if kind == 'freeall':
            return ' ; '.join(f'ffree st({i})' for i in range(n - 1, -1, -1))
        if kind == 'stp':
            return r.choice(('fincstp', 'fdecstp', f'ffree st({r.randrange(8)})'))
        if kind == 'store':
            s = self.slot()
            st = r.choice(('fstp dword ptr', 'fstp dword ptr', 'fst dword ptr', 'fstp qword ptr', 'fst qword ptr', 'fistp dword ptr',
                           'fistp dword ptr', 'fist word ptr', 'fistp qword ptr', 'fisttp dword ptr', 'fstp tbyte ptr', 'fist dword ptr'))
            out = [f'{st} {s}']
            x = r.random()
            g = [f for f in free if f != 'esp']
            if x < 0.4 and g and 'tbyte' not in st:
                reg = r.choice(g)
                size = st.split()[1]
                if size == 'word':
                    out.append(f'mov {rname(reg, 16)}, word ptr {s}')
                elif size == 'qword':
                    out.append(f'mov {reg}, dword ptr [{num(s[1:-1]) + r.choice((0, 4)):#x}]')
                else:
                    out.append(f'mov {reg}, dword ptr {s}')
            elif x < 0.6 and 'dword' in st:
                out.append(r.choice((f'test dword ptr {s}, 0x80000000', f'cmp dword ptr {s}, {r.randrange(-100, 100)}', f'test dword ptr {s}, 0x7fffffff')))
            return ' ; '.join(out)
        if kind in ('compare', 'peek'):
            return self.compare(S, free, floor, kind == 'peek')
        if kind == 'ftol':
            x = r.random()
            if x < 0.45:
                return 'call s32_ftol2'
            if x < 0.75:
                return 'call s32_ftol'
            return ' ; '.join(gen32.FTOL)
        if kind == 'cw':
            cw = S.cw
            x = r.random()
            if x < 0.4:
                # the filter's: the rounding set toward zero, the old word kept in a slot
                s1, s2 = self.slot(), self.slot()
                if s1 == s2:
                    return None
                return f'fnstcw word ptr {s1} ; mov ax, word ptr {s1} ; or ah, 0xc ; mov word ptr {s2}, ax ; fldcw word ptr {s2}'
            saved = [k for k, (kk, v) in S.scr.items() if kk == 'cw']
            if x < 0.7 and saved:
                return f'fldcw word ptr [{SCR + 16 * r.choice(saved):#x}]'
            i = r.choice([i for i, c in enumerate(CW_LIST) if (c & 0x300) == (cw & 0x300) or r.random() < 0.3])
            return f'fldcw word ptr [{CWS + 2 * i:#x}]'
        return None

    def compare(self, S, free, floor, peek):
        """a compare and how the program reads it: fnstsw ax and test ah, sahf, and ah, and eax; or fcomi"""
        r = self.r
        n = len(S.st)
        local = n - floor
        x = r.random()
        if x < 0.25 and n >= 2:
            i = r.randrange(1, n)
            m = r.choice(('fcomi', 'fucomi', 'fcomip', 'fucomip')) if local >= 1 and not peek else r.choice(('fcomi', 'fucomi'))
            return f'{m} st(0), st({i})'
        pops = 0 if peek or local < 1 else r.choice((0, 1, 1, 2)) if local >= 2 else r.choice((0, 1))
        cands = []
        if n >= 2:
            j = r.randrange(1, n)
            cands += [{0: f'fcom st({j})', 1: f'fcomp st({j})', 2: 'fcompp'}[pops], {0: f'fucom st({j})', 1: f'fucomp st({j})', 2: 'fucompp'}[pops]]
        if pops < 2:
            o = self.operand(S, r.choice(('f32', 'f32', 'f64')), free)
            if o:
                cands.append(' ; '.join(o[0] + [f'{"fcomp" if pops else "fcom"} {o[1]}']))
            o = self.operand(S, r.choice(('i16', 'i32')), free)
            if o:
                cands.append(' ; '.join(o[0] + [f'{"ficomp" if pops else "ficom"} {o[1]}']))
            if not pops:
                cands += ['ftst', 'fxam']
        if not cands:
            return None
        c = r.choice(cands)
        if 'eax' not in free:
            return None
        fxam = c == 'fxam'
        if fxam:
            ok = 0x47 | 0x38 | 0x80
        else:
            ok = 0x45 | 0x38 | 0x80
        imm = r.randrange(0x100000)
        y = r.random()
        # (a third of the time integer code between the compare and fnstsw, as a compiler schedules it: a flag
        # writer whose condition sahf must end, ESP aside)
        if r.random() < 0.35:
            g = [f for f in free if f != 'eax']
            for _ in range(r.randint(1, 3) if g else 0):
                a, b = r.choice(g), r.choice(FREE)
                c += ' ; ' + r.choice((f'cmp {a}, {b}', f'cmp {a}, {b}', f'test {a}, {b}', f'add {a}, {r.randrange(-40, 40)}', f'sub {a}, {b}',
                                       f'cmp {rname(a, 16)}, {r.randrange(-40, 40)}', f'inc {a}', f'mov {a}, {b}'))
        if r.random() < 0.08:
            s = self.slot()
            return f'{c} ; fnstsw word ptr {s} ; and word ptr {s}, {(ok << 8) & r.choice((0x4500, 0x4100, 0x0100, 0x7f00, 0xff00)):#x}'
        if y < 0.35:
            t = r.choice(TEST_IMMS + ((0x02, 0x42) if fxam else ()))
            return f'{c} ; fnstsw ax ; test ah, {t:#x} ; mov eax, {imm:#x}'
        if y < 0.6:
            return f'{c} ; fnstsw ax ; sahf ; mov eax, {imm:#x}'
        if y < 0.85:
            a = r.choice((0x45, 0x41, 0x05, 0x44, 0x01, 0x40) + ((0x47, 0x02) if fxam else ()))
            j = r.choice((0x40, 0x01, 0x00, 0x41, a))
            return f'{c} ; fnstsw ax ; and ah, {a:#x} ; {r.choice(("cmp", "cmp", "xor"))} ah, {j:#x} ; movzx eax, ah'
        mk = r.choice((0x4500, 0x4100, 0x3800, 0x7f00, 0xff00, 0xb8c0)) & ((ok << 8) | 0xc0)
        return f'{c} ; fnstsw ax ; and eax, {mk:#x}'

    # ---- blocks ----
    def straight(self, S, free, floor, top):
        r = self.r
        x = r.random()
        if x < 0.12:
            line = self.reader(S, free)
            if line:
                l, T = self.take(S, lambda: line, 1, free)
                if l:
                    return l, T
        if x < 0.17 and free:
            f = r.choice(free)
            v = r.choice((0, 1, 2, 7, 8, 15, 16, 17, 31, 32, 33, 0x80000000, 0xffffffff, r.randrange(256)))
            return self.take(S, lambda: f'mov {f}, {v}', 1)
        if x < 0.17 + self.x87w:
            l, T = self.x87_unit(S, free, floor, top)
            if l:
                return l, T
        return self.int_unit(S, free)

    def block(self, n, S, free, depth, floor):
        out = []
        for _ in range(n):
            x = self.r.random()
            if depth < 2 and x < 0.08:
                o, S = self.diamond(S, free, depth, floor)
            elif depth < 2 and x < 0.15:
                o, S = self.loop(S, free, depth, floor)
            else:
                l, S = self.straight(S, free, floor, depth == 0)
                o = [l] if l else []
            out += o
        return out, S

    def settle(self, S, to, floor, free):
        """pops (or pushes) to depth `to`: lines and the state after"""
        out = []
        while len(S.st) > to:
            l, S = self.take(S, lambda: self.r.choice(('fstp st(0)', 'ffreep st(0)', f'fstp dword ptr {self.slot()}', f'fistp dword ptr {self.slot()}', 'faddp st(1), st(0)' if len(S.st) - 1 > to else 'fstp st(0)')), 8)
            if not l:
                l = 'fstp st(0)'
                apply_unit(S, l)
            out.append(l)
        while len(S.st) < to:
            l = self.r.choice(('fldz', 'fld1'))
            apply_unit(S, l)
            out.append(l)
        return out, S

    def diamond(self, S, free, depth, floor):
        r = self.r
        pre = []
        if S.st and 'eax' in free and r.random() < 0.55:
            l, T = self.take(S, lambda: self.compare(S, free, floor, False), 8, free)
            if l and not ('and eax' in l or 'movzx eax' in l):
                pre, S = [l], T
        ok = [cc for cc in CC if not (set(CCF[cc]) & S.flags)]
        if not ok:
            a, b = r.sample(FREE, 2)
            w = r.choice((8, 16, 32)) if a in LEGACY and b in LEGACY else r.choice((16, 32))
            l, S = self.take(S, lambda: f'cmp {rname(a, w)}, {rname(b, w)}', 1)
            pre.append(l)
            ok = list(CC)
        cc = r.choice(ok)
        els, end = self.label('else'), self.label('end')
        t, ts = self.block(r.randint(1, 6), S.copy(), free, depth + 1, floor)
        if r.random() < 0.3:
            o, ts = self.settle(ts, len(S.st), floor, free)
            return pre + [f'j{cc} {end}'] + t + o + [f'{end}:'], join(ts, S)
        e, es = self.block(r.randint(1, 6), S.copy(), free, depth + 1, floor)
        d = min(len(ts.st), len(es.st))
        ot, ts = self.settle(ts, d, floor, free)
        oe, es = self.settle(es, d, floor, free)
        if ts.cw != es.cw:
            return pre, S
        return pre + [f'j{cc} {els}'] + t + ot + [f'jmp {end}', f'{els}:'] + e + oe + [f'{end}:'], join(ts, es)

    def loop(self, S, free, depth, floor):
        r = self.r
        cands = [c for c in COUNTERS if c in free]
        if not cands:
            return [], S
        c = r.choice(cands)
        inner = [f for f in free if f != c]
        big = depth == 0 and r.random() < 0.2
        n = r.randint(257, 700) if big else r.randint(1, 5)
        top, out = self.label('top'), self.label('out')
        kind = r.choice(('dec', 'sub', 'cmp', 'lea', 'top'))
        cr = c

        def gap():
            o = []
            for _ in range(r.choice((0, 0, 1, 2))):
                f = r.choice(inner)
                o.append(r.choice((f'mov {f}, {r.choice(inner)}', f'lea {f}, [{r.choice(inner)}+7]', f'not {rname(f, 16)}', f'bswap {f}')))
            return o
        if kind == 'dec':
            head, foot = [f'mov {c}, {n}', f'{top}:'], [f'dec {cr}'] + gap() + [f'jnz {top}']
        elif kind == 'sub':
            head, foot = [f'mov {c}, {n}', f'{top}:'], [f'sub {cr}, 1'] + gap() + [f'jne {top}']
        elif kind == 'cmp':
            head, foot = [f'mov {c}, 0', f'{top}:'], [f'inc {cr}', f'cmp {cr}, {n}'] + gap() + [f'{r.choice(("jb", "jne", "jl"))} {top}']
        elif kind == 'lea':
            head, foot = [f'mov {c}, {n}', f'{top}:'], [f'lea {c}, [{c}-1]', f'test {cr}, {cr}'] + gap() + [f'jnz {top}']
        else:
            head, foot = [f'mov {c}, {n}', f'{top}:', f'test {cr}, {cr}', f'jz {out}'], [f'dec {cr}', f'jmp {top}', f'{out}:']
        # half the time the body starts with a reader of the flags the last round's foot left, summed into memory
        # (where a loop that counts its rounds enters its function again, AGAIN_F's flags): the flags it reads in the
        # first round from a cmp before the loop
        sums = kind != 'top' and r.random() < 0.5
        if sums:
            head.insert(1, f'cmp {c}, {r.randrange(1, 1000)}')
        # the flags at the top of the body: from before the loop or from the last round's foot; the x87's condition
        # codes and scratch as the last round left them: taken as unknown
        back = ALL
        for l in foot:
            if not is_label(l) and not is_jump(l):
                back = (back - effect(*parse(l))[1]) | effect(*parse(l))[2]
        E = S.copy()
        for l in head:
            if is_label(l):
                E.flags = E.flags | back
                E.cc = CCS
                E.scr = {}
            elif not is_jump(l):
                apply_unit(E, l)
        first, F = [], E
        if sums:
            line = self.summer(E, inner)
            if line:
                l, T = self.take(E, lambda: line, 1, inner)
                if l:
                    first, F = [l], T
        body, B = self.block(r.randint(2, 6) if big else r.randint(2, 8), F.copy(), inner, depth + 1, len(E.st))
        close, B = self.settle(B, len(E.st), len(E.st), inner)
        if B.cw != E.cw:
            return [], S
        A = B.copy()
        for l in foot:
            if not is_label(l) and not is_jump(l):
                apply_unit(A, l)
        after = join(E, A)
        return head + first + body + close + foot, after

    def function(self):
        r = self.r
        cw = r.choice((0x27f, 0x07f))
        depth0 = r.choice((0, 0, 0, 1, 2, 3))
        self.x87w = r.choice((0.3, 0.5, 0.6, 0.7, 0.8))
        S = initial(cw, depth0)
        out = []
        if r.random() < 0.5:
            out.append('sahf')
            apply_unit(S, 'sahf')
        o, S = self.block(r.randint(5, 30), S, list(FREE), 0, 0)
        return out + o, cw, depth0


POOL = pool()

# ---- the fixed cases: the games' idioms by hand, and each finding minimized. (name, control word, depth, lines) ----
CASES = [
    # fixtures/perf32's cull: dot products, fcomp, fnstsw ax, test ah, 0x41 / jnp, test ah, 5 / jp
    ('cull', 0x07f, 0, ['mov ebx, 6', '.Lp:',
                        f'mov edi, {F_NZ:#x} ; fld dword ptr [edi] ; fmul dword ptr [edi+0x10] ; fld dword ptr [edi+4] ; fmul dword ptr [edi+0x14] ; faddp st(1), st(0)',
                        f'fadd dword ptr [{F_NZ + 8:#x}] ; fld st(0) ; fadd dword ptr [{F_NZ + 0x18:#x}]',
                        f'fcomp dword ptr [{F_Z:#x}] ; fnstsw ax ; test ah, 0x41 ; mov eax, 7', 'jnp .Lout',
                        f'fsub dword ptr [{F_NZ + 0x1c:#x}] ; fcomp dword ptr [{F_Z + 4:#x}] ; fnstsw ax ; test ah, 0x5 ; mov eax, 9', 'jp .Lin',
                        'inc edx', '.Lin:', 'dec ebx', 'jnz .Lp', 'jmp .Lend', '.Lout:', 'fstp st(0)', 'add ecx, 0x10000', '.Lend:']),
    # the matrix product's column: four loads, fld st(3) and fmul from memory, fxch, faddp, fstp, ffree in place of pops
    ('matrix', 0x07f, 0, ['mov edi, 300', '.Lc:',
                          f'fld dword ptr [{F_NZ:#x}] ; fld dword ptr [{F_NZ + 4:#x}] ; fld dword ptr [{F_NZ + 8:#x}] ; fld dword ptr [{F_NZ + 12:#x}]',
                          f'mov esi, edi ; and esi, 3 ; fld st(3) ; fmul dword ptr [esi*4+{F_NZ + 16:#x}] ; fld st(3) ; fmul dword ptr [{F_NZ + 20:#x}] ; fld st(3) ; fmul dword ptr [{F_NZ + 24:#x}]',
                          f'fld st(3) ; fmul dword ptr [{F_NZ + 28:#x}] ; fxch st(3) ; faddp st(1), st(0) ; fxch st(2) ; faddp st(1), st(0) ; faddp st(1), st(0)',
                          f'fstp dword ptr [{SCR:#x}] ; mov eax, dword ptr [{SCR:#x}] ; xor ecx, eax',
                          'ffree st(3) ; ffree st(2) ; ffree st(1) ; ffree st(0)', 'dec edi', 'jnz .Lc']),
    # _ftol2 and _ftol, and the filter's truncation around a loop of fistp
    ('ftol', 0x27f, 2, ['call s32_ftol2', 'add ebx, eax ; adc ecx, edx', 'call s32_ftol', 'xor ebx, eax',
                        f'fnstcw word ptr [{SCR:#x}] ; mov ax, word ptr [{SCR:#x}] ; or ah, 0xc ; mov word ptr [{SCR + 16:#x}], ax ; fldcw word ptr [{SCR + 16:#x}]',
                        'mov esi, 3', '.Lf:', f'mov edx, esi ; and edx, 7 ; fild dword ptr [edx*4+{I32:#x}] ; fiadd word ptr [{I16:#x}] ; fistp dword ptr [{SCR + 32:#x}]',
                        f'mov edx, dword ptr [{SCR + 32:#x}] ; add ebp, edx', 'dec esi', 'jnz .Lf', f'fldcw word ptr [{SCR:#x}]']),
    # rounding down and up, at 53 and at 24 bits (CW_LIST's 0x67f, 0xa7f, 0x47f, 0x87f), which the random functions
    # reach only now and then (seed 1's 150 never round down): fistp, fist and frndint of the table's floats, most
    # not integers, half negative; and fxam's C1 (the sign) of F_Z's zeros, -0 a sixth of the time, read by test ah, 2
    ('rounding', 0x67f, 0, [f'fld dword ptr [{F_NZ:#x}] ; fistp dword ptr [{SCR:#x}] ; mov eax, dword ptr [{SCR:#x}] ; xor ebx, eax',
                            f'fld dword ptr [{F_NZ + 4:#x}] ; frndint',
                            f'fldcw word ptr [{CWS + 12:#x}] ; fld dword ptr [{F_NZ + 8:#x}] ; fist word ptr [{SCR + 16:#x}] ; frndint ; mov cx, word ptr [{SCR + 16:#x}]',
                            f'fldcw word ptr [{CWS + 10:#x}] ; fld dword ptr [{F_NZ + 12:#x}] ; fistp qword ptr [{SCR + 32:#x}] ; mov edx, dword ptr [{SCR + 32:#x}]',
                            f'fld dword ptr [{F_NZ + 16:#x}] ; frndint ; fxch st(2)',
                            f'fldcw word ptr [{CWS + 14:#x}] ; fld dword ptr [{F_NZ + 20:#x}] ; fist dword ptr [{SCR + 48:#x}] ; frndint ; mov ebp, dword ptr [{SCR + 48:#x}]',
                            'mov esi, 4', '.Lz:',
                            f'mov edi, esi ; and edi, 3 ; fld dword ptr [edi*4+{F_Z:#x}] ; fxam ; fnstsw ax ; test ah, 0x2 ; mov eax, 0x5', 'jz .Lp',
                            'add ebx, esi', '.Lp:', 'fstp st(0)', 'dec esi', 'jnz .Lz']),
    # finding 14: xadd of a register with itself ends with the sum (the source is written first), at 32, 16 and 8 bits
    ('xadd_same', 0x27f, 0, ['xadd ecx, ecx ; xadd dx, dx ; xadd bl, bl ; xadd ah, ah ; add esi, ecx ; adc edi, edx']),
]


def read_cases(path):
    """a file of functions: `= <name> <control word> <depth>` starts one, then its lines"""
    out = []
    for l in open(path):
        l = l.rstrip('\n').strip()
        if not l or l.startswith('#'):
            continue
        if l.startswith('= '):
            p = l[2:].split()
            out.append((p[0], int(p[1], 0), int(p[2]), []))
        else:
            out[-1][3].append(l)
    return out


def functions(seed, count, cases=None):
    """[(name, lines, control word, depth, the state at the end)]: the cases, then the random functions"""
    out = []
    for name, cw, depth0, lines in (read_cases(cases) if cases else CASES):
        out.append((f'c_{name}', [re.sub(r'\.L(\w+)', rf'.Lc_{name}_\1', l) for l in lines], cw, depth0))
    for k in range(count):
        lines, cw, depth0 = Gen(seed, k).function()
        out.append((f's_{k}', lines, cw, depth0))
    res = []
    for name, lines, cw, depth0 in out:
        try:
            end = analyse(lines, cw, depth0)
        except Bad as e:
            sys.exit(f'seq32.py: {name} is not within the model: {e}')
        res.append((name, lines, cw, depth0, end))
    return res


# _ftol2 as fixtures/perf32 has it (the C runtime's, Visual C++ 7.1), and Visual C++ 6's _ftol (gen32.py FTOL)
FTOL2 = ['push ebp', 'mov ebp, esp', 'sub esp, 16', 'fst dword ptr [esp+12]', 'fld st(0)', 'fistp qword ptr [esp]', 'fild qword ptr [esp]',
         'fsubp st(1), st', 'fstp dword ptr [esp+8]', 'mov eax, [esp]', 'mov edx, [esp+4]', 'mov ecx, [esp+8]', 'test ecx, 0x7fffffff',
         'je .Lftol2_done', 'test dword ptr [esp+12], 0x80000000', 'jnz .Lftol2_neg', 'test ecx, ecx', 'jns .Lftol2_done', 'sub eax, 1',
         'sbb edx, 0', 'jmp .Lftol2_done', '.Lftol2_neg:', 'test ecx, ecx', 'js .Lftol2_done', 'add eax, 1', 'adc edx, 0', '.Lftol2_done:',
         'leave', 'ret']


def write_asm(seed, count, path, cases=None):
    fs = functions(seed, count, cases)
    out = ['# generated by tools/proofs/x86/seq32.py: the test functions', '.intel_syntax noprefix', '.text', '.globl _start', '_start:']
    out += [f' call {f[0]}' for f in fs] + [' ret']
    out += ['.globl s32_ftol2', 's32_ftol2:'] + [l if l.endswith(':') else ' ' + l for l in FTOL2]
    out += ['.globl s32_ftol', 's32_ftol:'] + [' ' + l for l in gen32.FTOL] + [' ret']
    for name, lines, cw, depth0, end in fs:
        out += [f'.globl {name}', f'{name}:']
        for l in lines:
            out += [l] if is_label(l) else [' ' + x for x in l.split(' ; ')]
        out += [f' mov dword ptr [{EAX_AT:#x}], eax', ' lahf', ' seto al', ' ret']
    open(path, 'w').write('\n'.join(out) + '\n')
    with open(path + '.meta', 'w') as f:
        for name, lines, cw, depth0, end in fs:
            ins = sum(len(l.split(' ; ')) for l in lines if not is_label(l))
            f.write(f'{name} {"".join(sorted(end.flags)) or "-"} {cw:#x} {depth0} {len(end.st)} {0xffff & ~sw_undef(end.cc):#x} {ins}\n')


def write_glue(meta, map_path, path):
    at = {}
    for line in open(map_path):
        p = line.split()
        if len(p) >= 3 and (p[1].startswith(('s_', 'c_'))):
            at[p[1]] = int(p[2], 16)
    rows = [l.split() for l in open(meta)]
    ah = {'C': 1, 'P': 4, 'A': 16, 'Z': 64, 'S': 128}
    out = ['// generated by tools/proofs/x86/seq32.py: each function, where the lifter put its C, what its end leaves undefined',
           '#ifdef FORM_LIFTED', 'void ' + ','.join(f'f_{at[r[0]]:x}(Cpu *)' for r in rows) + ';',
           'static void (*const lifted_fns[])(Cpu *) = {' + ','.join(f'f_{at[r[0]]:x}' for r in rows) + '};',
           'static const uint32_t lifted_at[] = {' + ','.join(f'0x{at[r[0]]:x}u' for r in rows) + '};', '#endif',
           '#ifdef FORM_TABLE',
           '// ah: AH\'s flag bits not compared; of: OF not compared; fcw, depth: the x87 at the start; end: its depth at the end;',
           '// sw: the status word\'s bits compared',
           'static const struct Seq { const char *name; uint32_t at; unsigned ah, of, fcw, depth, end, sw, lines; } seqs[] = {']
    for name, undef, cw, depth0, end, sw, n in rows:
        m = sum(v for k, v in ah.items() if k in undef)
        out.append(f'  {{"{name}",0x{at[name]:x}u,0x{m:x},{int("O" in undef)},{cw},{depth0},{end},{sw},{n}}},')
    out += ['};', '#endif']
    open(path, 'w').write('\n'.join(out) + '\n')


def valid(lines, cw, depth0):
    labels = {l[:-1] for l in lines if is_label(l)}
    for l in lines:
        if is_jump(l) and l.split()[1] not in labels:
            return False
    try:
        analyse(lines, cw, depth0)
    except Bad:
        return False
    return True


def minimize(path):
    """seq32.sh min: delta debugging over the units. Each try is `seq32.sh one` (assembled, lifted, built, run) on a
    file of lines in $SEQ_OUT; a try over 60 s (a loop whose counter is gone) is taken as no difference"""
    import subprocess
    (name, cw, depth0, lines), = read_cases(path)
    tries = 0

    def differs(ls):
        nonlocal tries
        tries += 1
        f = os.environ['SEQ_OUT'] + '.txt'
        open(f, 'w').write(f'= min {cw:#x} {depth0}\n' + '\n'.join(ls) + '\n')
        try:
            r = subprocess.run(['timeout', '60', os.environ['SEQ_SH'], 'one', os.environ['SEQ_OUT'], f], capture_output=True)
        except Exception:
            return False
        return r.returncode == 0
    if not differs(lines):
        sys.exit('seq32.py: the function does not differ alone')
    n = max(1, len(lines) // 2)
    while n >= 1:
        k, cut = 0, False
        while k < len(lines):
            cand = lines[:k] + lines[k + n:]
            if cand and valid(cand, cw, depth0) and differs(cand):
                lines, cut = cand, True
                print(f'seq32.py: {len(lines)} lines', file=sys.stderr)
            else:
                k += n
        if not cut:
            n //= 2
    print(f'= min {cw:#x} {depth0}')
    print('\n'.join(lines))
    print(f'# {tries} tries', file=sys.stderr)


def check():
    """every form of the pool, and the helpers, through the flag table; a few thousand functions through the analysis"""
    for name, lines in POOL:
        for l in lines:
            pre, m, ops = parse(l)
            if m and not l.startswith('t_'):
                effect(pre, m, ops)
    n = 0
    for k in range(300):
        lines, cw, depth0 = Gen(99, k).function()
        analyse(lines, cw, depth0)
        n += sum(len(l.split(' ; ')) for l in lines if not is_label(l))
    print(f'seq32.py: {len(POOL)} forms in the pool; 300 functions, {n} instructions, within the model')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['asm'] and len(a) in (4, 5):
        write_asm(int(a[1], 0), int(a[2]), a[3], a[4] if len(a) == 5 else None)
    elif a[:1] == ['glue'] and len(a) == 4:
        write_glue(a[1], a[2], a[3])
    elif a[:1] == ['index'] and len(a) == 2:
        names = [f'c_{c[0]}' for c in CASES]
        print(names.index(a[1]) if a[1] in names else len(CASES) + int(a[1][2:]))
    elif a[:1] == ['min'] and len(a) == 2:
        minimize(a[1])
    elif a[:1] == ['show'] and len(a) == 4:
        for name, lines, cw, depth0, end in functions(int(a[1], 0), int(a[2])):
            if name == a[3]:
                print(f'= {name} {cw:#x} {depth0}')
                print('\n'.join(lines))
                print(f'# at the end: flags undefined {"".join(sorted(end.flags)) or "none"}, x87 depth {len(end.st)}, '
                      f'C0..C3 undefined {"".join(sorted(end.cc)) or "none"}')
    elif a[:1] == ['check']:
        check()
    else:
        sys.exit(__doc__)
