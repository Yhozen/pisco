// SPDX-License-Identifier: GPL-2.0-or-later
// What Intel's manual says the x87 FPU does, for the x87 forms of gen32.py (SDM volume 1: 4.2.2 and 4.8 the formats,
// 4.8.3.5 the NaNs and Table 4-7, 4.9.1.6 the integer indefinite, chapter 8 the FPU's registers, control and status
// words and its exceptions; volume 2: each instruction's Operation, its "FPU Flags Affected" and its table of special
// operands). Written from the manual, not from rt/cpu.h, and tested as the rest: native32.c runs each form on the CPU
// against it.
//
// A register is the 80-bit format itself (X80), and the arithmetic is done here on integers: exact, then rounded once
// to the precision the control word's PC selects (24, 53 or 64 bits) as its RC says, with the 80-bit format's
// exponent range (PC narrows the significand only). No host floating point decides a basic result. The
// transcendentals are approximations on the CPU too (volume 1, 8.3.10: within one unit in the last place, for
// arguments reduced with a 66-bit pi): their values are this machine's long double functions, compared within a
// bound (XF_LOOSE), with the reduction by the manual's 66-bit pi done here.
//
// What is masked: every exception (the control words have their six mask bits set), so an invalid operation gives
// the indefinite, and the exception flags, C1 (round up, stack fault) and the bits an instruction leaves undefined
// are not compared (sw_any). A stack fault (a push onto a register that holds a value, a read of an empty one) is a
// mistake of the form here (oom), as an underflow to the 80-bit format's denormals is.
#pragma once
#include <math.h>
#include <string.h>

typedef struct { uint64_t m; uint16_t se; } X80;   // the significand with its integer bit; sign and 15-bit exponent
typedef unsigned __int128 xu128;
enum { XF_C0 = 0x100, XF_C1 = 0x200, XF_C2 = 0x400, XF_C3 = 0x4000, XF_CC = 0x4500 };

static struct {
  uint16_t cw, sw;    // the control word; the status word but TOP
  unsigned top;
  X80 r[8];           // R0 to R7 (ST(i) is R[(top + i) & 7])
  uint8_t valid[8];   // the tag word: a value, or empty (the manual's tags zero and special are values here)
  uint16_t sw_any;    // status word bits not compared after the form
  uint8_t loose[8];   // a register's value: 0 exact, 1 within XF_LOOSE, 2 undefined
  int oom;            // the form reached what this specification does not model
} xf;

// ---- the format (volume 1, 4.2.2, Table 4-3; 8.2.2 the unsupported encodings) ----
enum { XF_ZERO, XF_DEN, XF_NORM, XF_INF, XF_NAN, XF_UNSUP };
static int xf_class(X80 v) {
  unsigned e = v.se & 0x7fff; int j = (int)(v.m >> 63);
  if (e == 0x7fff) return !j ? XF_UNSUP : (v.m << 1) ? XF_NAN : XF_INF;
  if (e == 0) return v.m ? XF_DEN : XF_ZERO;   // (a pseudo-denormal, J set: a denormal's value too)
  return j ? XF_NORM : XF_UNSUP;               // (an unnormal)
}
static int xf_sign(X80 v) { return v.se >> 15; }
static int xf_snan(X80 v) { return xf_class(v) == XF_NAN && !((v.m >> 62) & 1); }
static X80 xf_quiet(X80 v) { v.m |= 1ull << 62; return v; }
// the "real indefinite": a QNaN, sign 1, significand 1.1000...
static const X80 XF_INDEF = {0xc000000000000000ull, 0xffff};
static X80 xf_inf(int s) { X80 v = {1ull << 63, (uint16_t)(s << 15 | 0x7fff)}; return v; }
static X80 xf_zero(int s) { X80 v = {0, (uint16_t)(s << 15)}; return v; }
static X80 xf_neg(X80 v) { v.se ^= 0x8000; return v; }
// a finite value not zero as m * 2^(e - 63), m's bit 63 set (a denormal's bits moved up)
static void xf_unpack(X80 v, int32_t *e, uint64_t *m) {
  int32_t x = v.se & 0x7fff; uint64_t f = v.m;
  if (x == 0) x = 1;
  x -= 16383;
  int z = __builtin_clzll(f); f <<= z; x -= z;
  *e = x; *m = f;
}
static int xf_clz128(xu128 v) { uint64_t h = (uint64_t)(v >> 64); return h ? __builtin_clzll(h) : 64 + __builtin_clzll((uint64_t)v); }

