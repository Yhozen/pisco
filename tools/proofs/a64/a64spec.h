// SPDX-License-Identifier: GPL-2.0-or-later
// What the Arm Architecture Reference Manual (DDI 0487, section C6: each instruction's "Operation", and the shared
// pseudocode of J1: AddWithCarry, ShiftReg, ExtendReg, DecodeBitMasks, ConditionHolds, CountLeadingSignBits) says
// a few A64 integer instructions do, written the plain way: sums in a wider type, the manual's own loops. It shares
// no code and no type with rt/linux-a64/a64.h or crates/lifter/src/a64.rs, and it is not fast.
//
// It is the one thing the proofs of tools/proofs/a64 trust beside the checker. So it is tested too: emu.py runs
// the same bytes in Unicorn (QEMU's AArch64 core; this host has no AArch64 CPU) and compares.
//
// Register numbers: 0-30 are X0-X30, 31 is XZR (reads 0, a write is lost), A_SP (32) is SP. Which of XZR and SP an
// encoding's register 31 means is the form's business (gen.py writes the number).
#pragma once
#include <stdint.h>

enum { A_ZR = 31, A_SP = 32 };
typedef struct {
  uint64_t x[33];          // X0-X30, (XZR), SP
  uint8_t n, z, c, v;      // PSTATE.NZCV, each 0 or 1
  uint64_t pc, next;       // the instruction's address, and the next one's (a branch taken changes it)
  // memory: the stores the instruction makes (address, bytes, value); covered: 0 when an address it reads or writes
  // is not below 4 GiB, or wraps there (the lifted code's memory is wasm's, 32 bits: the proof assumes the guest's
  // addresses are), or when the manual raises an alignment fault (an exclusive or acquire-release access not aligned
  // to its size: the lifted code does not fault, and nothing is claimed about such a state)
  struct { uint64_t a, v; unsigned n; } st[4];   // (STZ2G: four)
  unsigned nst;
  int covered;
} A64;
typedef __int128 a_int;
typedef unsigned __int128 a_nat;

static uint64_t a_mask(unsigned w) { return w == 64 ? ~(uint64_t)0 : ((uint64_t)1 << w) - 1; }
static uint64_t a_get(const A64 *s, unsigned r, unsigned w) { return r == A_ZR ? 0 : s->x[r] & a_mask(w); }
// a W register written is zero-extended into its X register (C1.2.4); SP likewise
static void a_set(A64 *s, unsigned r, unsigned w, uint64_t v) { if (r != A_ZR) s->x[r] = v & a_mask(w); }
static unsigned a_msb(uint64_t v, unsigned w) { return (unsigned)(v >> (w - 1)) & 1; }
static a_int a_sint(uint64_t v, unsigned w) { v &= a_mask(w); return a_msb(v, w) ? (a_int)v - ((a_int)1 << w) : (a_int)v; }
static uint64_t a_sext(uint64_t v, unsigned from, unsigned w) { return (uint64_t)a_sint(v, from) & a_mask(w); }

// ---- AddWithCarry (J1.1.3): the sums of the unsigned and the signed values, compared with the result ----
static uint64_t a_add(A64 *s, unsigned w, uint64_t x, uint64_t y, unsigned carry, int setflags) {
  x &= a_mask(w); y &= a_mask(w);
  a_nat usum = (a_nat)x + y + carry;
  a_int ssum = a_sint(x, w) + a_sint(y, w) + carry;
  uint64_t r = (uint64_t)usum & a_mask(w);
  if (setflags) { s->n = (uint8_t)a_msb(r, w); s->z = r == 0; s->c = (a_nat)r != usum; s->v = a_sint(r, w) != ssum; }
  return r;
}
// the logical instructions that set flags (ANDS, BICS, TST): N and Z from the result, C and V cleared
static uint64_t a_logic(A64 *s, unsigned w, uint64_t r, int setflags) {
  r &= a_mask(w);
  if (setflags) { s->n = (uint8_t)a_msb(r, w); s->z = r == 0; s->c = 0; s->v = 0; }
  return r;
}

