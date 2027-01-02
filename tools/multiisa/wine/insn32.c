// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// ns per instruction in 32-bit code, for the forms bench.c's float loop uses
#include <stdio.h>
#include <time.h>
static float m[64] __attribute__((aligned(16)));
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }
#define T(name, ins) { double t0 = now(); for (int i = 0; i < 100000; i++) \
  __asm__ volatile(ins "\n" ins "\n" ins "\n" ins "\n" ins "\n" ins "\n" ins "\n" ins :: "r"(m) : "xmm0", "xmm1", "memory", "cc"); \
  printf("%-22s %7.1f ns\n", name, (now() - t0) / 800000); fflush(stdout); }
int main(void) {
  for (int i = 0; i < 64; i++) m[i] = 1.0f;
  volatile float third = 3.f; third = 1.f / third; /* records "inexact", as any real program has */
  __asm__ volatile("movaps (%0), %%xmm0\n\tmovaps (%0), %%xmm1" :: "r"(m) : "xmm0", "xmm1");
  T("mulps reg", "mulps %%xmm1, %%xmm0")
  T("mulps mem", "mulps 16(%0), %%xmm0")
  T("addss mem", "addss 16(%0), %%xmm0")
  T("movss store", "movss %%xmm0, 32(%0)")
  T("movlps store", "movlps %%xmm0, 32(%0)")
  T("movsd load", "movsd 16(%0), %%xmm0")
  T("xorps mem", "xorps 16(%0), %%xmm1")
  return 0;
}
