// SPDX-License-Identifier: GPL-2.0-or-later
// What the RISC-V manual says the RV64IMAC integer instructions do (The RISC-V Instruction Set Manual, Volume I:
// Unprivileged ISA, 20240411: chapters RV32I, RV64I, "M" and "A", and "C" for the compressed forms, which it defines
// as their 32-bit expansions), written the plain way: products and quotients on 128-bit integers, the manual's
// table of division's special cases. It shares no code and no type with rt/linux-rv64, and it is not fast.
//
// It is the one thing the proofs of tools/proofs/rv64 trust beside the checker. So it is tested too: emu.py runs
// the same bytes in Unicorn (QEMU's RISC-V core) and compares (tools/proofs/run.sh rv64, tests/run.sh rv64insn).
//
// Memory is read through rv_byte, which the includer defines (emu.c: G, the lifted code's memory; harness.c: the
// window of bytes a proof gives a form). The specification reads it before the lifted code runs and writes nothing:
// a store is noted (RV.st), and the caller checks the lifted code wrote it.
#pragma once
#include <stdint.h>

static unsigned char rv_byte(uint64_t a);
typedef struct {
  uint64_t x[32];   // x0 stays 0
  uint64_t f[32];   // f0-f31 (rvfspec.h)
  unsigned frm;     // fcsr's rounding mode, for the instructions whose rm is dynamic (7)
  uint64_t pc;      // the form's address
  uint64_t next;    // the pc after it: the address after its bytes unless it jumps
  int call;         // a jump that links (rd = ra): the lifted code makes it a nested run (rv_call) to next
  int st; uint64_t st_addr; unsigned st_size; uint64_t st_val;   // the store it makes, if any (one)
} RV;
typedef __int128 rv_int;

// "x0 is hardwired with all bits equal to 0": a write to it is dropped
static void rv_wr(RV *s, unsigned rd, uint64_t v) { if (rd) s->x[rd] = v; }
static uint64_t rv_mask(unsigned n) { return n == 64 ? ~(uint64_t)0 : ((uint64_t)1 << n) - 1; }
// the low n bits, sign-extended to 64 (the manual's sext)
static uint64_t rv_sext(uint64_t v, unsigned n) { v &= rv_mask(n); return (v >> (n - 1)) & 1 ? v | ~rv_mask(n) : v; }
// a value as a signed one, without a C conversion that is implementation-defined
static rv_int rv_s(uint64_t v) { return (v >> 63) ? (rv_int)v - ((rv_int)1 << 64) : (rv_int)v; }
// the *W instructions: "operate on the low 32 bits and sign-extend the 32-bit result to 64 bits"
static uint64_t rv_w(uint64_t v) { return rv_sext(v, 32); }
// arithmetic right shift by n < 64: copies of the sign bit shifted in
static uint64_t rv_sra(uint64_t a, unsigned n) { return n ? (a >> n) | ((a >> 63) ? ~rv_mask(64 - n) : 0) : a; }

// MUL, MULH (both signed), MULHSU (rs1 signed, rs2 unsigned), MULHU: the 128-bit product's low or high half.
// kind 0: low; 1: high, signed by unsigned; 2: high, unsigned; 3: high, signed
static uint64_t rv_mul(uint64_t a, uint64_t b, int kind) {
  rv_int x = kind == 1 || kind == 3 ? rv_s(a) : (rv_int)a, y = kind == 3 ? rv_s(b) : (rv_int)b;
  if (kind == 0) return a * b;   // (the low 64 bits are the same for every signedness)
  if (kind == 2) return (uint64_t)(((unsigned __int128)a * b) >> 64);
  // |x * y| < 2^127: the product fits; its high 64 bits, of the two's complement form
  rv_int p = x * y;
  return (uint64_t)((unsigned __int128)p >> 64);
}
// DIV[U][W], REM[U][W] on n = 32 or 64 bits, from the manual's table: "the quotient of division by zero has all
// bits set, and the remainder of division by zero equals the dividend"; "signed division overflow occurs only when
// the most-negative integer is divided by -1: the quotient is equal to the dividend, and the remainder is zero".
// Otherwise the quotient rounds towards zero.
static rv_int rv_val(uint64_t v, int sign, unsigned n) { v &= rv_mask(n); return sign && (v >> (n - 1)) ? (rv_int)v - ((rv_int)1 << n) : (rv_int)v; }
static uint64_t rv_div(uint64_t a, uint64_t b, int sign, unsigned n) {
  rv_int x = rv_val(a, sign, n), y = rv_val(b, sign, n);
  if (y == 0) return rv_mask(n);
  if (sign && x == -((rv_int)1 << (n - 1)) && y == -1) return (uint64_t)x & rv_mask(n);
  rv_int q = x / y;   // C rounds towards zero, as the manual does; 128-bit, so no overflow here
  return (uint64_t)q & rv_mask(n);
}
static uint64_t rv_rem(uint64_t a, uint64_t b, int sign, unsigned n) {
  rv_int x = rv_val(a, sign, n), y = rv_val(b, sign, n);
  if (y == 0) return (uint64_t)x & rv_mask(n);
  if (sign && x == -((rv_int)1 << (n - 1)) && y == -1) return 0;
  return (uint64_t)(x - (x / y) * y) & rv_mask(n);
}

// little-endian loads of n bytes from G, and the store a form makes
static uint64_t rv_ld(const RV *s, uint64_t a, unsigned n) {
  (void)s; uint64_t v = 0;
  for (unsigned i = 0; i < n; i++) v |= (uint64_t)rv_byte(a + i) << (8 * i);
  return v;
}
static void rv_st(RV *s, uint64_t a, unsigned n, uint64_t v) { s->st = 1; s->st_addr = a; s->st_size = n; s->st_val = v & rv_mask(8 * n); }
#ifndef RV_NO_FP
#include "rvfspec.h"
#endif