// ---- ShiftReg: LSL 0, LSR 1, ASR 2, ROR 3 (the encodings' shift field) ----
enum { A_LSL, A_LSR, A_ASR, A_ROR };
static uint64_t a_ror(uint64_t v, unsigned sh, unsigned w) {
  uint64_t r = v & a_mask(w);
  for (unsigned i = 0; i < sh % w; i++) r = (r >> 1) | ((r & 1) << (w - 1));   // the manual's ROR_C, one bit at a time
  return r;
}
static uint64_t a_shift(uint64_t v, unsigned type, unsigned amount, unsigned w) {
  v &= a_mask(w);
  if (amount == 0) return v;
  switch (type) {
  case A_LSL: return amount >= w ? 0 : (v << amount) & a_mask(w);
  case A_LSR: return amount >= w ? 0 : v >> amount;
  case A_ASR: return (uint64_t)(a_sint(v, w) >> (amount >= w ? w - 1 : amount)) & a_mask(w);
  default: return a_ror(v, amount, w);
  }
}
// ---- ExtendReg: UXTB 0 .. UXTX 3, SXTB 4 .. SXTX 7; the value's low `len` bits, shifted, extended to w ----
static uint64_t a_extend(uint64_t v, unsigned type, unsigned shift, unsigned w) {
  unsigned len = 8u << (type & 3);
  if (len > w - shift) len = w - shift;
  uint64_t low = v & a_mask(len);
  uint64_t r = (type & 4) ? (uint64_t)(a_sint(low, len) * ((a_int)1 << shift)) : (uint64_t)((a_nat)low << shift);
  return r & a_mask(w);
}

// ---- ConditionHolds (J1.1.3): EQ NE CS CC MI PL VS VC HI LS GE LT GT LE AL NV ----
static int a_cond(const A64 *s, unsigned cond) {
  int r;
  switch (cond >> 1) {
  case 0: r = s->z; break;
  case 1: r = s->c; break;
  case 2: r = s->n; break;
  case 3: r = s->v; break;
  case 4: r = s->c && !s->z; break;
  case 5: r = s->n == s->v; break;
  case 6: r = s->n == s->v && !s->z; break;
  default: r = 1; break;
  }
  if ((cond & 1) && cond != 15) r = !r;
  return r;
}

// ---- DecodeBitMasks (J1.1.3), for the bitfield instructions (immediate = FALSE) ----
static int a_highest(uint64_t v) { for (int i = 63; i >= 0; i--) if (v >> i & 1) return i; return -1; }
static uint64_t a_replicate(uint64_t v, unsigned esize, unsigned w) {
  uint64_t r = 0; for (unsigned i = 0; i < w; i += esize) r |= (v & a_mask(esize)) << i; return r;
}
static void a_bitmasks(unsigned nbit, unsigned imms, unsigned immr, unsigned w, uint64_t *wmask, uint64_t *tmask) {
  int len = a_highest((uint64_t)nbit << 6 | (~imms & 0x3f));
  unsigned levels = (1u << len) - 1, esize = 1u << len;
  unsigned S = imms & levels, R = immr & levels;
  int diff = (int)((S - R) & 0x3f);
  unsigned d = (unsigned)diff & levels;
  uint64_t welem = a_mask(S + 1), telem = a_mask(d + 1);
  *wmask = a_replicate(a_ror(welem, R, esize), esize, w);
  *tmask = a_replicate(telem, esize, w);
}
// ---- SBFM, BFM, UBFM (C6.2): every alias of them (LSL, LSR, ASR #imm; SBFX, UBFX, SBFIZ, UBFIZ, BFI, BFXIL; SXT*, UXT*)
static void a_bfm(A64 *s, unsigned w, unsigned d, unsigned n, unsigned immr, unsigned imms, int inzero, int extend) {
  uint64_t wmask, tmask;
  a_bitmasks(w == 64, imms, immr, w, &wmask, &tmask);
  uint64_t dst = inzero ? 0 : a_get(s, d, w), src = a_get(s, n, w);
  uint64_t bot = (dst & ~wmask) | (a_ror(src, immr, w) & wmask);
  uint64_t top = extend ? (src >> imms & 1 ? a_mask(w) : 0) : dst;
  a_set(s, d, w, (top & ~tmask) | (bot & tmask));
}

