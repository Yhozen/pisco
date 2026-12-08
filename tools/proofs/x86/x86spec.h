// SPDX-License-Identifier: GPL-2.0-or-later
// What Intel's manual says a few integer instructions do in 64-bit mode (SDM volume 2: each instruction's
// "Operation" and "Flags Affected"; volume 1, 3.4.3.1 for what each flag means), written the plain way: sums in a
// wider type, the manual's own loops. It shares no code and no type with rt/cpu.h, and it is not fast.
//
// It is the one thing the proofs of tools/proofs/x86 trust beside the checker. So it is tested too: native.c runs
// the same bytes on this machine's CPU and compares (tools/proofs/run.sh x86).
//
// A flag the manual leaves undefined is written down as undefined (X86.undef), not guessed: nothing is claimed
// about it.
#pragma once
#include <stdint.h>

enum { X_RAX, X_RCX, X_RDX, X_RBX, X_RSP, X_RBP, X_RSI, X_RDI, X_R8, X_R9, X_R10, X_R11, X_R12, X_R13, X_R14, X_R15 };
enum { X_CF = 1, X_PF = 2, X_AF = 4, X_ZF = 8, X_SF = 16, X_OF = 32, X_ALL = 63 };
typedef struct {
  uint64_t r[16];
  uint8_t cf, pf, af, zf, sf, of;   // each 0 or 1
  uint8_t undef;                    // the flags that are undefined now (X_* bits)
  uint64_t any[16];                 // the bits of each register that hold an undefined value: any value is right
  int fault;                        // the instruction raises #DE
  // the vector unit (x86sse.h): YMM0-15, bytes 0-15 the XMM register and 16-31 the upper half, and MXCSR
  uint8_t x[16][32];
  uint32_t mxcsr;
  uint8_t xany[16][32];             // the bits of each that hold an undefined value
  uint8_t xfp[16];                  // the floating-point format of a register's lanes after the instruction (32,
                                    // 64; 0: integers), to tell a NaN's bits from other differences
  uint8_t approx[16];               // the 32-bit lanes (bit k: bytes 4k..4k+3) that are within the manual's bound of
                                    // x[] only (RCPPS, RSQRTPS: the manual gives a bound, not the bits)
} X86;
typedef __int128 x_int;             // wide enough for any exact result here
typedef unsigned __int128 x_nat;

static uint64_t x_mask(unsigned n) { return n == 64 ? ~(uint64_t)0 : ((uint64_t)1 << n) - 1; }
static uint64_t x_get(const X86 *s, unsigned reg, unsigned n) { return s->r[reg] & x_mask(n); }
// A 32-bit result is zero-extended into its 64-bit register; an 8- or 16-bit one leaves the bits above it
// (volume 1, 3.4.1.1)
static void x_set(X86 *s, unsigned reg, unsigned n, uint64_t v) {
  if (n >= 32) s->r[reg] = v & x_mask(n); else s->r[reg] = (s->r[reg] & ~x_mask(n)) | (v & x_mask(n));
}
// AH, CH, DH, BH: the second byte of the register
static uint64_t x_geth(const X86 *s, unsigned reg) { return (s->r[reg] >> 8) & 0xff; }
static void x_seth(X86 *s, unsigned reg, uint64_t v) { s->r[reg] = (s->r[reg] & ~(uint64_t)0xff00) | (v & 0xff) << 8; }
static unsigned x_msb(uint64_t v, unsigned n) { return (unsigned)(v >> (n - 1)) & 1; }
static x_int x_signed(uint64_t v, unsigned n) { v &= x_mask(n); return x_msb(v, n) ? (x_int)v - ((x_int)1 << n) : (x_int)v; }
// SF: the result's top bit. ZF: the result is 0. PF: its low byte has an even number of 1 bits.
static void x_szp(X86 *s, uint64_t r, unsigned n) {
  unsigned ones = 0; for (unsigned i = 0; i < 8; i++) ones += (unsigned)(r >> i) & 1;
  s->pf = ones % 2 == 0; s->zf = (r & x_mask(n)) == 0; s->sf = (uint8_t)x_msb(r, n);
}

