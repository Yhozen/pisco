// SPDX-License-Identifier: GPL-2.0-or-later
// What Intel's manual says the SSE and AVX instructions do (SDM volume 2: each instruction's "Operation"; volume 1,
// 4.8 and 4.9 for the formats, NaNs and the masked responses to exceptions; 10.2.3 for MXCSR), on the vector
// registers of X86 (x86spec.h): YMM0-15 as 32 bytes each, the XMM register in bytes 0-15. Written from the manual,
// not from rt/cpu.h or rt/avx.h, and tested the same way: native.c runs each form's bytes on the CPU against it.
//
// The manual's two rules for the upper bits: a legacy SSE instruction leaves bits 128 and up of its destination
// ("DEST[MAXVL-1:128] (Unmodified)"); a VEX.128 one clears them (x_vex128).
#pragma once
#include <string.h>

// lane k of `bits` (8, 16, 32, 64) of a register, and its write
static uint64_t x_lane(const X86 *s, unsigned reg, unsigned bits, unsigned k) { uint64_t v = 0; memcpy(&v, &s->x[reg][k * bits / 8], bits / 8); return v; }
static void x_lane_set(X86 *s, unsigned reg, unsigned bits, unsigned k, uint64_t v) { memcpy(&s->x[reg][k * bits / 8], &v, bits / 8); }
// a VEX.128 instruction's destination: DEST[MAXVL-1:128] := 0
static void x_vex128(X86 *s, unsigned d) { memset(&s->x[d][16], 0, 16); }

// ---- moves ----
// MOVAPS, MOVUPS, MOVAPD, MOVUPD, MOVDQA, MOVDQU between registers: DEST[127:0] := SRC[127:0] (bytes: 16; 32 for the
// VEX.256 forms)
static void x_mov(X86 *s, unsigned d, unsigned src, unsigned bytes) { uint8_t t[32]; memcpy(t, s->x[src], bytes); memcpy(s->x[d], t, bytes); }
// MOVD xmm, r32 and MOVQ xmm, r64: DEST[bits-1:0] := SRC; DEST[127:bits] := 0
static void x_movd_to(X86 *s, unsigned d, uint64_t v, unsigned bits) { memset(s->x[d], 0, 16); x_lane_set(s, d, bits, 0, v); }
// MOVQ xmm1, xmm2: DEST[63:0] := SRC[63:0]; DEST[127:64] := 0
static void x_movq(X86 *s, unsigned d, unsigned src) { uint64_t v = x_lane(s, src, 64, 0); x_movd_to(s, d, v, 64); }
// MOVSS, MOVSD between registers: the low 32 (64) bits, the others of DEST kept
static void x_movs(X86 *s, unsigned d, unsigned src, unsigned bits) { x_lane_set(s, d, bits, 0, x_lane(s, src, bits, 0)); }
// MOVHLPS: DEST[63:0] := SRC[127:64]. MOVLHPS: DEST[127:64] := SRC[63:0]
static void x_movhlps(X86 *s, unsigned d, unsigned src) { x_lane_set(s, d, 64, 0, x_lane(s, src, 64, 1)); }
static void x_movlhps(X86 *s, unsigned d, unsigned src) { x_lane_set(s, d, 64, 1, x_lane(s, src, 64, 0)); }

// ---- bitwise: PAND, PANDN, POR, PXOR and the PS/PD forms (ANDPS ...): DEST := DEST op SRC on 128 bits ----
enum { X_AND, X_ANDN, X_OR, X_XOR };
static void x_logic128(X86 *s, int op, unsigned d, unsigned a, unsigned b, unsigned bytes) {
  for (unsigned i = 0; i < bytes; i++) {
    uint8_t x = s->x[a][i], y = s->x[b][i];
    s->x[d][i] = op == X_AND ? x & y : op == X_ANDN ? (uint8_t)~x & y : op == X_OR ? x | y : x ^ y;
  }
}

