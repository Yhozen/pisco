// SPDX-License-Identifier: GPL-2.0-or-later
// float [vectors] [passes]: tools/tabc-poc/bench.c's 4x4 transform alone (SSE single precision), with its checksum.
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>
__attribute__((noinline)) static void transform(float (*v)[4], size_t n, const float m[4][4]) {
  for (size_t i = 0; i < n; i++) { float q[4]; memcpy(q, v[i], sizeof q);
    for (int r = 0; r < 4; r++) v[i][r] = m[r][0] * q[0] + m[r][1] * q[1] + m[r][2] * q[2] + m[r][3] * q[3]; }
}
// (a fault says where: the address and the instruction, through the ucontext the kernel gives)
static void on_fault(int sig, siginfo_t *si, void *uc) {
  greg_t *g = ((ucontext_t *)uc)->uc_mcontext.gregs;
  char m[160]; int k = snprintf(m, sizeof m, "signal %d at address %p, rip %llx rax %llx rbx %llx rdx %llx\n", sig,
    si->si_addr, (unsigned long long)g[REG_RIP], (unsigned long long)g[REG_RAX], (unsigned long long)g[REG_RBX], (unsigned long long)g[REG_RDX]);
  write(2, m, k); _exit(100 + sig);
}
int main(int argc, char **argv) {
  struct sigaction sa = { .sa_sigaction = on_fault, .sa_flags = SA_SIGINFO }; sigaction(SIGSEGV, &sa, 0);
  size_t n = argc > 1 ? (size_t)atoi(argv[1]) : 1u << 20; int passes = argc > 2 ? atoi(argv[2]) : 8;
  float (*v)[4] = malloc(n * 16); if (!v) return 98;
  if (getenv("SHOW")) printf("buffer %p to %p\n", (void *)v, (void *)(v + n));
  for (size_t i = 0; i < n; i++) { v[i][0] = (float)i; v[i][1] = 1; v[i][2] = 2; v[i][3] = 1; }
  static const float m[4][4] = { { 0.5f, 0.1f, 0, 1 }, { 0, 0.9f, 0.2f, 2 }, { 0.3f, 0, 0.7f, 3 }, { 0, 0, 0, 1 } };
  for (int j = 0; j < passes; j++) { transform(v, n, m); printf("pass %d: %08x %08x\n", j, *(uint32_t *)&v[n - 1][0], *(uint32_t *)&v[n - 1][2]); fflush(stdout); }
  float s = 0; for (size_t i = 0; i < n; i++) s += v[i][0] + v[i][1] + v[i][2];
  uint32_t b; memcpy(&b, &s, 4); printf("%zu vectors %d passes checksum %08x\n", n, passes, b);
  return 0;
}
