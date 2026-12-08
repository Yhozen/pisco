// SPDX-License-Identifier: GPL-2.0-or-later
// The lifted C of gen.py's forms built as PISCO builds an app's lifted C (tools/build-app.sh: wasi-sdk's clang for
// wasm32, -O2 -ffreestanding -fno-strict-aliasing, the same -m features), run by wasm.mjs in Node. emu.c compiles
// the same C for this machine; the two can differ where clang lowers the C differently for wasm (the libm calls
// behind __builtin_fmin and friends, a NaN's bits). emu random ... <file> compares this build's runs instead of its own.
//
//   reads from stdin, until it ends: a form's index (u32), x0-x31 and f0-f31 (u64 each), frm (u32)
//   writes for each: x0-x31, f0-f31, the next pc, whether it called, whether it stopped, then the bytes of memory
//   that differ from the first state (a count, then up to 16 (address << 8 | byte))
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rv64.h"
#define RV_NO_FP
#define RV_NO_SPEC
static unsigned char rv_byte(unsigned long long a);
#include "rvspec.h"
#define RV_NOMEM -1, 0, 0, 0
#include "mem.h"

u8 G[MEM];
static u8 mem0[MEM];
static unsigned char rv_byte(unsigned long long a) { return G[(u32)a]; }
int exiting; u64 rv_fcsr;
static int stopped;
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { stopped = 1; return 0; }
_Noreturn void trap(u64 pc, const char *why) { fprintf(stderr, "wasm: the lifted code traps at %llx: %s\n", (unsigned long long)pc, why); exit(3); }
u64 CSR_R(int csr) { stopped = 1; return 0; }
void CSR_W(int csr, u64 v) { stopped = 1; }
static int called; static u64 called_to;
u64 rv_call(u64 pc, u64 ret, u64 sp) { called = 1; called_to = pc; return ret; }
#define SAVEC
#define LOADC
struct Form { const char *name, *text; void (*lifted)(u64 *, u64 *, u64 *); void (*spec)(RV *); u64 addr; unsigned size; int mb; long long mo; unsigned ms; int al; };
#define FORM_TABLE 1
#include GLUE
#define COUNT (sizeof forms / sizeof *forms)

int main(void) {
  mem_fill(mem0); memcpy(G, mem0, MEM);
  setvbuf(stdin, 0, _IOFBF, 1 << 20); setvbuf(stdout, 0, _IOFBF, 1 << 20);   // (a call into the host per buffer, not per run)
  for (;;) {
    u32 k, frm; u64 X[32], F[32], pc, out[32 + 32 + 4 + 16]; unsigned o = 0, n = 0;
    if (fread(&k, 4, 1, stdin) != 1) { fflush(stdout); return 0; }
    if (fread(X, 8, 32, stdin) != 32 || fread(F, 8, 32, stdin) != 32 || fread(&frm, 4, 1, stdin) != 1 || k >= COUNT) return 2;
    const struct Form *f = &forms[k];
    X[0] = 0; called = 0; stopped = 0; rv_fcsr = (u64)frm << 5;
    f->lifted(X, F, &pc);
    X[0] = 0;
    memcpy(out, X, 256); o += 32; memcpy(out + o, F, 256); o += 32;
    out[o++] = called ? called_to : pc == 1 ? f->addr + f->size : pc; out[o++] = called; out[o++] = stopped;
    u64 *nd = &out[o++];
    if (f->mb >= 0) for (u64 p = 0; p < MEM; p += 4096) if (memcmp(G + p, mem0 + p, 4096)) {   // (only a form with a memory operand writes)
      for (u64 i = p; i < p + 4096; i++) if (G[i] != mem0[i]) { if (n < 16) out[o + n] = i << 8 | G[i]; n++; }
      memcpy(G + p, mem0 + p, 4096);
    }
    *nd = n; o += 16;
    fwrite(out, 8, o, stdout);
  }
  return 0;
}
