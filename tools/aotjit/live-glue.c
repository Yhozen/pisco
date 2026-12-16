// SPDX-License-Identifier: GPL-2.0-or-later
// tools/aotjit/live-glue.c: what a lifted module loaded into a running JIT (live-lift.sh) needs besides the lift: its
// own flags and system registers, and traps that end the run in JS. The workloads make no system calls
#include "linux-a64/a64.h"
u64 TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; int A_RET;
__attribute__((import_module("env"), import_name("trap"))) _Noreturn void js_trap(u64 pc);
_Noreturn void trap(u64 pc, const char *why) { js_trap(pc); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { js_trap(n); }
void SVC80(u64 pc) { js_trap(pc); }
u64 RNDR(void) { return 4; }
