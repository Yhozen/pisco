#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The prover's part of `tools/proofs/run.sh x86`.

  prove.py <out dir> <cbmc> <jobs> <seconds for a multiplication or a division> [unit ...]

Runs CBMC on every unit of gen.py, <jobs> at a time. A form that fails is then run alone with --trace, for the
registers the prover fails it from, and those registers are run on this machine's CPU (<out>/native case, when
run.sh built it): the line says what the CPU, the manual and the lifted C leave. Three kinds of failure:

  result   the lifted C leaves a register or a flag the manual does not (bits the manual leaves undefined aside)
  stop     the lifted C stops (rt_trap) where the manual has no fault, or goes on where the manual has one (#DE)
  ub       the lifted C, or rt/cpu.h under it, does what C leaves undefined (CBMC's own checks: a shift by the
           width or more, a signed overflow, a division by zero)

A multiplication or a division is a unit of its own, run with a limit of seconds. One that is not finished is run
again without the assertion on the registers' values (harness.c NO_RESULT): where it stops and what C leaves
undefined need no multiplier.

Writes <out>/findings.txt and <out>/times.txt. The forms that fail today are listed in known.txt with their kinds:
exit status 1 when a run's list is another one (a new failure, or a known one that is gone: take it off the list)."""
import concurrent.futures
import os
import re
import subprocess
import sys
import time

import gen

sys.path.insert(0, os.path.dirname(os.path.abspath(os.path.dirname(__file__))))
import cache  # noqa: E402  (tools/proofs/cache.py)

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
KEPT = set()   # the logs of runs kept from before (cache.py)
RESULT = re.compile(r'^\[(\S+)\] line \d+ (.*): (SUCCESS|FAILURE)$')
REGS = ['rax', 'rcx', 'rdx', 'rbx', 'rsp', 'rbp', 'rsi', 'rdi', 'r8', 'r9', 'r10', 'r11', 'r12', 'r13', 'r14', 'r15']
INPUT = re.compile(r'^  in\[(\d+)l?\]=(\d+)ul? ')


def cbmc(out, tool, define, log, seconds, trace=False, hard=False, more=()):
    """One run. Returns (status, seconds, [(property, text, passed)]): status is proved, failed, timeout or error.
    hard: with CaDiCaL (see cadical below)."""
    cmd = [tool, os.path.join(HERE, 'harness.c'), '-I', os.path.join(out, 'stub'), '-I', os.path.join(ROOT, 'rt'), '-I', HERE,
           f'-DLIFTED="{out}/forms.c"', f'-DGLUE="{out}/glue.h"', define, '-D__builtin_parity=pisco_parity',
           '--function', 'prove', '--unwind', '66', '--unwinding-assertions', '--no-pointer-check', '--no-bounds-check',
           '--object-bits', '16'] + (['--trace'] if trace else []) + (['--sat-solver', 'cadical'] if hard else []) + list(more)

    def prover():
        start = time.time()
        with open(log, 'w') as f:
            try:
                code = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, timeout=seconds).returncode
            except subprocess.TimeoutExpired:
                return 'timeout', time.time() - start, []
        took = time.time() - start
        results = [(m.group(1), m.group(2), m.group(3) == 'SUCCESS') for m in map(RESULT.match, open(log, errors='replace')) if m]
        if code not in (0, 10) or not results:
            return 'error', took, results
        return ('proved' if code == 0 else 'failed'), took, results
    # a run CBMC answered before, on the same C and options, is not run again (../cache.py)
    result, kept = cache.run('x86', tool, cmd[1:], log, seconds, [out, ROOT, HERE], prover)
    if kept:
        KEPT.add(log)
    return result


def cadical(unit):
    """The SAT solver for a unit. CBMC's own MiniSat is the faster one on most units (40 s against 75 s on the
    first) and on the divisions, which CaDiCaL does not finish in 120 s; CaDiCaL proves the 16- and 32-bit
    multiplications, which MiniSat does not finish in 150 s."""
    return unit.startswith(gen.HARD) and 'mul' in unit.split('_', 1)[1]


def kind_of(prop, text=''):
    if prop.startswith('prove.assertion'):
        return 'stop' if text.endswith(' goes-on') else 'result'
    if prop.startswith('rt_trap.') or prop.startswith('rt_unimpl.') or prop.startswith('rt_call.') or prop.startswith('rt_dispatch.'):
        return 'stop'
    return 'ub'


def traces(log):
    """The registers each failed property's trace starts from: {property: [16 values]}"""
    found, prop, regs = {}, None, {}
    for line in open(log, errors='replace'):
        if line.startswith('Trace for '):
            prop, regs = line[len('Trace for '):].strip().rstrip(':'), {}
        elif prop:
            m = INPUT.match(line)
            if m:
                regs[int(m.group(1))] = int(m.group(2))
            elif line.startswith('Violated property') and prop not in found:
                found[prop] = [regs.get(i, 0) for i in range(16)]
    return found