// ---- rounding (volume 1, 4.8.4 and 8.1.5.2 PC, 8.1.5.3 RC) ----
static unsigned xf_prec(void) { unsigned pc = (xf.cw >> 8) & 3; return pc == 0 ? 24 : pc == 2 ? 53 : 64; }   // (01 is reserved)
static unsigned xf_rc(void) { return (xf.cw >> 10) & 3; }   // 0 to nearest (even), 1 down, 2 up, 3 toward zero
// a rounded value: n * 2^(e - prec + 1), normal when n's bit prec-1 is set (else a denormal, e at the format's emin);
// inf when it overflowed to an infinity
typedef struct { int sign, inf; int32_t e; uint64_t n; } XR;
// sig * 2^(e - 127), sig's bit 127 set (and its low bits a sticky bit: anything below them counts as more), rounded to
// prec bits as rc says, in a format whose exponents go from emin to emax
static XR xf_round(int sign, int32_t e, xu128 sig, unsigned prec, unsigned rc, int32_t emin, int32_t emax) {
  XR r = {sign, 0, 0, 0};
  int32_t q = e - (int32_t)prec + 1;               // the weight of the last bit kept
  if (q < emin - (int32_t)prec + 1) q = emin - (int32_t)prec + 1;
  int32_t drop = q - (e - 127);                    // the bits of sig below it (128 - prec at least)
  xu128 n; int half, more;
  if (drop >= 129) { n = 0; half = 0; more = sig != 0; }
  else if (drop == 128) { n = 0; half = (int)(sig >> 127); more = (sig << 1) != 0; }
  else { n = sig >> drop; half = (int)((sig >> (drop - 1)) & 1); more = (sig & (((xu128)1 << (drop - 1)) - 1)) != 0; }
  int up = rc == 0 ? half && (more || (n & 1)) : rc == 1 ? sign && (half || more) : rc == 2 ? !sign && (half || more) : 0;
  n += up;
  if (n >> prec) { n >>= 1; q++; }
  r.e = q + (int32_t)prec - 1; r.n = (uint64_t)n;
  // overflow, masked (volume 1, 4.9.1.4, Table 4-10): an infinity, or the largest finite value toward zero
  if (r.e > emax && n >> (prec - 1)) {
    if (rc == 0 || (rc == 1 && sign) || (rc == 2 && !sign)) r.inf = 1;
    else { r.n = prec == 64 ? ~0ull : (1ull << prec) - 1; r.e = emax; }
  }
  return r;
}
static X80 xf_pack80(XR r, unsigned prec) {
  if (r.inf) return xf_inf(r.sign);
  if (!r.n) return xf_zero(r.sign);
  uint64_t m = r.n << (64 - prec);
  X80 v = {m, (uint16_t)(r.sign << 15 | ((m >> 63) ? r.e + 16383 : 0))};
  return v;
}
// a result in a register: rounded at the control word's precision and rounding, the 80-bit exponent range (an
// underflow to its denormals is outside what this models: the forms' values do not reach it)
static X80 xf_reg_p(int sign, int32_t e, xu128 sig, unsigned prec) {
  if (!sig) return xf_zero(sign);
  int z = xf_clz128(sig); sig <<= z; e -= z;
  if (e < -16382 && prec < 64) xf.oom = 1;   // (below the 80-bit format's normals at 24 or 53 bits: not modelled)
  return xf_pack80(xf_round(sign, e, sig, prec, xf_rc(), -16382, 16383), prec);
}
// not the manual's: set by native32.c to round the arithmetic's results another way (its model of the lifted C's
// registers, to tell why the lifted C differs from the CPU); null, as the manual says
static X80 (*xf_reg_as)(int sign, int32_t e, xu128 sig);
static X80 xf_reg(int sign, int32_t e, xu128 sig) { return xf_reg_as ? xf_reg_as(sign, e, sig) : xf_reg_p(sign, e, sig, xf_prec()); }

// ---- NaNs (volume 1, 4.8.3.5, Table 4-7, the x87 FPU's column) ----
// one NaN: it, quiet; two: an SNaN and a QNaN give the QNaN; two of a kind the one with the larger significand (equal
// significands, which the table leaves open: the positive one, as this CPU does)
static X80 xf_nan2(X80 a, X80 b) {
  int na = xf_class(a) == XF_NAN, nb = xf_class(b) == XF_NAN;
  if (!(na && nb)) return xf_quiet(na ? a : b);
  int sa = xf_snan(a), sb = xf_snan(b);
  if (sa != sb) return sa ? b : a;
  if (a.m != b.m) return xf_quiet(a.m > b.m ? a : b);
  return xf_quiet(xf_sign(a) ? b : a);
}

