#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The prover's part of `tools/proofs/run.sh rv64`: the x86 leg's prove.py, for the RV64 forms.

  prove.py <out dir> <cbmc> <jobs> <seconds for a 64-bit multiplication or division> [unit ...]

Runs CBMC on every unit of gen.py, <jobs> at a time. A form that fails is then run alone with --trace, for the
registers the prover fails it from, and those registers are run in Unicorn (<out>/emu case, when check.sh built it):
the line says what Unicorn, the manual and the lifted C leave. Kinds of failure:

  result   the lifted C leaves a register the manual does not
  next     it goes to another pc than the manual, or makes a call the manual does not (or not the one it does)
  memory   it reads or writes a byte the manual does not name, or writes another value
  stop     it traps, or makes a system call or a CSR access, in a form that has none
  ub       it, or rt/linux-rv64/rv64.h under it, does what C leaves undefined (CBMC's own checks)

A 64-bit multiplication or division (gen.py's group hard) is a unit of its own with a limit of seconds; one that is
not finished is run again without the assertion on the registers (harness.c NO_RESULT): what C leaves undefined
needs no multiplier. Writes <out>/findings.txt and <out>/times.txt. known.txt lists the forms that fail today: exit
status 1 when a run's list is another one."""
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
INPUT = re.compile(r'^  in\[(\d+)l?\]=(\d+)ul? ')


def cbmc(out, tool, define, log, seconds, trace=False, more=()):
    """One run: (status, seconds, [(property, text, passed)]); status is proved, failed, timeout or error"""
    cmd = [tool, os.path.join(HERE, 'harness.c'), '-I', os.path.join(ROOT, 'rt', 'linux-rv64'), '-I', HERE,
           f'-DGLUE="{out}/glue.h"', define, '--function', 'prove', '--unwind', '40', '--unwinding-assertions',
           '--no-pointer-check', '--no-bounds-check', '--object-bits', '16'] + (['--trace'] if trace else []) + list(more)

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
    result, kept = cache.run('rv64', tool, cmd[1:], log, seconds, [out, ROOT, HERE], prover)
    if kept:
        KEPT.add(log)
    return result


def kind_of(prop, text):
    if prop.startswith('prove.assertion'):
        for k, word in (('result', ' registers'), ('next', ' next'), ('memory', ' memory'), ('memory', ' window')):
            if text.endswith(word):
                return k
        return 'result'
    if prop.startswith('window.'):
        return 'memory'
    if prop.split('.')[0] in ('trap', 'SYS', 'CSR_R', 'CSR_W'):
        return 'stop'
    return 'ub'


def traces(log):
    """the registers each failed property's trace starts from: {property: [32 values]}"""
    found, prop, regs = {}, None, {}
    for line in open(log, errors='replace'):
        if line.startswith('Trace for '):
            prop, regs = line[len('Trace for '):].strip().rstrip(':'), {}
        elif prop:
            m = INPUT.match(line)
            if m:
                regs[int(m.group(1))] = int(m.group(2))
            elif line.startswith('Violated property') and prop not in found:
                found[prop] = [regs.get(i, 0) for i in range(32)]
    return found


def main():
    out, tool, jobs, hard = os.path.abspath(sys.argv[1]), sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    logs = os.path.join(out, 'logs')
    os.makedirs(logs, exist_ok=True)
    units = [u for u in gen.UNITS if not sys.argv[5:] or u[0] in sys.argv[5:]]
    lifted_of = {f'lifted_{gen.CNAME[n]}': n for n in gen.NAMES}
    started = time.time()

    def unit_run(u):
        name, forms = u
        is_hard = name.startswith(gen.HARD)
        return u, cbmc(out, tool, f'-DPROVE_{name}', os.path.join(logs, name + '.log'), hard if is_hard else 1800, trace=is_hard)
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        first = list(pool.map(unit_run, units))

    proved, again, alone, unfinished, properties, times, log_of = [], [], [], [], 0, [], {}
    for (name, forms), (status, took, results) in first:
        times.append(f'{name} {len(forms)} forms {status} {took:.1f} s {len(results)} properties' + (' (kept from before)' if os.path.join(logs, name + '.log') in KEPT else ''))
        properties += len(results)
        if status == 'error':
            print(f'rv64: {name}: CBMC gave no result, see {logs}/{name}.log')
            return 2
        if status == 'timeout':
            unfinished += forms
            continue
        if name.startswith(gen.HARD) and status == 'failed':
            alone.append((forms[0], (status, took, results)))
            log_of[forms[0]] = os.path.join(logs, name + '.log')
            continue
        bad = [(p, t) for p, t, ok in results if not ok]
        failed = {t.split(' ')[0] for p, t in bad if p.startswith('prove.assertion')} | {lifted_of[p.split('.')[0]] for p, t in bad if p.split('.')[0] in lifted_of}
        # a failure in a helper (rv64.h, rv_call, window) has no form's name on it: every form of the unit again
        if any(not p.startswith('prove.assertion') and p.split('.')[0] not in lifted_of for p, t in bad):
            failed = set(forms)
        proved += [f for f in forms if f not in failed]
        again += [f for f in forms if f in failed]

    def form_run(f):
        return f, cbmc(out, tool, f'-DPROVE_ONE={gen.CNAME[f]}', os.path.join(logs, 'one-' + gen.CNAME[f] + '.log'), 1800, trace=True)

    def stop_run(f):
        return f, cbmc(out, tool, f'-DPROVE_ONE={gen.CNAME[f]}', os.path.join(logs, 'stop-' + gen.CNAME[f] + '.log'), hard, trace=True, more=['-DNO_RESULT'])
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        second = alone + list(pool.map(form_run, again))
        stops = list(pool.map(stop_run, unfinished))
    stops_proved = [f for f, (status, took, results) in stops if status == 'proved']
    for f, (status, took, results) in stops:
        if status == 'failed':
            second.append((f, (status, took, results)))
            log_of[f] = os.path.join(logs, 'stop-' + gen.CNAME[f] + '.log')

    emu = os.path.join(out, 'emu')
    text = {f[1]: '; '.join(f[2]) for f in gen.FORMS}
    findings, report = {}, []
    for f, (status, took, results) in second:
        if status == 'proved':
            proved.append(f)
            continue
        if status != 'failed':
            print(f'rv64: {f}: CBMC gave no result alone, see {logs}/one-{gen.CNAME[f]}.log')
            return 2
        log = log_of.get(f, os.path.join(logs, 'one-' + gen.CNAME[f] + '.log'))
        bad = [(p, t) for p, t, ok in results if not ok]
        kinds = sorted({kind_of(p, t) for p, t in bad})
        findings[f] = kinds
        report.append(f'{f} ({text[f]}): {" ".join(kinds)}' + (f'; its result not finished in {hard} s' if f in unfinished else ''))
        from_ = traces(log)
        shown = set()
        for p, t in bad:
            regs = from_.get(p)
            if kind_of(p, t) == 'ub':
                report.append(f'  C leaves it undefined: {t}' + (' (from' + ''.join(f' x{i}={v:x}' for i, v in enumerate(regs) if v) + ')' if regs else ''))
            elif regs and tuple(regs) not in shown and os.access(emu, os.X_OK):
                shown.add(tuple(regs))
                run = subprocess.run([emu, 'case', f] + [f'{v:x}' for v in regs[1:]], capture_output=True, text=True).stdout
                report += ['  ' + line for line in run.splitlines()[1:]]
    open(os.path.join(out, 'findings.txt'), 'w').write('\n'.join(report) + '\n')
    open(os.path.join(out, 'times.txt'), 'w').write('\n'.join(times) + '\n')

    known = {}
    for line in open(os.path.join(HERE, 'known.txt')):
        p = line.split('#')[0].split()
        if p:
            known[p[0]] = p[1:]
    ran = {f for u in units for f in u[1]}
    status = 0
    for f in sorted(ran):
        if f in unfinished and f not in findings and f not in known:
            continue
        if findings.get(f, []) != known.get(f, []):
            status = 1
            print(f'rv64: {f}: {" ".join(findings.get(f, [])) or "proved"}, and known.txt says {" ".join(known.get(f, [])) or "proved"}')
    count = {k: sum(1 for v in findings.values() if k in v) for k in ('result', 'next', 'memory', 'stop', 'ub')}
    print(f'rv64: {len(ran)} forms: {len(proved)} proved, {len(findings)} not ({", ".join(f"{v} {k}" for k, v in count.items())};'
          f' {out}/findings.txt), {len(unfinished)} with the result not finished in {hard} s ({" ".join(unfinished) or "none"};'
          f' of them {" ".join(stops_proved) or "none"} proved to have nothing undefined in C and to stop nowhere);'
          f' {properties} properties, {time.time() - started:.0f} s with {jobs} at a time; {len(KEPT)} of the runs kept from before (PROOFS_CACHE)')
    return status


if __name__ == '__main__':
    sys.exit(main())
