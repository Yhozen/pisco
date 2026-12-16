// SPDX-License-Identifier: GPL-2.0-or-later
// tools/aotjit/live-glue.c: what a lifted module loaded into a running JIT (live-lift.sh) needs besides the lift: its
// registers, flags and system registers, and traps that end the run in JS. The registers are the module's own, so
// that clang can tell them from the guest's memory: h_<hex> (live-lift.sh) copies the JIT's in at the entry and back
// at the return, and a_jit around each call back into the JIT. The workloads make no system calls
#include "linux-a64/a64.h"
u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16]; int A_RET;
#define JX ((u8 *)A_FIXED_X)
#define JVR ((u8 *)A_FIXED_VR)
void live_in(void) { __builtin_memcpy(X, JX, 248); __builtin_memcpy(&SP, JX + 248, 8); __builtin_memcpy(VR, JVR, 512); }
void live_out(void) { __builtin_memcpy(JX, X, 248); __builtin_memcpy(JX + 248, &SP, 8); __builtin_memcpy(JVR, VR, 512); }
__attribute__((import_module("env"), import_name("a_jit"))) u64 js_jit(u64 pc);
u64 a_jit(u64 pc) { live_out(); u64 r = js_jit(pc); live_in(); return r; }
__attribute__((import_module("env"), import_name("trap"))) _Noreturn void js_trap(u64 pc);
_Noreturn void trap(u64 pc, const char *why) { live_out(); js_trap(pc); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { live_out(); js_trap(n); }
void SVC80(u64 pc) { live_out(); js_trap(pc); }
u64 RNDR(void) { return 4; }
