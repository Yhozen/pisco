#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# summarize.py <lifted.c> <out.c> [<wrapped.c> [<abi.c> sysv|win64]]: the register-summary experiment
# (docs/research/register-summaries.md).
#
# Reads the lifter's C, computes for each function it can analyse a summary (the registers it reads before writing,
# the ones it may write, and which of those its direct callers read afterwards), and writes the same C plus, per
# such function, a specialised copy s_<addr> that takes those registers as arguments and returns them, holding
# every register in a local array (which clang's SROA turns into SSA values, i.e. wasm locals). The original
# f_<addr>(Cpu*) stays for every other caller (the runtime's dispatch, indirect calls); its direct calls go to the
# specialised copies too, with everything treated as live at its return. <wrapped.c> goes further: each analysed
# f_<addr>(Cpu*) becomes a wrapper that loads what the function reads, calls a copy w_<addr> that returns every
# register the function may write, and stores those back: the Cpu struct is touched at the boundary only.
#
# It is a proof of concept over the lifter's text, not a lifter pass: a function is analysed only if, apart from
# its resume prelude and its direct calls, it never names `c` (no rt_call, no helper that reads c->r, no vectors,
# no x87) and its callees are analysed too. Flags need nothing: the lifter keeps them in a local already.
import re, sys

ALL = frozenset(range(16))
RSP = 4
REG = re.compile(r'R\[(\d+|RSP)\]')
DEF = re.compile(r'R\[(\d+|RSP)\]\s*(=(?!=)|\+=|-=|\|=|&=|\^=)')
CALL = re.compile(r'\bf_([0-9a-f]+)\(c\);')
LABEL = re.compile(r'^L_([0-9a-f]+):;')
GOTO = re.compile(r'goto L_([0-9a-f]+);')
PRELUDE = re.compile(r'^void f_([0-9a-f]+)\(Cpu\*__restrict c\)\{Flags f=\{0\};\(void\)f;(?:if\(__builtin_expect\(c->resume.*?rt_unimpl\(at\);\})?goto L_([0-9a-f]+);$')

def reg(s): return RSP if s == 'RSP' else int(s)

def parse(src):
    fns, order, cur = {}, [], None
    for line in src.split('\n'):
        m = PRELUDE.match(line)
        if m: cur = {'addr': m.group(1), 'head': line, 'start': m.group(2), 'lines': []}; continue
        if cur is not None:
            if line == '}': fns[cur['addr']] = cur; order.append(cur['addr']); cur = None
            else: cur['lines'].append(line)
    return fns, order

def eligible(fn):
    for l in fn['lines']:
        rest = CALL.sub('', l)
        if re.search(r'\bc\b', rest) or 'switch' in rest or re.search(r'\brt_(?!trap|unimpl)', rest) or 'X[' in rest: return False
    return True

def line_info(l):
    """uses, defs (killing), calls, succ-kind for one line of lifted C"""
    uses, defs, maydefs = set(), set(), set()
    for m in REG.finditer(l): uses.add(reg(m.group(1)))
    cond = l.startswith('if(') and '{goto' not in l   # an assignment under a condition does not kill
    for m in DEF.finditer(l):
        r = reg(m.group(1))
        (maydefs if cond else defs).add(r)
        if m.group(2) == '=':
            # a plain assignment: its target is not a use unless the register is also read elsewhere in the line
            if len(re.findall(r'R\[%s\]' % re.escape(m.group(1)), l)) == 1 and not (r == RSP and ('PUSH' in l or 'POP' in l)): uses.discard(r)
    if 'PUSH64' in l or 'POP64' in l: uses.add(RSP); defs.add(RSP)
    calls = CALL.findall(l)
    return uses, defs | maydefs, defs, calls

