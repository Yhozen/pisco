// SPDX-License-Identifier: GPL-2.0-or-later
// what lifted code needs of a libc in wasm, freestanding: memcpy and friends, fmaf (musl's, via double), clock_gettime
typedef __SIZE_TYPE__ size_t; typedef unsigned long long u64; typedef unsigned u32;
void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; if (a < b) while (n--) *a++ = *b++; else while (n--) a[n] = b[n]; return d; }
void *memset(void *d, int c, size_t n) { unsigned char *a = d; while (n--) *a++ = c; return d; }
// musl's fmaf: the product is exact in double; the sum rounded to double is right unless it lands on a float midpoint
float fmaf(float x, float y, float z) {
  double xy = (double)x * y, r = xy + z; union { double f; u64 i; } u = {r}; int e = u.i >> 52 & 0x7ff;
  if ((u.i & 0x1fffffff) != 0x10000000 || e == 0x7ff || (r - xy == z && r - z == xy)) return (float)r;
  double err = xy == r - z ? z - (r - xy) : xy - (r - z); /* round to odd: nudge r toward err */
  if ((err > 0) == (r > 0) && err != 0) u.i++; else if (err != 0) u.i--; return (float)u.f;
}
__attribute__((import_module("env"), import_name("now"))) double js_now(void);
struct timespec { long long tv_sec; long tv_nsec; };
int clock_gettime(int c, struct timespec *t) { double ms = js_now(); t->tv_sec = (long long)(ms / 1000); t->tv_nsec = (long)((ms - t->tv_sec * 1000.0) * 1e6); return 0; }
