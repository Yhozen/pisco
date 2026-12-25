// SPDX-License-Identifier: GPL-2.0-or-later
// One run of a form as native.c and wasm.c pass it through a pipe (native runs | node wasm.mjs | native random ...):
// going in, the form's index and the state it starts from; coming out, the state the lifted C leaves and whether it
// stopped. It holds all of the Cpu a form can read or write, the vector registers and MXCSR too, so a form on XMM or
// YMM needs no other format. Both sides are little-endian; the layout has no padding.
#pragma once
#include <stdint.h>
typedef struct {
  u32 form;      // in: the index in glue.h's tables
  u32 stopped;   // out: 0, or 2 rt_trap (#DE), 3 another stop (rt_unimpl, rt_call, rt_dispatch)
  u64 r[16];
  u8 x[16][16];  // xmm0..15, as Cpu.x
  u8 yh[16][16]; // the high 128 bits of ymm0..15, as Cpu.yh
  u32 mxcsr, pad;
} Run;
_Static_assert(sizeof(Run) == 8 + 128 + 256 + 256 + 8, "Run has no padding");
_Static_assert(sizeof(((Cpu *)0)->x) == 256 && sizeof(((Cpu *)0)->yh) == 256, "Cpu's vector registers are 16 bytes each");
// a stack for the lifted C (the state's RSP points nowhere): stack_on before it runs, stack_off after, which leaves RSP
// moved as far as the lifted C moved it
static u64 lifted_stack[64];
static inline void stack_on(Cpu *c) { c->r[4] = (uintptr_t)&lifted_stack[32]; }
static inline void stack_off(Cpu *c, const Run *in) { c->r[4] = in->r[4] + (c->r[4] - (uintptr_t)&lifted_stack[32]); }
static void run_to_cpu(const Run *r, Cpu *c) {
  memcpy(c->r, r->r, sizeof c->r); memcpy(c->x, r->x, sizeof c->x); memcpy(c->yh, r->yh, sizeof c->yh); c->mxcsr = r->mxcsr;
}
static void cpu_to_run(const Cpu *c, Run *r) {
  memcpy(r->r, c->r, sizeof r->r); memcpy(r->x, c->x, sizeof r->x); memcpy(r->yh, c->yh, sizeof r->yh); r->mxcsr = c->mxcsr;
}
