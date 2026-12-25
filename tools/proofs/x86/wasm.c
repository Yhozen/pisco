// SPDX-License-Identifier: GPL-2.0-or-later
// The lifted C of gen.py's forms built as PISCO builds an app's lifted C (tools/build-app.sh: wasi-sdk's clang for
// wasm32, -O2 -ffreestanding -fno-strict-aliasing, the same -m features, setjmp as wasm exceptions), with the real
// rt/cpu.h and rt/avx.h on the real wasm_simd128.h; run by wasm.mjs in Node. native.c builds the same C for this
// machine, where cpu.h's vector helpers are only declared; `native random <n> <seed> <results>` compares this
// build's runs with the CPU's.
//
//   reads from stdin, until it ends: Run records (run.h), each a form and the state going in
//   writes for each: the Run with the state the lifted C leaves, and whether it stopped
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "cpu.h"
#include LIFTED
#define FORM_LIFTED 1   // (glue.h: the lifted C alone, no specification)
#include GLUE
#include "run.h"
#define COUNT (sizeof lifted_forms / sizeof *lifted_forms)

static jmp_buf stop;
void rt_trap(u64 addr) { (void)addr; longjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; longjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; longjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; longjmp(stop, 3); }
void rt_again(Cpu *c, void (*fn)(Cpu *)) { fn(c); }   // (rt/core.c's: a loop that counts its rounds enters its function again, seq.sh)

static Cpu c;    // (static: what the lifted C wrote before a longjmp is kept)
static Run io;
int main(void) {
  setvbuf(stdin, 0, _IOFBF, 1 << 20); setvbuf(stdout, 0, _IOFBF, 1 << 20);   // (a call into the host per buffer, not per run)
  while (fread(&io, sizeof io, 1, stdin) == 1) {
    if (io.form >= COUNT) return 2;
    memset(&c, 0, sizeof c); run_to_cpu(&io, &c); stack_on(&c);
    int s = setjmp(stop);
    if (!s) lifted_forms[io.form](&c);
    stack_off(&c, &io); cpu_to_run(&c, &io); io.stopped = (u32)s;
    if (fwrite(&io, sizeof io, 1, stdout) != 1) return 2;
  }
  fflush(stdout);
  return 0;
}