// ---- add, subtract, multiply, divide (FADD to FDIVR: their tables of special operands) ----
enum { XF_ADD, XF_SUB, XF_MUL, XF_DIV };
static X80 xf_calc(int k, X80 x, X80 y) {
  int cx = xf_class(x), cy = xf_class(y);
  if (cx == XF_UNSUP || cy == XF_UNSUP) return XF_INDEF;
  if (cx == XF_NAN || cy == XF_NAN) return xf_nan2(x, y);
  int sx = xf_sign(x), sy = xf_sign(y);
  int32_t ex = 0, ey = 0; uint64_t mx = 0, my = 0;
  if (cx == XF_NORM || cx == XF_DEN) xf_unpack(x, &ex, &mx);
  if (cy == XF_NORM || cy == XF_DEN) xf_unpack(y, &ey, &my);
  if (k == XF_ADD || k == XF_SUB) {
    if (k == XF_SUB) sy ^= 1;
    if (cx == XF_INF || cy == XF_INF) {
      if (cx == XF_INF && cy == XF_INF && sx != sy) return XF_INDEF;
      return xf_inf(cx == XF_INF ? sx : sy);
    }
    // two zeros of the same sign keep it; else +0, or -0 when rounding down
    if (cx == XF_ZERO && cy == XF_ZERO) return xf_zero(sx == sy ? sx : xf_rc() == 1);
    if (cx == XF_ZERO) return xf_reg(sy, ey, (xu128)my << 64);
    if (cy == XF_ZERO) return xf_reg(sx, ex, (xu128)mx << 64);
    // the larger magnitude first; the other shifted to its exponent, what falls off kept as a sticky bit
    if (ey > ex || (ey == ex && my > mx)) { int32_t te = ex; ex = ey; ey = te; uint64_t tm = mx; mx = my; my = tm; int ts = sx; sx = sy; sy = ts; }
    xu128 a = (xu128)mx << 62, b = (xu128)my << 62;   // (bit 125: room for a carry)
    int32_t d = ex - ey;
    if (d >= 126) b = b != 0;
    else if (d) { xu128 lost = b & (((xu128)1 << d) - 1); b = (b >> d) | (lost != 0); }
    xu128 s = sx == sy ? a + b : a - b;
    if (!s) return xf_zero(xf_rc() == 1);
    return xf_reg(sx, ex + 2, s);   // (s * 2^(ex - 125): as sig * 2^(e - 127) with sig = s)
  }
  int s = sx ^ sy;
  if (k == XF_MUL) {
    if ((cx == XF_INF && cy == XF_ZERO) || (cx == XF_ZERO && cy == XF_INF)) return XF_INDEF;
    if (cx == XF_INF || cy == XF_INF) return xf_inf(s);
    if (cx == XF_ZERO || cy == XF_ZERO) return xf_zero(s);
    return xf_reg(s, ex + ey + 1, (xu128)mx * my);   // (mx * my * 2^(ex + ey - 126))
  }
  if ((cx == XF_INF && cy == XF_INF) || (cx == XF_ZERO && cy == XF_ZERO)) return XF_INDEF;
  if (cx == XF_INF) return xf_inf(s);
  if (cy == XF_INF) return xf_zero(s);
  if (cy == XF_ZERO) return xf_inf(s);   // (divide by zero, masked)
  if (cx == XF_ZERO) return xf_zero(s);
  // (mx * 2^64) / my, one bit more from the remainder, then whether anything is left: q * 2^(ex - ey - 66)
  xu128 n = (xu128)mx << 64, q = n / my, r = n % my;
  q = q << 1 | (2 * r >= my); r = 2 * r >= my ? 2 * r - my : 2 * r;
  q = q << 1 | (r != 0);
  return xf_reg(s, ex - ey + 61, q);
}
// FSQRT: exact digits of the root, then rounded once; -0 is -0, a negative value is invalid
static X80 xf_sqrt(X80 x) {
  int c = xf_class(x);
  if (c == XF_UNSUP) return XF_INDEF;
  if (c == XF_NAN) return xf_quiet(x);
  if (c == XF_ZERO) return x;
  if (xf_sign(x)) return XF_INDEF;
  if (c == XF_INF) return x;
  int32_t e; uint64_t m; xf_unpack(x, &e, &m);
  int32_t t = e - 63; xu128 v = m;
  if (t & 1) { v <<= 1; t -= 1; }
  // the root of v * 2^66, two bits of v a step (33 steps), then 33 steps of zeros: 66 bits
  xu128 rem = 0, root = 0;
  for (int i = 0; i < 66; i++) {
    unsigned pair = i < 33 ? (unsigned)(v >> (64 - 2 * i)) & 3 : 0;
    rem = rem << 2 | pair; xu128 tt = root << 2 | 1; root <<= 1;
    if (rem >= tt) { rem -= tt; root |= 1; }
  }
  root = root << 1 | (rem != 0);   // (root * 2^(t/2 - 34))
  return xf_reg(0, t / 2 + 93, root);
}

