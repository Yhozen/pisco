// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// ns per instruction: one instruction eight times in a loop
#include <stdio.h>
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }
#define R8(s) s "\n\t" s "\n\t" s "\n\t" s "\n\t" s "\n\t" s "\n\t" s "\n\t" s "\n\t"
#define T(name, ins) do { long n = 200000; double t0 = now(); \
  __asm__ volatile("pxor %%xmm0,%%xmm0\n\tpxor %%xmm1,%%xmm1\n1:\n\t" R8(ins) "dec %0\n\tjnz 1b" : "+r"(n) : "r"(mem) : "xmm0", "xmm1", "eax", "cc", "memory"); \
  printf("%-22s %8.1f ns\n", name, (now() - t0) / (200000 * 8.0)); fflush(stdout); } while (0)
int main(void) {
  static float mem[8] __attribute__((aligned(16)));
  T("add (integer)", "add $1, %%eax");
  T("movaps load", "movaps (%1), %%xmm1");
  T("addss", "addss %%xmm1, %%xmm0");
  T("mulss mem", "mulss (%1), %%xmm0");
  T("movss store", "movss %%xmm0, (%1)");
  T("xorps", "xorps %%xmm1, %%xmm0");
  T("addps", "addps %%xmm1, %%xmm0");
  T("mulps mem", "mulps (%1), %%xmm0");
  T("shufps", "shufps $0x55, %%xmm1, %%xmm0");
  T("unpcklps", "unpcklps %%xmm1, %%xmm0");
  T("movlhps", "movlhps %%xmm1, %%xmm0");
  T("ucomiss", "ucomiss %%xmm1, %%xmm0");
  T("comiss", "comiss %%xmm1, %%xmm0");
  T("cvtsi2ss", "cvtsi2ss %%eax, %%xmm0");
  T("cvttss2si", "cvttss2si %%xmm0, %%eax");
  T("cvtss2sd", "cvtss2sd %%xmm1, %%xmm0");
  T("cvtdq2ps", "cvtdq2ps %%xmm1, %%xmm0");
  T("sqrtss", "sqrtss %%xmm1, %%xmm0");
  T("minss", "minss %%xmm1, %%xmm0");
  T("cmpltps", "cmpltps %%xmm1, %%xmm0");
  T("x87 fld+fstp", "flds (%1)\n\tfstps (%1)");
  return 0;
}
