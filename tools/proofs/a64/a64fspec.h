// SPDX-License-Identifier: GPL-2.0-or-later
// What the Arm ARM (DDI 0487, the instructions' "Operation" in C7 and the shared pseudocode of J1: FPUnpack,
// FPProcessNaN(s), FPDefaultNaN, FPConvertNaN, FPMulAdd, FPCompare, FPRoundInt, FPToFixed, FixedToFP) says the scalar
// floating-point instructions of fpgen.py do, with FPCR 0: round to nearest (ties to even), no flush to zero, NaNs
// propagated (not the default one). The arithmetic is this machine's IEEE 754 arithmetic (the manual's FPRound of the
// exact result is IEEE's), and around it the manual's own rules for NaNs, which IEEE leaves open and wasm leaves to
// the engine. It shares no code with rt/linux-a64/a64.h or crates/lifter/src/a64.rs. fpemu.c tests it in Unicorn.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct {
  uint64_t x[33];          // X0-X30, (XZR), SP
  uint8_t n, z, c, v;      // PSTATE.NZCV
  uint8_t vr[32][16];      // V0-V31, little-endian
  uint64_t pc, next;
} F64;

static uint64_t a_x(const F64 *s, unsigned r, unsigned w) { uint64_t v = r == 31 ? 0 : s->x[r]; return w == 64 ? v : v & 0xffffffffu; }
static void a_setx(F64 *s, unsigned r, uint64_t v) { if (r != 31) s->x[r] = v; }
static uint64_t f_mask(unsigned w) { return w == 64 ? ~0ull : (1ull << w) - 1; }
static uint64_t f_sign(unsigned w) { return 1ull << (w - 1); }
// a scalar of w bits read from Vn's low bits; written, the rest of the 128-bit register is zero (C1.2.5)
static uint64_t f_get(const F64 *s, unsigned w, unsigned r) { uint64_t v = 0; memcpy(&v, s->vr[r], w / 8); return v; }
static void f_set(F64 *s, unsigned w, unsigned r, uint64_t v) { memset(s->vr[r], 0, 16); v &= f_mask(w); memcpy(s->vr[r], &v, w / 8); }

// ---- FPUnpack's kinds, and NaNs ----
static unsigned f_ebits(unsigned w) { return w == 64 ? 11 : 8; }
static uint64_t f_exp(uint64_t b, unsigned w) { return (b >> (w - 1 - f_ebits(w))) & ((1u << f_ebits(w)) - 1); }
static uint64_t f_frac(uint64_t b, unsigned w) { return b & ((1ull << (w - 1 - f_ebits(w))) - 1); }
static int f_isnan(uint64_t b, unsigned w) { return f_exp(b, w) == (1u << f_ebits(w)) - 1 && f_frac(b, w) != 0; }
static uint64_t f_qbit(unsigned w) { return 1ull << (w - 2 - f_ebits(w)); }
static int f_issnan(uint64_t b, unsigned w) { return f_isnan(b, w) && !(b & f_qbit(w)); }
static int f_isinf(uint64_t b, unsigned w) { return f_exp(b, w) == (1u << f_ebits(w)) - 1 && f_frac(b, w) == 0; }
static int f_iszero(uint64_t b, unsigned w) { return (b & ~f_sign(w) & f_mask(w)) == 0; }
static uint64_t f_quiet(uint64_t b, unsigned w) { return (b | f_qbit(w)) & f_mask(w); }   // FPProcessNaN
static uint64_t f_defnan(unsigned w) { return w == 64 ? 0x7ff8000000000000ull : 0x7fc00000u; }   // FPDefaultNaN: positive, quiet, no payload
// FPProcessNaNs(3): a signalling NaN first, in operand order, quietened; then a quiet one, in operand order
static int f_nans(unsigned w, const uint64_t *op, int k, uint64_t *r) {
  for (int i = 0; i < k; i++) if (f_issnan(op[i], w)) { *r = f_quiet(op[i], w); return 1; }
  for (int i = 0; i < k; i++) if (f_isnan(op[i], w)) { *r = op[i]; return 1; }
  return 0;
}
// IEEE's arithmetic on the bits; an invalid operation (its result a NaN with no NaN in) gives the default NaN
static double f_d(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }
static float f_f(uint64_t b) { float f; uint32_t u = (uint32_t)b; memcpy(&f, &u, 4); return f; }
static uint64_t f_bd(double d) { uint64_t b; memcpy(&b, &d, 8); return d != d ? f_defnan(64) : b; }
static uint64_t f_bf(float f) { uint32_t b; memcpy(&b, &f, 4); return f != f ? f_defnan(32) : b; }

