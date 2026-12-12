// SPDX-License-Identifier: GPL-2.0-or-later
// The lifted C of fpgen.py's forms built as PISCO builds an app's lifted C (tools/build-app.sh: wasi-sdk's clang for
// wasm32, -O2 -ffreestanding -fno-strict-aliasing, the same -m features), run by ../rv64/wasm.mjs in Node. fpemu.c
// compiles the same C for this machine; the two can differ where clang lowers the C differently for wasm (a NaN's
// bits are not fixed there, libm's calls). fpemu random ... <file> compares this build's runs instead of its own.
//
//   reads from stdin, until it ends: a form's index (u32), X0-X30 and SP (u64 each), NZCV (u32), V0-V31 (16 bytes
//   each), and for a form of the vmem group the data memory (fpemu's DSIZE bytes)
//   writes for each: whether it trapped (u32: 2, not lifted), X0-X30, SP, NZCV, V0-V31, the next pc (1: the next
//   instruction), the FNV-1a hash of the data memory (0 for a form not of the vmem group)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a64.h"
#include "a64fspec.h"
enum { DATA = 0x10000, DSIZE = 0x10000 };
u8 G[DATA + DSIZE]; u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16];
static u32 trapped;
_Noreturn void trap(u64 pc, const char *why) { fprintf(stderr, "fpwasm: a trap at %llx: %s\n", (unsigned long long)pc, why); exit(3); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { fprintf(stderr, "fpwasm: a system call\n"); exit(3); }
u64 a_run(u64 pc) { fprintf(stderr, "fpwasm: a call\n"); exit(3); }
// (no setjmp here: a form the lifter did not lift, its C `trap(0,"UNSUP");`, returns from its function instead)
#define trap(pc, why) do { trapped = 2; return 1; } while (0)
#include GLUE
#undef trap
#define COUNT (sizeof forms / sizeof *forms)
static u64 fnv(const u8 *b) { u64 h = 1469598103934665603ull; for (unsigned i = 0; i < DSIZE; i++) h = (h ^ b[i]) * 1099511628211ull; return h; }

int main(void) {
  setvbuf(stdin, 0, _IOFBF, 1 << 20); setvbuf(stdout, 0, _IOFBF, 1 << 20);   // (a call into the host per buffer, not per run)
  for (;;) {
    u32 k, nzcv;
    if (fread(&k, 4, 1, stdin) != 1) { fflush(stdout); return 0; }
    if (fread(X, 8, 31, stdin) != 31 || fread(&SP, 8, 1, stdin) != 1 || fread(&nzcv, 4, 1, stdin) != 1 || fread(VR, 16, 32, stdin) != 32 || k >= COUNT) return 2;
    const struct Form *f = &forms[k]; int mem = !strcmp(f->group, "vmem");
    if (mem && fread(G + DATA, 1, DSIZE, stdin) != DSIZE) return 2;
    X[31] = 0; N = nzcv >> 3 & 1; Z = nzcv >> 2 & 1; C = nzcv >> 1 & 1; V = nzcv & 1; trapped = 0;
    u64 t = f->lifted(), h = mem ? fnv(G + DATA) : 0;
    nzcv = (N & 1) << 3 | (Z & 1) << 2 | (C & 1) << 1 | (V & 1);
    fwrite(&trapped, 4, 1, stdout); fwrite(X, 8, 31, stdout); fwrite(&SP, 8, 1, stdout); fwrite(&nzcv, 4, 1, stdout);
    fwrite(VR, 16, 32, stdout); fwrite(&t, 8, 1, stdout); fwrite(&h, 8, 1, stdout);
  }
}
