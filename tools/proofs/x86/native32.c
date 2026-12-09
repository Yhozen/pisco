// SPDX-License-Identifier: GPL-2.0-or-later
// The test functions of gen32.py run three ways on this machine: their bytes on the CPU in 32-bit mode (call32.s),
// the specification (x86spec32.h), and the C the lifter wrote for them as a 32-bit program, compiled for this machine
// with the real rt/cpu.h. Built twice by native32.sh: once on the C of the PE32 (a Windows program), once with
// -DGUEST_DOS on the C of the LE (a DOS program: its divide error is the runtime's dos_divide_error, its `ret` reads
// the return address). A run is EAX..EDI and the memory window of run32.h, at the same address on all three sides:
// filled before each run, compared after it, and put back.
//
//   native32 random <vectors per form> [seed]            as native.c
//   native32 runs <vectors per form> [seed]              the runs random makes, as wasm32.c reads them (run32.h's
//                                                        records, to stdout)
//   native32 random <n> <seed> <results>                 random, with wasm32.c's results for those runs (a file or
//                                                        a pipe) in place of the lifted C built for this machine
//   native32 case <form> <eax> ... <edi>                 one form from these registers (hex; ESP is the harness's)
// Exit status 1 when the specification and the CPU differ somewhere, 3 when this machine runs no 32-bit code.
//
// A LIFTED line names the form and the kind of difference: `stop` when one side stops and the other does not,
// `memory` when only the window differs, else `result`.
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
#include "run32.h"
#define COUNT (sizeof forms / sizeof *forms)