static void f_arith(F64 *s, int k, unsigned w, unsigned d, unsigned n, unsigned m) {
  uint64_t op[2] = {f_get(s, w, n), f_get(s, w, m)}, r;
  if (!f_nans(w, op, 2, &r)) {
    if (w == 64) { double a = f_d(op[0]), b = f_d(op[1]); r = f_bd(k == 0 ? a + b : k == 1 ? a - b : k == 2 ? a * b : a / b); }
    else { float a = f_f(op[0]), b = f_f(op[1]); r = f_bf(k == 0 ? a + b : k == 1 ? a - b : k == 2 ? a * b : a / b); }
  }
  f_set(s, w, d, r);
}
static void f_sqrt(F64 *s, unsigned w, unsigned d, unsigned n) {
  uint64_t a = f_get(s, w, n);
  f_set(s, w, d, f_isnan(a, w) ? f_quiet(a, w) : w == 64 ? f_bd(sqrt(f_d(a))) : f_bf(sqrtf(f_f(a))));
}
// FPRoundInt: k 0 N (ties to even), 1 P, 2 M, 3 Z, 4 A (ties away), 5 X and 6 I (FPCR's mode: to nearest)
static void f_rint(F64 *s, unsigned w, unsigned d, unsigned n, int k) {
  uint64_t a = f_get(s, w, n);
  if (f_isnan(a, w)) { f_set(s, w, d, f_quiet(a, w)); return; }
  double x = w == 64 ? f_d(a) : (double)f_f(a), y;
  switch (k) { case 1: y = ceil(x); break; case 2: y = floor(x); break; case 3: y = trunc(x); break; case 4: y = round(x); break; default: y = nearbyint(x); }
  f_set(s, w, d, w == 64 ? f_bd(y) : f_bf((float)y));
}
// FMADD d = a + n*m, FMSUB a + (-n)*m, FNMADD (-a) + (-n)*m, FNMSUB (-a) + n*m: the negations (FPNeg, a NaN's sign
// too) before FPMulAdd(addend, op1, op2), which takes NaNs in that order, and gives the default NaN for a quiet NaN
// addend with an infinity times a zero
static void f_fma(F64 *s, unsigned w, unsigned d, unsigned n, unsigned m, unsigned a, int k) {
  uint64_t A = f_get(s, w, a) ^ (k >= 2 ? f_sign(w) : 0), N = f_get(s, w, n) ^ (k == 1 || k == 2 ? f_sign(w) : 0), M = f_get(s, w, m);
  uint64_t op[3] = {A, N, M}, r;
  int invalid = (f_isinf(N, w) && f_iszero(M, w)) || (f_iszero(N, w) && f_isinf(M, w));
  if (f_nans(w, op, 3, &r)) { if (f_isnan(A, w) && !f_issnan(A, w) && invalid) r = f_defnan(w); }
  else r = w == 64 ? f_bd(fma(f_d(N), f_d(M), f_d(A))) : f_bf(fmaf(f_f(N), f_f(M), f_f(A)));
  f_set(s, w, d, r);
}
// FPCompare: unordered 0011, equal 0110, less 1000, greater 0010
static void f_cmp(F64 *s, unsigned w, uint64_t a, uint64_t b) {
  unsigned f;
  if (f_isnan(a, w) || f_isnan(b, w)) f = 3;
  else { double x = w == 64 ? f_d(a) : f_f(a), y = w == 64 ? f_d(b) : f_f(b); f = x == y ? 6 : x < y ? 8 : 2; }
  s->n = f >> 3 & 1; s->z = f >> 2 & 1; s->c = f >> 1 & 1; s->v = f & 1;
}
// ConditionHolds (the codes fpgen.py uses: eq ne vs hi lt gt)
static int f_cond(const F64 *s, unsigned c) {
  switch (c) { case 0: return s->z; case 1: return !s->z; case 6: return s->v; case 8: return s->c && !s->z; case 11: return s->n != s->v;
  case 12: return !s->z && s->n == s->v; default: return 1; }
}
// FPToFixed, rounding toward zero (FCVTZS, FCVTZU): the value times 2^fbits, truncated, saturated; a NaN is 0. To a
// general register of iw bits (W zero-extended), or (tov) to the scalar Vd of the source's size
static void f_toint(F64 *s, unsigned w, unsigned n, unsigned d, unsigned iw, int uns, unsigned fbits, int tov) {
  uint64_t a = f_get(s, w, n), r;
  if (f_isnan(a, w)) r = 0;
  else {
    long double x = truncl((w == 64 ? (long double)f_d(a) : (long double)f_f(a)) * ldexpl(1, (int)fbits));
    long double hi = uns ? ldexpl(1, (int)iw) - 1 : ldexpl(1, (int)iw - 1) - 1, lo = uns ? 0 : -ldexpl(1, (int)iw - 1);
    if (x >= hi) r = uns ? f_mask(iw) : f_mask(iw) >> 1;
    else if (x <= lo) r = uns ? 0 : (f_sign(iw) & f_mask(iw));
    else r = uns ? (uint64_t)x : (uint64_t)(int64_t)x & f_mask(iw);
  }
  if (tov) f_set(s, w, d, r); else a_setx(s, d, r & f_mask(iw));
}
// FixedToFP: the integer (iw bits, signed or not) divided by 2^fbits, rounded once to the destination's size
static void f_fromint(F64 *s, unsigned w, unsigned d, uint64_t v, unsigned iw, int uns, unsigned fbits) {
  v &= f_mask(iw);
  int64_t sv = iw == 64 ? (int64_t)v : (v & f_sign(iw)) ? (int64_t)(v | ~f_mask(iw)) : (int64_t)v;
  if (w == 64) { double r = uns ? (double)v : (double)sv; f_set(s, 64, d, f_bd(ldexp(r, -(int)fbits))); }
  else { float r = uns ? (float)v : (float)sv; f_set(s, 32, d, f_bf(ldexpf(r, -(int)fbits))); }
}
// FCVT between single and double: a NaN by FPConvertNaN (quietened, its payload's top bits kept), else IEEE's
static void f_cvt(F64 *s, unsigned wd, unsigned d, unsigned n) {
  unsigned ws = wd == 64 ? 32 : 64; uint64_t a = f_get(s, ws, n), r;
  if (f_isnan(a, ws)) r = wd == 64 ? (a >> 31 & 1) << 63 | 0x7ff8000000000000ull | (a & 0x3fffff) << 29
                                   : (a >> 63) << 31 | 0x7fc00000u | (a >> 29 & 0x3fffff);
  else r = wd == 64 ? f_bd((double)f_f(a)) : f_bf((float)f_d(a));
  f_set(s, wd, d, r);
}