// ---- data processing (1 source) ----
static uint64_t a_clz(uint64_t v, unsigned w) { unsigned k = 0; for (int i = (int)w - 1; i >= 0 && !(v >> i & 1); i--) k++; return k; }
// CountLeadingSignBits(x) = CountLeadingZeroBits(x<N-1:1> EOR x<N-2:0>)
static uint64_t a_cls(uint64_t v, unsigned w) { v &= a_mask(w); return a_clz(((v >> 1) ^ v) & a_mask(w - 1), w - 1); }
static uint64_t a_rbit(uint64_t v, unsigned w) { uint64_t r = 0; for (unsigned i = 0; i < w; i++) r |= (v >> i & 1) << (w - 1 - i); return r; }
// REV16, REV32, REV (64-bit REV64): the bytes reversed within each container of `csize` bits
static uint64_t a_rev(uint64_t v, unsigned csize, unsigned w) {
  uint64_t r = 0;
  for (unsigned c = 0; c < w; c += csize)
    for (unsigned b = 0; b < csize; b += 8) r |= (v >> (c + b) & 0xff) << (c + csize - 8 - b);
  return r;
}

// ---- multiply and divide: exact products and quotients in wide integers ----
static uint64_t a_sdiv(uint64_t a, uint64_t b, unsigned w) {
  a_int x = a_sint(a, w), y = a_sint(b, w);
  if (y == 0) return 0;
  a_int q = x / y;   // C's division of integers rounds toward zero, as RoundTowardsZero does; |x| < 2^64 so no overflow
  return (uint64_t)q & a_mask(w);
}
static uint64_t a_udiv(uint64_t a, uint64_t b, unsigned w) { a &= a_mask(w); b &= a_mask(w); return b ? a / b : 0; }
static uint64_t a_mulh(uint64_t a, uint64_t b, int sign) {
  if (sign) return (uint64_t)((a_int)(int64_t)a * (int64_t)b >> 64);
  return (uint64_t)((a_nat)a * b >> 64);
}

// ---- memory (Mem[], little-endian): what the instruction reads comes from a_mem, the memory before it; a store is
// written down, not made, so the caller compares it with what the lifted code wrote
// (a byte of memory: emu.c's is the lifted code's G; harness.c defines its own)
#ifndef A_BYTE
extern uint8_t *a_mem;
#define A_BYTE(a) a_mem[(uint32_t)(a)]
#endif
static void a_access(A64 *s, uint64_t a, unsigned n) { if (a >> 32 || (a + n - 1) >> 32) s->covered = 0; }
static uint64_t a_load(A64 *s, uint64_t a, unsigned n) {
  a_access(s, a, n);
  uint64_t v = 0; for (unsigned i = 0; i < n; i++) v |= (uint64_t)A_BYTE(a + i) << (8 * i);
  return v;
}
static void a_store(A64 *s, uint64_t a, unsigned n, uint64_t v) {
  a_access(s, a, n);
  s->st[s->nst].a = a; s->st[s->nst].n = n; s->st[s->nst].v = v & a_mask(8 * n); s->nst++;
}
// LDAR, STLR, LDXR, LDAXR: an address not aligned to the size is an Alignment fault (B2.5.2)
static uint64_t a_aligned(A64 *s, uint64_t a, unsigned n) { if (a % n) s->covered = 0; return a; }