def analyse(fns, names, kept=None):
    info = {a: [line_info(l) for l in fns[a]['lines']] for a in names}
    may = {a: set() for a in names}
    changed = True
    while changed:
        changed = False
        for a in names:
            w = set().union(*[i[1] for i in info[a]]) if info[a] else set()
            for i in info[a]:
                for y in i[3]: w |= may[y]
            if w - may[a]: may[a] |= w; changed = True
    results = {a: set() if kept else {RSP} for a in names}
    params = {a: {RSP} for a in names}
    def live(a, exit_live):
        ls, lines = info[a], fns[a]['lines']
        labels = {}
        for k, l in enumerate(lines):
            m = LABEL.match(l)
            if m: labels[m.group(1)] = k
        n = len(ls); live_in = [set() for _ in range(n)]; after = [set() for _ in range(n)]
        changed = True
        while changed:
            changed = False
            for k in range(n - 1, -1, -1):
                l = lines[k]; out = set()
                ends = 'return' in l or (l.startswith('goto ') ) or l.startswith('rt_trap') or l.startswith('rt_unimpl')
                if 'return' in l: out |= exit_live
                for t in GOTO.findall(l): out |= live_in[labels[t]]
                if not ends and k + 1 < n: out |= live_in[k + 1]
                uses, _, kills, calls = ls[k]
                cur = set(out)
                if calls:   # `PUSH64(ret);f_Y(c);` [return;]: the push, then the call's arguments and results
                    y = calls[0]
                    cur = (cur - results[y]) | params[y]
                    after[k] = set(out)
                    cur = (cur - kills) | uses
                    cur |= {RSP}
                else:
                    cur = (cur - kills) | uses
                if cur != live_in[k]: live_in[k] = cur; changed = True
        start = labels[fns[a]['start']]
        return live_in[start], [(ls[k][3][0], after[k]) for k in range(n) if ls[k][3]]
    for _ in range(50):
        want = {a: set() for a in names}
        new_params = {}
        for a in names:
            for ctx_exit in (ALL, results[a]):
                entry, sites = live(a, ctx_exit)
                # a result some path leaves unwritten is live at the entry already (it is live at the return)
                if ctx_exit is not ALL: new_params[a] = entry | {RSP} | (kept[a] if kept else set())
                for y, aft in sites: want[y] |= aft
        new_results = {a: (may[a] & want[a]) - kept[a] if kept else (may[a] & want[a]) | {RSP} for a in names}
        if new_results == results and new_params == params: break
        results, params = new_results, new_params
    # --wrap: the state an outside caller sees is everything the function may write, so its copy for them
    # takes what is live at its entry when only those are live at its return
    wrap = {a: live(a, may[a] | {RSP})[0] | {RSP} for a in names}
    return may, params, results, wrap

