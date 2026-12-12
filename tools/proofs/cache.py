# SPDX-License-Identifier: GPL-2.0-or-later
"""The provers' results kept by what the prover reads (x86/, rv64/ and a64/ prove.py).

A run of CBMC reads one preprocessed C file and its options. Its answer depends on nothing else but CBMC itself, so
a run whose key is one CBMC answered before is not run again:

  key = sha256(CBMC's --version, the options (paths taken out), the time limit, the C prove() can reach)

The C prove() can reach: the harness as CBMC preprocesses it (cbmc --preprocess), cut into top-level items; kept
are the function definitions reachable from prove() by name, the declarations and types they name, and every item
whose name is not known for certain (a slicing mistake costs a proof run again, never a run skipped). The lifted
functions' f_<address> names are numbered in the order they are reached: the same C at another address is the
same proof. So a change to one lifted form proves again only the units that reach it, and a change in rt/cpu.h only
the units whose functions it touches.

Kept: proved, and a run stopped at its time limit (timeout; reported as before, `not finished in N s`). A failed run
or an error is never kept: it is run again each time.

  PROOFS_CACHE   where (default ~/.cache/pisco-proofs: outside the checkout, shared by its worktrees); off: none
  PROOFS_RETRY   1: the runs kept as timeout are run again
  PROOFS_FRESH   1: an audit. Nothing is taken from the store: every run is made, and its answer compared with the one
                 kept for its key. A run kept as proved that now fails or gives another count of properties, or one
                 kept as not finished that now fails, is written to <out>/fresh-differs.txt, and run.sh fails the leg

  cache.py test                                what the key must see and must not, checked on C written here
  cache.py key <cbmc> <cbmc's arguments...>    the text a run's key hashes (and the key), for a look at a unit"""
import gzip
import hashlib
import json
import os
import re
import subprocess
import sys
import threading
import time

IDENT = re.compile(r'[A-Za-z_]\w*')
KEYWORDS = set('void char short int long float double signed unsigned const volatile static extern inline restrict '
               '_Bool _Thread_local __thread __restrict __restrict__ __inline __inline__ struct union enum typedef '
               'register auto __attribute__ __extension__ _Alignas __int128 _Float128 __typeof__ typeof'.split())
TYPE_START = re.compile(r'^(?:__extension__\s+)?(typedef|struct|union|enum)\b')
VERSION = {}


def where():
    d = os.environ.get('PROOFS_CACHE', os.path.join(os.path.expanduser('~'), '.cache', 'pisco-proofs'))
    return None if d == 'off' else d


def split(cmd):
    """cbmc's arguments as (what the preprocessor takes: the source, -I and -D; every other option)"""
    src, opts, i = [], [], 0
    while i < len(cmd):
        a = cmd[i]
        if a == '-I':
            src += cmd[i:i + 2]; i += 2; continue
        if a.startswith('-I') or a.startswith('-D') or (not a.startswith('-') and a.endswith('.c')):
            src.append(a)
        else:
            opts.append(a)
        i += 1
    return src, opts


def top_level(text):
    """[(kind, name, text)]: 'fn' for a function definition (name: the identifier before its parameters), 'decl'
    for anything else that ends at depth 0"""
    items, i, n, start, depth = [], 0, len(text), 0, 0

    def skip_quoted(j):
        q = text[j]
        j += 1
        while j < n and text[j] != q:
            j += 2 if text[j] == '\\' else 1
        return j + 1
    while i < n:
        c = text[i]
        if c in '"\'':
            i = skip_quoted(i)
            continue
        if c == '{':
            if depth == 0:
                k = i - 1
                while k > start and text[k].isspace():
                    k -= 1
                if text[k] == ')':
                    d, m = 0, k
                    while m > start:
                        if text[m] == ')':
                            d += 1
                        elif text[m] == '(':
                            d -= 1
                            if d == 0:
                                break
                        m -= 1
                    head = text[start:m].rstrip()
                    names = [x for x in IDENT.findall(head) if x not in KEYWORDS]
                    if names and not head.endswith(names[-1]):   # u64 (*f(int x))(int) { ...: not sure
                        names = []
                    d, j = 0, i
                    while j < n:
                        ch = text[j]
                        if ch in '"\'':
                            j = skip_quoted(j)
                            continue
                        if ch == '{':
                            d += 1
                        elif ch == '}':
                            d -= 1
                            if d == 0:
                                break
                        j += 1
                    items.append(('fn', names[-1] if names else None, text[start:j + 1]))
                    i = start = j + 1
                    continue
            depth += 1
        elif c == '}':
            depth -= 1
        elif c == ';' and depth == 0:
            items.append(('decl', None, text[start:i + 1]))
            start = i + 1
        i += 1
    if text[start:].strip():
        items.append(('decl', None, text[start:]))
    return items


