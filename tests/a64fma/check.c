// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/check.c, built for wasm: rt/linux-a64/a64.h's FMAS on cases.c's cases, which the page
// writes at buf; check(n) is how many differ, the first's index in first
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