// ---- ADD, ADC: CF is the unsigned sum not fitting, OF the signed one, AF a carry out of bit 3 ----
static uint64_t x_add(X86 *s, unsigned n, uint64_t a, uint64_t b, unsigned carry) {
  a &= x_mask(n); b &= x_mask(n);
  x_nat sum = (x_nat)a + b + carry;
  x_int ssum = x_signed(a, n) + x_signed(b, n) + carry;
  uint64_t r = (uint64_t)sum & x_mask(n);
  s->cf = sum >> n != 0; s->of = ssum != x_signed(r, n); s->af = (a & 15) + (b & 15) + carry > 15;
  x_szp(s, r, n); s->undef = 0; return r;
}
// ---- SUB, SBB, CMP: CF is a borrow (the unsigned difference below 0), OF the signed one not fitting ----
static uint64_t x_sub(X86 *s, unsigned n, uint64_t a, uint64_t b, unsigned borrow) {
  a &= x_mask(n); b &= x_mask(n);
  x_int diff = (x_int)a - (x_int)b - borrow;
  x_int sdiff = x_signed(a, n) - x_signed(b, n) - borrow;
  uint64_t r = (uint64_t)diff & x_mask(n);
  s->cf = diff < 0; s->of = sdiff != x_signed(r, n); s->af = (x_int)(a & 15) - (x_int)(b & 15) - borrow < 0;
  x_szp(s, r, n); s->undef = 0; return r;
}
// ---- AND, OR, XOR, TEST: CF and OF cleared, AF undefined ----
static uint64_t x_logic(X86 *s, unsigned n, uint64_t r) {
  r &= x_mask(n); s->cf = 0; s->of = 0; x_szp(s, r, n); s->undef = X_AF; return r;
}
// ---- INC, DEC: as ADD and SUB of 1, CF unaffected. NEG: 0 - DEST, CF := DEST != 0 ----
static uint64_t x_inc(X86 *s, unsigned n, uint64_t a) { uint8_t cf = s->cf, u = s->undef & X_CF; uint64_t r = x_add(s, n, a, 1, 0); s->cf = cf; s->undef |= u; return r; }
static uint64_t x_dec(X86 *s, unsigned n, uint64_t a) { uint8_t cf = s->cf, u = s->undef & X_CF; uint64_t r = x_sub(s, n, a, 1, 0); s->cf = cf; s->undef |= u; return r; }
static uint64_t x_neg(X86 *s, unsigned n, uint64_t a) { uint64_t r = x_sub(s, n, 0, a, 0); s->cf = (a & x_mask(n)) != 0; return r; }