// ---- I8MM (FEAT_I8MM), integer lanes Unicorn does not run: the statements stand in for it in fpemu.c ----
static int64_t v_byte(const F64 *s, unsigned r, unsigned i, int uns) { return uns ? (int64_t)s->vr[r][i] : (int64_t)(int8_t)s->vr[r][i]; }
static uint32_t v_s(const F64 *s, unsigned r, unsigned e) { uint32_t v; memcpy(&v, s->vr[r] + 4 * e, 4); return v; }
// USDOT and SUDOT (C7.2: "Dot Product with unsigned and signed integers"): each 32-bit lane e of Vd plus the four
// products of Vn's bytes 4e..4e+3 with Vm's: the same bytes (vector), or bytes 4*idx..4*idx+3 of all of Vm (by
// element, idx >= 0); un and um say which operand is unsigned. Modulo 2^32; .2s zeroes Vd's upper 64 bits
static void v_dot8(F64 *s, unsigned d, unsigned n, unsigned m, unsigned lanes, int un, int um, int idx) {
  uint32_t r[4] = {0};
  for (unsigned e = 0; e < lanes; e++) {
    int64_t t = 0;
    for (unsigned i = 0; i < 4; i++) t += v_byte(s, n, 4 * e + i, un) * v_byte(s, m, idx < 0 ? 4 * e + i : 4 * (unsigned)idx + i, um);
    r[e] = v_s(s, d, e) + (uint32_t)t;
  }
  memset(s->vr[d], 0, 16); memcpy(s->vr[d], r, 4 * lanes);
}
// SMMLA, UMMLA and USMMLA (C7.2; the shared MatMulAdd): Vn is a 2x8 matrix of bytes (row i its bytes 8i..8i+7), Vm
// another (row j); Vd's 32-bit lane 2i+j plus the sum over k of Vn[8i+k] * Vm[8j+k]. Modulo 2^32
static void v_mmla(F64 *s, unsigned d, unsigned n, unsigned m, int un, int um) {
  uint32_t r[4];
  for (unsigned i = 0; i < 2; i++) for (unsigned j = 0; j < 2; j++) {
    int64_t t = 0;
    for (unsigned k = 0; k < 8; k++) t += v_byte(s, n, 8 * i + k, un) * v_byte(s, m, 8 * j + k, um);
    r[2 * i + j] = v_s(s, d, 2 * i + j) + (uint32_t)t;
  }
  memcpy(s->vr[d], r, 16);
}
