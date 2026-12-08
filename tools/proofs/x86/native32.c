// SPDX-License-Identifier: GPL-2.0-or-later
// The test functions of gen32.py run three ways on this machine: their bytes on the CPU in 32-bit mode (call32.s),
// the specification (x86spec32.h), and the C the lifter wrote for them as a 32-bit program, compiled for this machine
// with the real rt/cpu.h. Built twice by native32.sh: once on the C of the PE32 (a Windows program), once with
// -DGUEST_DOS on the C of the LE (a DOS program: its divide error is the runtime's dos_divide_error, its `ret` reads
// the return address).
//
//   native32 random <vectors per form> [seed]   as native.c
//   native32 case <form> <eax> ... <edi>         one form from these registers (hex; ESP is the harness's)
// Exit status 1 when the specification and the CPU differ somewhere, 3 when this machine runs no 32-bit code.
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000   // (Linux 4.17; an older C library does not name it)
#endif
#include "cpu.h"
#include LIFTED
#include "x86spec32.h"
#define FORM_TABLE 1
#include GLUE

extern uint32_t run32_regs[8], run32_fn;
void run32(void);
void run32_segments(void);
static sigjmp_buf stop;
static void on_signal(int sig) { siglongjmp(stop, sig == SIGFPE ? 1 : 4); }
void rt_trap(u64 addr) { (void)addr; siglongjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; siglongjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
#ifdef GUEST_DOS
// what the lifted C of a DOS program calls here: a divide error stops it as rt_trap does (the runtime's sends it to
// the program's handler), or, with dos_resume, comes back as a handler that resumes after the instruction does
// (Daggerfall's): then the lifted C must go on with the registers and flags as they were before the division. A
// `ret` reads its address and sees whether an `int n; ret` is there.
static int dos_resume;
void dos_divide_error(Cpu *c, u32 ip, u32 next) { (void)c; (void)ip; (void)next; if (!dos_resume) siglongjmp(stop, 2); }
void dos_ret_int(Cpu *c, u32 stub) { (void)c; (void)stub; siglongjmp(stop, 3); }
u32 dos_rt, dos_code_delta, dos_blob_delta;
int dos_budget;
void dos_poll(Cpu *c) { (void)c; }
#endif

static const char *const reg_names[8] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
// the stack of a run: ESP points at the return address (below 4 GiB, so that 32-bit code and the lifted C's M32
// reach it); what is there for the lifted C is the address of a byte that is not `int` (dos_ret reads it)
static uint32_t stack[1024];
static const uint8_t zero_byte;
#define ESP_IN ((uint32_t)(uintptr_t)&stack[512])
static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint32_t value(void) {
  static const uint32_t edge[] = {0, 1, 2, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff, 0xfffffffe, 0xffff8000, 0xffffff80};
  uint64_t k = rnd() % 10;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 5) return rnd() & 0xff;                       // small: shift counts, divisors
  if (k < 6) return (uint32_t)(int32_t)(int8_t)rnd();   // a byte sign-extended
  if (k < 7) return (uint32_t)(int32_t)(int16_t)rnd();  // a half sign-extended
  return (uint32_t)rnd();
}
typedef struct { uint64_t r[8]; int stopped; } Out;   // stopped: 1 #DE on the CPU, 2 rt_trap, 3 another stop, 4 another signal
static Out by_cpu(const struct Form *f, const uint32_t in[8]) {
  Out o; for (int i = 0; i < 8; i++) run32_regs[i] = in[i];
  run32_regs[4] = ESP_IN; run32_fn = f->at;
  o.stopped = sigsetjmp(stop, 1);
  if (!o.stopped) run32(); else run32_segments();
  for (int i = 0; i < 8; i++) o.r[i] = run32_regs[i];
  return o;
}
static Out by_lifted(const struct Form *f, const uint32_t in[8]) {
  Out o; static Cpu c; memset(&c, 0, sizeof c);
  for (int i = 0; i < 8; i++) c.r[i] = in[i];
  c.r[4] = ESP_IN; stack[512] = (uint32_t)(uintptr_t)&zero_byte;
  o.stopped = sigsetjmp(stop, 1);
  if (!o.stopped) f->lifted(&c);
  memcpy(o.r, c.r, sizeof o.r); return o;
}
static X86 by_spec(const struct Form *f, const uint32_t in[8]) {
  X86 s; memset(&s, 0, sizeof s); for (int i = 0; i < 8; i++) s.r[i] = in[i];
  s.r[4] = ESP_IN; f->spec(&s); return s;
}
// what differs between a run and the specification, outside the bits the manual leaves undefined: a bit per
// register, bit 16 for a fault on one side only
static unsigned differs(const Out *o, const X86 *s) {
  if ((o->stopped != 0) != (s->fault != 0)) return 1u << 16;
  if (s->fault) return 0;
  unsigned d = 0; for (int i = 0; i < 8; i++) if ((o->r[i] ^ s->r[i]) & ~s->any[i]) d |= 1u << i;
  return d;
}
static const char *stop_name(int s) { return s == 1 ? "raises #DE" : s == 2 ? "stops (#DE)" : s == 3 ? "stops (another stop)" : s == 4 ? "faults (a signal not #DE)" : "goes on"; }