// ---- loads and stores: the formats (volume 1, 4.2.2; FLD, FST: an SNaN becomes a QNaN, a NaN's significand is cut
// at the narrower format's width) ----
static X80 xf_from_bits(uint64_t v, unsigned bits) {
  unsigned eb = bits == 32 ? 8 : 11, mb = bits == 32 ? 23 : 52; int32_t bias = bits == 32 ? 127 : 1023;
  int s = (int)(v >> (bits - 1)) & 1; uint32_t ex = (uint32_t)(v >> mb) & ((1u << eb) - 1); uint64_t f = v & ((1ull << mb) - 1);
  X80 r;
  if (ex == (1u << eb) - 1) {
    if (!f) return xf_inf(s);
    r.m = 1ull << 63 | f << (63 - mb) | 1ull << 62; r.se = (uint16_t)(s << 15 | 0x7fff); return r;
  }
  if (ex == 0) {
    if (!f) return xf_zero(s);
    int msb = 63 - __builtin_clzll(f);
    r.m = f << (63 - msb); r.se = (uint16_t)(s << 15 | (1 - bias - (int32_t)mb + msb + 16383)); return r;
  }
  r.m = 1ull << 63 | f << (63 - mb); r.se = (uint16_t)(s << 15 | ((int32_t)ex - bias + 16383));
  return r;
}
static X80 xf_from_int(int64_t i) {
  if (!i) return xf_zero(0);
  uint64_t u = i < 0 ? 0 - (uint64_t)i : (uint64_t)i; int msb = 63 - __builtin_clzll(u);
  X80 r = {u << (63 - msb), (uint16_t)((i < 0) << 15 | (msb + 16383))};
  return r;
}
// FST m32, m64: rounded as RC says (PC does not apply), the narrower format's range: an overflow, a denormal
static uint64_t xf_to_bits(X80 v, unsigned bits, unsigned rc) {
  unsigned eb = bits == 32 ? 8 : 11, mb = bits == 32 ? 23 : 52; int32_t bias = bits == 32 ? 127 : 1023;
  uint64_t s = (uint64_t)xf_sign(v) << (bits - 1), emax = ((1ull << eb) - 1) << mb;
  switch (xf_class(v)) {
  case XF_ZERO: return s;
  case XF_INF: return s | emax;
  case XF_NAN: return s | emax | ((v.m >> (63 - mb)) & ((1ull << mb) - 1)) | 1ull << (mb - 1);
  case XF_UNSUP: return (1ull << (bits - 1)) | emax | 1ull << (mb - 1);
  }
  int32_t e; uint64_t m; xf_unpack(v, &e, &m);
  XR r = xf_round(xf_sign(v), e, (xu128)m << 64, mb + 1, rc, 1 - bias, bias);
  if (r.inf) return s | emax;
  if (r.n >> mb) return s | (uint64_t)(r.e + bias) << mb | (r.n & ((1ull << mb) - 1));
  return s | r.n;
}
// to an integer: the magnitude rounded as rc says (an integer below 2^64), or 0 with *big when it is 2^64 or more
static uint64_t xf_round_int(X80 v, unsigned rc, int *big) {
  int32_t e; uint64_t m; *big = 0;
  if (xf_class(v) == XF_ZERO) return 0;
  xf_unpack(v, &e, &m);
  if (e >= 64) { *big = 1; return 0; }
  if (e >= 63) return m;
  xu128 sig = (xu128)m << 64, n; int32_t drop = 127 - e; int half, more, sign = xf_sign(v);
  if (drop >= 129) { n = 0; half = 0; more = 1; }
  else if (drop == 128) { n = 0; half = (int)(sig >> 127); more = (sig << 1) != 0; }
  else { n = sig >> drop; half = (int)((sig >> (drop - 1)) & 1); more = (sig & (((xu128)1 << (drop - 1)) - 1)) != 0; }
  int up = rc == 0 ? half && (more || (n & 1)) : rc == 1 ? sign && (half || more) : rc == 2 ? !sign && (half || more) : 0;
  return (uint64_t)(n + up);
}
// FIST, FISTP (rc: the control word's), FISTTP (toward zero): n bits; a NaN, an infinity or a value out of range is
// the integer indefinite, 1 then zeros (volume 1, 4.9.1.6)
static uint64_t xf_to_int(X80 v, unsigned n, unsigned rc) {
  uint64_t indef = 1ull << (n - 1), mask = n == 64 ? ~0ull : (1ull << n) - 1; int c = xf_class(v), big;
  if (c == XF_NAN || c == XF_INF || c == XF_UNSUP) return indef;
  uint64_t u = xf_round_int(v, rc, &big);
  if (big || u > indef - !xf_sign(v)) return indef;
  return (xf_sign(v) ? 0 - u : u) & mask;
}
// FRNDINT: an integer as RC says, the sign kept (a -0.3 is -0); 2^63 and above are integers already
static X80 xf_rndint(X80 v) {
  int c = xf_class(v), big;
  if (c == XF_UNSUP) return XF_INDEF;
  if (c == XF_NAN) return xf_quiet(v);
  if (c == XF_INF || c == XF_ZERO) return v;
  uint64_t u = xf_round_int(v, xf_rc(), &big);
  if (big) return v;
  if (!u) return xf_zero(xf_sign(v));
  int msb = 63 - __builtin_clzll(u);   // (u may be 2^63)
  X80 r = {u << (63 - msb), (uint16_t)(xf_sign(v) << 15 | (msb + 16383))};
  return r;
}

