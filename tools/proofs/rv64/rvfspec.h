// SPDX-License-Identifier: GPL-2.0-or-later
// What the RISC-V manual says the F and D instructions do (Volume I, 20240411: "F" Extension for Single-Precision
// Floating-Point, "D" Extension for Double-Precision), for the forms emu.c runs; rvspec.h includes it. The arithmetic
// is this machine's IEEE 754 arithmetic (x86-64's SSE: correctly rounded, as the manual asks), in the rounding mode
// the instruction names (fenv); what the manual adds to IEEE 754 is written out here:
//
//   - NaN-boxing (12.2): a single-precision value is the low 32 bits of a register whose upper 32 bits are all 1;
//     a register that is not so is read as the canonical NaN. A single-precision result is written boxed.
//   - the canonical NaN (11.3): an operation whose result is a NaN writes 0x7fc00000 (single) or 0x7ff8000000000000
//     (double), whatever the inputs' NaNs were.
//   - FMIN, FMAX (11.6): a NaN operand is ignored (both NaN: the canonical NaN); -0 is less than +0.
//   - FCVT to an integer (11.7): rounded by the rounding mode, then clamped: NaN and +inf to the largest value, -inf
//     to the smallest; a 32-bit result is sign-extended to 64 bits.
//   - FCLASS (11.9): one bit of ten; the signalling NaN (bit 8) and the quiet one (bit 9) told apart.
//
// Not here: the exception flags (fflags; the lifted code does not keep them).
#pragma once
#include <fenv.h>
#include <math.h>
#include <string.h>

#define RV_QNAN_S 0x7fc00000u
#define RV_QNAN_D 0x7ff8000000000000ull