static int one_case(const char *name, char **hex) {
  const struct Form *f = 0; for (unsigned i = 0; i < sizeof forms / sizeof *forms; i++) if (!strcmp(forms[i].name, name)) f = &forms[i];
  if (!f) { fprintf(stderr, "native32: no form %s\n", name); return 2; }
  uint32_t in[8]; for (int i = 0; i < 8; i++) in[i] = (uint32_t)strtoull(hex[i], 0, 16);
  X86 s = by_spec(f, in); Out cpu = by_cpu(f, in), lifted = by_lifted(f, in);
  printf("%s: %s\n  from", f->name, f->text);
  for (int i = 0; i < 8; i++) if (i != 4) printf(" %s=%x", reg_names[i], in[i]);
  printf("\n  the CPU %s, the manual %s, the lifted C %s\n", stop_name(cpu.stopped), s.fault ? "says #DE" : "says no fault", stop_name(lifted.stopped));
  for (int i = 0; i < 8; i++) {
    uint64_t care = ~s.any[i];
    printf("  %-3s  the CPU %08llx  the manual %08llx  the lifted C %08llx%s\n", reg_names[i], (unsigned long long)cpu.r[i], (unsigned long long)s.r[i],
      (unsigned long long)lifted.r[i], ((cpu.r[i] ^ s.r[i]) & care) || ((lifted.r[i] ^ s.r[i]) & care) ? "  <" : "");
  }
  printf("  (EAX: AH the flags SF ZF - AF - PF - CF, AL OF; EBP: EAX after the instruction, or the branch taken)\n");
  unsigned a = differs(&cpu, &s), b = differs(&lifted, &s);
  printf("  the CPU %s the manual; the lifted C %s the manual\n", a ? "DIFFERS from" : "agrees with", b ? "DIFFERS from" : "agrees with");
  return 0;
}

int main(int argc, char **argv) {
  static char alt[1 << 16];
  stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt}; sigaltstack(&ss, 0);
  struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_signal; sa.sa_flags = SA_ONSTACK | SA_NODEFER;
  sigaction(SIGFPE, &sa, 0); sigaction(SIGSEGV, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGBUS, &sa, 0);
  // the code where both programs have it
  FILE *bin = fopen(TEXT_BIN, "rb");
  if (!bin) { fprintf(stderr, "native32: no %s\n", TEXT_BIN); return 2; }
  uint8_t *at = mmap((void *)(uintptr_t)TEXT_AT, 1 << 20, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (at != (uint8_t *)(uintptr_t)TEXT_AT) { fprintf(stderr, "native32: cannot map the code at 0x%x\n", TEXT_AT); return 2; }
  size_t got = fread(at, 1, 1 << 20, bin); fclose(bin);
  if (!got || got == 1 << 20) { fprintf(stderr, "native32: %s is empty or too long\n", TEXT_BIN); return 2; }
  // can this kernel run 32-bit code at all (IA32 emulation)? the first form, once
  { uint32_t in[8] = {0}; Out o = by_cpu(&forms[0], in);
    if (o.stopped == 4) { printf("native32: this kernel runs no 32-bit code (IA32 emulation is off)\n"); return 3; } }
  if (argc == 11 && !strcmp(argv[1], "case")) return one_case(argv[2], argv + 3);
  if (argc < 3 || strcmp(argv[1], "random")) { fprintf(stderr, "usage: native32 random <vectors per form> [seed] | native32 case <form> <8 registers, hex>\n"); return 2; }
  long n = atol(argv[2]); if (argc > 3) seed ^= strtoull(argv[3], 0, 0);
  unsigned count = sizeof forms / sizeof *forms, spec_bad = 0, lifted_bad = 0; unsigned long long vectors = 0, faults = 0;
  for (unsigned k = 0; k < count; k++) {
    const struct Form *f = &forms[k]; long spec_at = -1, lifted_at = -1; uint32_t spec_in[8], lifted_in[8];
    for (long v = 0; v < n; v++) {
      uint32_t in[8]; for (int i = 0; i < 8; i++) in[i] = value();
      X86 s = by_spec(f, in); Out cpu = by_cpu(f, in);
      vectors++; faults += cpu.stopped != 0;
      if ((cpu.stopped > 1 || differs(&cpu, &s)) && spec_at < 0) { spec_at = v; memcpy(spec_in, in, sizeof in); }
      Out lifted = by_lifted(f, in);
      int bad = (lifted.stopped != 0) != (cpu.stopped != 0) || lifted.stopped > 2;
      if (!bad && !cpu.stopped) for (int i = 0; i < 8; i++) if ((lifted.r[i] ^ cpu.r[i]) & ~s.any[i]) bad = 1;
      if (bad && lifted_at < 0) { lifted_at = v; memcpy(lifted_in, in, sizeof in); }
#ifdef GUEST_DOS
      // the divide error's handler resumes after the instruction: the specification of a fault changes nothing, and
      // the test function's end runs from there
      if (s.fault) {
        dos_resume = 1; Out back = by_lifted(f, in); dos_resume = 0;
        bad = back.stopped != 0;
        for (int i = 0; i < 8; i++) if ((back.r[i] ^ s.r[i]) & ~s.any[i]) bad = 1;
        if (bad && lifted_at < 0) { lifted_at = v; memcpy(lifted_in, in, sizeof in); }
      }
#endif
    }
    if (spec_at >= 0) { spec_bad++; printf("SPEC %s: the specification and the CPU differ, first at vector %ld:", f->name, spec_at); for (int i = 0; i < 8; i++) printf(" %x", spec_in[i]); printf("\n"); }
    if (lifted_at >= 0) { lifted_bad++; printf("LIFTED %s: the lifted C and the CPU differ, first at vector %ld:", f->name, lifted_at); for (int i = 0; i < 8; i++) printf(" %x", lifted_in[i]); printf("\n"); }
  }
  printf("native32: %u forms, %llu vectors (%llu raise #DE", count, vectors, faults);
#ifdef GUEST_DOS
  printf(", run again with the handler resuming after the instruction");
#endif
  printf("); the specification differs from the CPU in %u forms; the lifted C differs from the CPU in %u forms\n", spec_bad, lifted_bad);
  return spec_bad ? 1 : 0;
}