// ---- compares (FCOM, FUCOM, FICOM, FTST: C3 C2 C0; FCOMI, FUCOMI: ZF PF CF) ----
// -1 below, 0 equal (+0 and -0 too), 1 above, 2 unordered (a NaN, or an unsupported encoding)
static int xf_cmp(X80 a, X80 b) {
  int ca = xf_class(a), cb = xf_class(b);
  if (ca == XF_NAN || cb == XF_NAN || ca == XF_UNSUP || cb == XF_UNSUP) return 2;
  if (ca == XF_ZERO && cb == XF_ZERO) return 0;
  int sa = xf_sign(a), sb = xf_sign(b);
  if (ca == XF_ZERO) return sb ? 1 : -1;
  if (cb == XF_ZERO) return sa ? -1 : 1;
  if (sa != sb) return sa ? -1 : 1;
  int32_t ea, eb; uint64_t ma, mb;
  if (ca == XF_INF) { ea = 1 << 20; ma = 0; } else xf_unpack(a, &ea, &ma);
  if (cb == XF_INF) { eb = 1 << 20; mb = 0; } else xf_unpack(b, &eb, &mb);
  int mag = ea != eb ? (ea < eb ? -1 : 1) : ma != mb ? (ma < mb ? -1 : 1) : 0;
  return sa ? -mag : mag;
}
static unsigned xf_cc_of(int c) { return c == 2 ? XF_C3 | XF_C2 | XF_C0 : c < 0 ? XF_C0 : c == 0 ? XF_C3 : 0; }

// ---- the stack (volume 1, 8.1.2) ----
static X80 xf_get(unsigned i) { unsigned p = (xf.top + i) & 7; if (!xf.valid[p]) xf.oom = 1; return xf.r[p]; }
static void xf_put(unsigned i, X80 v) { unsigned p = (xf.top + i) & 7; if (!xf.valid[p]) xf.oom = 1; xf.r[p] = v; xf.loose[p] = 0; }
static void xf_push(X80 v) { xf.top = (xf.top - 1) & 7; if (xf.valid[xf.top]) xf.oom = 1; xf.r[xf.top] = v; xf.valid[xf.top] = 1; xf.loose[xf.top] = 0; }
static void xf_pop(void) { xf.valid[xf.top] = 0; xf.top = (xf.top + 1) & 7; }
// C0, C2, C3 undefined after the instruction; or set to c
static void xf_cund(void) { xf.sw_any |= XF_CC; }
static void xf_cset(unsigned c) { xf.sw = (uint16_t)((xf.sw & ~XF_CC) | c); xf.sw_any &= (uint16_t)~XF_CC; }
static uint16_t xf_sw(void) { return (uint16_t)((xf.sw & ~0x3800) | (xf.top & 7) << 11); }

