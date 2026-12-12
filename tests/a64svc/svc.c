// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64svc/svc.c: rt/linux-a64/sys.c's SVC80, the lifted `svc #0x80`, against xnu's platform call
// (osfmk/arm64/machine_routines.c's platform_syscall: X16 0x80000000, the code in X3's low 32 bits; code 2 stores X0
// as the thread pointer TPIDRRO_EL0, any value, code 3 reads it back into X0, any other code changes nothing) and its
// system calls (any other X16), which this Linux runtime stops on. Prints `ok <case>` or `differs <case>: ...` a line
// each; run.sh compares the second kind with known.txt. Built with the host's clang, sys.c included whole
#define A_MEM_MB 1
#define main sys_main
#include "../../rt/linux-a64/sys.c"
#undef main
#include <sys/wait.h>

// what sys.c's main and SYS name; never called here
const struct a_seg a_segs[1]; const int a_nsegs = 0;
const u64 a_entry = 0, a_phdr = 0; const int a_phnum = 0, a_phent = 0;
u64 a_run(u64 pc) { return pc; }
uint64_t lg_sys(const struct lg_isa *i, uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
                uint64_t a5, int *c) { (void)i, (void)n, (void)a0, (void)a1, (void)a2, (void)a3, (void)a4, (void)a5; *c = -1; return 0; }
uint64_t lg_start(const struct lg_isa *i, int ac, char **av, const struct lg_seg *s, int ns, uint64_t e, uint64_t p,
                  int pn, int pe) { (void)i, (void)ac, (void)av, (void)s, (void)ns, (void)e, (void)p, (void)pn, (void)pe; return 0; }

static int bad;
static void check(const char *name, int ok, const char *how, unsigned long long got, unsigned long long want) {
  if (ok) printf("ok %s\n", name);
  else { printf("differs %s: %s %#llx, xnu %#llx\n", name, how, got, want); bad = 1; }
}
// SVC80 with these registers; 0 when it returned, else the status the program stopped with
static int call(u64 x16, u64 x3, u64 x0) {
  fflush(stdout);
  pid_t p = fork();
  if (p == 0) { freopen("/dev/null", "w", stderr); X[16] = x16, X[3] = x3, X[0] = x0; SVC80(0x1000); _exit(0); }
  int st = 0; waitpid(p, &st, 0);
  if (!WIFEXITED(st) || WEXITSTATUS(st)) return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
  X[16] = x16, X[3] = x3, X[0] = x0; SVC80(0x1000); // returned in the child: again here, for its registers
  return 0;
}

int main(void) {
  int r;
  TPIDRRO = 0;
  r = call(0x80000000, 2, 0x10000);
  check("set", r == 0 && TPIDRRO == 0x10000, r ? "stopped with" : "TPIDRRO", r ? r : TPIDRRO, 0x10000);
  r = call(0x80000000, 3, 0);
  check("get", r == 0 && X[0] == 0x10000, r ? "stopped with" : "X0", r ? r : X[0], 0x10000);
  // xnu stores any base (osfmk/arm64/pcb.c's machine_thread_set_tsd_base; xnu-7195 and older refused the low 3 bits)
  r = call(0x80000000, 2, 0x20005);
  check("set-low-bits", r == 0 && TPIDRRO == 0x20005, r ? "stopped with" : "TPIDRRO", r ? r : TPIDRRO, 0x20005);
  r = call(0x80000000, 3, 0);
  check("get-low-bits", r == 0 && X[0] == 0x20005, r ? "stopped with" : "X0", r ? r : X[0], 0x20005);
  // the code is X3's low 32 bits, the call number X16's
  TPIDRRO = 0;
  r = call(0x80000000, 0xffffffff00000002ull, 0x30000);
  check("code-32-bits", r == 0 && TPIDRRO == 0x30000, r ? "stopped with" : "TPIDRRO", r ? r : TPIDRRO, 0x30000);
  r = call(0xffffffff80000000ull, 3, 0);
  check("number-32-bits", r == 0 && X[0] == 0x30000, r ? "stopped with" : "X0", r ? r : X[0], 0x30000);
  // codes 0 and 1 (the cache flushes xnu removed) and unknown codes change nothing
  for (u64 c = 0; c < 8; c += c == 1 ? 6 : 1) {
    r = call(0x80000000, c, 0x40000);
    char n[32]; snprintf(n, sizeof n, "code-%llu", (unsigned long long)c);
    check(n, r == 0 && X[0] == 0x40000 && TPIDRRO == 0x30000, r ? "stopped with" : "TPIDRRO", r ? r : TPIDRRO, 0x30000);
  }
  // any other svc #0x80 is a Darwin system call: the program stops (trap's 127)
  r = call(4, 0, 1);
  check("system-call", r == 127, "status", r, 127);
  return bad;
}