// ---- floating point (volume 1, 4.8 and 4.9; 10.2.3 MXCSR) ----
// A float of `bits` (32 or 64) is its bits in a uint64_t. The value of a result that is no NaN and no invalid
// operation is IEEE 754's, rounded as MXCSR.RC says: that part is this machine's own arithmetic under fesetround
// (the manual says no more than IEEE does). What is written out here is what the manual adds: which NaN comes out,
// the default NaN, MINPS and MAXPS, DAZ on the sources and FTZ on the result, the conversions' integer indefinite.
#include <fenv.h>
#include <math.h>
#pragma STDC FENV_ACCESS ON
enum { X_MX_DAZ = 1 << 6, X_MX_FTZ = 1 << 15 };
static unsigned x_ebits(unsigned bits) { return bits == 32 ? 8 : 11; }
static uint64_t x_sign(uint64_t v, unsigned bits) { return v & (uint64_t)1 << (bits - 1); }
static uint64_t x_mant(uint64_t v, unsigned bits) { return v & x_mask(bits - 1 - x_ebits(bits)); }
static unsigned x_exp(uint64_t v, unsigned bits) { return (unsigned)(v >> (bits - 1 - x_ebits(bits))) & ((1u << x_ebits(bits)) - 1); }
static int x_isnan(uint64_t v, unsigned bits) { return x_exp(v, bits) == (1u << x_ebits(bits)) - 1 && x_mant(v, bits); }
static int x_isinf(uint64_t v, unsigned bits) { return x_exp(v, bits) == (1u << x_ebits(bits)) - 1 && !x_mant(v, bits); }
static int x_iszero(uint64_t v, unsigned bits) { return (v & x_mask(bits - 1)) == 0; }
static int x_isdenormal(uint64_t v, unsigned bits) { return x_exp(v, bits) == 0 && x_mant(v, bits); }
// a NaN made quiet (an SNaN's quiet bit set: "converted to a QNaN"); the default NaN, the "QNaN floating-point
// indefinite" an invalid operation returns with its exception masked: sign 1, the quiet bit, payload 0
static uint64_t x_quiet(uint64_t v, unsigned bits) { return v | (uint64_t)1 << (bits - 2 - x_ebits(bits)); }
static uint64_t x_defnan(unsigned bits) { return bits == 32 ? 0xffc00000u : 0xfff8000000000000ull; }
// DAZ: a denormal source is a zero of its sign
static uint64_t x_daz(const X86 *s, uint64_t v, unsigned bits) { return s->mxcsr & X_MX_DAZ && x_isdenormal(v, bits) ? x_sign(v, bits) : v; }
// FTZ (with underflow masked, as in every state here): a tiny result is a zero of its sign. Tiny after rounding, as
// volume 1 4.9.1.5 says ("the result of rounding with unbounded exponent") and the CPU does (measured 2026-12-12):
// the result rounded as though the exponent had no lower bound is below the smallest normal. A denormal result is
// tiny; the smallest normal is too when only the denormals' coarser spacing rounded it up (tiny_min: the caller's
// operation again, scaled by 2^64, said so). mulps of 0x00ffffff by 0.5 is (1 - 2^-24) 2^-126, a float's 24 bits:
// the CPU flushes it, the denormal format holds 0x00800000
static uint64_t x_ftz(const X86 *s, uint64_t v, unsigned bits, int tiny_min) {
  int tiny = x_isdenormal(v, bits) || (tiny_min && x_exp(v, bits) == 1 && !x_mant(v, bits));
  return s->mxcsr & X_MX_FTZ && tiny ? x_sign(v, bits) : v;
}
static double x_d(uint64_t v, unsigned bits) { if (bits == 64) { double d; memcpy(&d, &v, 8); return d; } uint32_t w = (uint32_t)v; float f; memcpy(&f, &w, 4); return f; }
static uint64_t x_bits_of(double d, unsigned bits) { if (bits == 64) { uint64_t v; memcpy(&v, &d, 8); return v; } float f = (float)d; uint32_t w; memcpy(&w, &f, 4); return w; }
// MXCSR.RC (bits 13-14): 0 to nearest (even), 1 down, 2 up, 3 toward zero
static int x_rc_mode(unsigned rc) { static const int m[4] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}; return m[rc & 3]; }
static int x_rc(const X86 *s) { return x_rc_mode(s->mxcsr >> 13); }

