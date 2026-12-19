// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64shared/d.c: another program on the same framework as c.c, with work of its own around the sends
typedef unsigned long long u64; typedef unsigned int u32;
u64 sends(u32 n, u32 w);
static u64 mix(u64 r) { r ^= r >> 29; r *= 0xbf58476d1ce4e5b9ULL; return r; }
u64 work(u64 k) { u64 r = 1; for (int i = 0; i < 4; i++) r = mix(r + sends(50000, 64)); return r; }
