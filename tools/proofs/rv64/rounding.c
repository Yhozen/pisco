// SPDX-License-Identifier: GPL-2.0-or-later
// rounding.c [n]: rt/linux-rv64/rv64.h's rounding modes other than to nearest (rm 1-4, what the F and D operations and
// conversions do with them, out of the host's round-to-nearest) against this machine's own: fesetround, x86-64 rounds
// in all four IEEE directions. RMM (to nearest, ties away), which fenv has not, from a wider format: a tie is exact
// there (double for a single, x87's long double for a double). The inputs lean to the edges: subnormal, near
// overflow, few bits (ties), exponents far apart (fma), sums that cancel. n per operation, mode and precision.
// check.sh test runs it; it needs no Unicorn.
#include <fenv.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "rv64.h"
u64 rv_fcsr; u8 G[16];
static u64 seed = 0x9e3779b97f4a7c15ull;
static u64 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static const int FE[] = {FE_TONEAREST, FE_TOWARDZERO, FE_DOWNWARD, FE_UPWARD};
static u32 fb(float f) { u32 b; memcpy(&b, &f, 4); return b; }
static u64 db(double d) { u64 b; memcpy(&b, &d, 8); return b; }
static float bf(u32 b) { float f; memcpy(&f, &b, 4); return f; }
static double bd(u64 b) { double d; memcpy(&d, &b, 8); return d; }
// inputs near the edges: any bits; small and large exponents; near 1 (ties and cancellation)
static float rf(void) {
  u32 b = (u32)rnd(); switch (rnd() % 8) {
  case 0: b = (b & 0x807fffff) | (u32)(rnd() % 4) << 23; break;          // subnormal, smallest normal
  case 1: b = (b & 0x807fffff) | (u32)(250 + rnd() % 5) << 23; break;    // near overflow
  case 2: b = (b & 0x800000ff) | (u32)(124 + rnd() % 6) << 23; break;    // few bits: exact sums, ties
  case 3: b = (b & 0x80000000) | (u32)(100 + rnd() % 56) << 23 | (u32)(rnd() % 4) << 21; break;
  case 4: b = (b & 0x80ffffff) | 0x3f000000; break; }
  return bf(b);
}
static double rd(void) {
  u64 b = rnd(); switch (rnd() % 8) {
  case 0: b = (b & 0x800fffffffffffffull) | (rnd() % 4) << 52; break;
  case 1: b = (b & 0x800fffffffffffffull) | (2040 + rnd() % 7) << 52; break;
  case 2: b = (b & 0x80000000000000ffull) | (1020 + rnd() % 6) << 52; break;
  case 3: b = (b & 0x8000000000000000ull) | (900 + rnd() % 250) << 52 | (rnd() % 4) << 50; break;
  case 4: b = (b & 0x8000000000000000ull) | (rnd() % 2047) << 52 | (rnd() & 0xff) << 44; break;   // fma: exponents far apart
  case 5: b = (b & 0x80ffffffffffffffull) | 0x3fe0000000000000ull; break; }
  return bd(b);
}
// the exact op in a wider format, rounded each way; exact when down == up
static volatile float vf; static volatile double vd; static volatile long double vl;
static double wf(int o, float a, float b, float c, int fe) {
  fesetround(fe); volatile double x = a, y = b, z = c, r;
  switch (o) { case 0: r = x + y; break; case 1: r = x * y; break; case 2: r = x / y; break; case 3: r = sqrt(x); break; default: r = fma(x, y, z); }
  fesetround(FE_TONEAREST); return r;
}
static long double wd(int o, double a, double b, double c, int fe) {
  fesetround(fe); volatile long double x = a, y = b, z = c, r;
  switch (o) { case 0: r = x + y; break; case 1: r = x * y; break; case 2: r = x / y; break; case 3: r = sqrtl(x); break; default: r = fmal(x, y, z); }
  fesetround(FE_TONEAREST); return r;
}
static float of(int o, float a, float b, float c, int m) {   // the oracle
  if (m < 4) { fesetround(FE[m]); volatile float x = a, y = b, z = c, r;
    switch (o) { case 0: r = x + y; break; case 1: r = x * y; break; case 2: r = x / y; break; case 3: r = sqrtf(x); break; default: r = fmaf(x, y, z); }
    fesetround(FE_TONEAREST); return r; }
  float n = of(o, a, b, c, 0); double lo = wf(o, a, b, c, FE_DOWNWARD), hi = wf(o, a, b, c, FE_UPWARD);
  if (lo != hi || !isfinite(n)) return n;   // not exact in double: no tie
  float d = of(o, a, b, c, 2), u = of(o, a, b, c, 3);
  if (d != u && lo - d == u - lo) return lo > 0 ? u : d;   // a tie: away from zero
  return n;
}
static double od(int o, double a, double b, double c, int m) {
  if (m < 4) { fesetround(FE[m]); volatile double x = a, y = b, z = c, r;
    switch (o) { case 0: r = x + y; break; case 1: r = x * y; break; case 2: r = x / y; break; case 3: r = sqrt(x); break; default: r = fma(x, y, z); }
    fesetround(FE_TONEAREST); return r; }
  double n = od(o, a, b, c, 0); long double lo = wd(o, a, b, c, FE_DOWNWARD), hi = wd(o, a, b, c, FE_UPWARD);
  if (lo != hi || !isfinite(n)) return n;
  double d = od(o, a, b, c, 2), u = od(o, a, b, c, 3);
  if (d != u && lo - d == u - lo) return lo > 0 ? u : d;
  return n;
}
static float tf(int o, float a, float b, float c, int m) {
  switch (o) { case 0: return FADD_S(a, b, m); case 1: return FMUL_S(a, b, m); case 2: return FDIV_S(a, b, m); case 3: return FSQRT_S(a, m); default: return FMA_S(a, b, c, m); }
}
static double td(int o, double a, double b, double c, int m) {
  switch (o) { case 0: return FADD_D(a, b, m); case 1: return FMUL_D(a, b, m); case 2: return FDIV_D(a, b, m); case 3: return FSQRT_D(a, m); default: return FMA_D(a, b, c, m); }
}
// a conversion in a rounding mode: the operand read (volatile) after fesetround, the result stored before
#define CONV(name, T, S) static __attribute__((noinline)) T name(S x, int fe) { volatile S v = x; fesetround(fe); volatile T r = (T)v; fesetround(FE_TONEAREST); return r; }
CONV(cf, float, i64) CONV(cd, double, i64) CONV(cuf, float, u64) CONV(nf, float, double)
static const char *const OP[] = {"add", "mul", "div", "sqrt", "fma"};
int main(int argc, char **argv) {
  long n = argc > 1 ? atol(argv[1]) : 200000, bad = 0, runs = 0;
  for (int o = 0; o < 5; o++) for (int m = 1; m <= 4; m++) {
    long wrong = 0;
    for (long i = 0; i < n; i++) {
      float a = rf(), b = rf(), c = rf(); if (o == 3) a = fabsf(a);
      if (rnd() % 8 == 0) { b = -a; c = -(a * b); }   // (sums that cancel exactly; fma's when a*b is exact)
      float w = of(o, a, b, c, m), g = tf(o, a, b, c, m);
      if (fb(w) != fb(g) && !(w != w && g != g)) { if (wrong++ < 3) printf("single %s m=%d %a %a %a: %a, not %a\n", OP[o], m, a, b, c, w, g); }
      double A = rd(), B = rd(), C = rd(); if (o == 3) A = fabs(A);
      if (rnd() % 8 == 0) { B = -A; C = -(A * B); }
      double W = od(o, A, B, C, m), H = td(o, A, B, C, m);
      if (db(W) != db(H) && !(W != W && H != H)) { if (wrong++ < 3) printf("double %s m=%d %a %a %a: %a, not %a\n", OP[o], m, A, B, C, W, H); }
      runs += 2;
    }
    if (wrong) printf("%s m=%d: %ld wrong\n", OP[o], m, wrong);
    bad += wrong;
  }
  // the conversions: 64-bit integers to single and double, double to single
  for (int m = 1; m <= 4; m++) {
    long wrong = 0;
    for (long i = 0; i < n; i++) {
      i64 x = (i64)(rnd() >> (rnd() % 64)); if (rnd() % 2) x = -x; u64 u = rnd() >> (rnd() % 64);
      if (rnd() % 3 == 0) { int k = 25 + rnd() % 38; x = (i64)((u64)x & ~((1ull << (k - 25)) - 1)); u &= ~((1ull << (k - 25)) - 1); }
      double d = rd();
      float o1, g1; double o2, g2; float o3, g3; float o4, g4;
      if (m < 4) { o1 = cf(x, FE[m]); o2 = cd(x, FE[m]); o3 = nf(d, FE[m]); o4 = cuf(u, FE[m]); }
      else {   // RMM: a tie is exact in long double (64 bits), and in double for the narrowing
        float n1 = cf(x, FE_TONEAREST), d1 = cf(x, FE_DOWNWARD), u1 = cf(x, FE_UPWARD);
        double n2 = cd(x, FE_TONEAREST), d2 = cd(x, FE_DOWNWARD), u2 = cd(x, FE_UPWARD);
        float n3 = nf(d, FE_TONEAREST), d3 = nf(d, FE_DOWNWARD), u3 = nf(d, FE_UPWARD);
        float n4 = cuf(u, FE_TONEAREST), d4 = cuf(u, FE_DOWNWARD), u4 = cuf(u, FE_UPWARD);
        long double lx = x, lu = u;
        o1 = d1 != u1 && lx - d1 == u1 - lx ? (x > 0 ? u1 : d1) : n1;
        o2 = d2 != u2 && lx - d2 == u2 - lx ? (x > 0 ? u2 : d2) : n2;
        o3 = isfinite(n3) && d3 != u3 && d - d3 == u3 - d ? (d > 0 ? u3 : d3) : n3;
        o4 = d4 != u4 && lu - d4 == u4 - lu ? u4 : n4;
      }
      g1 = CVT_S_L(x, m); g2 = CVT_D_L(x, m); g3 = CVT_S_D(d, m); g4 = CVT_S_LU(u, m);
      if (fb(o1) != fb(g1)) { if (wrong++ < 3) printf("cvt.s.l m=%d %lld: %a, not %a\n", m, (long long)x, o1, g1); }
      if (db(o2) != db(g2)) { if (wrong++ < 3) printf("cvt.d.l m=%d %lld: %a, not %a\n", m, (long long)x, o2, g2); }
      if (fb(o3) != fb(g3) && !(o3 != o3 && g3 != g3)) { if (wrong++ < 3) printf("cvt.s.d m=%d %a: %a, not %a\n", m, d, o3, g3); }
      if (fb(o4) != fb(g4)) { if (wrong++ < 3) printf("cvt.s.lu m=%d %llu: %a, not %a\n", m, (unsigned long long)u, o4, g4); }
      runs += 4;
    }
    if (wrong) printf("cvt m=%d: %ld wrong\n", m, wrong);
    bad += wrong;
  }
  printf("rv64 rounding: %ld operations in the four other modes, %ld differ from this machine's\n", runs, bad);
  return bad != 0;
}
