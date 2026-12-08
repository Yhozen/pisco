// SPDX-License-Identifier: GPL-2.0-or-later
// x86spec.h for the forms of gen32.py: what a test function of 32-bit code runs around its instruction, and the
// instructions that gen.py does not have (BTS, BTR, BTC, XADD and CMPXCHG are written here from Intel's manual, SDM
// volume 2). The operations themselves are x86spec.h's, at 8, 16 and 32 bits: in 32-bit mode a register is its low 32
// bits (x_set of 32 bits leaves the upper half 0, as native32.c keeps it).
#pragma once
#include "x86spec.h"

// `cmp ebp, 0x80000000` then `sahf`: OF is set when EBP is not negative, the five other flags come from AH
static void x32_before(X86 *s) {
  (void)x_sub(s, 32, x_get(s, X_RBP, 32), 0x80000000u, 0);
  unsigned ah = (unsigned)(s->r[X_RAX] >> 8) & 0xff;   // SAHF: EFLAGS(SF:ZF:0:AF:0:PF:1:CF) := AH
  s->cf = ah & 1; s->pf = (ah >> 2) & 1; s->af = (ah >> 4) & 1; s->zf = (ah >> 6) & 1; s->sf = (ah >> 7) & 1;
}
// `mov ebp, eax`, `lahf`, `seto al`, `ret`: EAX's value kept in EBP, the flags in AH, OF in AL
static void x32_after(X86 *s) {
  s->r[X_RBP] = s->r[X_RAX]; s->any[X_RBP] = s->any[X_RAX];
  unsigned ah = (unsigned)(s->sf << 7 | s->zf << 6 | s->af << 4 | s->pf << 2 | 2 | s->cf);
  unsigned loose = (s->undef & X_SF ? 0x80u : 0) | (s->undef & X_ZF ? 0x40u : 0) | (s->undef & X_AF ? 0x10u : 0) | (s->undef & X_PF ? 4u : 0) | (s->undef & X_CF ? 1u : 0);
  s->r[X_RAX] = (s->r[X_RAX] & ~(uint64_t)0xffff) | (uint64_t)ah << 8 | s->of;
  s->any[X_RAX] = (s->any[X_RAX] & ~(uint64_t)0xffff) | (uint64_t)loose << 8 | (s->undef & X_OF ? 0xffu : 0);
  s->r[X_RSP] += 4;   // ret
}
// `setcc al`, `ret`
static void x32_after_setcc(X86 *s, unsigned cc) {
  uint8_t needs; unsigned v = x_cc(s, cc, &needs);
  x_set(s, X_RAX, 8, v); s->any[X_RAX] &= ~(uint64_t)0xff; if (s->undef & needs) s->any[X_RAX] |= 0xff;
  s->r[X_RSP] += 4;
}

// ---- BTS, BTR, BTC with a register operand: CF := the bit at the offset modulo the size, then the bit is set,
// cleared or flipped. ZF unaffected; OF, SF, AF, PF undefined (as BT) ----
static uint64_t x_btx(X86 *s, int kind, unsigned n, uint64_t base, uint64_t offset) {
  unsigned at = (unsigned)(offset % n);
  x_bt(s, n, base, offset);
  if (kind == 0) base |= (uint64_t)1 << at; else if (kind == 1) base &= ~((uint64_t)1 << at); else base ^= (uint64_t)1 << at;
  return base & x_mask(n);
}
