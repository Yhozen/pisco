// SPDX-License-Identifier: GPL-2.0-or-later
// seq.py's functions run on this machine's CPU (call.s) and as the C the lifter wrote for them, built for this
// machine with the real rt/cpu.h, from random states; or the lifted C's runs as wasm (wasm.c) read back. A state is
// run.h's Run: the sixteen registers, YMM0-15 and MXCSR.
//
//   seq random <states per function> [seed [results]]   each function from random states: the lifted C against
//                                                       the CPU (with results: wasm.c's runs in place of the build
//                                                       for this machine)
//   seq runs <states per function> [seed]               the runs random makes, as wasm.c reads them
//   seq show <function> <state> [seed]                  one of random's states again: what differs, each side
// Exit status 1 when the lifted C differs from the CPU in some function; 2 when a run is not what seq.py promises
// (the CPU faults: a division seq.py should have kept from faulting).
//
// Compared: every register (RSP after the return), XMM0-15 and the upper halves of YMM0-15 byte for byte, MXCSR but
// its six exception flags; the flags as the function's end leaves them in AH (lahf) and R10B (seto), but those that
// seq.py's flow analysis finds undefined there (the table's ah and of).
#include <setjmp.h>
#include <signal.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define __asm__(...)   // (rt's and the lifted C's empty asm, a vector in a wasm register "+r", is nothing here)
#include "cpu.h"
#include LIFTED
#undef __asm__
#define FORM_TABLE 1
#include GLUE
#include "run.h"
#define COUNT (sizeof seqs / sizeof *seqs)

