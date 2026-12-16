// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/cases.c <n> <seed> <file>: n single-precision FMLA/FMADD cases (the addend and the two factors:
// random bits, numbers near 1, subnormals, signed zeros, infinities, NaNs, and sums that cancel or land on a halfway
// point), each with rt/linux-a64/a64.h's FMAS built for this machine (fmaf from its libm), into file
#include <stdio.h>
#include <stdlib.h>
#include "linux-a64/a64.h"
u8 G[1];
static u64 s;
static u32 rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (u32)s; }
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
int main(int argc, char **argv) {
  if (argc != 4) { fprintf(stderr, "usage: %s <n> <seed> <file>\n", argv[0]); return 2; }
  long n = atol(argv[1]); s = strtoull(argv[2], 0, 0) | 1; FILE *o = fopen(argv[3], "wb"); if (!o) return 1;
  for (long i = 0; i < n; i++) {
    u32 a = f32(), x = f32(), y = f32();
    if (rnd() % 4 == 0) { y = 0x3f800000; a = x ^ 0x80000000; a += rnd() % 5 - 2; }  // x*1 - x, give or take an ulp
    if (rnd() % 8 == 0) { x = (rnd() & 0xffffff) | 0x4b000000; y = 0x3f000000 | (rnd() & 0x80000000); }  // n/2: halfway points
    u32 r = FB32(FMAS(BF32(a), BF32(x), BF32(y)));
    u32 c[4] = {a, x, y, r}; fwrite(c, 4, 4, o);
  }
  return fclose(o) ? 1 : 0;
}
