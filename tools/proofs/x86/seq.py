#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Random sequences of gen.py's forms, as functions with branches and loops, for seq.c to run on the CPU and as the
lifted C (seq.sh). What a single form cannot show: a flag written by one instruction and read several later, past
other flag writers, partial ones and labels; the lifter's passes over a whole function (LIFTER_LOCAL_REGS, AGAIN);
partial register writes in a row; the vector unit mixed with the general registers.

  seq.py asm <seed> <count> <out.s>           the fixed cases (CASES, below), then <count> random functions
  seq.py glue <meta> <nm output> <out.h>      seq.c's table: each function's addresses and the flags it leaves
                                              undefined (<meta>: what asm wrote beside <out.s>)
  seq.py show <seed> <count> <name>           one function's text, and the flags undefined at its end
  seq.py index <name>                         where the function is in the table (seq.c's PROOFS_SEQ_K)
  seq.py min <lines file>                     seq.sh min's delta debugging (SEQ_SH, SEQ_OUT, SEQ_ENV, SEQ_WASM)

A function is straight-line blocks of gen.py's forms (their registers renamed; 5 to 30 units at the top, a unit a
form, a flag reader, a move of a count, a diamond or a loop; nested two deep), if/else diamonds on a condition,
loops counted by a register (`dec`/`jnz`, `sub`/`jne`, `inc`/`cmp`/`jb`, `lea`/`test`/`jnz`, the test at the top),
some running 257 to 700 rounds so that a loop that counts its rounds (rt/cpu.h AGAIN) enters its function again.
It ends `seto r10b ; mov r11, rax ; lahf ; ret`: the flags where seq.c compares them. R10 and R11 are not used
before that, nor RSP; a loop's counter is used by nothing else inside it.

