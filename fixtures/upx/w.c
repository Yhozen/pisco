// SPDX-License-Identifier: GPL-2.0-or-later
// our own program, packed with UPX by tests/upx.sh
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static int cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
int main(void) {
  static int v[20000]; unsigned s = 1; for (int i = 0; i < 20000; i++) v[i] = (s = s * 1103515245 + 12345) >> 8;
  qsort(v, 20000, sizeof *v, cmp);
  double x = 0; for (int i = 1; i < 100000; i++) x += sqrt((double)i) / (double)i;
  char b[64]; strcpy(b, "packed"); strcat(b, " program");
  printf("%s: min %d max %d sum %.6f\n", b, v[0], v[19999], x);
  return 0;
}
