// The riscv64 runtime (base/linux-rv64): memory, the float CSRs and traps for the C the lifter makes of riscv64
// code (crates/lifter/src/rv64.rs). The system calls are the generic table's, in rt/linux-generic (shared with
// base/linux-a64; before, this file had its own copy, which returned WASI's errno numbers to the guest).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "rv64.h"
#include "../linux-generic/generic.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifndef RV_MEM_MB
#define RV_MEM_MB 128
#endif
#define MEM ((u64)RV_MEM_MB << 20)
u8 G[MEM] __attribute__((aligned(4096)));
int exiting;
u64 rv_fcsr;
struct rv_seg; extern const struct rv_seg rv_segs[]; extern const int rv_nsegs;
extern const u64 rv_entry, rv_phdr; extern const int rv_phnum, rv_phent;
int rv_run(u64 sp);
static const struct lg_isa isa = { "rv2c", "riscv64", "RV2C_TRACE", MEM };

_Noreturn void trap(u64 pc, const char *why) {
	fprintf(stderr, "rv2c: %s (pc %#llx)\n", why, (unsigned long long)pc);
	exit(127);
}
u64 CSR_R(int csr) {
	switch (csr) {
	case 1: return rv_fcsr & 31; case 2: return (rv_fcsr >> 5) & 7; case 3: return rv_fcsr & 0xff;
	case 0xc00: case 0xc01: case 0xc02: { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000000000ull + t.tv_nsec; }
	}
	return 0;
}
void CSR_W(int csr, u64 v) {
	switch (csr) {
	case 1: rv_fcsr = (rv_fcsr & ~31ull) | (v & 31); break;
	case 2: rv_fcsr = (rv_fcsr & 31) | ((v & 7) << 5); break;
	case 3: rv_fcsr = v & 0xff; break;
	}
}
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) {
	int code;
	u64 r = lg_sys(&isa, n, a0, a1, a2, a3, a4, a5, &code);
	if (code >= 0) { exiting = 1; return (u64)code; } // the lifted code leaves rv_run when it sees `exiting`
	return r;
}

int main(int argc, char **argv) {
	return rv_run(lg_start(&isa, argc, argv, (const struct lg_seg *)rv_segs, rv_nsegs, rv_entry, rv_phdr, rv_phnum, rv_phent));
}

// what tools/build-app.sh exports of every app (rt/core.c's, which this base does not use): the host reads them after a trap
volatile u32 rt_last_pc;
volatile u32 rt_pc_ring[257];