extern uint32_t run32_regs[8], run32_fn;
void run32(void);
void run32_segments(void);
static sigjmp_buf stop;
static void on_signal(int sig) { siglongjmp(stop, sig == SIGFPE ? 1 : 4); }
void rt_trap(u64 addr) { (void)addr; siglongjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; siglongjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
static int dos_resume;
#ifdef GUEST_DOS
// what the lifted C of a DOS program calls here: a divide error stops it as rt_trap does (the runtime's sends it to
// the program's handler), or, with dos_resume, comes back as a handler that resumes after the instruction does
// (Daggerfall's): then the lifted C must go on with the registers and flags as they were before the division. A
// `ret` reads its address and sees whether an `int n; ret` is there (PROBE: no).
void dos_divide_error(Cpu *c, u32 ip, u32 next) { (void)c; (void)ip; (void)next; if (!dos_resume) siglongjmp(stop, 2); }
void dos_ret_int(Cpu *c, u32 stub) { (void)c; (void)stub; siglongjmp(stop, 3); }
void dos_note_copy(u32 dst, u32 src, u32 bytes) { (void)dst; (void)src; (void)bytes; }   // (rep movs: no code is copied here)
u32 dos_rt, dos_code_delta, dos_blob_delta;
int dos_budget;
void dos_poll(Cpu *c) { (void)c; }
#endif

static const char *const reg_names[8] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
static uint8_t *const win = (uint8_t *)(uintptr_t)WIN_AT;   // mapped in main
static uint8_t before[WIN_SIZE];                             // what every run of the form starts from
static uint64_t seed0 = 0x9e3779b97f4a7c15ull, seed;
static void reseed(unsigned k) { seed = seed0 ^ (0x632be59bd9b4e019ull * (k + 1)); }   // (each form's states its own)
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
// a form's registers: random, but those its `set` names (gen32.py SET): p an address in the data, a one that is a
// multiple of 4, h one plus 2 GiB (a displacement of 2 GiB wraps it back), q 1 GiB plus a small index (times 4 it wraps),
// i a small index, n a count (0 one time in eight), b a bit offset (often past the operand, up or down), o ESI plus a
// few bytes (an overlapping copy), z what a scan looks for (0, 0x5a5a5a5a or random), k a count up to 16, e what is
// at ESI half the time
static void state(const struct Form *f, uint32_t in[8]) {
  for (int i = 0; i < 8; i++) in[i] = value();
  for (int i = 0; i < 8; i++) {
    uint32_t p = DATA_LO + (uint32_t)(rnd() % DATA_SPAN);
    switch (f->set[i]) {
    case 'p': in[i] = p; break;
    case 'a': in[i] = p & ~3u; break;
    case 'h': in[i] = p + 0x80000000u; break;
    case 'q': in[i] = 0x40000000u + (uint32_t)(rnd() % 32); break;
    case 'i': in[i] = (uint32_t)(rnd() % 32); break;
    case 'n': in[i] = rnd() % 8 == 0 ? 0 : (uint32_t)(rnd() % 41); break;
    case 'b': in[i] = rnd() % 2 ? (uint32_t)(rnd() % 64) : (uint32_t)((int32_t)(rnd() % 1201) - 600); break;
    case 'o': in[i] = in[6] + (uint32_t)(rnd() % 17) - 8; break;
    case 'z': { uint64_t k = rnd() % 3; in[i] = k == 0 ? 0 : k == 1 ? 0x5a5a5a5au : value(); break; }
    case 'k': in[i] = (in[i] & ~0xffu) | (uint32_t)(rnd() % 17); break;
    }
  }
  for (int i = 0; i < 8; i++) if (f->set[i] == 'e' && rnd() % 2) memcpy(&in[i], &before[in[6] - WIN_AT], 4);
  in[4] = ESP_IN;
}

// stopped: 1 #DE on the CPU, 2 rt_trap, 3 another stop, 4 another signal, 5 a trap as wasm; same: no byte of the
// window changed (m not kept), else m is the window as the run left it
typedef struct { uint64_t r[8]; int stopped, same; uint8_t m[WIN_SIZE]; } Out;
static const uint8_t *mem_of(const Out *o) { return o->same ? before : o->m; }
// after a run: the window as it was left, put back as it was
static void keep(Out *o) {
  o->same = win_same(win, before);
  if (!o->same) { memcpy(o->m, win, WIN_SIZE); memcpy(win, before, WIN_SIZE); }
}
static void by_cpu(const struct Form *f, const uint32_t in[8], Out *o) {
  for (int i = 0; i < 8; i++) run32_regs[i] = in[i];
  run32_regs[4] = ESP_IN; run32_fn = f->at;
  o->stopped = sigsetjmp(stop, 1);
  if (!o->stopped) run32(); else run32_segments();
  for (int i = 0; i < 8; i++) o->r[i] = run32_regs[i];
  memcpy(win + (ESP_IN - WIN_AT), before + (ESP_IN - WIN_AT), 4);   // (run32's own return address)
  keep(o);
}
static void by_lifted(const struct Form *f, const uint32_t in[8], Out *o) {
  static Cpu c; memset(&c, 0, sizeof c);   // (static: what the lifted C wrote before a stop is kept)
  for (int i = 0; i < 8; i++) c.r[i] = in[i];
  c.r[4] = ESP_IN;
  o->stopped = sigsetjmp(stop, 1);
  if (!o->stopped) f->lifted(&c);
  for (int i = 0; i < 8; i++) o->r[i] = c.r[i];
  keep(o);
}
// the lifted C's run as wasm32.c's build made it (native32 random ... <results>)
static FILE *wasm_results;
static Run32 wasm_io;
static void by_wasm(unsigned k, int resume, Out *o) {
  if (fread(&wasm_io, sizeof wasm_io, 1, wasm_results) != 1) { fprintf(stderr, "native32: wasm32.c's results end early\n"); exit(2); }
  if (wasm_io.form != k || wasm_io.resume != (uint32_t)resume) { fprintf(stderr, "native32: wasm32.c's results are for other runs\n"); exit(2); }
  for (int i = 0; i < 8; i++) o->r[i] = wasm_io.r[i];
  o->stopped = (int)wasm_io.stopped;
}
// wasm32.c's window against one: 2 when they differ
static int wasm_differs_m(const uint8_t *m) {
  uint32_t none[1], nd = win_diff(m, before, none, 0);
  return wasm_io.nd != nd || (nd && wasm_io.hash != win_hash(m)) ? 2 : 0;
}
static int wasm_differs(const Out *cpu) { return cpu->same ? (wasm_io.nd ? 2 : 0) : wasm_differs_m(cpu->m); }
static uint8_t spec_m[WIN_SIZE];
static X86 by_spec(const struct Form *f, const uint32_t in[8]) {
  X86 s; memset(&s, 0, sizeof s); for (int i = 0; i < 8; i++) s.r[i] = in[i];
  s.r[4] = ESP_IN; memcpy(spec_m, before, WIN_SIZE); x32_m = spec_m; x32_m_at = WIN_AT; x32_m_size = WIN_SIZE; x32_m_out = 0;
  f->spec(&s); return s;
}
// what differs between a run and the specification, outside the bits the manual leaves undefined: a bit per
// register, bit 16 for a fault on one side only, bit 17 the memory
static unsigned differs(const Out *o, const X86 *s) {
  if ((o->stopped != 0) != (s->fault != 0)) return 1u << 16;
  if (s->fault) return 0;
  unsigned d = 0; for (int i = 0; i < 8; i++) if ((o->r[i] ^ s->r[i]) & ~s->any[i]) d |= 1u << i;
  if (memcmp(mem_of(o), spec_m, WIN_SIZE)) d |= 1u << 17;
  return d;
}
// the lifted C against the CPU: 0 the same, 1 the registers, 2 the memory alone, 3 a stop on one side only (or a stop
// that is not #DE)
static int lifted_differs(const Out *l, const Out *cpu, const X86 *s, int as_wasm) {
  if ((l->stopped != 0) != (cpu->stopped != 0) || l->stopped > 2) return 3;
  if (cpu->stopped) return 0;
  for (int i = 0; i < 8; i++) if ((l->r[i] ^ cpu->r[i]) & ~s->any[i]) return 1;
  if (as_wasm) return wasm_differs(cpu);
  if (l->same && cpu->same) return 0;
  return memcmp(mem_of(l), mem_of(cpu), WIN_SIZE) ? 2 : 0;
}
static const char *stop_name(int s) { return s == 1 ? "raises #DE" : s == 2 ? "stops (#DE)" : s == 3 ? "stops (another stop)" : s == 4 ? "faults (a signal not #DE)" : s == 5 ? "traps (wasm)" : "goes on"; }
static const struct Form *form_named(const char *name) { for (unsigned i = 0; i < COUNT; i++) if (!strcmp(forms[i].name, name)) return &forms[i]; return 0; }
static void start_form(const struct Form *f) { win_at(before, f->at); win_at(win, f->at); }

static int one_case(const char *name, char **hex) {
  const struct Form *f = form_named(name);
  if (!f) { fprintf(stderr, "native32: no form %s\n", name); return 2; }
  start_form(f);
  uint32_t in[8]; for (int i = 0; i < 8; i++) in[i] = (uint32_t)strtoull(hex[i], 0, 16);
  static Out cpu, lifted; X86 s = by_spec(f, in); by_cpu(f, in, &cpu); by_lifted(f, in, &lifted);
  printf("%s: %s\n  from", f->name, f->text);
  for (int i = 0; i < 8; i++) if (i != 4) printf(" %s=%x", reg_names[i], in[i]);
  printf("\n  the CPU %s, the manual %s, the lifted C %s\n", stop_name(cpu.stopped), s.fault ? "says #DE" : "says no fault", stop_name(lifted.stopped));
  for (int i = 0; i < 8; i++) {
    uint64_t care = ~s.any[i];
    printf("  %-3s  the CPU %08llx  the manual %08llx  the lifted C %08llx%s\n", reg_names[i], (unsigned long long)cpu.r[i], (unsigned long long)s.r[i],
      (unsigned long long)lifted.r[i], ((cpu.r[i] ^ s.r[i]) & care) || ((lifted.r[i] ^ s.r[i]) & care) ? "  <" : "");
  }
  printf("  (EAX: AH the flags SF ZF - AF - PF - CF, AL OF; EBP: EAX after the instruction, or the branch taken)\n");
  unsigned shown = 0;
  const uint8_t *cm = mem_of(&cpu), *lm = mem_of(&lifted);
  for (uint32_t k = 0; k < WIN_SIZE; k++) {
    if (cm[k] == before[k] && spec_m[k] == before[k] && lm[k] == before[k]) continue;
    if (shown++ == 24) { printf("  ... (more bytes written)\n"); break; }
    printf("  [%08x]  was %02x  the CPU %02x  the manual %02x  the lifted C %02x%s\n", WIN_AT + k, before[k], cm[k], spec_m[k], lm[k],
      cm[k] != spec_m[k] || lm[k] != spec_m[k] ? "  <" : "");
  }
  if (!shown) printf("  (no byte of memory written)\n");
  if (x32_m_out) printf("  the manual reached outside the window: the form's registers are not an address in it\n");
  unsigned a = differs(&cpu, &s), b = differs(&lifted, &s);
  printf("  the CPU %s the manual; the lifted C %s the manual\n", a ? "DIFFERS from" : "agrees with", b ? "DIFFERS from" : "agrees with");
  return 0;
}

int main(int argc, char **argv) {
  static char alt[1 << 16];
  stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt}; sigaltstack(&ss, 0);
  struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_signal; sa.sa_flags = SA_ONSTACK | SA_NODEFER;
  sigaction(SIGFPE, &sa, 0); sigaction(SIGSEGV, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGBUS, &sa, 0);
  // the code where both programs have it, and the memory window where every side has it
  FILE *bin = fopen(TEXT_BIN, "rb");
  if (!bin) { fprintf(stderr, "native32: no %s\n", TEXT_BIN); return 2; }
  uint8_t *at = mmap((void *)(uintptr_t)TEXT_AT, 1 << 20, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (at != (uint8_t *)(uintptr_t)TEXT_AT) { fprintf(stderr, "native32: cannot map the code at 0x%x\n", TEXT_AT); return 2; }
  size_t got = fread(at, 1, 1 << 20, bin); fclose(bin);
  if (!got || got == 1 << 20) { fprintf(stderr, "native32: %s is empty or too long\n", TEXT_BIN); return 2; }
  if (mmap(win, WIN_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != win) {
    fprintf(stderr, "native32: cannot map the memory window at 0x%x\n", WIN_AT); return 2;
  }
  win_fill(before); memcpy(win, before, WIN_SIZE);
  // can this kernel run 32-bit code at all (IA32 emulation)? the first form, once
  { uint32_t in[8] = {0}; static Out o; start_form(&forms[0]); by_cpu(&forms[0], in, &o);
    if (o.stopped == 4) { printf("native32: this kernel runs no 32-bit code (IA32 emulation is off)\n"); return 3; } }
  if (argc == 11 && !strcmp(argv[1], "case")) return one_case(argv[2], argv + 3);
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) {
    fprintf(stderr, "usage: native32 random <vectors per form> [seed [results]] | native32 runs <vectors per form> [seed] | native32 case <form> <8 registers, hex>\n");
    return 2;
  }
  long n = atol(argv[2]); if (argc > 3) seed0 ^= strtoull(argv[3], 0, 0);
  if (argc > 4 && !(wasm_results = fopen(argv[4], "rb"))) { perror(argv[4]); return 2; }
  if (!strcmp(argv[1], "runs")) {
    // (a DOS program's divide error twice, as random runs it: the second resuming)
    setvbuf(stdout, 0, _IOFBF, 1 << 20);
    for (unsigned k = 0; k < COUNT; k++) {
      start_form(&forms[k]); reseed(k);
      for (long v = 0; v < n; v++) {
        Run32 io; memset(&io, 0, sizeof io); io.form = k; state(&forms[k], io.r);
        fwrite(&io, sizeof io, 1, stdout);
#ifdef GUEST_DOS
        X86 s = by_spec(&forms[k], io.r);
        if (s.fault) { io.resume = 1; fwrite(&io, sizeof io, 1, stdout); }
#endif
      }
    }
    return fflush(stdout) ? 2 : 0;
  }
  static const char *const kinds[] = {"", "result", "memory", "stop"};
  unsigned spec_bad = 0, lifted_bad = 0, outside = 0; unsigned long long vectors = 0, faults = 0;
  static Out cpu, lifted;
  for (unsigned k = 0; k < COUNT; k++) {
    const struct Form *f = &forms[k]; long spec_at = -1, lifted_at = -1; int worst = 0; uint32_t spec_in[8], lifted_in[8];
    start_form(f); reseed(k);
    for (long v = 0; v < n; v++) {
      uint32_t in[8]; state(f, in);
      X86 s = by_spec(f, in); by_cpu(f, in, &cpu);
      vectors++; faults += cpu.stopped != 0;
      if (x32_m_out) outside++;
      if ((cpu.stopped > 1 || x32_m_out || differs(&cpu, &s)) && spec_at < 0) { spec_at = v; memcpy(spec_in, in, sizeof in); }
      if (wasm_results) by_wasm(k, 0, &lifted); else by_lifted(f, in, &lifted);
      int kind = lifted_differs(&lifted, &cpu, &s, wasm_results != 0);
      if (kind > worst) { worst = kind; lifted_at = v; memcpy(lifted_in, in, sizeof in); }
#ifdef GUEST_DOS
      // the divide error's handler resumes after the instruction: the specification of a fault changes nothing, and
      // the test function's end runs from there
      if (s.fault) {
        dos_resume = 1;
        if (wasm_results) by_wasm(k, 1, &lifted); else by_lifted(f, in, &lifted);
        dos_resume = 0;
        int bad = lifted.stopped != 0 ? 3 : 0;
        for (int i = 0; i < 8; i++) if (!bad && ((lifted.r[i] ^ s.r[i]) & ~s.any[i])) bad = 1;
        if (!bad && (wasm_results ? wasm_differs_m(spec_m) : memcmp(mem_of(&lifted), spec_m, WIN_SIZE) != 0)) bad = 2;
        if (bad > worst) { worst = bad; lifted_at = v; memcpy(lifted_in, in, sizeof in); }
      }
#endif
    }
    if (spec_at >= 0) { spec_bad++; printf("SPEC %s: the specification and the CPU differ, first at vector %ld:", f->name, spec_at); for (int i = 0; i < 8; i++) printf(" %x", spec_in[i]); printf("\n"); }
    if (lifted_at >= 0) {
      lifted_bad++;
      printf("LIFTED %s %s: the lifted C%s and the CPU differ, at vector %ld:", f->name, kinds[worst], wasm_results ? " as wasm" : "", lifted_at);
      for (int i = 0; i < 8; i++) printf(" %x", lifted_in[i]);
      printf("\n");
    }
  }
  if (outside) printf("native32: the specification reached outside the memory window in %u runs: a form's registers are wrong\n", outside);
  printf("native32: %u forms, %llu vectors (%llu raise #DE", (unsigned)COUNT, vectors, faults);
#ifdef GUEST_DOS
  printf(", run again with the handler resuming after the instruction");
#endif
  printf("); the specification differs from the CPU in %u forms; the lifted C%s differs from the CPU in %u forms\n", spec_bad, wasm_results ? " as wasm" : "", lifted_bad);
  return spec_bad ? 1 : 0;
}
