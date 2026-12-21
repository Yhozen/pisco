// SPDX-License-Identifier: GPL-2.0-or-later
// Drives the lifted functions of tests/regsum/work.rs without the runtime: a Cpu, a guest stack, the entry points.
#include "cpu.h"
void f_401050(Cpu *c);   // loop_mix
void f_401090(Cpu *c);   // run_fib
volatile u32 rt_last_pc;
void rt_pc(struct Cpu *c, u32 pc) { (void)c; rt_last_pc = pc; }
void rt_trap(u64 a) { (void)a; __builtin_trap(); }
void rt_unimpl(u64 a) { (void)a; __builtin_trap(); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; __builtin_trap(); }   // no indirect calls in these functions
static Cpu cpu;
static u64 stack[1 << 15];
// which: 0 run_fib, 1 loop_mix. Every register starts at a known value, so state() can be compared across builds.
u64 run(u32 which, u64 n) {
  Cpu *c = &cpu;
  for (int i = 0; i < 16; i++) c->r[i] = 0x1111111111111111ull * i;
  c->r[RSP] = (u64)(uptr)&stack[(1 << 15) - 2];
  PUSH64(0xdead0000ull);   // the caller's return address
  c->r[RDI] = n;
  if (which) f_401050(c); else f_401090(c);
  return c->r[RAX];
}
u64 *state(void) { return cpu.r; }
u64 *stack_base(void) { return stack; }
