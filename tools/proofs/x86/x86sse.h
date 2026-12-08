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
// FTZ (with underflow masked, as in every state here): a denormal result is a zero of its sign
static uint64_t x_ftz(const X86 *s, uint64_t v, unsigned bits) { return s->mxcsr & X_MX_FTZ && x_isdenormal(v, bits) ? x_sign(v, bits) : v; }
static double x_d(uint64_t v, unsigned bits) { if (bits == 64) { double d; memcpy(&d, &v, 8); return d; } uint32_t w = (uint32_t)v; float f; memcpy(&f, &w, 4); return f; }
static uint64_t x_bits_of(double d, unsigned bits) { if (bits == 64) { uint64_t v; memcpy(&v, &d, 8); return v; } float f = (float)d; uint32_t w; memcpy(&w, &f, 4); return w; }
// MXCSR.RC (bits 13-14): 0 to nearest (even), 1 down, 2 up, 3 toward zero
static int x_rc_mode(unsigned rc) { static const int m[4] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}; return m[rc & 3]; }
static int x_rc(const X86 *s) { return x_rc_mode(s->mxcsr >> 13); }

enum { X_FADD, X_FSUB, X_FMUL, X_FDIV, X_FMIN, X_FMAX, X_FSQRT };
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
  uint64_t r;
  if (bits == 64) {
    volatile double x = x_d(a, 64), y = x_d(b, 64);
    volatile double v = op == X_FADD ? x + y : op == X_FSUB ? x - y : op == X_FMUL ? x * y : op == X_FDIV ? x / y : sqrt(y);
    r = x_bits_of(v, 64);
  } else {
    volatile float x = (float)x_d(a, 32), y = (float)x_d(b, 32);
    volatile float v = op == X_FADD ? x + y : op == X_FSUB ? x - y : op == X_FMUL ? x * y : op == X_FDIV ? x / y : sqrtf(y);
    float f = v; uint32_t w; memcpy(&w, &f, 4); r = w;
  }
  fesetround(was);
  return x_ftz(s, r, bits);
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
  fesetround(was); return x_ftz(s, w, 32);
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
// * 2^126 and sure not to up to 1.11111111110100000000000b * 2^125; between them the lane is undefined
static void x_rcp(X86 *s, int rsqrt, unsigned lanes, unsigned d, unsigned src) {
  uint8_t r[16]; memcpy(r, s->x[d], 16);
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
  memcpy(s->x[d], r, 16); s->xfp[d] = 32;
}

// ---- integers (PADDB ... PSADBW, the shifts, packs, unpacks and shuffles). gen.py writes each instruction's
// "Operation" lane by lane on XA (DEST, the first source: XMM1) and XB (SRC: XMM2), lane k of n bits ----
#define XA(n, k) x_lane(s, 1, n, k)
#define XB(n, k) x_lane(s, 2, n, k)
static int64_t x_sx(uint64_t v, unsigned n) { return (int64_t)x_signed(v, n); }
// SaturateToSignedByte and the others: the value cut to the nearest of the type's limits
static uint64_t x_sat_s(int64_t v, unsigned n) { int64_t hi = ((int64_t)1 << (n - 1)) - 1, lo = -hi - 1; return (uint64_t)(v > hi ? hi : v < lo ? lo : v) & x_mask(n); }
static uint64_t x_sat_u(int64_t v, unsigned n) { int64_t hi = (int64_t)x_mask(n); return (uint64_t)(v > hi ? hi : v < 0 ? 0 : v); }
// PSADBW: the sum of the absolute differences of the eight bytes of quadword k
static uint64_t x_sad(const X86 *s, unsigned k) { uint64_t t = 0; for (unsigned j = 0; j < 8; j++) { int64_t d = (int64_t)XA(8, 8 * k + j) - (int64_t)XB(8, 8 * k + j); t += (uint64_t)(d < 0 ? -d : d); } return t; }
// PMOVMSKB, MOVMSKPS, MOVMSKPD: the top bit of each lane of n bits of the low 128, from bit 0 up
static uint64_t x_movmsk(const X86 *s, unsigned reg, unsigned n) { uint64_t m = 0; for (unsigned k = 0; k < 128 / n; k++) m |= (x_lane(s, reg, n, k) >> (n - 1) & 1) << k; return m; }