// FADD, FSUB, FMUL, FDIV and the reversed (op: XF_ADD .. XF_DIV; rev: the source first): ST(d) := ST(d) op src
static void xf_arith(int op, int rev, unsigned d, X80 src, int pop) {
  X80 a = xf_get(d);
  xf_put(d, rev ? xf_calc(op, src, a) : xf_calc(op, a, src));
  if (pop) xf_pop();
  xf_cund();
}
static void xf_com(X80 b, int pops) { xf_cset(xf_cc_of(xf_cmp(xf_get(0), b))); xf.sw &= (uint16_t)~XF_C1; while (pops--) xf_pop(); }
static void xf_comi(X86 *s, unsigned i, int pop) {
  int c = xf_cmp(xf_get(0), xf_get(i));
  s->zf = c == 0 || c == 2; s->pf = c == 2; s->cf = c < 0 || c == 2; s->of = s->sf = s->af = 0; s->undef = 0;
  if (pop) xf_pop();
}
// FNSTSW AX, then SAHF: AH's SF ZF AF PF CF are B, C3, TOP's bit 1, C2, C0
static void xf_fnstsw_ax(X86 *s) {
  x_set(s, X_RAX, 16, xf_sw());
  s->any[X_RAX] |= xf.sw_any;
}
static void xf_fxam(void) {
  X80 v = xf_get(0); unsigned c = 0;
  switch (xf_class(v)) {
  case XF_NAN: c = XF_C0; break;
  case XF_NORM: c = XF_C2; break;
  case XF_INF: c = XF_C2 | XF_C0; break;
  case XF_ZERO: c = XF_C3; break;
  case XF_DEN: c = XF_C3 | XF_C2; break;
  }
  xf_cset(c);
  xf.sw = (uint16_t)((xf.sw & ~XF_C1) | (xf_sign(v) ? XF_C1 : 0)); xf.sw_any &= (uint16_t)~XF_C1;   // (C1: the sign)
}
// FXTRACT: ST(0) := the exponent, then the significand pushed (its exponent 0); a zero gives -inf and the zero
static void xf_fxtract(void) {
  X80 v = xf_get(0), ex, sig;
  switch (xf_class(v)) {
  case XF_ZERO: ex = xf_inf(1); sig = v; break;
  case XF_INF: ex = xf_inf(0); sig = v; break;
  case XF_NAN: ex = sig = xf_quiet(v); break;
  case XF_UNSUP: ex = sig = XF_INDEF; break;
  default: { int32_t e; uint64_t m; xf_unpack(v, &e, &m); ex = xf_from_int(e); sig.m = m; sig.se = (uint16_t)(xf_sign(v) << 15 | 16383); }
  }
  xf_put(0, ex); xf_push(sig); xf_cund();
}
// FSCALE: ST(0) * 2^trunc(ST(1)), exact but for the range; its table of special operands for the infinities
static void xf_fscale(void) {
  X80 a = xf_get(0), b = xf_get(1), r; int ca = xf_class(a), cb = xf_class(b);
  if (ca == XF_UNSUP || cb == XF_UNSUP) r = XF_INDEF;
  else if (ca == XF_NAN || cb == XF_NAN) r = xf_nan2(a, b);
  else if (cb == XF_INF) {
    if (xf_sign(b)) r = ca == XF_INF ? XF_INDEF : ca == XF_ZERO ? a : xf_zero(xf_sign(a));
    else r = ca == XF_ZERO ? XF_INDEF : ca == XF_INF ? a : xf_inf(xf_sign(a));
  } else if (ca == XF_ZERO || ca == XF_INF) r = a;
  else {
    int big; uint64_t t = xf_round_int(b, 3, &big);
    int64_t k = big || t > 100000 ? 100000 : (int64_t)t; if (xf_sign(b)) k = -k;
    int32_t e; uint64_t m; xf_unpack(a, &e, &m);
    r = xf_reg_p(xf_sign(a), (int32_t)(e + k), (xu128)m << 64, 64);
  }
  xf_put(0, r); xf_cund();
}
// FPREM, FPREM1 (nearest): ST(0) := ST(0) - ST(1) * Q, Q the quotient chopped (rounded to nearest even), when the
// exponents differ by less than 64; C0, C3, C1 := Q's bits 2, 1, 0, C2 := 0. Else a partial remainder whose
// reduction the manual leaves to the implementation: C2 := 1, ST(0) and the other bits not compared
static void xf_fprem(int nearest) {
  X80 a = xf_get(0), b = xf_get(1), r; int ca = xf_class(a), cb = xf_class(b);
  if (ca == XF_NAN || cb == XF_NAN) { xf_put(0, xf_nan2(a, b)); xf_cund(); return; }
  if (ca == XF_UNSUP || cb == XF_UNSUP || ca == XF_INF || cb == XF_ZERO) { xf_put(0, XF_INDEF); xf_cund(); return; }
  if (ca == XF_ZERO || cb == XF_INF) { xf_cset(0); xf.sw &= (uint16_t)~XF_C1; xf.sw_any &= (uint16_t)~XF_C1; return; }
  int32_t ea, eb; uint64_t ma, mb; xf_unpack(a, &ea, &ma); xf_unpack(b, &eb, &mb);
  int32_t d = ea - eb;
  if (d >= 64) { xf_put(0, a); xf.loose[xf.top] = 2; xf_cset(XF_C2); xf.sw_any |= XF_C0 | XF_C3; return; }
  uint64_t q = 0; int sign = xf_sign(a);
  if (d < -1) r = a;
  else {
    xu128 A = (xu128)ma << (d + 1), B = (xu128)mb << 1, Q = A / B, Rm = A - Q * B;   // (A / B = |a / b|)
    if (nearest && (2 * Rm > B || (2 * Rm == B && (Q & 1)))) { Q++; Rm = B - Rm; sign ^= 1; }
    q = (uint64_t)Q;
    r = Rm ? xf_reg_p(sign, eb - 64 + 127, Rm, 64) : xf_zero(xf_sign(a));   // (Rm * 2^(eb - 64))
  }
  xf_put(0, r);
  xf_cset((q & 4 ? XF_C0 : 0) | (q & 2 ? XF_C3 : 0));
  xf.sw = (uint16_t)((xf.sw & ~XF_C1) | (q & 1 ? XF_C1 : 0)); xf.sw_any &= (uint16_t)~XF_C1;
}