static uint32_t rv_fS(const RV *s, unsigned r) { return (s->f[r] >> 32) == 0xffffffffu ? (uint32_t)s->f[r] : RV_QNAN_S; }
static uint64_t rv_fD(const RV *s, unsigned r) { return s->f[r]; }
static void rv_wfS(RV *s, unsigned rd, uint32_t v) { s->f[rd] = 0xffffffff00000000ull | v; }
static void rv_wfD(RV *s, unsigned rd, uint64_t v) { s->f[rd] = v; }
static float rv_asS(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static double rv_asD(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }
static uint32_t rv_bitsS(float f) { uint32_t b; memcpy(&b, &f, 4); return isnan(f) ? RV_QNAN_S : b; }
static uint64_t rv_bitsD(double d) { uint64_t b; memcpy(&b, &d, 8); return isnan(d) ? RV_QNAN_D : b; }
static int rv_nanS(uint32_t b) { return (b & 0x7f800000u) == 0x7f800000u && (b & 0x7fffff); }
static int rv_nanD(uint64_t b) { return (b & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (b & 0xfffffffffffffull); }

// rm: 0 RNE, 1 RTZ, 2 RDN, 3 RUP, 4 RMM, 7 dynamic (frm). fenv has no RMM: the arithmetic forms do not use it
static unsigned rv_rm(const RV *s, unsigned rm) { return rm == 7 ? s->frm : rm; }
static void rv_round(unsigned rm) {
  static const int mode[] = {FE_TONEAREST, FE_TOWARDZERO, FE_DOWNWARD, FE_UPWARD, FE_TONEAREST};
  fesetround(mode[rm < 5 ? rm : 0]);
}

// op 0 add, 1 sub, 2 mul, 3 div, 4 sqrt, 5 a*b+c, 6 a*b-c, 7 -(a*b)+c, 8 -(a*b)-c: one rounding each
static uint32_t rv_arithS(RV *s, int op, uint32_t a, uint32_t b, uint32_t c, unsigned rm) {
  volatile float x = rv_asS(a), y = rv_asS(b), z = rv_asS(c), r;
  rv_round(rv_rm(s, rm));
  switch (op) {
  case 0: r = x + y; break; case 1: r = x - y; break; case 2: r = x * y; break; case 3: r = x / y; break;
  case 4: r = sqrtf(x); break; case 5: r = fmaf(x, y, z); break; case 6: r = fmaf(x, y, -z); break;
  case 7: r = fmaf(-x, y, z); break; default: r = fmaf(-x, y, -z); break;
  }
  fesetround(FE_TONEAREST);
  return rv_bitsS(r);
}
static uint64_t rv_arithD(RV *s, int op, uint64_t a, uint64_t b, uint64_t c, unsigned rm) {
  volatile double x = rv_asD(a), y = rv_asD(b), z = rv_asD(c), r;
  rv_round(rv_rm(s, rm));
  switch (op) {
  case 0: r = x + y; break; case 1: r = x - y; break; case 2: r = x * y; break; case 3: r = x / y; break;
  case 4: r = sqrt(x); break; case 5: r = fma(x, y, z); break; case 6: r = fma(x, y, -z); break;
  case 7: r = fma(-x, y, z); break; default: r = fma(-x, y, -z); break;
  }
  fesetround(FE_TONEAREST);
  return rv_bitsD(r);
}
// max 0: FMIN, 1: FMAX
static uint32_t rv_minmaxS(int max, uint32_t a, uint32_t b) {
  if (rv_nanS(a) && rv_nanS(b)) return RV_QNAN_S;
  if (rv_nanS(a)) return b;
  if (rv_nanS(b)) return a;
  float x = rv_asS(a), y = rv_asS(b);
  if (x == y) return max ? (a & b) : (a | b);   // (+0 and -0: the sign bit decides; equal values: the same bits)
  return (max ? x > y : x < y) ? a : b;
}
static uint64_t rv_minmaxD(int max, uint64_t a, uint64_t b) {
  if (rv_nanD(a) && rv_nanD(b)) return RV_QNAN_D;
  if (rv_nanD(a)) return b;
  if (rv_nanD(b)) return a;
  double x = rv_asD(a), y = rv_asD(b);
  if (x == y) return max ? (a & b) : (a | b);
  return (max ? x > y : x < y) ? a : b;
}
// k 0 FSGNJ, 1 FSGNJN, 2 FSGNJX: a's bits but the sign, which is b's, not b's, or the two signs' xor
static uint32_t rv_sgnjS(int k, uint32_t a, uint32_t b) {
  uint32_t sa = a & 0x80000000u, sb = b & 0x80000000u, sign = k == 0 ? sb : k == 1 ? sb ^ 0x80000000u : sa ^ sb;
  return (a & 0x7fffffffu) | sign;
}
static uint64_t rv_sgnjD(int k, uint64_t a, uint64_t b) {
  uint64_t m = 0x8000000000000000ull, sa = a & m, sb = b & m, sign = k == 0 ? sb : k == 1 ? sb ^ m : sa ^ sb;
  return (a & ~m) | sign;
}
// k 0 FEQ, 1 FLT, 2 FLE: 0 when either is a NaN
static uint64_t rv_cmpS(int k, uint32_t a, uint32_t b) { float x = rv_asS(a), y = rv_asS(b); return k == 0 ? x == y : k == 1 ? x < y : x <= y; }
static uint64_t rv_cmpD(int k, uint64_t a, uint64_t b) { double x = rv_asD(a), y = rv_asD(b); return k == 0 ? x == y : k == 1 ? x < y : x <= y; }
static uint64_t rv_classS(uint32_t b) {
  int neg = b >> 31; uint32_t e = (b >> 23) & 0xff, m = b & 0x7fffff;
  if (e == 0xff) return m ? (m >> 22 ? 1u << 9 : 1u << 8) : neg ? 1 : 1u << 7;
  if (e == 0) return m ? (neg ? 1u << 2 : 1u << 5) : (neg ? 1u << 3 : 1u << 4);
  return neg ? 1u << 1 : 1u << 6;
}
static uint64_t rv_classD(uint64_t b) {
  int neg = b >> 63; uint64_t e = (b >> 52) & 0x7ff, m = b & 0xfffffffffffffull;
  if (e == 0x7ff) return m ? (m >> 51 ? 1u << 9 : 1u << 8) : neg ? 1 : 1u << 7;
  if (e == 0) return m ? (neg ? 1u << 2 : 1u << 5) : (neg ? 1u << 3 : 1u << 4);
  return neg ? 1u << 1 : 1u << 6;
}
// a value as a double, exactly (a single's NaN stays a NaN)
static double rv_valS(uint32_t b) { return (double)rv_asS(b); }
static double rv_valD(uint64_t b) { return rv_asD(b); }
// FCVT.W[U]/L[U]: k 0 w, 1 wu, 2 l, 3 lu
static uint64_t rv_toint(RV *s, int k, double v, unsigned rm) {
  static const double lo[] = {-2147483648.0, 0, -9223372036854775808.0, 0};
  static const double hi[] = {2147483647.0, 4294967295.0, 9223372036854775807.0, 18446744073709551615.0};   // (the last two: 2^63, 2^64)
  static const uint64_t max[] = {0x7fffffff, 0xffffffff, 0x7fffffffffffffffull, ~0ull}, min[] = {0x80000000u, 0, 0x8000000000000000ull, 0};
  uint64_t r;
  if (isnan(v)) r = max[k];
  else {
    switch (rv_rm(s, rm)) { case 1: v = trunc(v); break; case 2: v = floor(v); break; case 3: v = ceil(v); break; case 4: v = round(v); break; default: v = nearbyint(v); }
    if (k >= 2 ? v >= hi[k] : v > hi[k]) r = max[k];
    else if (v < lo[k]) r = min[k];
    else r = k == 0 ? (uint64_t)(int64_t)v : k == 1 ? (uint64_t)v : k == 2 ? (uint64_t)(int64_t)v : (uint64_t)v;
  }
  return k < 2 ? rv_sext(r, 32) : r;
}
// FCVT.S/D.W[U]/L[U]: x's low 32 bits (w, wu) or all 64, rounded by rm
static uint32_t rv_fromS(RV *s, int k, uint64_t x, unsigned rm) {
  volatile float r; rv_round(rv_rm(s, rm));
  switch (k) { case 0: r = (float)(int32_t)(uint32_t)x; break; case 1: r = (float)(uint32_t)x; break; case 2: r = (float)(int64_t)x; break; default: r = (float)x; }
  fesetround(FE_TONEAREST); return rv_bitsS(r);
}
static uint64_t rv_fromD(RV *s, int k, uint64_t x, unsigned rm) {
  volatile double r; rv_round(rv_rm(s, rm));
  switch (k) { case 0: r = (double)(int32_t)(uint32_t)x; break; case 1: r = (double)(uint32_t)x; break; case 2: r = (double)(int64_t)x; break; default: r = (double)x; }
  fesetround(FE_TONEAREST); return rv_bitsD(r);
}
static uint32_t rv_narrow(RV *s, uint64_t d, unsigned rm) { volatile double x = rv_asD(d); volatile float r; rv_round(rv_rm(s, rm)); r = (float)x; fesetround(FE_TONEAREST); return rv_bitsS(r); }
static uint64_t rv_widen(uint32_t f) { return rv_bitsD((double)rv_asS(f)); }