enum { X_FADD, X_FSUB, X_FMUL, X_FDIV, X_FMIN, X_FMAX, X_FSQRT };
// x_ftz's tiny_min for x op y (add, sub, mul, div), in the rounding mode set: the operation again with the result
// scaled by 2^64, below the smallest normal scaled so. The scaling is exact where the result is near the smallest
// normal: a factor scaled up is the smaller one (below 2^-60), a dividend scaled up is below 1, a divisor scaled down
// is above 2^125; a sum's operands are both small (a sum of larger ones is a multiple of their spacing). Past that
// an overflow gives an infinity: not tiny
static int x_tiny_d(int op, double x, double y) {
  volatile double a = x, b = y;
  if (op == X_FMUL) { if (fabs(a) < fabs(b)) a *= 0x1p64; else b *= 0x1p64; }
  else if (op == X_FDIV) { if (fabs(a) < 1) a *= 0x1p64; else b *= 0x1p-64; }
  else { a *= 0x1p64; b *= 0x1p64; }
  volatile double v = op == X_FADD ? a + b : op == X_FSUB ? a - b : op == X_FMUL ? a * b : a / b;
  return fabs(v) < 0x1p-958;
}
static int x_tiny_f(int op, float x, float y) {
  volatile float a = x, b = y;
  if (op == X_FMUL) { if (fabsf(a) < fabsf(b)) a *= 0x1p64f; else b *= 0x1p64f; }
  else if (op == X_FDIV) { if (fabsf(a) < 1) a *= 0x1p64f; else b *= 0x1p-64f; }
  else { a *= 0x1p64f; b *= 0x1p64f; }
  volatile float v = op == X_FADD ? a + b : op == X_FSUB ? a - b : op == X_FMUL ? a * b : a / b;
  return fabsf(v) < 0x1p-62f;
}
// ADDPS ... DIVSD, MINPS ... MAXSD, SQRTPS ... SQRTSD on one lane: a the first source (DEST of the legacy forms), b the
// second (SQRT reads b alone)
static uint64_t x_farith(const X86 *s, int op, unsigned bits, uint64_t a, uint64_t b) {
  a = x_daz(s, a, bits); b = x_daz(s, b, bits);
  // MINPS: "If the values being compared are both 0.0s (of either sign), the value in the second operand (source
  // operand) is returned. If only one value is a NaN (SNaN or QNaN) for this instruction, the second operand (source
  // operand), either a NaN or a valid floating-point value, is written to the result" (and for two NaNs too):
  // MIN(SRC1, SRC2) := SRC1 < SRC2 ? SRC1 : SRC2, as it is, an SNaN not made quiet
  if (op == X_FMIN || op == X_FMAX) {
    if (x_isnan(a, bits) || x_isnan(b, bits)) return b;
    double x = x_d(a, bits), y = x_d(b, bits);
    return (op == X_FMIN ? x < y : x > y) ? a : b;
  }
  // a NaN source: the first source's, made quiet, else the second's (table 4-7: "first source operand")
  if (op != X_FSQRT && x_isnan(a, bits)) return x_quiet(a, bits);
  if (x_isnan(b, bits)) return x_quiet(b, bits);
  // invalid operations (4.9.1.2): inf - inf, 0 * inf, 0 / 0, inf / inf, the square root of a number below 0
  int ia = x_isinf(a, bits), ib = x_isinf(b, bits), za = x_iszero(a, bits), zb = x_iszero(b, bits);
  int same = !x_sign(a, bits) == !x_sign(b, bits);
  if ((op == X_FADD && ia && ib && !same) || (op == X_FSUB && ia && ib && same) || (op == X_FMUL && ((za && ib) || (ia && zb)))
      || (op == X_FDIV && ((za && zb) || (ia && ib))) || (op == X_FSQRT && x_sign(b, bits) && !zb)) return x_defnan(bits);
  int was = fegetround(); fesetround(x_rc(s));
  uint64_t r; int tiny_min;
  if (bits == 64) {
    volatile double x = x_d(a, 64), y = x_d(b, 64);
    volatile double v = op == X_FADD ? x + y : op == X_FSUB ? x - y : op == X_FMUL ? x * y : op == X_FDIV ? x / y : sqrt(y);
    r = x_bits_of(v, 64);
    tiny_min = op != X_FSQRT && fabs(v) == 0x1p-1022 && x_tiny_d(op, x, y);   // (a root is never near it)
  } else {
    volatile float x = (float)x_d(a, 32), y = (float)x_d(b, 32);
    volatile float v = op == X_FADD ? x + y : op == X_FSUB ? x - y : op == X_FMUL ? x * y : op == X_FDIV ? x / y : sqrtf(y);
    float f = v; uint32_t w; memcpy(&w, &f, 4); r = w;
    tiny_min = op != X_FSQRT && fabsf(v) == 0x1p-126f && x_tiny_f(op, x, y);
  }
  fesetround(was);
  return x_ftz(s, r, bits, tiny_min);
}
// a packed (bytes 16 or 32) or scalar (bytes = bits / 8) operation: the lanes of DEST := a op b; a scalar one keeps
// a's other lanes of the low 128 bits. Bits 128 and up of DEST are a's too, kept for the legacy forms (DEST is a);
// a VEX.128 form clears them after (x_vex128)
static void x_fp2(X86 *s, int op, unsigned bits, unsigned bytes, unsigned d, unsigned a, unsigned b) {
  uint8_t r[32]; memcpy(r, s->x[a], 32);
  for (unsigned k = 0; k < bytes * 8 / bits; k++) { uint64_t v = x_farith(s, op, bits, x_lane(s, a, bits, k), x_lane(s, b, bits, k)); memcpy(r + k * bits / 8, &v, bits / 8); }
  memcpy(s->x[d], r, bytes > 16 ? 32 : 16); s->xfp[d] = (uint8_t)bits;
}