def strip_attrs(s):
    return re.sub(r'__attribute__\s*\(\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\)\)', ' ', s)


def type_names(s):
    """the names a type declaration may define: every identifier outside its braces (a tag, a typedef's names, an
    object declared with it) and an enum's constants. More names than it defines only puts it in more keys"""
    body = strip_attrs(s)
    outer = re.sub(r'\{.*\}', ' ', body, flags=re.S)
    names = {x for x in IDENT.findall(outer) if x not in KEYWORDS}
    if re.match(r'\s*(?:__extension__\s+)?(?:typedef\s+)?enum\b', body):
        inner = re.search(r'\{(.*)\}', body, re.S)
        if inner:
            names |= set(re.findall(r'(\w+)\s*(?:=[^,}]*)?(?:,|$)', inner.group(1)))
    return names or None


def decl_names(s):
    """the names a declaration of a function or an object may declare (each way of reading it); None when not sure"""
    lhs = strip_attrs(s.split('=')[0])
    lhs = re.sub(r'__asm__\s*\([^)]*\)', ' ', lhs)
    flat = lhs
    while re.search(r'\([^()]*\)', flat):
        flat = re.sub(r'\([^()]*\)', '', flat)
    if ',' in flat:   # int a, b; : more than one
        return None
    names = set()
    fp = re.search(r'\(\s*\*\s*(?:const\s+)?(\w+)', lhs)   # a function pointer, or a table of them
    if fp:
        names.add(fp.group(1))
    for m in re.finditer(r'(\w+)\s*\(', lhs):   # a function: the word before a parameter list
        if m.group(1) not in KEYWORDS:
            names.add(m.group(1))
    ids = [x for x in IDENT.findall(re.sub(r'\[.*', '', lhs).split('(')[0]) if x not in KEYWORDS]
    if ids:
        names.add(ids[-1])
    return names or None


def reached(text, entry='prove'):
    """the text of what `entry` can reach, f_<address> names numbered"""
    text = '\n'.join(line for line in text.splitlines() if not re.match(r'#\s*\d', line))
    fns, decls, always, types = {}, {}, [], []   # always: items whose name is not known, in every key
    for kind, name, t in top_level(text):
        s = t.strip()
        if not s or s == ';':
            continue
        if kind == 'fn':
            if name:
                fns.setdefault(name, []).append(s)
            else:
                always.append(s)
        elif TYPE_START.match(s) and (s.lstrip().startswith(('typedef', '__extension__ typedef')) or '(' not in s.split('{')[0]):
            names = type_names(s)
            if names is None:
                always.append(s)
            else:
                types.append((names, s))
        else:
            names = decl_names(s)
            if names is None:
                always.append(s)
            else:
                for x in names:
                    decls.setdefault(x, []).append(s)
    if entry not in fns:
        raise ValueError(f'no {entry}() in the preprocessed harness')
    tnames = {}
    for names, s in types:
        for x in names:
            tnames.setdefault(x, []).append(s)
    seen, taken, parts, todo, used = set(), set(), [], [entry] + [x for s in always for x in IDENT.findall(s)], []
    while todo:
        x = todo.pop(0)
        if x in seen:
            continue
        seen.add(x)
        for t in fns.get(x, []) + decls.get(x, []) + tnames.get(x, []):
            if id(t) in taken:
                continue
            taken.add(id(t))
            (used if t in tnames.get(x, []) else parts).append(t)
            todo += [y for y in IDENT.findall(t) if y not in seen]
    label = {}
    out = '\n'.join(sorted(used)) + '\n--\n' + '\n'.join(always) + '\n--\n' + '\n'.join(parts)
    out = re.sub(r'\bf_[0-9a-f]+\b', lambda m: label.setdefault(m.group(0), f'F{len(label)}'), out)
    return re.sub(r'[ \t]+', ' ', out)


