#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/perf/cost.py [can | out dir, default out/cost]: the cost table, a tripwire for the lifted code's speed (docs/speed.md#the-speed-gate).
# For every instruction form of tools/proofs/x86 (gen.py's 64-bit forms, gen32.py's 32-bit ones lifted as a Windows
# program): the number of wasm instructions clang emits for the form's lifted function, and a hash of their opcodes
# (operands' numbers left out: addresses and offsets move when forms are added). Built with an app's flags
# (crates/pisco/src/build.rs cflags): the 64-bit forms at -O2, the 32-bit forms at -O1 and -O2 (Narbacular Drop's
# level and the base's). Compared with tools/perf/cost64.txt and cost32.txt, one line a form:
#   <form> <instructions> <hash>                       (cost64.txt: -O2)
#   <form> <instructions> <hash> <instructions> <hash>  (cost32.txt: -O1, then -O2)
# It says *that* a form's code changed, and the pull request's diff shows which; it does not say what that costs
# (tools/perf/ab.sh does). COST_RECORD=1 writes the tables again. Exit status 1 when a form differs from its line, 2
# when it cannot run (said in one line); the clang must be packaging/toolchain.lock's wasi-sdk (WASI_SDK, else
# ${TOOLS:-~/tools}/<its folder>): another clang emits other code, and the step is skipped (exit 0, one line).
# `cost.py can` says in one line why it cannot run here and exits 1; else nothing, 0 (tests/run.sh cost).
import hashlib, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

R = os.path.realpath(os.path.join(os.path.dirname(__file__), '..', '..'))
HERE = os.path.join(R, 'tools', 'perf')
# crates/pisco/src/build.rs: TARGET, then cflags (the memory analysis limits, -fno-strict-aliasing) and flags_of's switch
FLAGS = ['--target=wasm32-wasip1-threads', '-matomics', '-mbulk-memory', '-msimd128', '-mnontrapping-fptoint', '-msign-ext',
         '-mllvm', '-wasm-enable-sjlj', '-fno-strict-aliasing', '-Wno-everything', '-mllvm', '-switch-to-lookup=false']
for limit in ['-memdep-block-scan-limit=2000', '-memdep-block-number-limit=5000', '-dse-memoryssa-scanlimit=2000',
              '-dse-memoryssa-walklimit=1000', '-dse-memoryssa-defs-per-block-limit=50000', '-earlycse-mssa-optimization-cap=5000']:
    FLAGS += ['-mllvm', limit]


CAN = sys.argv[1:2] == ['can']


def skip(why):
    """`cost.py can`: the reason, exit status 1; else one line, exit status 0"""
    print(why if CAN else f'skip  cost: {why}')
    sys.exit(1 if CAN else 0)


def wasi_sdk():
    """packaging/toolchain.lock's wasi-sdk for this machine: (its folder, its version), or why not"""
    lock = open(os.path.join(R, 'packaging', 'toolchain.lock')).read().split('\n[')
    sec = next(s for s in lock if s.startswith('wasi-sdk]'))
    version = re.search(r'^version = "([^"]+)"', sec, re.M).group(1)
    cpu = {'x86_64': 'x86_64', 'aarch64': 'arm64', 'arm64': 'arm64'}.get(os.uname().machine, os.uname().machine)
    osn = 'macos' if sys.platform == 'darwin' else 'linux'
    m = re.search(rf'^{cpu}-{osn} = {{.*dir = "([^"]+)"', sec, re.M)
    w = os.environ.get('WASI_SDK') or (m and os.path.join(os.environ.get('TOOLS', os.path.expanduser('~/tools')), m.group(1)))
    if not w or not os.path.isfile(os.path.join(w, 'bin', 'clang')):
        skip(f'no wasi-sdk {version} (tools/setup-toolchain.sh wasi, or WASI_SDK)')
    try: have = open(os.path.join(w, 'VERSION')).readline().strip()
    except OSError: have = '?'
    if have != version:
        skip(f'the clang in {w} is wasi-sdk {have}, not {version} (packaging/toolchain.lock): its code is not the table\'s')
    return w


