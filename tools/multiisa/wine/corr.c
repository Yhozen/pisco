// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// the new compiled float instructions against the real CPU: hash of the results of each over many inputs
#include <stdio.h>
#include <string.h>
#include <stdint.h>
static float in[64][4] __attribute__((aligned(16)));
#define RUN(name, ins) do { uint64_t h = 14695981039346656037ull; for (int r = 0; r < 3000; r++) for (int i = 0; i < 64; i++) { \
  uint32_t out[4] __attribute__((aligned(16))); float *a = in[i], *b = in[(i * 7 + r) & 63]; \
  __asm__ volatile("movaps (%1), %%xmm0\n\tmovaps (%2), %%xmm1\n\t" ins "\n\tmovaps %%xmm0, (%0)" : : "r"(out), "r"(a), "r"(b) : "xmm0", "xmm1", "memory"); \
  for (int k = 0; k < 4; k++) { uint32_t v = out[k]; if ((v & 0x7fffffff) > 0x7f800000) v = 0x7fc00000; h = (h ^ v) * 1099511628211ull; } } \
  printf("%-14s %016llx\n", name, (unsigned long long)h); } while (0)
int main(void) {
  const float special[] = {0.f, -0.f, 1.f, -1.f, 0.5f, 3.25f, -1000.75f, 1e30f, -1e30f, 1e-30f, __builtin_inff(), -__builtin_inff(), __builtin_nanf(""), 16777216.f, 7.f, 123456.7f};
  for (int i = 0; i < 64; i++) for (int k = 0; k < 4; k++) in[i][k] = (i < 16) ? special[(i + k * 5) & 15] : (float)((i * 37 + k * 11) % 101 - 50) * 0.37f;
  RUN("addps", "addps %%xmm1, %%xmm0"); RUN("subps", "subps %%xmm1, %%xmm0"); RUN("mulps", "mulps %%xmm1, %%xmm0"); RUN("divps", "divps %%xmm1, %%xmm0");
  RUN("addpd", "addpd %%xmm1, %%xmm0"); RUN("mulpd", "mulpd %%xmm1, %%xmm0");
  RUN("addps mem", "addps (%2), %%xmm0"); RUN("mulps mem", "mulps (%2), %%xmm0"); RUN("sqrtps mem", "sqrtps (%2), %%xmm0");
  RUN("minps", "minps %%xmm1, %%xmm0"); RUN("maxps", "maxps %%xmm1, %%xmm0"); RUN("minss", "minss %%xmm1, %%xmm0"); RUN("maxss", "maxss %%xmm1, %%xmm0");
  RUN("sqrtps", "sqrtps %%xmm1, %%xmm0"); RUN("sqrtss", "sqrtss %%xmm1, %%xmm0"); RUN("cvtdq2ps", "cvtdq2ps %%xmm1, %%xmm0");
  RUN("shufps 1b", "shufps $0x1b, %%xmm1, %%xmm0"); RUN("shufps e4", "shufps $0xe4, %%xmm1, %%xmm0"); RUN("shufps 55", "shufps $0x55, %%xmm1, %%xmm0");
  RUN("unpcklps", "unpcklps %%xmm1, %%xmm0"); RUN("unpckhps", "unpckhps %%xmm1, %%xmm0"); RUN("movlhps", "movlhps %%xmm1, %%xmm0"); RUN("movhlps", "movhlps %%xmm1, %%xmm0"); RUN("cvtss2sd", "cvtss2sd %%xmm1, %%xmm0"); RUN("cvtsd2ss", "cvtsd2ss %%xmm1, %%xmm0");
  RUN("cmpeqps", "cmpeqps %%xmm1, %%xmm0"); RUN("cmpltps", "cmpltps %%xmm1, %%xmm0"); RUN("cmpleps", "cmpleps %%xmm1, %%xmm0"); RUN("cmpneqps", "cmpneqps %%xmm1, %%xmm0");
  return 0;
}
