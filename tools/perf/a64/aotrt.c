// SPDX-License-Identifier: GPL-2.0-or-later
// a minimal runtime for pisco's lifted aarch64 code: one guest memory, the registers, a timer; runs a workload by
// calling the entry with x0 = k and x30 = 0 (lifted code returns 0 to a_run when the entry returns)
#include "linux-a64/a64.h"
#ifndef MEM_MB
#define MEM_MB 256
#endif
u8 G[(u64)MEM_MB << 20] __attribute__((aligned(4096)));
u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16];
int A_RET; // what lifts before the return flag (bit 0 of a chunk's result) use: ab.sh times them too
extern const struct a_seg a_segs[]; extern const int a_nsegs; extern const u64 a_entry;
u64 a_run(u64 pc);
#ifdef __wasm__
__attribute__((import_module("env"), import_name("trap"))) _Noreturn void js_trap(u64 pc);
_Noreturn void trap(u64 pc, const char *why) { js_trap(pc); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { js_trap(n); }
void SVC80(u64 pc) { js_trap(pc); }
u64 RNDR(void) { return 4; }
#else
#include <stdio.h>
#include <stdlib.h>
_Noreturn void trap(u64 pc, const char *why) { fprintf(stderr, "trap: %s (pc %#llx)\n", why, (unsigned long long)pc); exit(127); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { trap(n, "system call"); }
void SVC80(u64 pc) { trap(pc, "svc 0x80"); }
u64 RNDR(void) { return 4; }
#endif
void setup(void) {
  for (int i = 0; i < a_nsegs; i++) { for (u64 j = 0; j < a_segs[i].filesz; j++) G[a_segs[i].va + j] = a_segs[i].data[j]; for (u64 j = a_segs[i].filesz; j < a_segs[i].memsz; j++) G[a_segs[i].va + j] = 0; }
}
u64 run(u64 k) { for (int i = 0; i < 32; i++) X[i] = 0; SP = ((u64)MEM_MB << 20) - 4096; X[0] = k; X[30] = 0; a_run(a_entry); return X[0]; }
#ifndef __wasm__
#include <time.h>
int main(int argc, char **argv) {
  setup();
  for (int a = 1; a < argc; a++) { u64 k = atoi(argv[a]); struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0); u64 r = run(k); clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("%llu %016llx %.1f ms\n", k, r, (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6); }
}
#endif