def key(tool, cmd, seconds, paths):
    """the key of a run of `tool` with `cmd` (its arguments) and a limit of `seconds`; `paths`: the folders to
    take out of the options (they differ between checkouts, the files in them are in the text)"""
    if tool not in VERSION:
        VERSION[tool] = subprocess.run([tool, '--version'], capture_output=True, text=True).stdout.strip()
    src, opts = split(cmd)
    pre = subprocess.run([tool] + src + ['--preprocess'], capture_output=True, text=True)
    if pre.returncode != 0:
        return None, ''
    norm = ' '.join(opts)
    for p in sorted(paths, key=len, reverse=True):
        norm = norm.replace(p, '<' + str(paths.index(p)) + '>')
    defines = ' '.join(sorted(a for a in src if a.startswith('-D') and '/' not in a))
    text = f'{VERSION[tool]}\n{norm}\n{defines}\n{seconds}\n' + reached(pre.stdout)
    return hashlib.sha256(text.encode()).hexdigest(), text


def kept(leg, k):
    """(status, seconds, results, when) kept for key k, or None"""
    d = where()
    if not d or not k:
        return None
    p = os.path.join(d, leg, k[:2], k + '.json.gz')
    try:
        r = json.loads(gzip.decompress(open(p, 'rb').read()))
    except (OSError, ValueError):
        return None
    return r['status'], r['seconds'], [tuple(x) for x in r['results']], r['when']


def get(leg, k):
    """what a run takes from the store: kept(), but none with PROOFS_FRESH, nor a timeout with PROOFS_RETRY"""
    r = kept(leg, k)
    if not r or os.environ.get('PROOFS_FRESH') == '1':
        return None
    if r[0] == 'timeout' and os.environ.get('PROOFS_RETRY') == '1':
        return None
    return r


def differs(before, now):
    """why a fresh answer `now` (status, seconds, results) says another thing than the kept `before` (status,
    seconds, results, when); None when it does not. A proof kept that a fresh run does not give is what the audit is
    for; a slower machine not finishing what was proved is not (said, not failed)"""
    (bs, _, br, when), (ns, _, nr) = before, now
    if bs == 'proved' and ns in ('failed', 'error'):
        return f'kept as proved ({when}), now {ns}'
    if bs == 'timeout' and ns == 'failed':
        return f'kept as not finished ({when}), now failed'
    if bs == 'proved' and ns == 'proved' and len(br) != len(nr):
        return f'proved both times, but {len(br)} properties kept and {len(nr)} now'
    return None


AUDIT = threading.Lock()


def put(leg, k, status, seconds, results):
    d = where()
    if not d or not k or status not in ('proved', 'timeout'):
        return
    p = os.path.join(d, leg, k[:2], k + '.json.gz')
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = f'{p}.{os.getpid()}.tmp'
    with open(tmp, 'wb') as f:
        f.write(gzip.compress(json.dumps({'status': status, 'seconds': round(seconds, 1), 'results': results,
                                          'when': time.strftime('%Y-%m-%d %H:%M')}).encode()))
    os.replace(tmp, p)


def run(leg, tool, cmd, log, seconds, paths, prover):
    """a run through the store: `prover()` runs CBMC and returns (status, seconds, results). Returns the same and
    whether it was kept from before. On a kept run the log says so."""
    try:
        k, _ = key(tool, cmd, seconds, paths) if where() else (None, '')
    except (ValueError, OSError) as e:   # no key: the run is made, and not kept
        print(f'cache.py: no key for {os.path.basename(log)}: {e}', file=sys.stderr)
        k = None
    if os.environ.get('PROOFS_FRESH') == '1':
        before = kept(leg, k)
        status, took, results = prover()
        why = differs(before, (status, took, results)) if before else None
        if before and not why and before[0] == 'proved' and status == 'timeout':
            print(f'cache.py: {os.path.basename(log)}: kept as proved ({before[3]}), not finished here in {seconds} s', file=sys.stderr)
        if why:
            with AUDIT, open(os.path.join(os.path.dirname(os.path.dirname(log)), 'fresh-differs.txt'), 'a') as f:
                f.write(f'{os.path.basename(log)[:-4]}: {why} (key {k})\n')
        put(leg, k, status, took, results)
        return (status, took, results), False
    hit = get(leg, k)
    if hit:
        status, took, results, when = hit
        with open(log, 'w') as f:
            f.write(f'kept: {status} on {when} in {took} s, key {k} (tools/proofs/cache.py; PROOFS_CACHE=off runs it)\n')
        return (status, took, results), True
    status, took, results = prover()
    put(leg, k, status, took, results)
    return (status, took, results), False