// CMPPS, CMPPD, CMPSS, CMPSD and VCMP's 32 predicates (CMPPS, table 3-1; the legacy forms read imm bits 0-2). The
// signalling and quiet forms differ only in the exception, not in the result
static int x_fpred(const X86 *s, unsigned p, unsigned bits, uint64_t a, uint64_t b) {
  a = x_daz(s, a, bits); b = x_daz(s, b, bits);
  int un = x_isnan(a, bits) || x_isnan(b, bits); double x = x_d(a, bits), y = x_d(b, bits);
  int eq = !un && x == y, lt = !un && x < y, gt = !un && x > y;
  switch (p & 15) {
  case 0: return eq;            // EQ_OQ
  case 1: return lt;            // LT_OS
  case 2: return lt || eq;      // LE_OS
  case 3: return un;            // UNORD_Q
  case 4: return !eq;           // NEQ_UQ (true when unordered)
  case 5: return !lt;           // NLT_US
  case 6: return !(lt || eq);   // NLE_US
  case 7: return !un;           // ORD_Q
  case 8: return eq || un;      // EQ_UQ
  case 9: return !(gt || eq);   // NGE_US
  case 10: return !gt;          // NGT_US
  case 11: return 0;            // FALSE_OQ
  case 12: return !un && !eq;   // NEQ_OQ
  case 13: return gt || eq;     // GE_OS
  case 14: return gt;           // GT_OS
  default: return 1;            // TRUE_UQ
  }
}
static void x_fcmp(X86 *s, unsigned p, unsigned bits, unsigned bytes, unsigned d, unsigned a, unsigned b) {
  uint8_t r[32]; memcpy(r, s->x[a], 32);
  for (unsigned k = 0; k < bytes * 8 / bits; k++) { uint64_t v = x_fpred(s, p, bits, x_lane(s, a, bits, k), x_lane(s, b, bits, k)) ? x_mask(bits) : 0; memcpy(r + k * bits / 8, &v, bits / 8); }
  memcpy(s->x[d], r, bytes > 16 ? 32 : 16);
}
// UCOMISS, COMISS, UCOMISD, COMISD: ZF, PF, CF := 111 unordered, 000 greater, 001 less, 100 equal; OF, SF, AF := 0
static void x_comis(X86 *s, unsigned bits, unsigned a, unsigned b) {
  uint64_t x = x_daz(s, x_lane(s, a, bits, 0), bits), y = x_daz(s, x_lane(s, b, bits, 0), bits);
  if (x_isnan(x, bits) || x_isnan(y, bits)) s->zf = s->pf = s->cf = 1;
  else { double u = x_d(x, bits), v = x_d(y, bits); s->zf = u == v; s->pf = 0; s->cf = u < v; }
  s->of = s->sf = s->af = 0; s->undef = 0;
}

// ---- conversions ----
// a float to an integer of n bits (32, 64), rounded as RC says or toward zero (CVTT*): a NaN, or a value out of the
// integer's range after rounding, is the integer indefinite, 1 followed by zeros
static uint64_t x_f2i(const X86 *s, unsigned bits, uint64_t v, unsigned n, int truncate) {
  v = x_daz(s, v, bits);
  uint64_t indefinite = (uint64_t)1 << (n - 1);
  if (x_isnan(v, bits)) return indefinite;
  volatile double d = x_d(v, bits); double r;
  if (truncate) r = trunc(d); else { int was = fegetround(); fesetround(x_rc(s)); r = nearbyint(d); fesetround(was); }
  double lim = n == 32 ? 2147483648.0 : 9223372036854775808.0;
  if (!(r >= -lim && r < lim)) return indefinite;
  return (uint64_t)(int64_t)r & x_mask(n);
}
// an integer of n bits to a float, rounded as RC says
static uint64_t x_i2f(const X86 *s, unsigned bits, uint64_t v, unsigned n) {
  volatile int64_t i = (int64_t)x_signed(v, n);
  int was = fegetround(); fesetround(x_rc(s));
  uint64_t r;
  if (bits == 64) { volatile double d = (double)i; r = x_bits_of(d, 64); }
  else { volatile float f = (float)i; float g = f; uint32_t w; memcpy(&w, &g, 4); r = w; }
  fesetround(was); return r;
}
// a float to the other format: a NaN keeps its sign and its payload's high bits and is made quiet; a narrowing is
// rounded as RC says (an overflow to infinity or the largest number, as IEEE says), then FTZ
static uint64_t x_f2f(const X86 *s, unsigned from, unsigned to, uint64_t v) {
  v = x_daz(s, v, from);
  if (x_isnan(v, from)) {
    uint64_t sign = x_sign(v, from) ? (uint64_t)1 << (to - 1) : 0, m = x_mant(v, from);
    m = to > from ? m << 29 : m >> 29;
    return x_quiet(sign | (uint64_t)((1u << x_ebits(to)) - 1) << (to - 1 - x_ebits(to)) | m, to);
  }
  if (to == 64) return x_bits_of(x_d(v, 32), 64);
  int was = fegetround(); fesetround(x_rc(s));
  volatile double d = x_d(v, 64); volatile float f = (float)d; float g = f; uint32_t w; memcpy(&w, &g, 4);
  int tiny_min = fabsf(g) == 0x1p-126f && fabsf((float)(d * 0x1p64)) < 0x1p-62f;   // (x_ftz: d * 2^64 is exact here)
  fesetround(was); return x_ftz(s, w, 32, tiny_min);
}