// ---- the transcendentals (FSIN, FCOS, FSINCOS, FPTAN, FPATAN, F2XM1, FYL2X, FYL2XP1): this machine's long double
// (the 80-bit format: an X80 is its bytes) ----
static long double xf_ld(X80 v) { long double d = 0; memcpy(&d, &v.m, 8); memcpy((char *)&d + 8, &v.se, 2); return d; }
static X80 xf_x(long double d) { X80 v; memcpy(&v.m, &d, 8); memcpy(&v.se, (char *)&d + 8, 2); return v; }
// how close a transcendental's value is to the CPU's: XF_LOOSE bits (relative); the forms' arguments, measured
#define XF_LOOSE 58
static void xf_put_loose(unsigned i, long double v) {
  X80 x = xf_x(v); int c = xf_class(x);
  xf_put(i, x);
  if (c == XF_NORM || c == XF_DEN) xf.loose[(xf.top + i) & 7] = 1;
}
// an argument reduced as volume 1, 8.3.10 says the FPU does it: by multiples of pi/2 taken to 66 bits
// (0.C90FDAA2_2168C234_C * 4, rounded to 66 bits). Returns r = x - k * P (P the 66-bit pi/2, k the nearest integer to
// x / P) and k mod 4: exact on integers (x = m * 2^(e+2) * 2^-65, P = p66 * 2^-65), then one rounding of r
static long double xf_reduce(X80 v, int *quadrant) {
  const xu128 p66 = ((xu128)0xc90fdaa22168c234ull << 2) | 3;   // pi = p66 * 2^-64, pi/2 = p66 * 2^-65
  int32_t e; uint64_t m; xf_unpack(v, &e, &m); *quadrant = 0;
  if (e < -2) return xf_ld(v);   // (below 1/2, under pi/4: k = 0)
  xu128 n = (xu128)m << (e + 2), k = n / p66, rr = n % p66;   // (e < 63 here: n < 2^128)
  int neg = 0;
  if (2 * rr > p66) { k++; rr = p66 - rr; neg = 1; }
  long double r = ldexpl((long double)rr, -65);
  if (xf_sign(v)) { neg ^= 1; k = 0 - k; }
  *quadrant = (int)(k & 3);
  return neg ? -r : r;
}
// FSIN, FCOS, FSINCOS, FPTAN: an argument of 2^63 or more sets C2 and changes nothing (volume 2: "out of range")
static int xf_trig_range(X80 v) {
  int c = xf_class(v);
  if (c == XF_NORM || c == XF_DEN) { int32_t e; uint64_t m; xf_unpack(v, &e, &m); return e < 63; }
  return 1;
}
// kind 0 sin, 1 cos, 2 tan: an infinity is invalid; a NaN stays; 0 stays 0 for sin and tan, cos 0 is 1
static X80 xf_trig(int kind, X80 v, int *exact) {
  int c = xf_class(v); *exact = 1;
  if (c == XF_NAN) return xf_quiet(v);
  if (c == XF_INF || c == XF_UNSUP) return XF_INDEF;
  if (c == XF_ZERO) return kind == 1 ? xf_from_int(1) : v;
  int q; long double r = xf_reduce(v, &q), y;
  if (kind == 0) y = q == 0 ? sinl(r) : q == 1 ? cosl(r) : q == 2 ? -sinl(r) : -cosl(r);
  else if (kind == 1) y = q == 0 ? cosl(r) : q == 1 ? -sinl(r) : q == 2 ? -cosl(r) : sinl(r);
  else y = q & 1 ? -1.0L / tanl(r) : tanl(r);
  *exact = 0;
  return xf_x(y);
}
static void xf_put_t(unsigned i, X80 v, int exact) { if (exact) xf_put(i, v); else xf_put_loose(i, xf_ld(v)); }
static void xf_fsin(int kind) {   // 0 FSIN, 1 FCOS
  X80 v = xf_get(0); int ex;
  if (!xf_trig_range(v)) { xf_cset(XF_C2); xf.sw_any |= XF_C0 | XF_C3; return; }
  X80 y = xf_trig(kind, v, &ex); xf_put_t(0, y, ex); xf_cset(0); xf.sw_any |= XF_C0 | XF_C3;
}
static void xf_fsincos(void) {
  X80 v = xf_get(0); int e1, e2;
  if (!xf_trig_range(v)) { xf_cset(XF_C2); xf.sw_any |= XF_C0 | XF_C3; return; }
  X80 sn = xf_trig(0, v, &e1), cs = xf_trig(1, v, &e2);
  xf_put_t(0, sn, e1); xf_push(cs); if (!e2) xf.loose[xf.top] = 1;
  xf_cset(0); xf.sw_any |= XF_C0 | XF_C3;
}
static void xf_fptan(void) {
  X80 v = xf_get(0); int ex;
  if (!xf_trig_range(v)) { xf_cset(XF_C2); xf.sw_any |= XF_C0 | XF_C3; return; }
  X80 y = xf_trig(2, v, &ex); xf_put_t(0, y, ex); xf_push(xf_class(y) == XF_NAN ? y : xf_from_int(1));   // (a NaN: pushed in place of the 1)
  xf_cset(0); xf.sw_any |= XF_C0 | XF_C3;
}
// FPATAN: ST(1) := arctan(ST(1) / ST(0)) in the quadrant of (ST(0), ST(1)), then a pop (its table: C's atan2)
static void xf_fpatan(void) {
  X80 x = xf_get(0), y = xf_get(1); int cx = xf_class(x), cy = xf_class(y);
  if (cx == XF_NAN || cy == XF_NAN) xf_put(1, xf_nan2(y, x));
  else if (cx == XF_UNSUP || cy == XF_UNSUP) xf_put(1, XF_INDEF);
  else xf_put_loose(1, atan2l(xf_ld(y), xf_ld(x)));
  xf_pop(); xf_cund();
}
// F2XM1: 2^x - 1 for -1 <= x <= 1 (outside, undefined: the forms stay inside)
static void xf_f2xm1(void) {
  X80 x = xf_get(0); int c = xf_class(x);
  if (c == XF_NAN) xf_put(0, xf_quiet(x));
  else if (c == XF_ZERO) { /* stays */ }
  else xf_put_loose(0, expm1l(xf_ld(x) * 0.693147180559945309417232121458176568L));
  xf_cund();
}
// FYL2X: ST(1) := ST(1) * log2(ST(0)), then a pop. FYL2XP1: ST(1) := ST(1) * log2(ST(0) + 1), |ST(0)| < 1 - sqrt(2)/2
static void xf_fyl2x(int p1) {
  X80 x = xf_get(0), y = xf_get(1); int cx = xf_class(x), cy = xf_class(y);
  if (cx == XF_NAN || cy == XF_NAN) xf_put(1, xf_nan2(x, y));
  else {
    long double lx = p1 ? log1pl(xf_ld(x)) * 1.44269504088896340735992468100189214L : log2l(xf_ld(x));
    xf_put_loose(1, xf_ld(y) * lx);
  }
  xf_pop(); xf_cund();
}

