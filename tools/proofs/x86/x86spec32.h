// SPDX-License-Identifier: GPL-2.0-or-later
// x86spec.h for the forms of gen32.py: what a test function of 32-bit code runs around its instruction, the
// instructions that gen.py does not have (BTS, BTR, BTC, XADD and CMPXCHG are written here from Intel's manual, SDM
// volume 2), and memory: loads and stores, the stack (PUSH, POP, PUSHAD, POPAD, ENTER, LEAVE), BT and the rest on
// memory, and the string instructions, from the same volume's Operation sections. The operations themselves are
// x86spec.h's, at 8, 16 and 32 bits: in 32-bit mode a register is its low 32 bits (x_set of 32 bits leaves the upper
// half 0, as native32.c keeps it).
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

// ---- memory: the bytes of a window at x32_m_at (native32.c gives it a copy of what a run starts from). Addresses are
// 32 bits, little-endian; an access outside the window is the form's mistake, not the CPU's (x32_m_out) ----
static uint8_t *x32_m; static uint32_t x32_m_at, x32_m_size; static int x32_m_out;
static uint8_t *x_byte(uint64_t a) {
  uint32_t k = (uint32_t)a - x32_m_at;
  if (k >= x32_m_size) { static uint8_t none; x32_m_out = 1; return &none; }
  return &x32_m[k];
}
static uint64_t x_ld(uint64_t a, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n / 8; i++) v |= (uint64_t)*x_byte(a + i) << (8 * i); return v; }
static void x_st(uint64_t a, unsigned n, uint64_t v) { for (unsigned i = 0; i < n / 8; i++) *x_byte(a + i) = (uint8_t)(v >> (8 * i)); }
// PUSH, POP: ESP goes down by the operand's size, then the store; the load, then ESP goes up
static void x_push(X86 *s, unsigned n, uint64_t v) { s->r[X_RSP] = (uint32_t)(s->r[X_RSP] - n / 8); x_st(s->r[X_RSP], n, v); }
static uint64_t x_pop(X86 *s, unsigned n) { uint64_t v = x_ld(s->r[X_RSP], n); s->r[X_RSP] = (uint32_t)(s->r[X_RSP] + n / 8); return v; }
// PUSHAD: EAX, ECX, EDX, EBX, ESP as it was before the first push, EBP, ESI, EDI. POPAD: the reverse, ESP's slot skipped
static void x_pushad(X86 *s) {
  uint64_t sp = s->r[X_RSP];
  for (unsigned r = 0; r < 8; r++) x_push(s, 32, r == X_RSP ? sp : s->r[r]);
}
static void x_popad(X86 *s) {
  for (int r = 7; r >= 0; r--) { uint64_t v = x_pop(s, 32); if (r != X_RSP) s->r[r] = v; }
}
// PUSHA / POPA with the operand-size prefix: the same order, 16 bits each; POPA writes the low 16 bits only
static void x_pushaw(X86 *s) {
  uint64_t sp = s->r[X_RSP];
  for (unsigned r = 0; r < 8; r++) x_push(s, 16, (r == X_RSP ? sp : s->r[r]) & 0xFFFF);
}
static void x_popaw(X86 *s) {
  for (int r = 7; r >= 0; r--) { uint64_t v = x_pop(s, 16); if (r != X_RSP) s->r[r] = (s->r[r] & ~0xFFFFull) | v; }
}
// ENTER size, level (32-bit stack): EBP pushed; for a level above 1, level-1 frame pointers copied from below EBP; then
// the new frame's pointer; EBP := the frame; ESP := ESP - size. LEAVE: ESP := EBP, EBP := pop
static void x_enter(X86 *s, unsigned size, unsigned level) {
  level %= 32;
  x_push(s, 32, s->r[X_RBP]);
  uint64_t frame = s->r[X_RSP];
  if (level > 0) {
    for (unsigned i = 1; i < level; i++) { s->r[X_RBP] = (uint32_t)(s->r[X_RBP] - 4); x_push(s, 32, x_ld(s->r[X_RBP], 32)); }
    x_push(s, 32, frame);
  }
  s->r[X_RBP] = frame; s->r[X_RSP] = (uint32_t)(s->r[X_RSP] - size);
}
static void x_leave(X86 *s) { s->r[X_RSP] = s->r[X_RBP]; s->r[X_RBP] = x_pop(s, 32); }
// BT, BTS, BTR, BTC on memory (kind -1 for BT): a register's bit offset is signed and reaches past the operand, the
// operand of its size at base + its size * (offset SAR log2(size)); an immediate offset is within the operand
static void x_btm(X86 *s, int kind, unsigned n, uint64_t base, x_int offset) {
  x_int k = offset >= 0 ? offset / n : -((-offset + n - 1) / n);   // (floor division)
  uint32_t a = (uint32_t)(base + (uint64_t)(k * (x_int)(n / 8)));
  unsigned at = (unsigned)(offset - k * n);
  uint64_t v = x_ld(a, n);
  x_bt(s, n, v, at);
  if (kind < 0) return;
  if (kind == 0) v |= (uint64_t)1 << at; else if (kind == 1) v &= ~((uint64_t)1 << at); else v ^= (uint64_t)1 << at;
  x_st(a, n, v);
}
// MOVS, STOS, LODS, CMPS, SCAS (kind 0 to 4) of n bits, ESI and EDI going up or (df) down. rep: 0 none, 1 REP (REPE for
// CMPS and SCAS), 2 REPNE. With a prefix, the manual's loop: while ECX is not 0, one element, ECX - 1, and for CMPS
// and SCAS out when ZF says so; a count of 0 changes nothing
static void x_string(X86 *s, int kind, unsigned n, int rep, int df) {
  uint32_t d = df ? (uint32_t)-(int32_t)(n / 8) : n / 8;
  for (;;) {
    if (rep && (uint32_t)s->r[X_RCX] == 0) break;
    uint32_t si = (uint32_t)s->r[X_RSI], di = (uint32_t)s->r[X_RDI];
    switch (kind) {
    case 0: x_st(di, n, x_ld(si, n)); break;
    case 1: x_st(di, n, s->r[X_RAX]); break;
    case 2: x_set(s, X_RAX, n, x_ld(si, n)); break;
    case 3: (void)x_sub(s, n, x_ld(si, n), x_ld(di, n), 0); break;
    default: (void)x_sub(s, n, s->r[X_RAX], x_ld(di, n), 0); break;
    }
    if (kind != 1 && kind != 4) s->r[X_RSI] = (uint32_t)(si + d);
    if (kind != 2) s->r[X_RDI] = (uint32_t)(di + d);
    if (!rep) break;
    s->r[X_RCX] = (uint32_t)(s->r[X_RCX] - 1);
    if (kind >= 3 && ((rep == 1 && !s->zf) || (rep == 2 && s->zf))) break;
  }
}
