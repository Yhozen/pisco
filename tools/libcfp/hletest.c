// SPDX-License-Identifier: GPL-2.0-or-later
// hletest: the C library's string helpers on many sizes, alignments, overlaps and contents; prints a hash of every
// result and of the buffers (native and lifted, with LIFTER_HLE=1 and without, must print the same)
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
static uint64_t s = 88172645463325252ull;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static uint64_t h = 1469598103934665603ull;
static void mix(uint64_t v) { for (int k = 0; k < 8; k++) { h ^= (v >> (8 * k)) & 0xff; h *= 1099511628211ull; } }
static unsigned char A[4096], B[4096];
void *(*volatile p_memcpy)(void *, const void *, size_t) = memcpy;
void *(*volatile p_memmove)(void *, const void *, size_t) = memmove;
void *(*volatile p_memset)(void *, int, size_t) = memset;
size_t (*volatile p_strlen)(const char *) = strlen;
int (*volatile p_memcmp)(const void *, const void *, size_t) = memcmp;
int (*volatile p_bcmp)(const void *, const void *, size_t) = bcmp;
int (*volatile p_strcmp)(const char *, const char *) = strcmp;
int (*volatile p_strncmp)(const char *, const char *, size_t) = strncmp;
static void fill(unsigned char *p, int n, int zeros) { for (int k = 0; k < n; k++) { p[k] = rnd() % 7 == 0 && zeros ? 0 : (unsigned char)(rnd() % 5 ? 'a' + rnd() % 3 : rnd()); } }
static void dump(const char *what) { for (int k = 0; k < 4096; k += 8) { uint64_t v; memcpy(&v, A + k, 8); mix(v); memcpy(&v, B + k, 8); mix(v); } printf("%-8s %016llx\n", what, (unsigned long long)h); }
static size_t sz(void) { int r = rnd() % 10; return r < 5 ? rnd() % 33 : r < 8 ? rnd() % 300 : rnd() % 1500; }
int main(void) {
  fill(A, 4096, 0); fill(B, 4096, 0);
  for (int i = 0; i < 20000; i++) { size_t n = sz(), d = rnd() % 2000, o = rnd() % 2000; mix((uint64_t)((unsigned char *)p_memcpy(A + d, B + o, n) - A)); if (i % 7 == 0) fill(B + rnd() % 2000, rnd() % 64, 0); }
  dump("memcpy");
  for (int i = 0; i < 20000; i++) { size_t n = sz(), d = rnd() % 2000, o = d + (rnd() % 64) - 32; if (o > 2000) o = d; mix((uint64_t)((unsigned char *)p_memmove(A + d, A + o, n) - A)); if (i % 7 == 0) fill(A + rnd() % 2000, rnd() % 64, 0); }
  dump("memmove");
  for (int i = 0; i < 20000; i++) { size_t n = sz(), d = rnd() % 2000; mix((uint64_t)((unsigned char *)p_memset(A + d, (int)rnd(), n) - A)); }
  dump("memset");
  fill(A, 4096, 1); fill(B, 4096, 1); A[4095] = B[4095] = 0;
  for (int i = 0; i < 20000; i++) mix(p_strlen((char *)A + rnd() % 4000));
  dump("strlen");
  for (int i = 0; i < 20000; i++) {
    size_t n = sz(), a = rnd() % 2000, b = rnd() % 2000;
    if (rnd() % 2) { memcpy(B + b, A + a, n); if (rnd() % 2 && n) B[b + rnd() % n] ^= (unsigned char)rnd(); }
    if (rnd() % 8 == 0) b = a;
    mix((uint64_t)(uint32_t)p_memcmp(A + a, B + b, n)); mix((uint64_t)(uint32_t)p_bcmp(A + a, B + b, n));
    mix((uint64_t)(uint32_t)p_strcmp((char *)A + a, (char *)B + b)); mix((uint64_t)(uint32_t)p_strncmp((char *)A + a, (char *)B + b, n));
    if (i % 5 == 0) { fill(A + rnd() % 2000, rnd() % 64, 1); A[4095] = 0; }
  }
  dump("cmp");
  printf("memcmp %d %d %d bcmp %d strcmp %d %d strncmp %d %d\n", p_memcmp("ab", "az", 2), p_memcmp("b", "a", 1), p_memcmp("\xff", "\x01", 1), p_bcmp("ab", "ac", 2), p_strcmp("abc", "abd"), p_strcmp("b", "a\xff"), p_strncmp("abc", "abd", 2), p_strncmp("abc", "abz", 3));
  return 0;
}