void run_native(u64 *regs, void (*fn)(void));   // call.s
static sigjmp_buf stop;
static void on_fpe(int sig) { (void)sig; siglongjmp(stop, 1); }
// a run that has not ended in a second (lifted code whose loop does not end: a wrong condition) stops as 5
static void on_alarm(int sig) { (void)sig; siglongjmp(stop, 5); }
static void timer(int on) { struct itimerval t; memset(&t, 0, sizeof t); t.it_value.tv_sec = on; setitimer(ITIMER_REAL, &t, 0); }
void rt_trap(u64 addr) { (void)addr; siglongjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; siglongjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_again(Cpu *c, void (*fn)(Cpu *)) { fn(c); }   // (rt/core.c's)
void native_no_wasm(void) { siglongjmp(stop, 4); }

static const char *const reg_names[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
#include "state.h"
// PROOFS_SEQ_K: the index the first function's states are made from (seq.sh min: a function alone, from the states it
// had among the others)
static unsigned k0;
// a state: registers as value() makes them, vector registers as vector() does, MXCSR as at reset
static Run state(unsigned k) {
  Run io; memset(&io, 0, sizeof io); io.form = k; io.mxcsr = 0x1f80;
  for (int i = 0; i < 16; i++) io.r[i] = value();
  for (int i = 0; i < 16; i++) { vector(io.x[i]); vector(io.yh[i]); }
  return io;
}

static Run by_cpu(const struct Seq *f, const Run *in) {
  Run o = *in; o.stopped = (u32)sigsetjmp(stop, 1);
  if (!o.stopped) { timer(1); run_native(o.r, f->native); timer(0); o.r[4] = in->r[4] + 8; }
  else { timer(0); unsigned m = 0x1f80; __asm__ volatile("ldmxcsr %0" : : "m"(m)); }
  return o;
}
static Run by_lifted(const struct Seq *f, const Run *in) {
  static Cpu c;
  Run o = *in; memset(&c, 0, sizeof c); run_to_cpu(in, &c); o.stopped = (u32)sigsetjmp(stop, 1);
  if (!o.stopped) { timer(1); f->lifted(&c); }
  timer(0);
  cpu_to_run(&c, &o); return o;
}
static FILE *wasm_results;
static Run by_wasm(unsigned k) {
  Run io;
  if (fread(&io, sizeof io, 1, wasm_results) != 1) { fprintf(stderr, "seq: wasm.c's results end early\n"); exit(2); }
  if (io.form != k) { fprintf(stderr, "seq: wasm.c's results are for other runs\n"); exit(2); }
  return io;
}

#define MXCSR_CARE (~0x3fu)
// the bits of each register compared: AH's undefined flags and R10B's OF are not
static uint64_t care(const struct Seq *f, int i) {
  if (i == 0) return ~((uint64_t)f->ah << 8);
  if (i == 10) return f->of ? ~(uint64_t)1 : ~(uint64_t)0;
  return ~(uint64_t)0;
}
// what differs: a bit per register (0-15), 16 a stop on one side only, 17 MXCSR, 32 and up the vector registers
static uint64_t differs(const struct Seq *f, const Run *l, const Run *cpu) {
  if ((l->stopped != 0) != (cpu->stopped != 0)) return 1ull << 16;
  uint64_t d = 0;
  for (int i = 0; i < 16; i++) if ((l->r[i] ^ cpu->r[i]) & care(f, i)) d |= 1ull << i;
  for (int i = 0; i < 16; i++) if (memcmp(l->x[i], cpu->x[i], 16) || memcmp(l->yh[i], cpu->yh[i], 16)) d |= 1ull << (32 + i);
  if ((l->mxcsr ^ cpu->mxcsr) & MXCSR_CARE) d |= 1ull << 17;
  return d;
}
// whether vector register i differs in NaNs' bits only: each 8 bytes that differ a double NaN on both sides, or each
// 4 of them that differ a float NaN on both sides. Two NaN sources in one operation: which comes out is the order of
// the operands, which C leaves to clang (known.txt's `addps nan` and the research page's findings 1 and 7); in a
// sequence a compare's all-ones mask is a NaN, so two meet far more often than in a single form's states
static int f32nan(const u8 *b) { u32 v; memcpy(&v, b, 4); return (v & 0x7f800000) == 0x7f800000 && (v & 0x7fffff); }
static int f64nan(const u8 *b) { u64 v; memcpy(&v, b, 8); return (v & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (v & 0xfffffffffffffull); }
static int nan_only(const Run *l, const Run *cpu, int i) {
  u8 a[32], b[32]; memcpy(a, l->x[i], 16); memcpy(a + 16, l->yh[i], 16); memcpy(b, cpu->x[i], 16); memcpy(b + 16, cpu->yh[i], 16);
  for (int q = 0; q < 32; q += 8) {
    if (!memcmp(a + q, b + q, 8) || (f64nan(a + q) && f64nan(b + q))) continue;
    for (int h = q; h < q + 8; h += 4) if (memcmp(a + h, b + h, 4) && !(f32nan(a + h) && f32nan(b + h))) return 0;
  }
  return 1;
}
static void hex16(const u8 *b) { for (int k = 15; k >= 0; k--) printf("%02x%s", b[k], k && k % 4 == 0 ? "_" : ""); }
static void show(const struct Seq *f, const Run *in, const Run *cpu, const Run *l, const char *lname, uint64_t d) {
  printf("  from");
  for (int i = 0; i < 16; i++) if (i != 4) printf(" %s=%llx", reg_names[i], (unsigned long long)in->r[i]);
  printf("\n");
  if (d >> 16 & 1) printf("  the CPU %s, %s %s\n", cpu->stopped ? "faults" : "goes on", lname, l->stopped == 4 ? "reaches wasm SIMD" : l->stopped == 5 ? "runs on (no end in a second)" : l->stopped ? "stops" : "goes on");
  for (int i = 0; i < 16; i++) if (d >> i & 1) {
    printf("  %-4s the CPU %016llx  %s %016llx", reg_names[i], (unsigned long long)cpu->r[i], lname, (unsigned long long)l->r[i]);
    if (i == 0) { unsigned x = (unsigned)((cpu->r[0] ^ l->r[0]) & care(f, 0)) >> 8 & 0xff;
      if (x) printf("  (flags:%s%s%s%s%s)", x & 0x80 ? " SF" : "", x & 0x40 ? " ZF" : "", x & 0x10 ? " AF" : "", x & 4 ? " PF" : "", x & 1 ? " CF" : ""); }
    if (i == 10 && ((cpu->r[10] ^ l->r[10]) & 1)) printf("  (OF)");
    printf("\n");
  }
  if (d >> 17 & 1) printf("  mxcsr the CPU %x  %s %x\n", cpu->mxcsr, lname, l->mxcsr);
  for (int i = 0; i < 16; i++) if (d >> (32 + i) & 1) {
    printf("  ymm%-2d from ", i); hex16(in->yh[i]); printf("|"); hex16(in->x[i]);
    printf("\n        the CPU "); hex16(cpu->yh[i]); printf("|"); hex16(cpu->x[i]);
    printf("\n        %s ", lname); hex16(l->yh[i]); printf("|"); hex16(l->x[i]); printf("\n");
  }
}

static int one_show(const char *name, long v) {
  unsigned k = 0;
  while (k < COUNT && strcmp(seqs[k].name, name)) k++;
  if (k == COUNT) { fprintf(stderr, "seq: no function %s\n", name); return 2; }
  const struct Seq *f = &seqs[k]; reseed(k + k0);
  Run io; for (long i = 0; i <= v; i++) io = state(k);
  Run cpu = by_cpu(f, &io), l = by_lifted(f, &io);
  uint64_t d = differs(f, &l, &cpu);
  printf("%s (state %ld): the lifted C %s the CPU\n", f->name, v, d ? "DIFFERS from" : "agrees with");
  show(f, &io, &cpu, &l, "the lifted C", d ? d : 0);
  return 0;
}

int main(int argc, char **argv) {
  signal(SIGFPE, on_fpe); signal(SIGALRM, on_alarm);
  if (getenv("PROOFS_SEQ_K")) k0 = (unsigned)atoi(getenv("PROOFS_SEQ_K"));
  if ((argc == 4 || argc == 5) && !strcmp(argv[1], "show")) { if (argc == 5) seed0 ^= strtoull(argv[4], 0, 0); return one_show(argv[2], atol(argv[3])); }
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) {
    fprintf(stderr, "usage: seq random <states> [seed [results]] | seq runs <states> [seed] | seq show <function> <state> [seed]\n");
    return 2;
  }
  long n = atol(argv[2]); if (argc > 3) seed0 ^= strtoull(argv[3], 0, 0);
  if (argc > 4 && !(wasm_results = fopen(argv[4], "rb"))) { perror(argv[4]); return 2; }
  if (!strcmp(argv[1], "runs")) {
    setvbuf(stdout, 0, _IOFBF, 1 << 20);
    for (unsigned k = 0; k < COUNT; k++) { reseed(k + k0); for (long v = 0; v < n; v++) { Run io = state(k); fwrite(&io, sizeof io, 1, stdout); } }
    return fflush(stdout) ? 2 : 0;
  }
  unsigned bad = 0, nans = 0, wasm_only = 0, faults = 0; unsigned long long runs = 0, lines = 0;
  const char *lname = wasm_results ? "as wasm" : "the lifted C";
  for (unsigned k = 0; k < COUNT; k++) {
    const struct Seq *f = &seqs[k]; int skipped = 0, first = 1, nan_first = 1;
    reseed(k + k0); lines += f->lines;
    for (long v = 0; v < n; v++) {
      Run io = state(k), cpu = by_cpu(f, &io), l = wasm_results ? by_wasm(k) : by_lifted(f, &io);
      runs++;
      if (cpu.stopped) { if (!faults++) printf("FAULT %s: the CPU faults at state %ld (seq.py should keep it from that)\n", f->name, v); continue; }
      if (l.stopped == 4) { skipped = 1; continue; }
      uint64_t d = differs(f, &l, &cpu), dn = 0;
      for (int i = 0; i < 16; i++) if (d >> (32 + i) & 1 && nan_only(&l, &cpu, i)) dn |= 1ull << (32 + i);
      if (dn && d == dn && first && nan_first) {
        nan_first = 0; nans++;
        printf("NAN %s: %s and the CPU differ in NaNs' bits only, at state %ld\n", f->name, lname, v);
        show(f, &io, &cpu, &l, lname, d);
      }
      if (d != dn && first) {
        first = 0; bad++; nans -= !nan_first;
        printf("SEQ %s: %s and the CPU differ, at state %ld\n", f->name, lname, v);
        show(f, &io, &cpu, &l, lname, d);
      }
      if (l.stopped == 5) break;   // (the function's other states would each take their second too)
    }
    wasm_only += skipped;
  }
  printf("seq: %u functions (%llu instructions), %llu runs; %s differs from the CPU in %u functions", (unsigned)COUNT, lines, runs, lname, bad);
  if (nans) printf(" (and in NaNs' bits only in %u)", nans);
  if (wasm_only) printf("; %u functions reach wasm SIMD, run as wasm only", wasm_only);
  printf("\n");
  return faults ? 2 : bad ? 1 : 0;
}
