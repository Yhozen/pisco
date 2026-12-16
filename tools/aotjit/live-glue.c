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
// Each call back into the JIT is counted by its pc in MISS (pc and count pairs, 65,536 of them, at 278 MB, between the
// guest's memory and a2w.py's TGT): live.mjs lifts the functions lifted code keeps calling the JIT for (RETIER)
#define MISS ((u64 *)(278u << 20))
static void miss(u64 pc) {
  for (unsigned h = (unsigned)(pc >> 2) & 65535, i = 0; i < 8; i++, h = (h + 1) & 65535) {
    u64 *e = MISS + 2 * h; if (e[0] == pc) { e[1]++; return; } if (!e[0]) { e[0] = pc; e[1] = 1; return; }
  }
}
u64 a_jit(u64 pc) { miss(pc); live_out(); u64 r = js_jit(pc); live_in(); return r; }
// And each entry from the JIT, by where it was called from (x30, the return address: a pc in the caller), in CROSS
// (as MISS, at 276 MB): live.mjs lifts the code that keeps calling into lifted code through the JIT (RETIER), as a
// frame of a few loops round with a send in every line, which the JIT's counts do not make hot
#define CROSS ((u64 *)(276u << 20))
void live_cross(void) {
  u64 pc = X[30];
  for (unsigned h = (unsigned)(pc >> 2) & 65535, i = 0; i < 8; i++, h = (h + 1) & 65535) {
    u64 *e = CROSS + 2 * h; if (e[0] == pc) { e[1]++; return; } if (!e[0]) { e[0] = pc; e[1] = 1; return; }
  }
}
__attribute__((import_module("env"), import_name("trap"))) _Noreturn void js_trap(u64 pc);
_Noreturn void trap(u64 pc, const char *why) { live_out(); js_trap(pc); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { live_out(); js_trap(n); }
void SVC80(u64 pc) { live_out(); js_trap(pc); }
u64 RNDR(void) { return 4; }