// ---- the rest: memory of 80 bits, SAHF after FNSTSW AX ----
static X80 xf_ld80(uint64_t a) { X80 v = {x_ld(a, 64), (uint16_t)x_ld(a + 8, 16)}; return v; }
static void xf_st80(uint64_t a, X80 v) { x_st(a, 64, v.m); x_st(a + 8, 16, v.se); }
// SAHF: SF ZF AF PF CF := AH's bits 7 6 4 2 0 (after FNSTSW AX: B, C3, TOP's bit 1, C2, C0); a bit not compared in AH
// leaves its flag undefined
static void xf_sahf(X86 *s) {
  unsigned ah = (unsigned)(s->r[X_RAX] >> 8) & 0xff, loose = (unsigned)(s->any[X_RAX] >> 8) & 0xff;
  s->cf = ah & 1; s->pf = (ah >> 2) & 1; s->af = (ah >> 4) & 1; s->zf = (ah >> 6) & 1; s->sf = (ah >> 7) & 1;
  s->undef = (uint8_t)((s->undef & X_OF) | (loose & 1 ? X_CF : 0) | (loose & 4 ? X_PF : 0) | (loose & 0x10 ? X_AF : 0) | (loose & 0x40 ? X_ZF : 0) | (loose & 0x80 ? X_SF : 0));
}
// a constant of FLD1 ... FLDPI: hi, the 64 bits after them (lo) and the exponent, rounded to 64 bits as RC says
static X80 xf_const(uint64_t hi, uint64_t lo, int32_t e) {
  return xf_pack80(xf_round(0, e, (xu128)hi << 64 | lo, 64, xf_rc(), -16382, 16383), 64);
}
