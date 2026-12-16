// SPDX-License-Identifier: GPL-2.0-or-later
// the native reference: bench.c compiled for the host, its message send in C
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef unsigned long long u64;
struct bucket { u64 sel; u64 (*imp)(void *, u64, u64); };
struct cls { u64 isa, super; struct bucket *b; unsigned mask, pad; };
u64 msg(void *o, u64 sel, u64 a) { struct cls *c = *(struct cls **)o; unsigned i = sel & c->mask; while (c->b[i].sel != sel) i = (i + 1) & c->mask; return c->b[i].imp(o, sel, a); }
u64 work(u64 k);
int main(int argc, char **argv) {
  for (int a = 1; a < argc; a++) { u64 k = atoi(argv[a]); struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0); u64 r = work(k); clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("%llu %016llx %.1f ms\n", k, r, (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6); }
}
