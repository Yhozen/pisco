// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// every fpext form on awkward operands, under several MXCSR settings, with the sticky flags cleared or left:
// result bits, MXCSR and EFLAGS afterwards. One hash per form and setting, to compare with the real CPU.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef unsigned long W;
typedef struct { uint32_t u[4]; } V __attribute__((aligned(16)));
static const uint32_t pool[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x40200000, 0x3eaaaaab, 0x7f800000, 0xff800000,
  0x7fc00001, 0xffc12345, 0x7f800001, 0x00000001, 0x807fffff, 0x00800000, 0x80800001, 0x7f7fffff, 0xff7fffff, 0x4f000000,
  0xcf000000, 0x4effffff, 0x34000000, 0x0c000000, 0x73000000, 0x3f800001};
#define N (int)(sizeof pool / 4)
static uint64_t h; static void mix(uint64_t v) { h = (h ^ v) * 1099511628211ull; }
static V va[64], vb[64];
static uint32_t rnd(void) { static uint32_t s = 2463534242u; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
#define FORM(name, ins) { h = 14695981039346656037ull; uint32_t csr = set; __asm__ volatile("ldmxcsr %0" :: "m"(csr)); \
  for (int r = 0; r < 40; r++) for (int i = 0; i < 64; i++) { V out; uint32_t after; W fl, gp = va[i].u[0]; \
    if (clear) __asm__ volatile("ldmxcsr %0" :: "m"(csr)); \
    __asm__ volatile("movaps %4, %%xmm0\n\tmovaps %5, %%xmm1\n\tcmp %k3, %k3\n\t" ins "\n\tpushf\n\tpop %2\n\tmovaps %%xmm0, %0\n\tstmxcsr %1" \
      : "=m"(out), "=m"(after), "=&r"(fl), "+&r"(gp) : "m"(va[(i + r) & 63]), "m"(vb[(i * 5 + r) & 63]) : "xmm0", "xmm1", "cc"); \
    for (int k = 0; k < 4; k++) mix(out.u[k]); mix(after); mix(fl & 0x8d5); mix((uint32_t)gp); } \
  printf("%-10s %04x %s %016llx\n", name, set, clear ? "clr " : "keep", (unsigned long long)h); }
int main(void) {
  for (int i = 0; i < 64; i++) for (int k = 0; k < 4; k++) {
    va[i].u[k] = i < N ? pool[(i + k) % N] : i < 48 ? pool[rnd() % N] : (rnd() & 0x807fffff) | ((100 + rnd() % 56) << 23);
    vb[i].u[k] = i < N ? pool[(i * 7 + k) % N] : i < 48 ? pool[rnd() % N] : (rnd() & 0x807fffff) | ((100 + rnd() % 56) << 23);
  }
  const uint32_t sets[] = {0x1f80, 0x7f80, 0x3f80, 0x9fc0};
  for (int s = 0; s < 4; s++) for (int clear = 0; clear < 2; clear++) {
    uint32_t set = sets[s];
    FORM("addps", "addps %%xmm1, %%xmm0") FORM("subps", "subps %%xmm1, %%xmm0") FORM("mulps", "mulps %%xmm1, %%xmm0") FORM("divps", "divps %%xmm1, %%xmm0")
    FORM("minps", "minps %%xmm1, %%xmm0") FORM("maxps", "maxps %%xmm1, %%xmm0") FORM("sqrtps", "sqrtps %%xmm1, %%xmm0")
    FORM("cvtdq2ps", "cvtdq2ps %%xmm1, %%xmm0") FORM("shufps", "shufps $0x9c, %%xmm1, %%xmm0")
    FORM("cmpeqps", "cmpps $0, %%xmm1, %%xmm0") FORM("cmpltps", "cmpps $1, %%xmm1, %%xmm0") FORM("cmpleps", "cmpps $2, %%xmm1, %%xmm0") FORM("cmpneqps", "cmpps $4, %%xmm1, %%xmm0")
    FORM("minss", "minss %%xmm1, %%xmm0") FORM("maxss", "maxss %%xmm1, %%xmm0") FORM("sqrtss", "sqrtss %%xmm1, %%xmm0")
    FORM("unpcklps", "unpcklps %%xmm1, %%xmm0") FORM("unpckhps", "unpckhps %%xmm1, %%xmm0") FORM("movlhps", "movlhps %%xmm1, %%xmm0") FORM("movhlps", "movhlps %%xmm1, %%xmm0")
    FORM("cvtss2sd", "cvtss2sd %%xmm1, %%xmm0") FORM("cvtsd2ss", "cvtsd2ss %%xmm1, %%xmm0")
    FORM("comiss", "comiss %%xmm1, %%xmm0") FORM("ucomiss", "ucomiss %%xmm1, %%xmm0") FORM("comisd", "comisd %%xmm1, %%xmm0") FORM("comissm", "comiss %5, %%xmm0")
    FORM("cvtsi2ss", "cvtsi2ss %k3, %%xmm0") FORM("cvtsi2sd", "cvtsi2sd %k3, %%xmm0") FORM("cvttss2si", "cvttss2si %%xmm1, %k3") FORM("cvttsd2si", "cvttsd2si %%xmm1, %k3")
  }
  return 0;
}