// ---- SHL / SAL, SHR, SAR: the manual's loop. The count is masked to 5 bits (6 with a 64-bit operand); a count of
// 0 affects no flag; OF is defined for a count of 1 only; AF is undefined; CF is undefined for SHL and SHR when the
// count is not below the operand's size ----
enum { X_SHL, X_SHR, X_SAR };
static uint64_t x_shift(X86 *s, int kind, unsigned n, uint64_t dest, uint64_t count) {
  unsigned c = (unsigned)(count & (n == 64 ? 63 : 31));
  dest &= x_mask(n);
  uint64_t before = dest;
  if (c == 0) return dest;
  for (unsigned k = 0; k < c; k++) {
    if (kind == X_SHL) { s->cf = (uint8_t)x_msb(dest, n); dest = (dest << 1) & x_mask(n); }
    else { s->cf = dest & 1; dest = kind == X_SAR ? (dest >> 1) | (dest & ((uint64_t)1 << (n - 1))) : dest >> 1; }
  }
  s->undef = X_AF;
  if (c == 1) s->of = kind == X_SHL ? (uint8_t)(x_msb(dest, n) ^ s->cf) : kind == X_SAR ? 0 : (uint8_t)x_msb(before, n);
  else s->undef |= X_OF;
  if (kind != X_SAR && c >= n) s->undef |= X_CF;
  x_szp(s, dest, n); return dest;
}
// ---- ROL, ROR, RCL, RCR: the manual's loops. Only CF and OF are affected, and none when the masked count is 0. ROL
// and ROR turn by the masked count modulo the size, yet set CF whenever the masked count is not 0. RCL and RCR turn
// through CF, by the masked count modulo size + 1 for 8 and 16 bits. OF is defined for a masked count of 1 only ----
enum { X_ROL, X_ROR, X_RCL, X_RCR };
static uint64_t x_rotate(X86 *s, int kind, unsigned n, uint64_t dest, uint64_t count) {
  unsigned masked = (unsigned)(count & (n == 64 ? 63 : 31)), c;
  dest &= x_mask(n);
  if (kind == X_RCL || kind == X_RCR) c = n == 8 ? masked % 9 : n == 16 ? masked % 17 : masked;
  else c = masked % n;
  if (kind == X_RCR && masked == 1) s->of = (uint8_t)(x_msb(dest, n) ^ s->cf);   // (RCR decides OF before it turns)
  for (unsigned k = 0; k < c; k++) {
    unsigned top = x_msb(dest, n), low = dest & 1;
    if (kind == X_ROL) dest = ((dest << 1) & x_mask(n)) | top;
    else if (kind == X_ROR) dest = (dest >> 1) | ((uint64_t)low << (n - 1));
    else if (kind == X_RCL) { dest = ((dest << 1) & x_mask(n)) | s->cf; s->cf = (uint8_t)top; }
    else { dest = (dest >> 1) | ((uint64_t)s->cf << (n - 1)); s->cf = (uint8_t)low; }
  }
  if (masked == 0) return dest;
  if (kind == X_ROL) s->cf = dest & 1;
  if (kind == X_ROR) s->cf = (uint8_t)x_msb(dest, n);
  s->undef &= ~X_CF;
  if (masked != 1) { s->undef |= X_OF; return dest; }
  if (kind == X_ROL || kind == X_RCL) s->of = (uint8_t)(x_msb(dest, n) ^ s->cf);
  if (kind == X_ROR) s->of = (uint8_t)(x_msb(dest, n) ^ ((dest >> (n - 2)) & 1));
  s->undef &= ~X_OF;
  return dest;
}
// ---- SHLD, SHRD: bits of SRC come in. The count is taken modulo 32 (64 with a 64-bit operand); 0 does nothing; a
// count above the size (16-bit operands only) leaves DEST and the flags undefined. CF is the last bit out, OF a
// change of sign for a count of 1 and undefined otherwise, AF undefined ----
static uint64_t x_shiftd(X86 *s, int left, unsigned n, unsigned reg, uint64_t dest, uint64_t src, uint64_t count) {
  unsigned c = (unsigned)(count & (n == 64 ? 63 : 31));
  dest &= x_mask(n); src &= x_mask(n);
  if (c == 0) return dest;
  if (c > n) { s->undef = X_ALL; s->any[reg] |= x_mask(n); return dest; }
  uint64_t r = 0;
  for (unsigned i = 0; i < n; i++) {      // each bit of the result, from where the manual's two loops take it
    unsigned bit;
    if (left) bit = i >= c ? (unsigned)(dest >> (i - c)) & 1 : (unsigned)(src >> (i + n - c)) & 1;
    else bit = i + c < n ? (unsigned)(dest >> (i + c)) & 1 : (unsigned)(src >> (i + c - n)) & 1;
    r |= (uint64_t)bit << i;
  }
  s->cf = left ? (dest >> (n - c)) & 1 : (dest >> (c - 1)) & 1;
  s->undef = X_AF;
  if (c == 1) s->of = (uint8_t)(x_msb(dest, n) ^ x_msb(r, n)); else s->undef |= X_OF;
  x_szp(s, r, n); return r;
}

