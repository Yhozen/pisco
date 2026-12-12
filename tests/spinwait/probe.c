// SPDX-License-Identifier: GPL-2.0-or-later
// tests/spinwait: calls the lifted wait_pause / wait_plain on a Cpu of its own, no runtime.
#include "cpu.h"
void f_401000(Cpu *c); void f_401020(Cpu *c);
void rt_trap(u64 a) { __builtin_trap(); }
void rt_unimpl(u64 a) { __builtin_trap(); }
void rt_call(Cpu *c, u64 t) { __builtin_trap(); }
static Cpu cpu; static u64 stack[1024]; u32 flag;
u32 *flag_at(void) { return &flag; }
u64 run(u32 which) {
  cpu.r[RSP] = (u64)(uptr)&stack[1000]; cpu.r[RSP] -= 8; M64(cpu.r[RSP]) = 0xdead0000;
  cpu.r[7] = (u64)(uptr)&flag;
  if (which) f_401020(&cpu); else f_401000(&cpu);
  return cpu.r[RAX];
}
