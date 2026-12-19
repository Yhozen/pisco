// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64shared/b.c: another program on the same framework (a.c): it calls into it at f1, which a.c does too, and
// at f2, which it does not
typedef unsigned long long u64;
u64 f1(u64, u64, int), f2(u64, u64, int);
static u64 mine(u64 r, u64 i) { r ^= r >> 17; r *= 0xff51afd7ed558ccdULL + i; return r; }
u64 helper(u64 r, u64 i) { return mine(r, i) + mine(i, r); }
u64 work(u64 k) { u64 r = 7; for (int i = 0; i < 2000; i++) { r += f1(r ^ i, k, 3); r += f2(r, i + k, 3); r = helper(r, i); } return r; }