// ---- MUL, IMUL with one operand: the double-width product in AX, DX:AX, EDX:EAX or RDX:RAX. CF = OF = the upper half
// carries something (MUL: it is not 0; IMUL: the product is not its lower half sign-extended). SF, ZF, AF, PF
// undefined ----
static void x_put2(X86 *s, unsigned n, x_nat lo_hi) {
  if (n == 8) x_set(s, X_RAX, 16, (uint64_t)lo_hi);
  else { x_set(s, X_RAX, n, (uint64_t)lo_hi); x_set(s, X_RDX, n, (uint64_t)(lo_hi >> n)); }
}
// The exact product of two n-bit numbers, computed in 2n bits (in 128 for n = 64): it cannot overflow there, and the
// SAT solver's multiplier is no wider than it has to be.
static x_nat x_times(uint64_t a, uint64_t b, unsigned n) {
  if (n == 8) return (uint16_t)((uint16_t)a * (uint16_t)b);
  if (n == 16) return (uint32_t)a * (uint32_t)b;
  if (n == 32) return a * b;
  return (x_nat)a * (x_nat)b;
}
static x_int x_stimes(x_int a, x_int b, unsigned n) {
  if (n == 8) return (int16_t)((int16_t)a * (int16_t)b);
  if (n == 16) return (int32_t)a * (int32_t)b;
  if (n == 32) return (int64_t)a * (int64_t)b;
  return a * b;
}
static void x_mul1(X86 *s, unsigned n, uint64_t src) {
  x_nat p = x_times(x_get(s, X_RAX, n), src & x_mask(n), n);
  x_put2(s, n, p); s->cf = s->of = (p >> n) != 0; s->undef = X_SF | X_ZF | X_AF | X_PF;
}
static void x_imul1(X86 *s, unsigned n, uint64_t src) {
  x_int p = x_stimes(x_signed(x_get(s, X_RAX, n), n), x_signed(src, n), n);
  x_put2(s, n, (x_nat)p); s->cf = s->of = p != x_signed((uint64_t)p, n); s->undef = X_SF | X_ZF | X_AF | X_PF;
}
// ---- IMUL with two or three operands: the product cut to the operand's size; CF = OF = it did not fit ----
static uint64_t x_imul2(X86 *s, unsigned n, uint64_t a, uint64_t b) {
  x_int p = x_stimes(x_signed(a, n), x_signed(b, n), n); uint64_t r = (uint64_t)p & x_mask(n);
  s->cf = s->of = p != x_signed(r, n); s->undef = X_SF | X_ZF | X_AF | X_PF; return r;
}
// ---- DIV, IDIV: AX, DX:AX, EDX:EAX or RDX:RAX divided. #DE when the divisor is 0 or the quotient does not fit. IDIV
// rounds toward 0 and its remainder has the dividend's sign. All six flags undefined ----
static void x_div(X86 *s, unsigned n, uint64_t src) {
  src &= x_mask(n);
  x_nat num = n == 8 ? (x_nat)x_get(s, X_RAX, 16) : ((x_nat)x_get(s, X_RDX, n) << n) | x_get(s, X_RAX, n);
  if (src == 0) { s->fault = 1; return; }
  x_nat q = num / src, rem = num % src;
  if (q > x_mask(n)) { s->fault = 1; return; }
  if (n == 8) x_set(s, X_RAX, 16, (uint64_t)(rem << 8 | q)); else { x_set(s, X_RAX, n, (uint64_t)q); x_set(s, X_RDX, n, (uint64_t)rem); }
  s->undef = X_ALL;
}
static void x_idiv(X86 *s, unsigned n, uint64_t src) {
  x_int d = x_signed(src, n), num;
  if (n == 8) num = x_signed(x_get(s, X_RAX, 16), 16);
  else if (n == 64) num = (x_int)(((x_nat)s->r[X_RDX] << 64) | s->r[X_RAX]);
  else num = x_signed((x_get(s, X_RDX, n) << n) | x_get(s, X_RAX, n), 2 * n);
  x_int lowest = -((x_int)1 << (n - 1)), highest = ((x_int)1 << (n - 1)) - 1;
  if (d == 0) { s->fault = 1; return; }
  if (d == -1 && num < -highest) { s->fault = 1; return; }   // (-num does not fit; said first: the 128-bit case has no -num)
  x_int q = num / d, rem = num % d;
  if (q < lowest || q > highest) { s->fault = 1; return; }
  if (n == 8) x_set(s, X_RAX, 16, ((uint64_t)rem & 0xff) << 8 | ((uint64_t)q & 0xff));
  else { x_set(s, X_RAX, n, (uint64_t)q); x_set(s, X_RDX, n, (uint64_t)rem); }
  s->undef = X_ALL;
}

// ---- bits ----
// BSF, BSR: ZF := the source is 0, and then DEST is undefined (AMD's manual: unchanged); else DEST := the index of its
// lowest (highest) 1 bit. CF, OF, SF, AF, PF undefined
static void x_bitscan(X86 *s, int reverse, unsigned n, unsigned reg, uint64_t src) {
  src &= x_mask(n); s->zf = src == 0; s->undef = X_ALL & ~X_ZF;
  if (src == 0) { s->any[reg] |= n >= 32 ? ~(uint64_t)0 : x_mask(n); return; }
  unsigned at = 0;
  for (unsigned i = 0; i < n; i++) if ((src >> i) & 1) { at = i; if (!reverse) break; }
  x_set(s, reg, n, at);
}
// POPCNT: the count of 1 bits; ZF := the source is 0; OF, SF, AF, CF, PF cleared
static uint64_t x_popcnt(X86 *s, unsigned n, uint64_t src) {
  unsigned ones = 0; for (unsigned i = 0; i < n; i++) ones += (unsigned)(src >> i) & 1;
  s->zf = (src & x_mask(n)) == 0; s->cf = s->of = s->sf = s->af = s->pf = 0; s->undef = 0; return ones;
}
// BT with a register: CF := the bit at the offset modulo the size; ZF unaffected; OF, SF, AF, PF undefined
static void x_bt(X86 *s, unsigned n, uint64_t base, uint64_t offset) {
  s->cf = (base >> (offset % n)) & 1; s->undef = (s->undef & ~X_CF) | X_OF | X_SF | X_AF | X_PF;
}
static uint64_t x_bswap(unsigned n, uint64_t v) { uint64_t r = 0; for (unsigned i = 0; i < n / 8; i++) r |= ((v >> (8 * i)) & 0xff) << (n - 8 - 8 * i); return r; }

