#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/sitesprog.py [classes]: writes to stdout a C program whose message sends are each monomorphic and all of
# them megamorphic, as an iOS app's are: `classes` classes (default 512) with a method each, and a frame (work(1),
# 200 times over) that sends to every class from a call site of its own. All the sends go through the one br of
# fixtures/a64bench's objc_msgSend, which sees every method; the frame is entered once and its loop goes round 200
# times, so the JIT's counts alone do not make it hot (tools/aotjit/live.sh FIXTURE=sites)
import sys
n = int(sys.argv[1]) if len(sys.argv) > 1 else 512
p = ['typedef unsigned long long u64; typedef unsigned int u32;',
     'struct bucket { u64 sel; u64 (*imp)(void *, u64, u64); };',
     'struct cls { u64 isa, super; struct bucket *b; u32 mask, pad; };', 'struct obj { struct cls *isa; u64 v; };',
     'u64 msg(void *o, u64 sel, u64 a);']
p += ['static u64 m%d(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * %du + a; }' % (i, 2 * i + 3) for i in range(n)]
p.append('static u64 (*const ms[%d])(void *, u64, u64) = {%s};' % (n, ', '.join('m%d' % i for i in range(n))))
p.append('static struct bucket caches[%d][4]; static struct cls cl[%d]; static struct obj os[%d];' % (n, n, n))
p.append('__attribute__((noinline)) static void setup(void) { _Pragma("clang loop vectorize(disable) interleave(disable)") '
         'for (int i = 0; i < %d; i++) { cl[i].b = caches[i]; cl[i].mask = 3; caches[i][1].sel = 0x1001; caches[i][1].imp = ms[i]; '
         'os[i].isa = &cl[i]; os[i].v = i; } }' % n)
p.append('__attribute__((noinline)) u64 frame(u32 n) {\n  u64 acc = 0;\n  for (u32 k = 0; k < n; k++) {')
p += ['    acc += msg(&os[%d], 0x1001, k);' % i for i in range(n)]
p.append('  }\n  return acc;\n}')
p.append('u64 work(u64 k) { setup(); return frame(k ? 200 : 2000); }')
print('\n'.join(p))
