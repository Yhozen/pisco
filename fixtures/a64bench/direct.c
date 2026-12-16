// SPDX-License-Identifier: GPL-2.0-or-later
// bench.c compiled straight to wasm (the wasm ceiling): its message send in C
typedef unsigned long long u64;
struct bucket { u64 sel; u64 (*imp)(void *, u64, u64); };
struct cls { u64 isa, super; struct bucket *b; unsigned mask, pad; };
u64 msg(void *o, u64 sel, u64 a) { struct cls *c = *(struct cls **)o; unsigned i = sel & c->mask; while (c->b[i].sel != sel) i = (i + 1) & c->mask; return c->b[i].imp(o, sel, a); }
u64 work(u64 k);
void setup(void) {}
u64 run(u64 k) { return work(k); }