def env(path):
    return dict(l.strip().split('=', 1) for l in open(path) if '=' in l)


def compile_s(clang, c, defs, opt):
    """the lifted C as wasm assembly text, with an app's flags"""
    cmd = [os.path.join(clang, 'bin', 'clang')] + FLAGS + [opt, f'-I{os.path.join(R, "rt")}'] + defs + ['-S', '-o', '-', c]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if p.returncode != 0:
        sys.exit(f'cost: clang failed on {c}: {p.stderr[-400:]}')
    return p.stdout


NUM = re.compile(r'\b(0x[0-9a-fA-F]+|-?\d+)\b|(?<=_)[0-9a-f]{5,}\b')


def functions(s, wanted):
    """{function: (instructions, hash of their opcodes)} for the functions named in wanted"""
    out, name, ops = {}, None, []
    for line in s.split('\n'):
        if name is None:
            if line.endswith(':') or ':' in line and not line.startswith(('\t', ' ', '.', '#')):
                n = line.split(':', 1)[0]
                if n in wanted: name, ops = n, []
            continue
        t = line.strip()
        if t.startswith('end_function'):
            out[name] = (len(ops), hashlib.sha1('\n'.join(ops).encode()).hexdigest()[:10])
            name = None
            continue
        if not t or t.startswith(('.', '#')) or t.endswith(':') or not line.startswith('\t'):
            continue
        t = t.split('#', 1)[0].split()
        ops.append(' '.join([t[0]] + [NUM.sub('#', a) for a in t[1:]]))
    return out


def table(clang, c, envf, names, opts):
    """[(form, instructions, hash, ...)] for the forms (name -> address) of one lifted file"""
    e = env(envf)
    defs = [f'-DGUEST_BITS={e["GUEST_BITS"]}'] + (['-DGUEST_LINUX=1'] if e.get('OS') == 'linux' else [])
    wanted = {f'f_{a:x}': n for n, a in names.items()}
    with ThreadPoolExecutor(len(opts)) as ex:
        found = list(ex.map(lambda o: functions(compile_s(clang, c, defs, o), wanted), opts))
    rows = []
    for f, n in sorted(wanted.items(), key=lambda x: x[1]):
        if any(f not in x for x in found):
            sys.exit(f'cost: {n}: no function {f} in the compiled {c}')
        rows.append(' '.join([n] + [f'{x[f][0]} {x[f][1]}' for x in found]))
    return rows


def compare(path, rows, what):
    """the forms whose line differs from the table's, said; True when none does"""
    old = {l.split()[0]: l for l in open(path) if l.strip() and not l.startswith('#')} if os.path.exists(path) else {}
    new = {l.split()[0]: l for l in rows}
    changed = [n for n in new if n in old and old[n].split() != new[n].split()]
    added = [n for n in new if n not in old]
    gone = [n for n in old if n not in new]
    if not (changed or added or gone):
        return True
    def counts(l): return '/'.join(l.split()[1::2])
    if changed:
        print(f'cost: {len(changed)} {what} forms emit other code than {os.path.relpath(path, R)} says (instructions, old -> new):')
        for n in changed[:40]:
            print(f'  {n} {counts(old[n])} -> {counts(new[n])}')
        if len(changed) > 40: print(f'  ... and {len(changed) - 40} more')
    if added: print(f'cost: {len(added)} {what} forms not in {os.path.relpath(path, R)}: {" ".join(added[:20])}{" ..." if len(added) > 20 else ""}')
    if gone: print(f'cost: {len(gone)} {what} forms in {os.path.relpath(path, R)} are gone: {" ".join(gone[:20])}{" ..." if len(gone) > 20 else ""}')
    return False