The flags: each instruction defines some flags, leaves some undefined (Intel's manual), and keeps the rest. Every
reader the generator writes (jcc, setcc, cmovcc, adc, sbb, cmc, lahf) reads only flags that are defined on every
path to it: a flow analysis of the function's instructions (the union of undefined flags over the ways in, to a fixed
point) checks that, and gives the flags undefined at the end, which seq.c does not compare. An instruction whose
effect depends on its count at run time (a shift by CL) leaves undefined what it might leave undefined, and keeps
defined what it defines or keeps: the analysis is sound for every count. Undefined results are kept out: `bsf` and
`bsr` get a source with a bit set, divisions a divisor and dividend that cannot fault, `shld` and `shrd` of 16 bits
by CL a count below 16."""
import os
import random
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True   # (no __pycache__ beside gen.py)
import gen  # noqa: E402

FLAGS = 'CPAZSO'
ALL = frozenset(FLAGS)
# the flags each condition reads
CCF = {'o': 'O', 'no': 'O', 'b': 'C', 'ae': 'C', 'e': 'Z', 'ne': 'Z', 'be': 'CZ', 'a': 'CZ', 's': 'S', 'ns': 'S',
       'p': 'P', 'np': 'P', 'l': 'SO', 'ge': 'SO', 'le': 'ZSO', 'g': 'ZSO',
       'c': 'C', 'nc': 'C', 'z': 'Z', 'nz': 'Z', 'nae': 'C', 'nb': 'C', 'na': 'CZ', 'nbe': 'CZ', 'pe': 'P', 'po': 'P',
       'nge': 'SO', 'nl': 'SO', 'ng': 'ZSO', 'nle': 'ZSO'}

# ---- registers ----
FAM = ['rax', 'rcx', 'rdx', 'rbx', 'rsp', 'rbp', 'rsi', 'rdi'] + [f'r{i}' for i in range(8, 16)]
NAME = {}   # register name -> (family, width; 'h' for AH, BH, CH, DH)
for f, n8, n16, n32 in (('rax', 'al', 'ax', 'eax'), ('rcx', 'cl', 'cx', 'ecx'), ('rdx', 'dl', 'dx', 'edx'), ('rbx', 'bl', 'bx', 'ebx'),
                        ('rsp', 'spl', 'sp', 'esp'), ('rbp', 'bpl', 'bp', 'ebp'), ('rsi', 'sil', 'si', 'esi'), ('rdi', 'dil', 'di', 'edi')):
    NAME.update({n8: (f, 8), n16: (f, 16), n32: (f, 32), f: (f, 64)})
for i in range(8, 16):
    NAME.update({f'r{i}b': (f'r{i}', 8), f'r{i}w': (f'r{i}', 16), f'r{i}d': (f'r{i}', 32), f'r{i}': (f'r{i}', 64)})
for f, h in (('rax', 'ah'), ('rcx', 'ch'), ('rdx', 'dh'), ('rbx', 'bh')):
    NAME[h] = (f, 'h')
BYNAME = {v: k for k, v in NAME.items()}
LEGACY = ('rax', 'rcx', 'rdx', 'rbx')            # the families with a high byte (no REX in the instruction)
FREE = [f for f in FAM if f not in ('rsp', 'r10', 'r11')]
COUNTERS = ['rbx', 'rbp', 'rsi', 'rdi', 'r8', 'r9', 'r12', 'r13', 'r14', 'r15']   # no instruction writes these implicitly
REG_RE = re.compile(r'\b(' + '|'.join(sorted(NAME, key=len, reverse=True)) + r')\b')
VREG_RE = re.compile(r'\b([xy]mm)(\d+)\b')


def rname(fam, w):
    return BYNAME[(fam, w)]


def width(tok):
    return NAME[tok][1] if tok in NAME else None


# ---- what an instruction does to the flags: (reads, defines, leaves undefined), and where it jumps ----
VEC_FLAGS = ('comiss', 'comisd', 'ucomiss', 'ucomisd', 'ptest', 'testps', 'testpd', 'pcmpestri', 'pcmpestrm', 'pcmpistri',
             'pcmpistrm', 'pcmpestriq', 'pcmpestrmq')
NO_FLAGS = {'mov', 'movzx', 'movsx', 'movsxd', 'lea', 'xchg', 'bswap', 'not', 'cbw', 'cwde', 'cdqe', 'cwd', 'cdq', 'cqo', 'nop',
            'crc32'}


def imm(t):
    return int(t, 0)


def effect(line, vec=False):
    """(reads, defines, undefined) of one line of assembly; vec: a line of a form on the vector unit"""
    p = line.split(None, 1)
    m, ops = p[0], [o.strip() for o in p[1].split(',')] if len(p) > 1 else []
    e = frozenset()
    if m.startswith('set') and m[3:] in CCF:
        return frozenset(CCF[m[3:]]), e, e
    if m.startswith('cmov') and m[4:] in CCF:
        return frozenset(CCF[m[4:]]), e, e
    if m.startswith('j') and m[1:] in CCF:
        return frozenset(CCF[m[1:]]), e, e
    if m in ('jmp', 'ret') or m in NO_FLAGS:
        return e, e, e
    if m in ('add', 'sub', 'cmp', 'neg'):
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
            # count 0: nothing changes; else CF SF ZF PF (CF alone for a rotate) are defined: defined after when
            # defined before. OF (and AF for a shift) may be undefined; CF past the width of 8 and 16 bits too
            u = {'O'} | (set() if rot else {'A'}) | ({'C'} if w in (8, 16) and not rot else set())
            return e, e, frozenset(u)
        n = imm(ops[1]) & (63 if w == 64 else 31)
        if n == 0:
            return e, e, e
        if rot:
            return e, frozenset('CO' if n == 1 else 'C'), frozenset('' if n == 1 else 'O')
        d, u = set('CPZS'), {'A'}
        (d if n == 1 else u).add('O')
        if w in (8, 16) and n >= w:
            d.discard('C'); u.add('C')
        return e, frozenset(d), frozenset(u)
    if m in ('rcl', 'rcr'):
        # they read CF. By CL: a count of 0 changes nothing; OF is defined for a count of 1 only
        w = width(ops[0])
        if ops[1] == 'cl':
            return frozenset('C'), e, frozenset('O')
        n = imm(ops[1]) & (63 if w == 64 else 31)
        n %= {8: 9, 16: 17}.get(w, 65)
        if n == 0:
            return frozenset('C'), e, frozenset('O')
        return frozenset('C'), frozenset('CO' if n == 1 else 'C'), frozenset('' if n == 1 else 'O')
    if m in ('shld', 'shrd'):
        w = width(ops[0])
        if ops[2] == 'cl':
            # (of 16 bits, a count past 16 leaves the result undefined: guard() puts `and cl, 15` first)
            return e, e, frozenset('OA')
        n = imm(ops[2]) & (63 if w == 64 else 31)
        assert n <= w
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
    if m in VEC_FLAGS or (m.startswith('v') and m[1:] in VEC_FLAGS):
        return e, ALL, e
    if vec:
        return e, e, e
    raise ValueError(f'seq.py: no flags known for {line!r}')


def reads_ok(state, lines, vec=False):
    for l in lines:
        if effect(l, vec)[0] & state:
            return False
        state = apply(state, l, vec)
    return True


def apply(state, line, vec=False):
    r, d, u = effect(line, vec)
    return (state - d) | u


# ---- the forms: gen.py's, by group ----
INT_GROUPS = ('alu', 'shift', 'rotate', 'shiftd', 'muldiv', 'muldiv64', 'bits')
VEC_GROUPS = ('ssemov', 'sselogic', 'ssefp', 'ssecmp', 'ssecvt', 'sseint', 'sse41', 'ssse3', 'sse3', 'sseshift', 'sseshuf',
              'sse42', 'avxmov', 'avxlogic', 'avxfp', 'avxcmp', 'avxcvt', 'avxint', 'avxshuf', 'avxshift', 'avxperm')
# (left out: FMA and the forms under another MXCSR, the differences known.txt lists, RCP and RSQRT, and DPPS and DPPD,
# whose NaN's sign and payload the specification leaves undefined: each would need its result's bits masked. And the
# float arithmetic of two sources (add, sub, mul, div, addsub, hadd, hsub): which NaN comes out of two is the C's
# operand order, clang's choice (known.txt's `addps nan`), and clang folds `x - 0.0` to x, so a signalling NaN goes
# through unquieted where a sequence has made the other operand a known zero. In a single form two NaNs seldom meet;
# in a sequence a compare's all-ones mask is a NaN, and the NaN's bits then reach an integer operation (`pslld`,
# `pcmpistrm`) as a plain wrong result. Measured on seeds 2 to 13 before they were left out: 14 functions, all this)
TWO_NAN = re.compile(r'v?(add|sub|mul|div)[ps][sd]|v?addsubp[sd]|v?h(add|sub)p[sd]')


def known_forms():
    out = set()
    for line in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'known.txt')):
        p = line.split('#')[0].split()
        if p:
            out.add(p[0])
    return out


def pool():
    known = known_forms()
    ints, vecs = [], []
    for group, name, lines, spec, tail, opts in gen.FORMS:
        if name in known or 'rcp' in name or 'rsqrt' in name or 'dpp' in name or opts.get('mxcsr') or any(TWO_NAN.fullmatch(l.split()[0]) for l in lines):
            continue
        if group in INT_GROUPS:
            ints.append((name, lines))
        elif group in VEC_GROUPS:
            vecs.append((name, lines))
    return ints, vecs


# a form's guard: what makes its result defined and keeps it from faulting (lines in the form's own registers)
def guard(name, lines):
    m = re.match(r'(i?div)(8|16|32|64)$', name)
    if m:
        op, w = m.group(1), int(m.group(2))
        d = lines[0].split()[1]                      # the divisor, BL BX EBX RBX
        if op == 'div':
            return ([f'or {d}, 1', 'movzx eax, al'] if w == 8 else [f'or {d}, 1', 'xor edx, edx']), lines
        ext = {8: 'cbw', 16: 'cwd', 32: 'cdq', 64: 'cqo'}[w]
        return [f'shr {d}, 1', f'or {d}, 2', ext], lines
    m = re.match(r'(bsf|bsr)(16|32|64)$', name)
    if m:
        src = lines[0].split(',')[1].strip()
        return [f'bts {src}, BIT{int(m.group(2))}'], lines
    if re.match(r'sh[lr]d16_cl$', name):
        return ['and cl, 15'], lines
    return [], lines


class Gen:
    def __init__(self, seed, k):
        self.r = random.Random(seed * 1000003 + k)
        self.k = k
        self.labels = 0
        self.vec = False

    def label(self, what):
        self.labels += 1
        return f'.L{self.k}_{what}{self.labels}'

    # a form, its registers renamed: the general registers it names (but RAX and RDX, which some name of themselves,
    # and CL as a count) to any of `free`; XMM1-15 to any other
    def instance(self, name, lines, free, vec):
        pre, lines = guard(name, lines)
        text = pre + lines
        legacy = any(re.search(r'\b[abcd]h\b', l) for l in text)
        fams = []
        for l in text:
            for t in REG_RE.findall(l):
                f = NAME[t][0]
                if f not in fams:
                    fams.append(f)
        count_cl = any(re.match(r'(sh[lr]d?|sar|r[oc][lr])\b', l) and l.rstrip().endswith(', cl') for l in text)
        keep = {'rax', 'rdx'} | ({'rcx'} if count_cl or 'pcmp' in name else set())
        to = {}
        for f in fams:
            if f in keep:
                to[f] = f
                continue
            cand = [c for c in free if c not in ('rsp',)]
            if legacy:
                cand = [c for c in cand if c in LEGACY]
            if re.match(r'i?div', name):
                cand = [c for c in cand if c != 'rdx' and (c != 'rax' or name.startswith('div'))]
            to[f] = self.r.choice(cand)
        def ren(l):
            l = REG_RE.sub(lambda mt: rname(to[NAME[mt.group(1)][0]], NAME[mt.group(1)][1]), l)
            return l
        out = [ren(l) for l in text]
        if vec:
            xs = sorted({int(n) for l in out for _, n in VREG_RE.findall(l)})
            fixed0 = 0 in xs or re.search(r'blendv|pcmp[ei]strm', name)
            pick = self.r.sample(range(1, 16) if fixed0 else range(16), len([x for x in xs if not (fixed0 and x == 0)]))
            xm = dict(zip([x for x in xs if not (fixed0 and x == 0)], pick))
            if fixed0:
                xm[0] = 0
            out = [VREG_RE.sub(lambda mt: f'{mt.group(1)}{xm[int(mt.group(2))]}', l) for l in out]
        bits = re.search(r'BIT(\d+)', ' '.join(out))
        if bits:
            out = [l.replace(bits.group(0), str(self.r.randrange(int(bits.group(1))))) for l in out]
        return out

    def reader(self, state, free):
        """an instruction that reads defined flags, or None"""
        ok = [cc for cc in gen.CC if not (set(CCF[cc]) & state)]
        kinds = []
        if ok:
            kinds += ['set', 'cmov', 'cmov']
        if 'C' not in state:
            kinds += ['adc', 'cmc']
        if not (set('CPAZS') & state) and 'rax' in free:
            kinds.append('lahf')
        if not kinds:
            return None
        k = self.r.choice(kinds)
        if k == 'set':
            f = self.r.choice(free)
            return [f'set{self.r.choice(ok)} {rname(f, 8)}']
        if k == 'cmov':
            w = self.r.choice((32, 64, 16))
            return [f'cmov{self.r.choice(ok)} {rname(self.r.choice(free), w)}, {rname(self.r.choice(free), w)}']
        if k == 'adc':
            w = self.r.choice((8, 16, 32, 64))
            op = self.r.choice(('adc', 'sbb'))
            src = self.r.choice([rname(self.r.choice(free), w)] * 3 + (['-5'] if w == 64 else []))
            return [f'{op} {rname(self.r.choice(free), w)}, {src}']
        if k == 'cmc':
            return ['cmc']
        return ['lahf']

    def straight(self, state, free, ints, vecs):
        """one unit of a block: a form, a flag reader, or a move that sets a count"""
        x = self.r.random()
        if x < 0.17:
            r = self.reader(state, free)
            if r:
                return r, False
        if x < 0.25:
            f = self.r.choice(free)
            v = self.r.choice((0, 1, 2, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 0x80000000, 0xffffffff, self.r.randrange(256)))
            return [f'mov {rname(f, 32)}, {v}'], False
        v = bool(vecs) and x < 0.45
        while True:
            name, lines = self.r.choice(vecs if v else ints)
            o = self.instance(name, lines, free, v)
            if reads_ok(state, o, v):
                return o, v

    def block(self, n, state, free, ints, vecs, depth):
        """n units from a flag state (the set of undefined flags); returns (lines, state after)"""
        out = []
        for _ in range(n):
            x = self.r.random()
            if depth < 2 and x < 0.09:
                o, state = self.diamond(state, free, ints, vecs, depth)
            elif depth < 2 and x < 0.15:
                o, state = self.loop(state, free, ints, vecs, depth)
            else:
                o, v = self.straight(state, free, ints, vecs)
                for l in o:
                    state = apply(state, l, v)
            out += o
        return out, state

    def diamond(self, state, free, ints, vecs, depth):
        ok = [cc for cc in gen.CC if not (set(CCF[cc]) & state)]
        if not ok:
            # (no flag defined: a compare first)
            a, b = self.r.sample(free, 2)
            w = self.r.choice((8, 16, 32, 64))
            pre = [f'cmp {rname(a, w)}, {rname(b, w)}']
            state = apply(state, pre[0])
            ok = list(gen.CC)
        else:
            pre = []
        cc = self.r.choice(ok)
        els, end = self.label('else'), self.label('end')
        t, ts = self.block(self.r.randint(1, 6), state, free, ints, vecs, depth + 1)
        if self.r.random() < 0.3:
            return pre + [f'j{cc} {end}'] + t + [f'{end}:'], ts | state
        e, es = self.block(self.r.randint(1, 6), state, free, ints, vecs, depth + 1)
        return pre + [f'j{cc} {els}'] + t + [f'jmp {end}', f'{els}:'] + e + [f'{end}:'], ts | es

    def loop(self, state, free, ints, vecs, depth):
        cands = [c for c in COUNTERS if c in free]
        if not cands:
            return [], state
        c = self.r.choice(cands)
        inner = [f for f in free if f != c]
        w = self.r.choice((32, 64))
        cr = rname(c, w)
        big = depth == 0 and self.r.random() < 0.2
        n = self.r.randint(257, 700) if big else self.r.randint(1, 5)
        top, out = self.label('top'), self.label('out')
        kind = self.r.choice(('dec', 'sub', 'cmp', 'lea', 'top'))
        # a few instructions that write no flag between the counter's update and the jump: the jump's flags from
        # further back
        def gap():
            o = []
            for _ in range(self.r.choice((0, 0, 1, 2))):
                f = self.r.choice(inner)
                o.append(self.r.choice((f'mov {rname(f, 32)}, {rname(self.r.choice(inner), 32)}', f'lea {rname(f, 64)}, [{rname(self.r.choice(inner), 64)}+7]',
                                        f'not {rname(f, 16)}', f'bswap {rname(f, 64)}')))
            return o
        if kind == 'dec':
            head, foot = [f'mov {rname(c, 32)}, {n}', f'{top}:'], [f'dec {cr}'] + gap() + [f'jnz {top}']
        elif kind == 'sub':
            head, foot = [f'mov {rname(c, 32)}, {n}', f'{top}:'], [f'sub {cr}, 1'] + gap() + [f'jne {top}']
        elif kind == 'cmp':
            head, foot = [f'mov {rname(c, 32)}, 0', f'{top}:'], [f'inc {cr}', f'cmp {cr}, {n}'] + gap() + [f'{self.r.choice(("jb", "jne", "jl"))} {top}']
        elif kind == 'lea':
            head, foot = [f'mov {rname(c, 32)}, {n}', f'{top}:'], [f'lea {rname(c, 64)}, [{rname(c, 64)}-1]', f'test {cr}, {cr}'] + gap() + [f'jnz {top}']
        else:
            head, foot = [f'mov {rname(c, 32)}, {n}', f'{top}:', f'test {cr}, {cr}', f'jz {out}'], [f'dec {cr}', f'jmp {top}', f'{out}:']
        # the flags at the top of the body: from before the loop, or from the last round's foot (what it does not
        # define stays as the body left it: taken as undefined)
        back = ALL
        for l in foot:
            if not l.endswith(':') and not l.startswith(('j',)):
                back = apply(back, l)
        enter = state | back
        for l in head:
            if not l.endswith(':') and not l.startswith('j'):
                enter = apply(enter, l)
        body, bs = self.block(self.r.randint(2, 8) if not big else self.r.randint(2, 6), enter, inner, ints, vecs if not big else vecs, depth + 1)
        after = bs
        for l in foot:
            if not l.endswith(':') and not l.startswith('j'):
                after = apply(after, l)
        # (the test at the top: the loop leaves from there)
        return head + body + foot, enter if kind == 'top' else after

    def function(self, ints, vecs):
        use_vec = self.r.random() < 0.3
        state = ALL
        out = []
        if self.r.random() < 0.5:
            out.append('sahf')
            state = apply(state, 'sahf')
        o, state = self.block(self.r.randint(5, 30), state, list(FREE), ints, vecs if use_vec else [], 0)
        return out + o


# ---- the flow analysis: which flags are undefined at each line, on every path ----
def analyse(lines, vecline=None):
    """lines: the function's (labels end with ':'). Returns the flags undefined at its end, after checking that no
    line reads a flag undefined on some way to it. vecline(i): whether line i is a form of the vector unit"""
    at = {l[:-1]: i for i, l in enumerate(lines) if l.endswith(':')}
    n = len(lines)
    succ = []
    for i, l in enumerate(lines):
        m = l.split()[0] if not l.endswith(':') else ''
        if m == 'jmp':
            succ.append([at[l.split()[1]]])
        elif m.startswith('j'):
            succ.append([i + 1, at[l.split()[1]]])
        else:
            succ.append([i + 1])
    inn = [None] * (n + 1)
    inn[0] = ALL
    work = [0]
    while work:
        i = work.pop()
        if i >= n:
            continue
        s = inn[i]
        l = lines[i]
        o = s if l.endswith(':') else apply(s, l, vecline(i) if vecline else False)
        for j in succ[i]:
            new = o if inn[j] is None else inn[j] | o
            if new != inn[j]:
                inn[j] = new
                work.append(j)
    for i, l in enumerate(lines):
        if inn[i] is None or l.endswith(':'):
            continue
        r = effect(l, vecline(i) if vecline else False)[0]
        if r & inn[i]:
            raise ValueError(f'line {i} {l!r} reads {"".join(sorted(r & inn[i]))}, undefined there')
    return inn[n] if inn[n] is not None else ALL


# ---- the fixed cases: sequences that once differed, minimized (the findings of seq.sh), and a few by hand ----
CASES = [
    # a carry kept through inc and dec and a loop, read after it
    ('carry_through_loop', ['stc', 'mov ebx, 3', '.Ltop:', 'inc rsi', 'dec ebx', 'jnz .Ltop', 'adc rdi, rsi']),
    # a flag from before a diamond whose sides write none
    ('flag_past_diamond', ['cmp rsi, rdi', 'jz .Lelse', 'mov ebx, 1', 'jmp .Lend', '.Lelse:', 'bswap rbx', '.Lend:', 'setb cl', 'cmovl rax, rbx']),
    # seed 3, s_272: a rotate by CL of 0 keeps CF, which sbb reads from the round before; the loop runs past 256
    # rounds and its function is entered again with the flags it holds live (the lifter took the rotate as a write)
    ('rotate_cl0_keeps_carry', ['and ecx, 0x41', 'test rax, r8', 'mov ebx, 0', '.Ltop:', 'ror r12, cl', 'sbb r14b, al', 'inc ebx',
                                'cmp ebx, 648', 'jl .Ltop']),
]


def read_cases(path):
    """a file of functions: `= <name>` starts one, then its lines (a file without `=` is one function, `min`)"""
    out = []
    for l in open(path):
        l = l.strip()
        if not l or l.startswith('#'):
            continue
        if l.startswith('= '):
            out.append((l[2:], []))
        else:
            if not out:
                out.append(('min', []))
            out[-1][1].append(l)
    return out


VEC_MN = None


def is_vec(l):
    global VEC_MN
    if VEC_MN is None:
        VEC_MN = {x.split()[0] for _, ls in pool()[1] for x in ls}
    return not l.endswith(':') and l.split()[0] in VEC_MN


def functions(seed, count, cases=None):
    """[(name, lines, undefined at the end, vec)]: the cases (CASES, or those of a file), then the random functions"""
    ints, vecs = pool()
    out = []
    for name, lines in (read_cases(cases) if cases else CASES):
        out.append((f'c_{name}', [re.sub(r'\.L(\w+)', rf'.Lc_{name}_\1', l) for l in lines]))
    for k in range(count):
        g = Gen(seed, k)
        out.append((f's_{k}', g.function(ints, vecs)))
    res = []
    for name, lines in out:
        vl = [is_vec(l) for l in lines]
        undef = analyse(lines, lambda i: vl[i])
        res.append((name, lines, undef, any(vl)))
    return res


def write_asm(seed, count, path, cases=None):
    fs = functions(seed, count, cases)
    out = ['# generated by tools/proofs/x86/seq.py: the test functions', '.intel_syntax noprefix', '.text', '.globl _start', '_start: ret']
    for name, lines, undef, vec in fs:
        out += [f'.globl {name}', f'{name}:'] + [(l if l.endswith(':') else ' ' + l) for l in lines]
        out += [' seto r10b', ' mov r11, rax', ' lahf', ' ret']
    open(path, 'w').write('\n'.join(out) + '\n')
    with open(path + '.meta', 'w') as f:
        for name, lines, undef, vec in fs:
            f.write(f'{name} {"".join(sorted(undef)) or "-"} {int(vec)} {len([l for l in lines if not l.endswith(":")])}\n')


def write_glue(meta, nm, path):
    at = {}
    for line in open(nm):
        p = line.split()
        if len(p) == 3 and (p[2].startswith('s_') or p[2].startswith('c_')):
            at[p[2]] = int(p[0], 16)
    rows = [l.split() for l in open(meta)]
    ah = {'C': 1, 'P': 4, 'A': 16, 'Z': 64, 'S': 128}
    out = ['// generated by tools/proofs/x86/seq.py: each function, where the lifter put its C, and the flags it leaves undefined',
           '#ifdef FORM_TABLE', 'extern void ' + ','.join(f'{r[0]}(void)' for r in rows) + ';',
           '// ah: the bits of AH (lahf) not compared; of: OF (seto r10b) not compared',
           'static const struct Seq { const char *name; void (*lifted)(Cpu *); void (*native)(void); unsigned ah, of, vec, lines; } seqs[] = {']
    for name, undef, vec, n in rows:
        m = sum(v for k, v in ah.items() if k in undef)
        out.append(f'  {{"{name}",f_{at[name]:x},{name},0x{m:x},{int("O" in undef)},{vec},{n}}},')
    out += ['};', '#endif', '#ifdef FORM_LIFTED',
            'static void (*const lifted_forms[])(Cpu *) = {' + ','.join(f'f_{at[r[0]]:x}' for r in rows) + '};', '#endif']
    open(path, 'w').write('\n'.join(out) + '\n')


def valid(lines):
    labels = {l[:-1] for l in lines if l.endswith(':')}
    for l in lines:
        p = l.split()
        if p[0].startswith('j') and p[1] not in labels:
            return False
    try:
        analyse(lines, lambda i: is_vec(lines[i]))
    except ValueError:
        return False
    return True


def minimize(path):
    """seq.sh min: delta debugging. Each try is `seq.sh one` (assembled, lifted, built, run) on a file of lines, in
    $SEQ_OUT; a try that runs over 20 s (a loop whose counter is gone) is taken as no difference"""
    import subprocess
    lines = [l for _, ls in read_cases(path) for l in ls]
    tries = 0

    def differs(ls):
        nonlocal tries
        tries += 1
        f = os.environ['SEQ_OUT'] + '.txt'
        open(f, 'w').write('\n'.join(ls) + '\n')
        try:
            r = subprocess.run(['timeout', '20', os.environ['SEQ_SH'], 'one', os.environ['SEQ_OUT'], f, '300'], capture_output=True)
        except Exception:
            return False
        return r.returncode == 0
    if not differs(lines):
        sys.exit('seq.py: the function does not differ alone')
    n = max(1, len(lines) // 2)
    while n >= 1:
        k, cut = 0, False
        while k < len(lines):
            cand = lines[:k] + lines[k + n:]
            if cand and valid(cand) and differs(cand):
                lines, cut = cand, True
                print(f'seq.py: {len(lines)} lines', file=sys.stderr)
            else:
                k += n
        if not cut:
            n //= 2
    print('\n'.join(lines))
    print(f'# {tries} tries', file=sys.stderr)


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['asm'] and len(a) in (4, 5):
        write_asm(int(a[1], 0), int(a[2]), a[3], a[4] if len(a) == 5 else None)
    elif a[:1] == ['index'] and len(a) == 2:
        # (where a function is in the table: its states are made from that, seq.c's PROOFS_SEQ_K)
        names = [f'c_{n}' for n, _ in CASES]
        print(names.index(a[1]) if a[1] in names else len(CASES) + int(a[1][2:]))
    elif a[:1] == ['min'] and len(a) == 2:
        minimize(a[1])
    elif a[:1] == ['glue'] and len(a) == 4:
        write_glue(a[1], a[2], a[3])
    elif a[:1] == ['show'] and len(a) == 4:
        for name, lines, undef, vec in functions(int(a[1], 0), int(a[2])):
            if name == a[3]:
                print('\n'.join(lines))
                print(f'# undefined at the end: {"".join(sorted(undef)) or "none"}')
    else:
        sys.exit(__doc__)
