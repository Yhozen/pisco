// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/cases.c <n> <seed> <file> <file64>: n FMLA/FMADD cases of single precision into file and of double into
// file64 (the addend and the two factors:
// random bits, numbers near 1, subnormals, signed zeros, infinities, NaNs, and sums that cancel or land on a halfway
// point), each with rt/linux-a64/a64.h's FMAS or FMAD built for this machine (fmaf and fma from its libm)
#include <stdio.h>
#include <stdlib.h>
#include "linux-a64/a64.h"
u8 G[1];
static u64 s;
static u32 rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (u32)s; }
static u64 rnd64(void) { return (u64)rnd() << 32 | rnd(); }
static u32 f32(void) {
  static const u32 sp[] = {0, 0x80000000, 0x7f800000, 0xff800000, 0x7fc00000, 0x7f800001, 0xffc12345, 0x7f7fffff, 0x00800000, 0x00000001, 0x3f800000, 0xbf800000};
  u32 r = rnd();
  switch (rnd() % 8) {
  case 0: return (r & 0x807fffff) | (100 + rnd() % 56) << 23;
  case 1: return r & 0x80ffffff;
  case 2: return (r & 0x803fffff) | (60 + rnd() % 8) << 23;
  case 3: return sp[rnd() % 12];
  default: return r;
  }
}
static u64 f64(void) {
  static const u64 sp[] = {0, 1ULL << 63, 0x7ff0000000000000ULL, 0xfff0000000000000ULL, 0x7ff8000000000000ULL, 0x7ff0000000000001ULL, 0xfff8000000012345ULL, 0x7fefffffffffffffULL, 0x0010000000000000ULL, 1, 0x3ff0000000000000ULL};
  u64 r = rnd64();
  switch (rnd() % 8) {
  case 0: return (r & 0x800fffffffffffffULL) | (u64)(900 + rnd() % 248) << 52;
  case 1: return r & 0x801fffffffffffffULL;
  case 2: return (r & 0x8003ffffffffffffULL) | (u64)(480 + rnd() % 8) << 52;
  case 3: return sp[rnd() % 11];
  default: return r;
  }
}
int main(int argc, char **argv) {
  if (argc != 5) { fprintf(stderr, "usage: %s <n> <seed> <file> <file64>\n", argv[0]); return 2; }
  long n = atol(argv[1]); s = strtoull(argv[2], 0, 0) | 1; FILE *o = fopen(argv[3], "wb"), *o64 = fopen(argv[4], "wb"); if (!o || !o64) return 1;
  for (long i = 0; i < n; i++) {
    u32 a = f32(), x = f32(), y = f32();
    if (rnd() % 4 == 0) { y = 0x3f800000; a = x ^ 0x80000000; a += rnd() % 5 - 2; }  // x*1 - x, give or take an ulp
    if (rnd() % 8 == 0) { x = (rnd() & 0xffffff) | 0x4b000000; y = 0x3f000000 | (rnd() & 0x80000000); }  // n/2: halfway points
    u32 r = FB32(FMAS(BF32(a), BF32(x), BF32(y)));
    u32 c[4] = {a, x, y, r}; fwrite(c, 4, 4, o);
    u64 A = f64(), X = f64(), Y = f64();
    if (rnd() % 4 == 0) { Y = 0x3ff0000000000000ULL; A = (X ^ 1ULL << 63) + rnd() % 5 - 2; }
    if (rnd() % 8 == 0) { X = (rnd64() & 0xfffffffffffffULL) | 0x4330000000000000ULL; Y = 0x3fe0000000000000ULL | (rnd64() & 1ULL << 63); }
    u64 d[4] = {A, X, Y, FB64(FMAD(BF64(A), BF64(X), BF64(Y)))}; fwrite(d, 8, 4, o64);
  }
  return fclose(o) | fclose(o64) ? 1 : 0;
}