def emit(src, fns, order, names, params, results, may=None, wrap=None, kept=None):
    out = []
    def call_sub(l):
        def rep(m):
            y = m.group(1)
            if y not in names: return m.group(0)
            args = ','.join('R[%d]' % r for r in sorted(params[y]))
            rs = sorted(results[y])
            back = 'R[4]+=8;' if kept else ''   # the copy does not return rsp: it left it 8 above where it got it
            if len(rs) == 0: return 's_%s(%s);%s' % (y, args, back)
            if len(rs) == 1: return 'R[%d]=s_%s(%s);%s' % (rs[0], y, args, back)
            return '{S_%s o=s_%s(%s);%s}%s' % (y, y, args, ''.join('R[%d]=o.r%d;' % (r, r) for r in rs), back)
        return CALL.sub(rep, l)
    for a in names:
        rs = sorted(results[a])
        if len(rs) > 1: out.append('typedef struct { %s } S_%s;' % (' '.join('u64 r%d;' % r for r in rs), a))
        ret = 'void' if not rs else 'u64' if len(rs) == 1 else 'S_%s' % a
        out.append('static %s s_%s(%s);' % (ret, a, ','.join('u64 a%d' % r for r in sorted(params[a]))))
    decls = '\n'.join(out)
    text = src
    # rewrite direct calls inside the original functions that were analysed
    for a in order:
        if a not in names: continue   # an unanalysed caller keeps f_Y(c): its liveness is unknown
        old = fns[a]['head'] + '\n' + '\n'.join(fns[a]['lines']) + '\n}'
        new = fns[a]['head'] + '\n' + '\n'.join(call_sub(l) for l in fns[a]['lines']) + '\n}'
        text = text.replace(old, new, 1)
    spec = ['#undef R', '#define R rr']
    def copy(name, a, ps, rs, sname, guard=''):
        ret = 'void' if not rs else 'u64' if len(rs) == 1 else sname
        retv = '' if not rs else 'R[%d]' % rs[0] if len(rs) == 1 else '(%s){%s}' % (sname, ','.join('R[%d]' % r for r in rs))
        spec.append('static %s %s(%s){u64 rr[16]={0};%sFlags f={0};(void)f;goto L_%s;' % (
            ret, name, ','.join('u64 a%d' % r for r in ps), ''.join('rr[%d]=a%d;' % (r, r) for r in ps), fns[a]['start']))
        for l in fns[a]['lines']:
            spec.append(call_sub(l).replace('return;', '%sreturn %s;' % (guard, retv)))
        spec.append('}')
    for a in names:
        # what the copy does not return it must have left as it found it (rsp: 8 above); it traps if it did not
        guard = 'if(__builtin_expect(%s,0))rt_trap(0x%sull);' % ('|'.join('(R[%d]!=a%d%s)' % (r, r, '+8' if r == RSP else '') for r in sorted(kept[a])), a) if kept else ''
        copy('s_%s' % a, a, sorted(params[a]), sorted(results[a]), 'S_%s' % a, guard)
    if wrap:
        for a in names:
            rs = sorted(may[a] | {RSP}); spec.append('typedef struct { %s } W_%s;' % (' '.join('u64 r%d;' % r for r in rs), a))
            copy('w_%s' % a, a, sorted(wrap[a]), rs, 'W_%s' % a)
    spec += ['#undef R', '#define R (c->r)']
    if wrap:   # the f_ an outside caller enters: its state into locals, the copy, its state back (resuming: the original)
        for a in names:
            rs = sorted(may[a] | {RSP}); ps = sorted(wrap[a])
            text = text.replace('void f_%s(Cpu*__restrict c){' % a, 'void fo_%s(Cpu*__restrict c){' % a, 1)
            call = 'w_%s(%s)' % (a, ','.join('R[%d]' % r for r in ps))
            back = 'R[%d]=%s;' % (rs[0], call) if len(rs) == 1 else '{W_%s o=%s;%s}' % (a, call, ''.join('R[%d]=o.r%d;' % (r, r) for r in rs))
            spec.append('void f_%s(Cpu*__restrict c){if(__builtin_expect(c->resume!=0,0)){fo_%s(c);return;}%s}' % (a, a, back))
        decls += '\n' + '\n'.join('static void fo_%s(Cpu*c);' % a for a in names)
    # declarations after the forward declarations of the f_ functions, specialised copies before the tables
    if wrap: text = text.replace('\nvoid fo_', '\nstatic void fo_')
    head_end = text.index('\n', text.index('#include "cpu.h"')) + 1
    text = text[:head_end] + decls + '\n' + text[head_end:]
    tables = text.index('const unsigned fn_count')
    return text[:tables] + '\n'.join(spec) + '\n' + text[tables:]

def main():
    src = open(sys.argv[1]).read()
    fns, order = parse(src)
    names = {a for a in order if eligible(fns[a])}
    changed = True
    while changed:   # a function is analysed only if all its direct callees are
        changed = False
        for a in list(names):
            if any(y not in names for l in fns[a]['lines'] for y in CALL.findall(l)): names.discard(a); changed = True
    may, params, results, wrap = analyse(fns, names)
    fmt = lambda s: ','.join(['rax', 'rcx', 'rdx', 'rbx', 'rsp', 'rbp', 'rsi', 'rdi', 'r8', 'r9', 'r10', 'r11', 'r12', 'r13', 'r14', 'r15'][r] for r in sorted(s))
    for a in order:
        if a in names: print('f_%s  args %-28s returns %-24s may write %s' % (a, fmt(params[a]), fmt(results[a]), fmt(may[a])), file=sys.stderr)
        else: print('f_%s  not analysed (kept as Cpu*)' % a, file=sys.stderr)
    open(sys.argv[2], 'w').write(emit(src, fns, order, names, params, results))
    if len(sys.argv) > 3: open(sys.argv[3], 'w').write(emit(src, fns, order, names, params, results, may, wrap))
    if len(sys.argv) > 5:   # <abi.c> sysv|win64: the copies keep the ABI's callee-saved registers and rsp, checked at each return
        saved = {'sysv': {3, 5, 12, 13, 14, 15}, 'win64': {3, 5, 6, 7, 12, 13, 14, 15}}[sys.argv[5]]
        kept = {a: (may[a] & saved) | {RSP} for a in names}
        may, params, results, wrap = analyse(fns, names, kept)
        for a in order:
            if a in names: print('f_%s  abi: args %-28s returns %-12s keeps %s' % (a, fmt(params[a]), fmt(results[a]) or '-', fmt(kept[a])), file=sys.stderr)
        open(sys.argv[4], 'w').write(emit(src, fns, order, names, params, results, kept=kept))

main()