// ROUNDPS, ROUNDPD, ROUNDSS, ROUNDSD: to an integral value, as imm bits 0-1 say or (bit 2 set) MXCSR.RC; a NaN made
// quiet
static uint64_t x_round(const X86 *s, unsigned bits, uint64_t v, unsigned imm) {
  v = x_daz(s, v, bits);
  if (x_isnan(v, bits)) return x_quiet(v, bits);
  int was = fegetround(); fesetround(imm & 4 ? x_rc(s) : x_rc_mode(imm & 3));
  volatile double d = x_d(v, bits); volatile double r = nearbyint(d);
  fesetround(was); return x_bits_of(r, bits);
}

// RCPPS, RCPSS, RSQRTPS, RSQRTSS: an approximation, |relative error| <= 1.5 * 2^-12 (the bits are the CPU's own
// table: Intel's and AMD's differ). The manual: a 0.0 or a denormal source gives an infinity of its sign; RCP's tiny
// results are 0.0 of the operand's sign; RSQRT of a number below 0 is the default NaN; a NaN comes back quiet. Here
// the exact value, its lane marked approximate (X86.approx). RCP is sure to flush from |x| = 1.00000000000110000000001b
// * 2^126 and sure not to up to 1.11111111110100000000000b * 2^125; between them the lane is undefined. lanes: 1 (the
// scalar forms), 4 or 8 (VEX.256)
static void x_rcp(X86 *s, int rsqrt, unsigned lanes, unsigned d, unsigned src) {
  uint8_t r[32]; memcpy(r, s->x[d], 32);
  for (unsigned k = 0; k < lanes; k++) {
    uint32_t v = (uint32_t)x_lane(s, src, 32, k), out; float f; memcpy(&f, &v, 4);
    int approx = 0;
    if (x_isnan(v, 32)) out = (uint32_t)x_quiet(v, 32);
    else if (x_iszero(v, 32) || x_isdenormal(v, 32)) out = (uint32_t)x_sign(v, 32) | 0x7f800000;
    else if (rsqrt && x_sign(v, 32)) out = 0xffc00000;
    else if (x_isinf(v, 32)) out = (uint32_t)x_sign(v, 32);
    else {
      double e = rsqrt ? 1.0 / sqrt((double)f) : 1.0 / (double)f, m = fabs((double)f); float g = (float)e; memcpy(&out, &g, 4); approx = 1;
      if (!rsqrt && m >= 0x1.0018p126 + 0x1p103) { out = (uint32_t)x_sign(v, 32); approx = 0; }
      else if (!rsqrt && m > 0x1.ffdp125) { memset(s->xany[d] + 4 * k, 0xff, 4); approx = 0; }
    }
    memcpy(r + 4 * k, &out, 4);
    if (approx) s->approx[d] |= (uint8_t)(1u << k);
  }
  memcpy(s->x[d], r, lanes > 4 ? 32 : 16); s->xfp[d] = 32;
}

