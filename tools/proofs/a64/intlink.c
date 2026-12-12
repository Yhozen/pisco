// SPDX-License-Identifier: GPL-2.0-or-later
// gen.py's forms' lifted C built and linked as tools/build-app.sh builds an app's (wasi-sdk's clang for
// wasm32-wasip1-threads, -matomics, -O2): it links, or a form calls something wasm has not got (clang's
// __atomic_load and __atomic_compare_exchange where it did not know an atomic's address aligned). Not run: emu.c runs
// the same C on this machine.
#include "a64.h"
#include "a64spec.h"
u8 G[1 << 16]; uint8_t *a_mem = G; u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16];
_Noreturn void trap(u64 pc, const char *why) { (void)pc; (void)why; __builtin_trap(); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { (void)n; (void)a0; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; __builtin_trap(); }
void SVC80(u64 pc) { (void)pc; __builtin_trap(); }
u64 RNDR(void) { return 0; }
u64 a_run(u64 pc) { (void)pc; __builtin_trap(); }
#define FORM_TABLE 1
#include GLUE
#define COUNT (sizeof forms / sizeof *forms)

int main(int argc, char **argv) {
  (void)argv;
  // (every form's function kept: the count of arguments picks one, which no run does)
  u64 r = 0;
  for (unsigned k = 0; k < COUNT; k++) if ((unsigned)argc == k + 1000) r += forms[k].lifted();
  return (int)r;
}