def main():
    out, tool, jobs, hard = os.path.abspath(sys.argv[1]), sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    logs = os.path.join(out, 'logs')
    os.makedirs(logs, exist_ok=True)
    units = [u for u in gen.UNITS if not sys.argv[5:] or u[0] in sys.argv[5:]]
    addr = {}   # f_<address> -> form, from the glue
    for m in re.finditer(r'^#define lifted_(\S+) (f_[0-9a-f]+)$', open(os.path.join(out, 'glue.h')).read(), re.M):
        addr[m.group(2)] = m.group(1)
    started = time.time()

    def unit_run(u):
        name, forms = u
        is_hard = name.startswith(gen.HARD)   # a form alone: its trace at once
        return u, cbmc(out, tool, f'-DPROVE_{name}', os.path.join(logs, name + '.log'), hard if is_hard else 1800, trace=is_hard, hard=cadical(name))
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        first = list(pool.map(unit_run, units))

    proved, again, alone, unfinished, properties, times = [], [], [], [], 0, []
    log_of = {}
    for (name, forms), (status, took, results) in first:
        times.append(f'{name} {len(forms)} forms {status} {took:.1f} s {len(results)} properties' + (' (kept from before)' if os.path.join(logs, name + '.log') in KEPT else ''))
        properties += len(results)
        if status == 'error':
            print(f'x86: {name}: CBMC gave no result, see {logs}/{name}.log')
            return 2
        if status == 'timeout':
            unfinished += forms
            continue
        if name.startswith(gen.HARD) and status == 'failed':
            alone.append((forms[0], (status, took, results)))
            log_of[forms[0]] = os.path.join(logs, name + '.log')
            continue
        bad = [(p, t) for p, t, ok in results if not ok]
        failed = {t.split(' ')[0] for p, t in bad if p.startswith('prove.assertion')} | {addr[p.split('.')[0]] for p, t in bad if p.split('.')[0] in addr}
        # a failure in a helper of rt/cpu.h or in rt_trap has no form's name on it: every form of the unit again
        if any(not p.startswith('prove.assertion') and p.split('.')[0] not in addr for p, t in bad):
            failed = set(forms)
        proved += [f for f in forms if f not in failed]
        again += [f for f in forms if f in failed]

    def form_run(f):
        return f, cbmc(out, tool, f'-DPROVE_ONE={f}', os.path.join(logs, 'one-' + f + '.log'), 1800, trace=True)

    # a form the solver did not finish: everything but the registers' values (harness.c NO_RESULT), which needs no
    # multiplier: where it stops, and what C leaves undefined
    def stop_run(f):
        return f, cbmc(out, tool, f'-DPROVE_ONE={f}', os.path.join(logs, 'stop-' + f + '.log'), hard, trace=True, more=['-DNO_RESULT'])
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        second = alone + list(pool.map(form_run, again))
        stops = list(pool.map(stop_run, unfinished))
    stops_proved = [f for f, (status, took, results) in stops if status == 'proved']
    for f, (status, took, results) in stops:
        if status == 'failed':
            second.append((f, (status, took, results)))
            log_of[f] = os.path.join(logs, 'stop-' + f + '.log')

    native = os.path.join(out, 'native')
    text = {f[1]: '; '.join(f[2]) for f in gen.FORMS}
    findings, report = {}, []
    for f, (status, took, results) in second:
        if status == 'proved':
            proved.append(f)
            continue
        if status != 'failed':
            print(f'x86: {f}: CBMC gave no result alone, see {logs}/one-{f}.log')
            return 2
        log = log_of.get(f, os.path.join(logs, 'one-' + f + '.log'))
        bad = [(p, t) for p, t, ok in results if not ok]
        kinds = sorted({kind_of(p, t) for p, t in bad})
        findings[f] = kinds
        report.append(f'{f} ({text[f]}): {" ".join(kinds)}' + (f'; its result not finished in {hard} s' if f in unfinished else ''))
        from_ = traces(log)
        shown = set()
        for p, t in bad:
            regs = from_.get(p)
            if kind_of(p, t) == 'ub':
                report.append(f'  C leaves it undefined: {t}' + (' (from' + ''.join(f' {REGS[i]}={v:x}' for i, v in enumerate(regs) if v and i != 4) + ')' if regs else ''))
            if regs and tuple(regs) not in shown and kind_of(p, t) != 'ub' and os.access(native, os.X_OK):
                shown.add(tuple(regs))
                run = subprocess.run([native, 'case', f] + [f'{v:x}' for v in regs], capture_output=True, text=True).stdout
                report += ['  ' + line for line in run.splitlines()[1:]]
    open(os.path.join(out, 'findings.txt'), 'w').write('\n'.join(report) + '\n')
    open(os.path.join(out, 'times.txt'), 'w').write('\n'.join(times) + '\n')

    known = {}
    for line in open(os.path.join(HERE, 'known.txt')):
        p = line.split('#')[0].split()
        kinds = [k for k in p[1:] if k not in ('wasm', 'either')]   # (wasm, either: native.sh's; not the prover's)
        if kinds:
            known[p[0]] = kinds
    ran = {f for u in units for f in u[1]}
    status = 0
    for f in sorted(ran):
        if f in unfinished and f not in findings and f not in known:
            continue
        if findings.get(f, []) != known.get(f, []):
            status = 1
            print(f'x86: {f}: {" ".join(findings.get(f, [])) or "proved"}, and known.txt says {" ".join(known.get(f, [])) or "proved"}')
    count = {k: sum(1 for v in findings.values() if k in v) for k in ('result', 'stop', 'ub')}
    print(f'x86: {len(ran)} forms: {len(proved)} proved, {len(findings)} not ({count["result"]} result, {count["stop"]} stop, {count["ub"]} ub;'
          f' {out}/findings.txt), {len(unfinished)} with the result not finished in {hard} s ({" ".join(unfinished) or "none"};'
          f' of them {" ".join(stops_proved) or "none"} proved to stop exactly where the CPU faults, with nothing undefined in C);'
          f' {properties} properties, {time.time() - started:.0f} s with {jobs} at a time; {len(KEPT)} of the runs kept from before (PROOFS_CACHE)')
    return status


if __name__ == '__main__':
    sys.exit(main())
