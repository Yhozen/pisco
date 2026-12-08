// SPDX-License-Identifier: GPL-2.0-or-later
// The test functions of gen.py run three ways on this machine, an x86-64 one: their bytes on the CPU (call.s), the
// specification (x86spec.h), and the C the lifter wrote for them, compiled for this machine with the real rt/cpu.h.
//
//   native random <vectors per form> [seed]   every form from random registers: the specification against the CPU
//                                             (it must agree: the proofs are only as good as it), and the lifted
//                                             C against the CPU (what testing alone finds)
//   native runs <vectors per form> [seed]     the runs random makes, as wasm.c reads them (run.h's records, to
//                                             stdout)
//   native random <n> <seed> <results>        random, with wasm.c's results for those runs (a file or a pipe) in
//                                             place of the lifted C built for this machine
//   native case <form> <r0> ... <r15>         one form from the registers a proof's counterexample names (hex):
//                                             what the CPU, the specification and the lifted C leave
// Exit status 1 when the specification and the CPU differ somewhere.
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu.h"
#include LIFTED
#include "x86spec.h"
#define FORM_TABLE 1
#include GLUE
#include "run.h"

void run_native(uint64_t regs[16], void (*fn)(void));
static sigjmp_buf stop;
static void on_fpe(int sig) { (void)sig; siglongjmp(stop, 1); }
void rt_trap(u64 addr) { (void)addr; siglongjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; siglongjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }

static const char *const reg_names[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
// a register's value: any 64 bits, or one of the values arithmetic turns on
static uint64_t value(void) {
  static const uint64_t edge[] = {0, 1, 2, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff,
    0x100000000ull, 0x7fffffffffffffffull, 0x8000000000000000ull, 0xffffffffffffffffull, 0xfffffffffffffffeull, 0xffffffff80000000ull};
  uint64_t k = rnd() % 10;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 5) return rnd() & 0xff;                       // small: shift counts, divisors
  if (k < 6) return (uint64_t)(int64_t)(int8_t)rnd();   // a byte sign-extended
  if (k < 7) return rnd() & 0xffffffff;
  return rnd();
}
typedef struct { uint64_t r[16]; int stopped; } Out;   // stopped: 1 #DE on the CPU, 2 rt_trap, 3 another stop of lifted code
static Out by_cpu(const struct Form *f, const uint64_t in[16]) {
  Out o; memcpy(o.r, in, sizeof o.r); o.stopped = sigsetjmp(stop, 1);
  if (!o.stopped) { run_native(o.r, f->native); o.r[4] = in[4] + 8; }   // (the test function's ret, on a stack of its own in the other two)
  return o;
}
static Out by_lifted(const struct Form *f, const uint64_t in[16]) {
  Out o; Cpu c; memset(&c, 0, sizeof c); memcpy(c.r, in, sizeof o.r); o.stopped = sigsetjmp(stop, 1);
  if (!o.stopped) f->lifted(&c);
  memcpy(o.r, c.r, sizeof o.r); return o;
}
// the lifted C's run as wasm.c's build made it (native random ... <results>): the same Out
static FILE *wasm_results;
static Out by_wasm(unsigned k) {
  Run io; Out o;
  if (fread(&io, sizeof io, 1, wasm_results) != 1) { fprintf(stderr, "native: wasm.c's results end early\n"); exit(2); }
  if (io.form != k) { fprintf(stderr, "native: wasm.c's results are for other runs\n"); exit(2); }
  memcpy(o.r, io.r, sizeof o.r); o.stopped = (int)io.stopped; return o;
}
// the state a run starts from: random registers; the vector registers 0 and MXCSR as at reset (no form reads them yet)
static Run state(unsigned k) {
  Run io; memset(&io, 0, sizeof io); io.form = k; io.mxcsr = 0x1f80;
  for (int i = 0; i < 16; i++) io.r[i] = value();
  return io;
}
// what differs between a run and the specification, outside the bits the manual leaves undefined: a bit per register,
// bit 16 for a fault on one side only
static unsigned differs(const Out *o, const X86 *s) {
  if ((o->stopped != 0) != (s->fault != 0)) return 1u << 16;
  if (s->fault) return 0;
  unsigned d = 0; for (int i = 0; i < 16; i++) if ((o->r[i] ^ s->r[i]) & ~s->any[i]) d |= 1u << i;
  return d;
}
static X86 by_spec(const struct Form *f, const uint64_t in[16]) { X86 s; memset(&s, 0, sizeof s); memcpy(s.r, in, sizeof s.r); f->spec(&s); return s; }

