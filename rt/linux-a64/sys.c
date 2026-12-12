// The aarch64 runtime (base/linux-a64): memory, registers and traps for the C the lifter makes of aarch64 code
// (crates/lifter/src/a64.rs; tools/multiisa/a2c/a2c-rt.c, which it was copied from). The system calls are the
// generic table's, in rt/linux-generic (shared with base/linux-rv64).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "a64.h"
#include "../linux-generic/generic.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#ifndef A_MEM_MB
#define A_MEM_MB 128
#endif
#define MEM ((u64)A_MEM_MB << 20)
u8 G[MEM] __attribute__((aligned(4096)));
u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16]; int A_RET;
extern const struct a_seg a_segs[]; extern const int a_nsegs;
extern const u64 a_entry, a_phdr; extern const int a_phnum, a_phent;
u64 a_run(u64 pc);
static const struct lg_isa isa = { "a2c", "aarch64", "A2C_STRACE", MEM };

_Noreturn void trap(u64 pc, const char *why) {
	fprintf(stderr, "a2c: %s (pc %#llx)\n", why, (unsigned long long)pc);
	if (getenv("A2C_ABORT")) __builtin_trap(); // a wasm trap: the engine prints the call stack
	exit(127);
}
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) {
	int code;
	u64 r = lg_sys(&isa, n, a0, a1, a2, a3, a4, a5, &code);
	if (code >= 0) exit(code);
	return r;
}

// svc #0x80 is Darwin's system call: a Linux program has none. One is kept, Darwin's platform call (X16 0x80000000,
// xnu's PLATFORM_SYSCALL_TRAP_NO; the code in X3), whose codes 2 and 3 set and read the thread pointer TPIDRRO_EL0
// (libpthread's _pthread_set_self; xnu's machine_thread_set_tsd_base): with no kernel, nothing else sets it. A base
// with its low 3 bits set (xnu keeps the CPU's number there) is refused, as xnu does; the rest stop the program
void SVC80(u64 pc) {
	if ((u32)X[16] == 0x80000000u && X[3] == 2) { if (!(X[0] & 7)) TPIDRRO = X[0]; return; }
	if ((u32)X[16] == 0x80000000u && X[3] == 3) { X[0] = TPIDRRO & ~7ull; return; }
	trap(pc, "svc #0x80: a Darwin system call (this runtime is Linux's)");
}

// RNDR, RNDRRS: the host's random numbers (getentropy, the source getrandom(2) reads)
u64 RNDR(void) { u64 r = 0; if (getentropy(&r, sizeof r)) r = CNTVCT() * 0x9e3779b97f4a7c15ULL; return r; }

int main(int argc, char **argv) {
	SP = lg_start(&isa, argc, argv, (const struct lg_seg *)a_segs, a_nsegs, a_entry, a_phdr, a_phnum, a_phent);
	a_run(a_entry);
	return 0;
}

// what tools/build-app.sh exports of every app (rt/core.c's, which this base does not use): the host reads them after a trap
volatile u32 rt_last_pc;
volatile u32 rt_pc_ring[257];
