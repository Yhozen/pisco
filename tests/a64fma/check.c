// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/check.c, built for wasm: rt/linux-a64/a64.h's FMAS on cases.c's cases, which the page
// writes at buf; check(n) is how many differ, the first's index in first. With A64_WASM_RELAXED_FMA, check64 does
// FMAD's (the default build would call libm's fma, which tools/perf/a64/wlibc.c has not got)
#include "linux-a64/a64.h"
u8 G[1];
unsigned char buf[16 << 16];
int first = -1;
int check(int n) {
  int bad = 0;
  for (int i = 0; i < n; i++) {
    u32 c[4]; memcpy(c, buf + i * 16, 16);
    int b = FB32(FMAS(BF32(c[0]), BF32(c[1]), BF32(c[2]))) != c[3];
    if (b && first < 0) first = i;
    bad += b;
  }
  return bad;
}
#ifdef A64_WASM_RELAXED_FMA
int check64(int n) {
  int bad = 0;
  for (int i = 0; i < n; i++) {
    u64 d[4]; memcpy(d, buf + i * 32, 32);
    int b = FB64(FMAD(BF64(d[0]), BF64(d[1]), BF64(d[2]))) != d[3];
    if (b && first < 0) first = i;
    bad += b;
  }
  return bad;
}
#endif