static int one_case(const char *name, char **hex) {
  const struct Form *f = 0; for (unsigned i = 0; i < sizeof forms / sizeof *forms; i++) if (!strcmp(forms[i].name, name)) f = &forms[i];
  if (!f) { fprintf(stderr, "native: no form %s\n", name); return 2; }
  uint64_t in[16]; for (int i = 0; i < 16; i++) in[i] = strtoull(hex[i], 0, 16);
  X86 s = by_spec(f, in); Out cpu = by_cpu(f, in), lifted = by_lifted(f, in);
  printf("%s: %s\n  from", f->name, f->text);
  for (int i = 0; i < 16; i++) if (i != 4 && in[i]) printf(" %s=%llx", reg_names[i], (unsigned long long)in[i]);
  printf("\n");
  if (cpu.stopped || s.fault || lifted.stopped)
    printf("  the CPU %s, the manual %s, the lifted C %s\n", cpu.stopped ? "raises #DE" : "goes on", s.fault ? "says #DE" : "says no fault",
      lifted.stopped == 2 ? "stops (rt_trap)" : lifted.stopped ? "stops" : "goes on");
  for (int i = 0; i < 16; i++) {
    uint64_t care = ~s.any[i];
    int cpu_spec = !cpu.stopped && !s.fault && ((cpu.r[i] ^ s.r[i]) & care), lift_spec = !lifted.stopped && !s.fault && ((lifted.r[i] ^ s.r[i]) & care);
    if (!cpu_spec && !lift_spec) continue;
    printf("  %-3s  the CPU %016llx  the manual %016llx  the lifted C %016llx", reg_names[i], (unsigned long long)cpu.r[i], (unsigned long long)s.r[i], (unsigned long long)lifted.r[i]);
    // the flags a test function leaves in AH (lahf: SF ZF - AF - PF - CF) and R10B (seto)
    if (i == 0) { unsigned d = (unsigned)((lifted.r[0] ^ s.r[0]) & care) >> 8 & 0xff; printf("  (flags that differ:%s%s%s%s%s)", d & 0x80 ? " SF" : "", d & 0x40 ? " ZF" : "", d & 0x10 ? " AF" : "", d & 4 ? " PF" : "", d & 1 ? " CF" : ""); }
    if (i == 10) printf("  (OF, or the condition)");
    printf("\n");
  }
  unsigned a = differs(&cpu, &s), b = differs(&lifted, &s);
  printf("  the CPU %s the manual; the lifted C %s the manual\n", a ? "DIFFERS from" : "agrees with", b ? "DIFFERS from" : "agrees with");
  return 0;
}

int main(int argc, char **argv) {
  signal(SIGFPE, on_fpe);
  if (argc == 19 && !strcmp(argv[1], "case")) return one_case(argv[2], argv + 3);
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) { fprintf(stderr, "usage: native random <vectors per form> [seed [results]] | native runs <vectors per form> [seed] | native case <form> <16 registers, hex>\n"); return 2; }
  long n = atol(argv[2]); if (argc > 3) seed ^= strtoull(argv[3], 0, 0);
  if (argc > 4 && !(wasm_results = fopen(argv[4], "rb"))) { perror(argv[4]); return 2; }
  if (!strcmp(argv[1], "runs")) {
    setvbuf(stdout, 0, _IOFBF, 1 << 20);
    for (unsigned k = 0; k < sizeof forms / sizeof *forms; k++) for (long v = 0; v < n; v++) { Run io = state(k); fwrite(&io, sizeof io, 1, stdout); }
    return fflush(stdout) ? 2 : 0;
  }
  unsigned count = sizeof forms / sizeof *forms, spec_bad = 0, lifted_bad = 0; unsigned long long vectors = 0, faults = 0;
  for (unsigned k = 0; k < count; k++) {
    const struct Form *f = &forms[k]; long spec_at = -1, lifted_at = -1; uint64_t spec_in[16], lifted_in[16];
    for (long v = 0; v < n; v++) {
      Run io = state(k); uint64_t in[16]; memcpy(in, io.r, sizeof in);
      X86 s = by_spec(f, in); Out cpu = by_cpu(f, in);
      vectors++; faults += cpu.stopped != 0;
      if (differs(&cpu, &s) && spec_at < 0) { spec_at = v; memcpy(spec_in, in, sizeof in); }
      // the lifted C against the CPU, on what the manual defines (a run that stops is compared by its stopping)
      Out lifted = wasm_results ? by_wasm(k) : by_lifted(f, in);
      int bad = (lifted.stopped != 0) != (cpu.stopped != 0);
      if (!bad && !cpu.stopped) for (int i = 0; i < 16; i++) if ((lifted.r[i] ^ cpu.r[i]) & ~s.any[i]) bad = 1;
      if (bad && lifted_at < 0) { lifted_at = v; memcpy(lifted_in, in, sizeof in); }
    }
    if (spec_at >= 0) { spec_bad++; printf("SPEC %s: the specification and the CPU differ, first at vector %ld:", f->name, spec_at); for (int i = 0; i < 16; i++) printf(" %llx", (unsigned long long)spec_in[i]); printf("\n"); }
    if (lifted_at >= 0) { lifted_bad++; printf("LIFTED %s: the lifted C%s and the CPU differ, first at vector %ld:", f->name, wasm_results ? " as wasm" : "", lifted_at); for (int i = 0; i < 16; i++) printf(" %llx", (unsigned long long)lifted_in[i]); printf("\n"); }
  }
  printf("native: %u forms, %llu vectors (%llu raise #DE); the specification differs from the CPU in %u forms; the lifted C%s differs from the CPU in %u forms\n",
    count, vectors, faults, spec_bad, wasm_results ? " as wasm" : "", lifted_bad);
  return spec_bad ? 1 : 0;
}