HEAD64 = '# tools/perf/cost.py: each 64-bit form\'s lifted function at -O2 (wasi-sdk {v}): wasm instructions, opcode hash\n'
HEAD32 = '# tools/perf/cost.py: each 32-bit form\'s lifted function (a Windows program, wasi-sdk {v}): -O1 instructions, hash, -O2 instructions, hash\n'


def main():
    out = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(R, 'out', 'cost'))
    clang = wasi_sdk()
    version = open(os.path.join(clang, 'VERSION')).readline().strip()
    for tool in ['as', 'ld', 'nm']:
        if subprocess.run(['sh', '-c', f'command -v {tool}'], stdout=subprocess.DEVNULL).returncode:
            skip(f'no {tool} (GNU binutils) to assemble the 64-bit forms')
    if subprocess.run(['sh', '-c', 'command -v clang && command -v lld-link'], stdout=subprocess.DEVNULL).returncode:
        skip('no clang and lld-link for this machine to assemble the 32-bit forms')
    if not os.access(os.path.join(R, 'target', 'release', 'lifter'), os.X_OK):
        skip('no target/release/lifter (cargo build --release -p pisco-lifter)')
    if CAN:
        return
    x = os.path.join(R, 'tools', 'proofs', 'x86')
    for sh, d in [('native.sh', 'x64'), ('native32.sh', 'x86')]:
        p = subprocess.run([os.path.join(x, sh), 'lift', os.path.join(out, d)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if p.returncode: sys.exit(f'cost: {sh} lift failed: {p.stdout[-400:]}')
    # the forms are the ones glue.h has a specification of (spec_<form>); a symbol t_<form>_<x> is a label inside one
    def forms(d): return set(re.findall(r'^static void spec_(\w+)\(', open(os.path.join(out, d, 'glue.h') if d == 'x64' else os.path.join(out, 'x86', 'glue.h')).read(), re.M))
    f64, f32 = forms('x64'), forms('x86')
    n64 = {m.group(2): int(m.group(1), 16) for m in re.finditer(r'^([0-9a-f]+) T t_(\S+)$', open(os.path.join(out, 'x64', 'forms.nm')).read(), re.M) if m.group(2) in f64}
    n32 = {m.group(1): int(m.group(2), 16) for m in re.finditer(r'^\s*\S+\s+t_(\S+)\s+([0-9a-f]{16})\s', open(os.path.join(out, 'x86', 'forms.map')).read(), re.M) if m.group(1) in f32}
    with ThreadPoolExecutor(2) as ex:
        a = ex.submit(table, clang, os.path.join(out, 'x64', 'forms.c'), os.path.join(out, 'x64', 'forms.env'), n64, ['-O2'])
        b = ex.submit(table, clang, os.path.join(out, 'x86', 'win', 'forms.c'), os.path.join(out, 'x86', 'win', 'forms.env'), n32, ['-O1', '-O2'])
        r64, r32 = a.result(), b.result()
    p64, p32 = os.path.join(HERE, 'cost64.txt'), os.path.join(HERE, 'cost32.txt')
    if os.environ.get('COST_RECORD'):
        open(p64, 'w').write(HEAD64.format(v=version) + '\n'.join(r64) + '\n')
        open(p32, 'w').write(HEAD32.format(v=version) + '\n'.join(r32) + '\n')
        print(f'cost: recorded {len(r64):,} 64-bit forms (-O2) and {len(r32):,} 32-bit forms (-O1, -O2)')
        return
    ok = compare(p64, r64, '64-bit') & compare(p32, r32, '32-bit')
    if not ok:
        print('cost: the lifted code changed: if it is meant to, measure it (tools/perf/ab.sh) and record the tables again (COST_RECORD=1)')
        sys.exit(1)
    i64 = sum(int(l.split()[1]) for l in r64); i32 = sum(int(l.split()[1]) for l in r32)
    print(f'{len(r64):,} 64-bit forms (-O2, {i64:,} wasm instructions) and {len(r32):,} 32-bit forms (-O1, {i32:,}; and -O2) emit the code the tables say')


main()