// ---- the sixteen conditions of Jcc, SETcc and CMOVcc (volume 1, appendix B), numbered as their opcodes are. `needs`
// is the flags the condition reads ----
static const char *const x_cc_names[16] = {"o", "no", "b", "ae", "e", "ne", "be", "a", "s", "ns", "p", "np", "l", "ge", "le", "g"};
static unsigned x_cc(const X86 *s, unsigned cc, uint8_t *needs) {
  unsigned v; uint8_t m;
  switch (cc >> 1) {
  case 0: v = s->of; m = X_OF; break;
  case 1: v = s->cf; m = X_CF; break;
  case 2: v = s->zf; m = X_ZF; break;
  case 3: v = s->cf | s->zf; m = X_CF | X_ZF; break;
  case 4: v = s->sf; m = X_SF; break;
  case 5: v = s->pf; m = X_PF; break;
  case 6: v = s->sf != s->of; m = X_SF | X_OF; break;
  default: v = s->zf | (s->sf != s->of); m = X_ZF | X_SF | X_OF; break;
  }
  if (needs) *needs = m;
  return cc & 1 ? !v : v;
}

// ---- what every test function runs around its instruction (gen.py writes the same instructions) ----
// `cmp r8b, r9b` then `sahf`: OF from the compare, the five other flags from AH. Every one of the 64 flag states
// can be asked for this way, by choosing R8B, R9B and AH.
static void x_before(X86 *s) {
  (void)x_sub(s, 8, x_get(s, X_R8, 8), x_get(s, X_R9, 8), 0);
  unsigned ah = (unsigned)(s->r[X_RAX] >> 8) & 0xff;   // SAHF: RFLAGS(SF:ZF:0:AF:0:PF:1:CF) := AH
  s->cf = ah & 1; s->pf = (ah >> 2) & 1; s->af = (ah >> 4) & 1; s->zf = (ah >> 6) & 1; s->sf = (ah >> 7) & 1;
}
// `seto r10b`, `mov r11, rax`, `lahf`, `ret`: the six flags and RAX where a caller can read them
static void x_after(X86 *s) {
  x_set(s, X_R10, 8, s->of); if (s->undef & X_OF) s->any[X_R10] |= 0xff;
  s->r[X_R11] = s->r[X_RAX]; s->any[X_R11] = s->any[X_RAX];
  unsigned ah = (unsigned)(s->sf << 7 | s->zf << 6 | s->af << 4 | s->pf << 2 | 2 | s->cf);   // LAHF: AH := RFLAGS(SF:ZF:0:AF:0:PF:1:CF)
  unsigned loose = (s->undef & X_SF ? 0x80u : 0) | (s->undef & X_ZF ? 0x40u : 0) | (s->undef & X_AF ? 0x10u : 0) | (s->undef & X_PF ? 4u : 0) | (s->undef & X_CF ? 1u : 0);
  s->r[X_RAX] = (s->r[X_RAX] & ~(uint64_t)0xff00) | (uint64_t)ah << 8;
  s->any[X_RAX] = (s->any[X_RAX] & ~(uint64_t)0xff00) | (uint64_t)loose << 8;
  s->r[X_RSP] += 8;   // ret
}
// `setcc r10b`, `ret`
static void x_after_setcc(X86 *s, unsigned cc) {
  uint8_t needs; unsigned v = x_cc(s, cc, &needs);
  x_set(s, X_R10, 8, v); if (s->undef & needs) s->any[X_R10] |= 0xff;
  s->r[X_RSP] += 8;
}
#ifndef __CPROVER__   // (the vector unit is tested on the CPU, not proved yet)
#include "x86sse.h"
#endif