// ---- integers, shuffles and the rest, lane by lane. gen.py writes each instruction's "Operation" on XA (the first
// source: DEST of a legacy form, the second operand of a VEX one) and XB (the second source), lane k of n bits of
// one 128-bit half; for a VEX.256 form the same runs on each half (h_). The registers are the snippet's xa_ and
// xb_. XB0: lane 0 of the second source, whatever the half (a shift's count) ----
#define XA(n, k) x_lane(s, xa_, n, (k) + h_ * (128 / (n)))
#define XB(n, k) x_lane(s, xb_, n, (k) + h_ * (128 / (n)))
#define XB0(n) x_lane(s, xb_, n, 0)
#define XR(r, n, k) x_lane(s, r, n, (k) + h_ * (128 / (n)))   // another register (XMM0, BLENDV's mask)
static int64_t x_sx(uint64_t v, unsigned n) { return (int64_t)x_signed(v, n); }
// SaturateToSignedByte and the others: the value cut to the nearest of the type's limits
static uint64_t x_sat_s(int64_t v, unsigned n) { int64_t hi = ((int64_t)1 << (n - 1)) - 1, lo = -hi - 1; return (uint64_t)(v > hi ? hi : v < lo ? lo : v) & x_mask(n); }
static uint64_t x_sat_u(int64_t v, unsigned n) { int64_t hi = (int64_t)x_mask(n); return (uint64_t)(v > hi ? hi : v < 0 ? 0 : v); }
// PSADBW: the sum of the absolute differences of the eight bytes of quadword q of registers a and b
static uint64_t x_sad(const X86 *s, unsigned a, unsigned b, unsigned q) {
  uint64_t t = 0; for (unsigned j = 0; j < 8; j++) { int64_t d = (int64_t)x_lane(s, a, 8, 8 * q + j) - (int64_t)x_lane(s, b, 8, 8 * q + j); t += (uint64_t)(d < 0 ? -d : d); } return t;
}
// PMOVMSKB, MOVMSKPS, MOVMSKPD: the top bit of each lane of n bits of the low `bits` (128, 256), from bit 0 up
static uint64_t x_movmsk(const X86 *s, unsigned reg, unsigned n, unsigned bits) { uint64_t m = 0; for (unsigned k = 0; k < bits / n; k++) m |= (x_lane(s, reg, n, k) >> (n - 1) & 1) << k; return m; }
// PTEST (and VPTEST on `bytes` 16 or 32): ZF := (a AND b) = 0; CF := (NOT a AND b) = 0; AF, OF, PF, SF := 0
static void x_ptest(X86 *s, unsigned a, unsigned b, unsigned bytes) {
  int z = 1, c = 1; for (unsigned i = 0; i < bytes; i++) { if (s->x[a][i] & s->x[b][i]) z = 0; if ((uint8_t)~s->x[a][i] & s->x[b][i]) c = 0; }
  s->zf = (uint8_t)z; s->cf = (uint8_t)c; s->af = s->of = s->pf = s->sf = 0; s->undef = 0;
}
// VTESTPS, VTESTPD: the same on the sign bits of lanes of n bits only
static void x_testp(X86 *s, unsigned a, unsigned b, unsigned bytes, unsigned n) {
  int z = 1, c = 1;
  for (unsigned k = 0; k < bytes * 8 / n; k++) { uint64_t x = x_lane(s, a, n, k) >> (n - 1) & 1, y = x_lane(s, b, n, k) >> (n - 1) & 1; if (x & y) z = 0; if (!x & y) c = 0; }
  s->zf = (uint8_t)z; s->cf = (uint8_t)c; s->af = s->of = s->pf = s->sf = 0; s->undef = 0;
}
// PHMINPOSUW: the least unsigned word of SRC in word 0, the index of its first place in word 1 (3 bits), zeros above
static void x_phminposuw(X86 *s, unsigned d, unsigned src) {
  unsigned at = 0; for (unsigned k = 1; k < 8; k++) if (x_lane(s, src, 16, k) < x_lane(s, src, 16, at)) at = k;
  uint64_t m = x_lane(s, src, 16, at); memset(s->x[d], 0, 16); x_lane_set(s, d, 16, 0, m); x_lane_set(s, d, 16, 1, at);
}
// DPPS (DP_primitive): the products imm bits 4-7 pick (else +0.0), summed as (p0 + p1) + (p2 + p3), into the lanes
// imm bits 0-3 pick (else +0.0); each multiply and add as the manual's own (x_farith: its NaNs, DAZ, FTZ, RC). vex: 1
// a VEX.128 form, 2 a VEX.256 one (each half). Which NaN comes out of a sum with NaNs is not the manual's order on
// this CPU, and not even the same in two lanes of one result (from p0 = the default NaN, p1 = 0xfff80000 it writes
// 0xfff80000 to lanes 0 and 2 and 0xffc00000 to 1 and 3): a NaN result's sign and payload are left undefined (xany)
static void x_dpps(X86 *s, unsigned d, unsigned a, unsigned b, unsigned imm, int vex) {
  uint8_t r[32]; memcpy(r, s->x[d], 32);
  for (unsigned h = 0; h < (vex == 2 ? 2u : 1u); h++) {
    uint64_t p[4];
    for (unsigned k = 0; k < 4; k++) p[k] = imm >> (4 + k) & 1 ? x_farith(s, X_FMUL, 32, x_lane(s, a, 32, 4 * h + k), x_lane(s, b, 32, 4 * h + k)) : 0;
    uint64_t sum = x_farith(s, X_FADD, 32, x_farith(s, X_FADD, 32, p[0], p[1]), x_farith(s, X_FADD, 32, p[2], p[3]));
    for (unsigned k = 0; k < 4; k++) {
      uint32_t v = imm >> k & 1 ? (uint32_t)sum : 0; memcpy(r + 16 * h + 4 * k, &v, 4);
      if (imm >> k & 1 && x_isnan(sum, 32)) { uint32_t m = 0x803fffff; memcpy(s->xany[d] + 16 * h + 4 * k, &m, 4); }
    }
  }
  memcpy(s->x[d], r, 32); if (vex == 1) x_vex128(s, d); s->xfp[d] = 32;
}
static void x_dppd(X86 *s, unsigned d, unsigned a, unsigned b, unsigned imm) {
  uint64_t p[2];
  for (unsigned k = 0; k < 2; k++) p[k] = imm >> (4 + k) & 1 ? x_farith(s, X_FMUL, 64, x_lane(s, a, 64, k), x_lane(s, b, 64, k)) : 0;
  uint64_t sum = x_farith(s, X_FADD, 64, p[0], p[1]);
  for (unsigned k = 0; k < 2; k++) {
    x_lane_set(s, d, 64, k, imm >> k & 1 ? sum : 0);
    if (imm >> k & 1 && x_isnan(sum, 64)) { uint64_t m = 0x8007ffffffffffffull; memcpy(s->xany[d] + 8 * k, &m, 8); }
  }
  s->xfp[d] = 64;
}
// VFMADD, VFMSUB, VFNMADD, VFNMSUB (and the ADDSUB forms lane by lane) on one lane: (-)(a * b) (-) c, rounded once
// as RC says (this machine's fma under fesetround), DAZ on the sources and FTZ on the result. Invalid: an infinity
// times 0, or a product that is an infinity plus c the infinity of the other sign: the default NaN. With a NaN among
// the sources the result is a NaN; which one the manual's three-operand rule picks is left undefined (x_fnan_any)
static uint64_t x_ffma(const X86 *s, unsigned bits, uint64_t a, uint64_t b, uint64_t c, int negp, int negc) {
  a = x_daz(s, a, bits); b = x_daz(s, b, bits); c = x_daz(s, c, bits);
  if (x_isnan(a, bits)) return x_quiet(a, bits);
  if (x_isnan(b, bits)) return x_quiet(b, bits);
  int ia = x_isinf(a, bits), ib = x_isinf(b, bits);
  if ((ia && x_iszero(b, bits)) || (ib && x_iszero(a, bits))) return x_defnan(bits);
  if (x_isnan(c, bits)) return x_quiet(c, bits);
  uint64_t top = (uint64_t)1 << (bits - 1);
  if (negp) a ^= top;
  if (negc) c ^= top;
  int product_neg = !x_sign(a, bits) != !x_sign(b, bits);
  if ((ia || ib) && x_isinf(c, bits) && product_neg != !!x_sign(c, bits)) return x_defnan(bits);
  int was = fegetround(); fesetround(x_rc(s));
  uint64_t r; int tiny_min;
  // (x_ftz's tiny_min as x_tiny_d says, the smaller factor and the addend scaled by 2^64: near the smallest normal a
  // large addend would cancel a large product, whose sum is a multiple of a large spacing)
  if (bits == 64) {
    volatile double x = x_d(a, 64), y = x_d(b, 64), z = x_d(c, 64), v = fma(x, y, z); r = x_bits_of(v, 64);
    if (fabs(x) < fabs(y)) x *= 0x1p64; else y *= 0x1p64;
    tiny_min = fabs(v) == 0x1p-1022 && fabs(fma(x, y, z * 0x1p64)) < 0x1p-958;
  } else {
    volatile float x = (float)x_d(a, 32), y = (float)x_d(b, 32), z = (float)x_d(c, 32), v = fmaf(x, y, z); float f = v; uint32_t w; memcpy(&w, &f, 4); r = w;
    if (fabsf(x) < fabsf(y)) x *= 0x1p64f; else y *= 0x1p64f;
    tiny_min = fabsf(v) == 0x1p-126f && fabsf(fmaf(x, y, z * 0x1p64f)) < 0x1p-62f;
  }
  fesetround(was);
  return x_ftz(s, r, bits, tiny_min);
}
// the NaN lanes of `bytes` of register d: their sign and payload undefined (a NaN result is still a quiet NaN)
static void x_fnan_any(X86 *s, unsigned d, unsigned bits, unsigned bytes) {
  uint64_t m = bits == 32 ? 0x803fffffu : 0x8007ffffffffffffull;
  for (unsigned k = 0; k < bytes * 8 / bits; k++) if (x_isnan(x_lane(s, d, bits, k), bits)) memcpy(s->xany[d] + k * bits / 8, &m, bits / 8);
}
// PCLMULQDQ: quadword k of the carry-less product of a and b
static uint64_t x_clmul(uint64_t a, uint64_t b, unsigned k) {
  uint64_t lo = 0, hi = 0;
  for (unsigned i = 0; i < 64; i++) if (b >> i & 1) { lo ^= a << i; if (i) hi ^= a >> (64 - i); }
  return k ? hi : lo;
}
// CRC32 (SSE4.2): the CRC-32C (Castagnoli, polynomial 11EDC6F41H) of the n bits of SRC, on the 32 of DEST; the
// manual's bit-reflected division, written as the usual reflected loop
static uint64_t x_crc32c(uint64_t crc, uint64_t v, unsigned n) {
  uint32_t c = (uint32_t)crc;
  for (unsigned i = 0; i < n; i++) { c ^= (uint32_t)(v >> i & 1); c = c & 1 ? (c >> 1) ^ 0x82f63b78u : c >> 1; }
  return c;
}
// PCMPESTRI, PCMPESTRM, PCMPISTRI, PCMPISTRM (volume 2, 4.1), src1 XMM1, src2 XMM2. imm bits 0-1: the elements
// (unsigned bytes, unsigned words, signed bytes, signed words); 2-3: the aggregation (equal any, ranges, equal each,
// equal ordered); 4-5: the polarity (+, -, masked +, masked -); 6: the most significant set bit instead of the least
// (index), bytes or words instead of bits (mask). A length is EAX or EDX (RAX, RDX with REX.W) made absolute and
// saturated to the count (explicit), or the place of the first zero element (implicit); table 4-7 overrides the
// comparison of an element past its length. CF: IntRes2 is not 0; ZF: src2 is shorter than the count; SF: src1 is;
// OF: IntRes2 bit 0; AF, PF: 0. The index goes to ECX (the count when IntRes2 is 0), the mask to XMM0
static int64_t x_pelem(const X86 *s, unsigned reg, unsigned fmt, unsigned i) {
  uint64_t v = x_lane(s, reg, fmt & 1 ? 16 : 8, i);
  return fmt & 2 ? x_sx(v, fmt & 1 ? 16 : 8) : (int64_t)v;
}
static unsigned x_plen(const X86 *s, unsigned reg, unsigned fmt, int explicit_, int64_t len) {
  unsigned n = fmt & 1 ? 8 : 16;
  if (explicit_) {
    if (len < 0) len = len == INT64_MIN ? INT64_MAX : -len;
    return len > (int64_t)n ? n : (unsigned)len;
  }
  unsigned l = 0;
  while (l < n && x_pelem(s, reg, fmt, l)) l++;
  return l;
}
static void x_pcmpstr(X86 *s, unsigned imm, int explicit_, int wide, int mask_out) {
  unsigned fmt = imm & 3, n = fmt & 1 ? 8 : 16, agg = imm >> 2 & 3, pol = imm >> 4 & 3;
  int64_t ea = wide ? (int64_t)s->r[X_RAX] : x_sx(s->r[X_RAX], 32), ed = wide ? (int64_t)s->r[X_RDX] : x_sx(s->r[X_RDX], 32);
  unsigned l1 = x_plen(s, 1, fmt, explicit_, ea), l2 = x_plen(s, 2, fmt, explicit_, ed);
  int b[16][16];   // BoolRes[i][j]: src1 element i against src2 element j
  for (unsigned i = 0; i < n; i++)
    for (unsigned j = 0; j < n; j++) {
      int64_t e1 = x_pelem(s, 1, fmt, i), e2 = x_pelem(s, 2, fmt, j);
      int v1 = i < l1, v2 = j < l2, r;
      if (agg == 1) r = i % 2 == 0 ? e2 >= e1 : e2 <= e1;   // ranges: even src1 elements are lower bounds, odd upper
      else r = e1 == e2;
      if (!v1 || !v2) {
        if (agg <= 1) r = 0;
        else if (agg == 2) r = !v1 && !v2;
        else r = !v1;   // equal ordered: an src1 element past its length matches anything
      }
      b[i][j] = r;
    }
  unsigned res1 = 0;
  for (unsigned j = 0; j < n; j++) {
    int r = 0;
    if (agg == 0) for (unsigned i = 0; i < n; i++) r |= b[i][j];
    else if (agg == 1) for (unsigned i = 0; i + 1 < n; i += 2) r |= b[i][j] && b[i + 1][j];
    else if (agg == 2) r = b[j][j];
    else { r = 1; for (unsigned i = 0; i < n - j; i++) r &= b[i][j + i]; }
    res1 |= (unsigned)r << j;
  }
  unsigned res2 = res1;
  if (pol == 1) res2 = ~res1 & ((1u << n) - 1);
  else if (pol == 3) res2 = res1 ^ ((1u << l2) - 1);   // masked -: negated where the src2 element is valid
  s->cf = res2 != 0; s->zf = l2 < n; s->sf = l1 < n; s->of = res2 & 1; s->af = s->pf = 0; s->undef = 0;
  if (!mask_out) {
    unsigned at = n;
    for (unsigned j = 0; j < n; j++) if (res2 >> j & 1) { at = j; if (!(imm & 0x40)) break; }
    x_set(s, X_RCX, 32, at);
  } else {
    memset(s->x[0], 0, 16);
    if (!(imm & 0x40)) x_lane_set(s, 0, 16, 0, res2);
    else for (unsigned j = 0; j < n; j++) x_lane_set(s, 0, fmt & 1 ? 16 : 8, j, res2 >> j & 1 ? x_mask(fmt & 1 ? 16 : 8) : 0);
  }
}
