// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
#include <stdio.h>
#include <stdint.h>
typedef struct { uint32_t u[4]; } V __attribute__((aligned(16)));
#define RUN(name, ins, x) { V in = {{(x), 0, 0, 0}}, out = {{0}}; uint32_t set = 0x1f80, after; \
  __asm__ volatile("ldmxcsr %2\n\tpxor %%xmm0, %%xmm0\n\tmovaps %3, %%xmm1\n\t" ins "\n\tmovaps %%xmm0, %0\n\tstmxcsr %1" : "=m"(out), "=m"(after) : "m"(set), "m"(in) : "xmm0", "xmm1"); \
  printf("%s %08x -> %08x%08x mxcsr %04x\n", name, (uint32_t)(x), out.u[1], out.u[0], after); }
int main(void) {
  const uint32_t s[] = {0x3eaaaaab, 0x40200000, 0x7fc00001, 0x7f800001, 0x00000001, 0xbf800000, 0x80000000, 0x34000000, 0x7f7fffff};
  for (int i = 0; i < 9; i++) { RUN("sqrtss", "sqrtss %%xmm1, %%xmm0", s[i]) RUN("cvtss2sd", "cvtss2sd %%xmm1, %%xmm0", s[i]) }
  const uint64_t d[] = {0x3ff0000000000000ull, 0x3fd5555555555555ull, 0x47efffffe0000000ull, 0x47f0000000000000ull, 0x3690000000000000ull, 0x7ff8000000000001ull};
  for (int i = 0; i < 6; i++) { V in = {{(uint32_t)d[i], (uint32_t)(d[i] >> 32), 0, 0}}, out; uint32_t set = 0x1f80, after;
    __asm__ volatile("ldmxcsr %2\n\tpxor %%xmm0, %%xmm0\n\tcvtsd2ss %3, %%xmm0\n\tmovaps %%xmm0, %0\n\tstmxcsr %1" : "=m"(out), "=m"(after) : "m"(set), "m"(in) : "xmm0");
    printf("cvtsd2ss %016llx -> %08x mxcsr %04x\n", (unsigned long long)d[i], out.u[0], after); }
  return 0;
}
