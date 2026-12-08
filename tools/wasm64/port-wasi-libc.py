#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# port-wasi-libc.py <wasi-libc folder>: wasi-libc (wasi-sdk 34's) made to build for wasm64-wasip1-threads, in place
# (tools/wasm64/build-sysroot.sh; docs/memory.md). wasi-libc supports only wasm32; what changes for wasm64:
#   - WASI preview 1's imports take pointers and sizes as intptr_t, so 64 bits in a wasm64 build (the host reads an
#     iovec as two 64-bit words, writes a size as one); a wasm32 build is unchanged, intptr_t being 32 bits there
#   - <wasi/api.h> allows wasm64; its layout asserts, which are wasm32's, are kept for wasm32 only
#   - the thread entry (wasi_thread_start.s) and the stack pointer's global are i64
#   - musl's a_cas_p, which wasm32 got from a 32-bit a_cas, is a pointer-sized compare-and-swap
# Each edit checks that the text it replaces is there, so a different wasi-libc fails here rather than later.
import re
import sys

root = sys.argv[1].rstrip('/')


def edit(rel, fn):
    p = f'{root}/{rel}'
    s = open(p).read()
    t = fn(s)
    if t == s:
        sys.exit(f'port-wasi-libc.py: {rel} unchanged: not the wasi-libc this was written for?')
    open(p, 'w').write(t)


def once(s, a, b):
    if s.count(a) != 1:
        sys.exit(f'port-wasi-libc.py: expected once: {a[:60]!r}')
    return s.replace(a, b)


# ---- <wasi/api.h> ----
def api(s):
    s = once(s, '''#ifndef __wasm32__
#error <wasi/api.h> only supports wasm32; doesn't yet support wasm64
#endif
''', '''#if !defined(__wasm32__) && !defined(__wasm64__)
#error <wasi/api.h> only supports wasm32 and wasm64
#endif

/* wasm64 (PISCO's port): pointers and sizes are 64 bits, so the structures that hold them are laid out
 * otherwise than witx says; these asserts are wasm32's. */
#ifdef __wasm64__
#define __WASI_LAYOUT_ASSERT(c, m) _Static_assert(1, m)
#else
#define __WASI_LAYOUT_ASSERT(c, m) _Static_assert(c, m)
#endif
''')
    head, sep, rest = s.partition('#define __WASI_LAYOUT_ASSERT(c, m) _Static_assert(c, m)\n#endif\n')
    return head + sep + rest.replace('_Static_assert(', '__WASI_LAYOUT_ASSERT(')


edit('libc-bottom-half/headers/public/wasi/wasip1.h', api)