def test():
    """what the key must see and must not: on C written here, so in a second and without CBMC"""
    base = {
        'types': 'typedef unsigned char u8;\ntypedef struct { u8 a, b; } X;\nstruct Cpu { u8 r[16]; };\n',
        'rt': 'static u8 add8(u8 a, u8 b) { return a + b; }\nstatic u8 sub8(u8 a, u8 b) { return a - b; }\n',
        'lifted': 'void f_401000(struct Cpu *c) { c->r[0] = add8(c->r[0], 1); }\n'
                  'void f_401010(struct Cpu *c) { c->r[0] = sub8(c->r[0], 1); }\n',
        'prove': {'add': 'void prove(void) { X x; struct Cpu c; f_401000(&c); x.a = 0; }\n',
                  'sub': 'void prove(void) { struct Cpu c; f_401010(&c); }\n'},
    }

    def keys(b):
        return {u: hashlib.sha256(reached(b['types'] + b['rt'] + b['lifted'] + p).encode()).hexdigest() for u, p in b['prove'].items()}

    def edit(**kw):
        b = dict(base)
        b.update(kw)
        return keys(b)
    k0, bad = keys(base), []

    def expect(what, k, changed, ref=None):
        got = {u for u in k if k[u] != (ref or k0)[u]}
        if got != set(changed):
            bad.append(f'{what}: the keys of {sorted(got) or "none"} changed, not of {sorted(changed) or "none"}')
    expect('a lifted function changed', edit(lifted=base['lifted'].replace('add8(c->r[0], 1)', 'add8(c->r[0], 2)')), ['add'])
    expect('a helper of the runtime changed', edit(rt=base['rt'].replace('a + b', 'a + b + 0')), ['add'])
    expect('a function nothing calls added', edit(rt=base['rt'] + 'static u8 neg8(u8 a) { return -a; }\n'), [])
    expect('a type nothing names added', edit(types=base['types'] + 'typedef int unused_t;\n'), [])
    expect('a field added to a struct every unit uses', edit(types=base['types'].replace('u8 r[16];', 'u8 r[16]; u8 mxcsr;')), ['add', 'sub'])
    expect('a typedef with two names, the second one used', edit(types=base['types'].replace('} X;', '} Y, X;').replace('u8 a, b;', 'u8 a, b, c;')), ['add'])
    expect('the lifted functions at other addresses', edit(lifted=base['lifted'].replace('401000', '402000').replace('401010', '402010'),
                                                          prove={u: p.replace('4010', '4020') for u, p in base['prove'].items()}), [])
    expect('a global declared with its struct, then used', edit(types=base['types'] + 'struct G { u8 v; } g;\n',
                                                               rt=base['rt'].replace('return a + b;', 'return a + b + g.v;')), ['add'])
    g, with_g = 'struct G { u8 v; } g;\n', base['rt'].replace('return a + b;', 'return a + b + g.v;')
    expect('the struct of such a global changed', edit(types=base['types'] + g.replace('u8 v;', 'u8 v, w;'), rt=with_g), ['add'],
           ref=edit(types=base['types'] + g, rt=with_g))
    k1 = edit(rt=base['rt'] + 'int p, q;\n')   # two names in one declaration: not sure which is used, in every key
    expect('a declaration of two names', k1, ['add', 'sub'])
    # a header whose name is not right before its parameters: in every key
    expect('a function returning a function pointer', edit(rt=base['rt'] + 'u8 (*pick(int x))(u8) { return 0; }\n'), ['add', 'sub'])
    for b, n, want in ((('proved', 1, [1, 2], 'd'), ('failed', 1, [1, 2]), True), (('proved', 1, [1, 2], 'd'), ('error', 1, []), True),
                       (('timeout', 1, [], 'd'), ('failed', 1, [1]), True), (('proved', 1, [1, 2], 'd'), ('proved', 1, [1]), True),
                       (('proved', 1, [1, 2], 'd'), ('proved', 2, [3, 4]), False), (('proved', 1, [1], 'd'), ('timeout', 9, []), False),
                       (('timeout', 1, [], 'd'), ('proved', 1, [1]), False)):
        if bool(differs(b, n)) != want:
            bad.append(f'the audit: kept {b[0]}, now {n[0]} ({len(b[2])} and {len(n[2])} properties): {"a difference" if want else "none"} expected')
    for line in bad:
        print('cache.py test:', line)
    return 1 if bad else 0


if __name__ == '__main__':
    if sys.argv[1:] == ['test']:
        sys.exit(test())
    if len(sys.argv) > 3 and sys.argv[1] == 'key':
        k, text = key(sys.argv[2], sys.argv[3:], 0, [])
        print(text)
        print(k, file=sys.stderr)
    else:
        print(__doc__.split('\n\n')[-1].strip())
        sys.exit(2)
