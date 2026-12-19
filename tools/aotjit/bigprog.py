#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/aotjit/bigprog.py [functions [wide]]: writes to stdout a C program the size of an app's or a framework's code
# (default 2,000 functions, about 230,000 AArch64 instructions at -O2) for tools/aotjit/compilecost.sh. Each function
# runs a short loop on a shared table, a switch and two calls to others, a fixed pseudo-random graph three deep;
# work(0) calls the first 2,000 times, work(1) 300,000. The same functions every time (a fixed seed). With `wide`
# after the count, work(2) is a frame of a UI's shape: every function called directly in turn, four times over, so
# that each is entered a few times a frame and none is hot by itself. With `lib`, the functions alone, with no work(): a
# framework for programs of their own (fixtures/a64shared)
import random, sys
n = int(sys.argv[1]) if len(sys.argv) > 1 else 2000; wide = sys.argv[2:] == ['wide']; lib = sys.argv[2:] == ['lib']
r = random.Random(1)
p = ['typedef unsigned long long u64; typedef unsigned int u32;', 'static u64 tab[256];']
p += ['u64 f%d(u64 x, u64 y, int d);' % i for i in range(n)]
for i in range(n):
    p += ['u64 f%d(u64 x, u64 y, int d) {' % i,
          '  u64 s = x ^ %dULL;' % r.randrange(1 << 20),
          '  for (int k = 0; k < %d; k++) { s = s * 6364136223846793005ULL + y; s ^= s >> %d; tab[(s >> 7) & 255] += s; }'
          % (r.randrange(3, 9), r.randrange(1, 63)),
          '  switch ((u32)(s >> 13) & 7) {',
          '  case 0: s += y * 3; break; case 1: s ^= y << 5; break; case 2: s -= x; break; case 3: s = (s << 9) | (s >> 55); break;',
          '  case 4: s += tab[y & 255]; break; case 5: s *= 0x9e3779b97f4a7c15ULL; break; default: s ^= 0x5555; }',
          '  if (d > 0) { s += f%d(s, y + %d, d - 1); if (s & 1) s ^= f%d(y, s, d - 1); }' % (r.randrange(n), i, r.randrange(n)),
          '  return s;', '}']
if wide:
    p.append('__attribute__((noinline)) u64 wide(u64 r) {\n' + ''.join('  r += f%d(r, %d, 1);\n' % (i, i) for i in range(n)) + '  return r;\n}')
    p.append('u64 work(u64 k) { u64 r = 0; if (k == 2) { for (int j = 0; j < 4; j++) r += wide(r + j); return r; }'
             ' for (int i = 0; i < (k ? 300000 : 2000); i++) r += f0(r + i, k + i, 3); return r; }')
elif not lib:
    p.append('u64 work(u64 k) { u64 r = 0; for (int i = 0; i < (k ? 300000 : 2000); i++) r += f0(r + i, k + i, 3); return r; }')
print('\n'.join(p))