# ---- the imports: pointers and sizes as intptr_t ----
def split_args(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        depth += (ch == '(') - (ch == ')')
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def bare(a):
    return re.sub(r'^\(\w+\)', '', a).strip()


def imports(src):
    # (the type and the name may be on two lines: poll_oneoff's are, and a pattern with one space between them left
    # its four pointers cut to 32 bits)
    imp_re = re.compile(r'int32_t\s+(__imported_\w+)\(([^)]*)\)\s*__attribute__', re.S)
    wrap_re = re.compile(r'\n(?:\w+\s+)+(__wasi_\w+)\(([^)]*)\)\s*\{(.*?)\n\}', re.S)
    pos = changed = seen = 0
    while True:
        m = imp_re.search(src, pos)
        if not m:
            break
        name = m.group(1)
        seen += 1
        w = wrap_re.search(src, m.end())   # the wrapper that calls it, just after it
        sig = {}
        for p in split_args(w.group(2)):
            if p != 'void':
                pm = re.match(r'(.*?)(\w+)$', p)
                sig[pm.group(2)] = pm.group(1).strip()
        body = w.group(3)
        for lm in re.finditer(r'\b(size_t|__wasi_size_t) (\w+) =', body):
            sig[lm.group(2)] = lm.group(1)
        cm = re.search(re.escape(name) + r'\((.*?)\);', body, re.S)
        if not cm:
            sys.exit(f'port-wasi-libc.py: no call of {name} in the wrapper after it')
        args = split_args(cm.group(1))
        wide = [i for i, a in enumerate(args)
                if '*' in sig.get(bare(a), '') or sig.get(bare(a), '') in ('size_t', '__wasi_size_t')]
        if wide:
            params = split_args(m.group(2))
            newargs = ['(intptr_t)' + bare(a) if i in wide else a for i, a in enumerate(args)]
            newparams = [re.sub(r'^int32_t', 'intptr_t', p) if i in wide else p for i, p in enumerate(params)]
            body = body.replace(cm.group(0), cm.group(0).replace(cm.group(1), ', '.join(newargs)))
            src = src[:w.start(3)] + body + src[w.end(3):]
            src = src[:m.start(2)] + ', '.join(newparams) + src[m.end(2):]
            changed += 1
        pos = m.end()
    if changed < 30:
        sys.exit(f'port-wasi-libc.py: only {changed} imports with pointers found')
    # every import that returns a value was looked at, and no wrapper still cuts a pointer or a size to 32 bits
    declared = len(re.findall(r'int32_t\s+__imported_\w+\(', src))
    if seen != declared:
        sys.exit(f'port-wasi-libc.py: {declared} imports declared, {seen} read')
    for w in wrap_re.finditer(src):
        sig = {}
        for p in split_args(w.group(2)):
            if p != 'void':
                pm = re.match(r'(.*?)(\w+)$', p)
                sig[pm.group(2)] = pm.group(1).strip()
        for cast in re.finditer(r'\(int32_t\)\s*(\w+)', w.group(3)):
            t = sig.get(cast.group(1), '')
            if '*' in t or t in ('size_t', '__wasi_size_t'):
                sys.exit(f'port-wasi-libc.py: {w.group(1)} still cuts {cast.group(1)} ({t}) to 32 bits')
    return once(src, '#include <string.h>\n', '#include <string.h>\n#include <stdint.h>\n')


edit('libc-bottom-half/sources/__wasilibc_real.c', imports)

# ---- the stack pointer, the thread entry ----
edit('libc-top-half/musl/src/env/__init_tls.c', lambda s: once(s, '''  __asm__(".globaltype __stack_pointer, i32\\n"''', '''#ifdef __wasm64__
  __asm__(".globaltype __stack_pointer, i64\\n"
#else
  __asm__(".globaltype __stack_pointer, i32\\n"
#endif'''))

start = open(f'{root}/libc-top-half/musl/src/thread/wasi-threads/wasi_thread_start.s').read()
for a, b in [('__stack_pointer, i32', '__stack_pointer, i64'), ('__tls_base, i32', '__tls_base, i64'),
             ('(i32, i32) -> ()', '(i32, i64) -> ()'), ('i32.load    0', 'i64.load    0'), ('i32.load    4', 'i64.load    8'),
             ('i32.const   __thread_list_lock', 'i64.const   __thread_list_lock')]:
    if a not in start:
        sys.exit(f'port-wasi-libc.py: wasi_thread_start.s has no {a!r}')
    start = start.replace(a, b)
open(f'{root}/libc-top-half/musl/src/thread/wasi-threads/wasi_thread_start64.s', 'w').write(
    '\t# wasm64 (PISCO\'s port, made by tools/wasm64/port-wasi-libc.py): 64-bit pointers, start_arg\'s tls_base at 8\n' + start)

edit('libc-top-half/CMakeLists.txt', lambda s: once(s, '''    musl/src/thread/wasi-threads/wasi_thread_start.s
    musl/src/thread/wasi-threads/__wasilibc_busywait.c
  )''', '''    musl/src/thread/wasi-threads/__wasilibc_busywait.c
  )
  if(TARGET_TRIPLE MATCHES "^wasm64")
    list(APPEND top_half_sources musl/src/thread/wasi-threads/wasi_thread_start64.s)
  else()
    list(APPEND top_half_sources musl/src/thread/wasi-threads/wasi_thread_start.s)
  endif()'''))

# ---- musl's pointer compare-and-swap ----
edit('libc-top-half/musl/arch/wasm32/atomic_arch.h', lambda s: s + '#define a_cas_p(p, t, s) (__sync_val_compare_and_swap((void *volatile *)(p), (t), (s)))\n')
print(f'{root}: ported to wasm64', file=sys.stderr)
