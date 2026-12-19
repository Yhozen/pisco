// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64shared/a.c: a program of its own on tools/aotjit/bigprog.py's framework (`lib`), which
// tools/aotjit/shared.sh links at the same addresses in each program, as iOS maps its frameworks: work() calls into it
// at f0 and f1 and does some work of its own
typedef unsigned long long u64;
u64 f0(u64, u64, int), f1(u64, u64, int);
static u64 own(u64 r, u64 i) { for (int j = 0; j < 8; j++) r = (r ^ (i << j)) * 31 + 7; return r; }
u64 work(u64 k) { u64 r = 0; for (int i = 0; i < 2000; i++) { r += f0(r + i, k + i, 3); r += f1(r, i, 3); r = own(r, i); } return r; }
