// SPDX-License-Identifier: GPL-2.0-or-later
// Lifted 16-bit code (crates/lifter/src/dos16.rs) and the runtime that runs it (real.c): the stack at SS:SP, segments
// that are paragraphs, and where the guest goes on. A lifted function ends with CS and d16_ip telling that; its caller
// goes on when that is its own next instruction, and ends too when it is not, up to real.c's loop, which enters the code
// there. So the C stack only remembers where calls came from: guest code may return to wherever it likes.
#pragma once
#include "../cpu.h"

#define D16_LOAD 0x110            // the paragraph the program is loaded at, after its PSP (dos16.rs LOAD)
extern u32 d16_ip;                // where the guest goes on, in CS
extern u32 d16_depth;             // jumps between functions still open as C calls
extern int dos_if;                // the interrupt flag (irq.c)
typedef struct { u64 at; void (*fn)(Cpu *); u32 inside; } D16Entry;   // inside: not the function's start (c->resume)
typedef struct { const char *name; u32 size, known; u8 head[256]; } D16Unit;   // a driver the program loads
typedef struct { u32 cs, ip, ss, sp, size, sum; } D16Def;               // the program as the lifter unpacked it

void d16_enter(Cpu *c);                       // the code at CS:d16_ip: lifted, or the BIOS's
void d16_int(Cpu *c, u32 n, u32 next);        // int n, which returns to CS:next
void d16_poll(Cpu *c, u32 ip);                // takes the interrupts that are due before CS:ip
void d16_changed(Cpu *c, u32 ip) __attribute__((noreturn));   // the program wrote over an instruction the lifter could only take as it was

#define D16_SEG(c, s, v) do { u16 seg_v_ = (u16)(v); (c)->sel[s] = seg_v_; (c)->sb[s] = (u32)seg_v_ << 4; } while (0)
#define R16_SET(r, v) (R[r] = (R[r] & ~0xFFFFull) | (u16)(v))
#define PUSH16S(v) do { u16 push_v_ = (u16)(v); u32 push_s_ = (u16)(R[RSP] - 2); R16_SET(RSP, push_s_); M16(c->sb[2] + push_s_) = push_v_; } while (0)
#define PUSH32S(v) do { u32 push_v_ = (u32)(v); u32 push_s_ = (u16)(R[RSP] - 4); R16_SET(RSP, push_s_); M32(c->sb[2] + push_s_) = push_v_; } while (0)
#define POP16S() ({ u32 pop_s_ = (u16)R[RSP]; R16_SET(RSP, pop_s_ + 2); M16(c->sb[2] + pop_s_); })
#define POP32S() ({ u32 pop_s_ = (u16)R[RSP]; R16_SET(RSP, pop_s_ + 4); M32(c->sb[2] + pop_s_); })

// a call, or a jump into another function (a call that comes back only to end too). A chain of them (a loop over
// functions, calls whose return address is dropped) would fill the C stack: past a depth nothing is called, each
// function on it finds that the guest is not at its next instruction and ends, and real.c's loop goes on from there with
// an empty one
#define D16_TAIL(fn) do { if (__builtin_expect(d16_depth < 200, 1)) { d16_depth++; fn(c); d16_depth--; } } while (0)
#define D16_ENTER(c) do { if (__builtin_expect(d16_depth < 200, 1)) { d16_depth++; d16_enter(c); d16_depth--; } } while (0)
// a jump back: where interrupts are taken (irq.c)
#define D16_POLL(ip) do { if (__builtin_expect(--dos_budget < 0, 0)) { c->jf = f; d16_poll(c, ip); f = c->jf; } } while (0)

// FLAGS as PUSHF gives them: the interrupt flag, and bits 12-14 as they were written (how a program tells a 386)
FI u32 d16_flags(Cpu *c, const Flags *f) { return (eflags_get(c, f) & ~0x200u) | (dos_if ? 0x200u : 0) | (c->eflags & 0x7000u); }
FI void d16_set_flags(Cpu *c, Flags *f, u32 v) { eflags_set(c, f, v); c->eflags |= v & 0x7000u; dos_if = (v >> 9) & 1; }
#define D16_FLAGS(c, f) d16_flags(c, f)

// rep movs and rep stos of 16-bit code: CX elements, SI and DI wrap in their segments
static inline void d16_rep_movs(Cpu *c, u8 df, u32 size, u64 src) {
  u32 n = (u16)R[RCX], di = (u16)R[RDI], si = (u16)R[RSI], bytes = n * size; u64 dst = c->sb[0];
  if (!df && di + bytes <= 0x10000 && si + bytes <= 0x10000 && (dst + di + bytes <= src + si || src + si + bytes <= dst + di)) {
    __builtin_memcpy((void *)GM(dst + di), (void *)GM(src + si), bytes); di += bytes; si += bytes;
  } else {
    s32 d = df ? -(s32)size : (s32)size;
    for (u32 k = 0; k < n; k++) {
      if (size == 1) M8(dst + di) = M8(src + si); else if (size == 2) M16(dst + di) = M16(src + si); else M32(dst + di) = M32(src + si);
      di = (u16)(di + d); si = (u16)(si + d);
    }
  }
  R16_SET(RCX, 0); R16_SET(RDI, di); R16_SET(RSI, si);
}
static inline void d16_rep_stos(Cpu *c, u8 df, u32 size) {
  u32 n = (u16)R[RCX], di = (u16)R[RDI], v = (u32)R[RAX]; u64 dst = c->sb[0]; s32 d = df ? -(s32)size : (s32)size;
  if (!df && size == 1 && di + n <= 0x10000) { __builtin_memset((void *)GM(dst + di), (u8)v, n); di += n; }
  else for (u32 k = 0; k < n; k++) { if (size == 1) M8(dst + di) = (u8)v; else if (size == 2) M16(dst + di) = (u16)v; else M32(dst + di) = v; di = (u16)(di + d); }
  R16_SET(RCX, 0); R16_SET(RDI, di);
}
