// SPDX-License-Identifier: GPL-2.0-or-later
// seq32.py's functions run on this machine's CPU in 32-bit mode (call32.s) and as the C the lifter wrote for them as
// a 32-bit program (a PE32, or with -DGUEST_DOS an LE), built for this machine with the real rt/cpu.h, from random
// states; or the lifted C's runs as wasm (seq32w.c) read back. seq.c's process, with native32.c's harness: a state is
// EAX..EDI, the x87 (control and status words, TOP, the registers that hold a value) and seq32.h's window, whose x87
// tables are new for each state.
//
//   seq32 random <states per function> [seed [results]]   each function from random states: the lifted C against
//                                                         the CPU (with results: seq32w.c's runs in place of the
//                                                         build for this machine)
//   seq32 runs <states per function> [seed]               the runs random makes, as seq32w.c reads them
//   seq32 show <function> <state> [seed]                  one of random's states again: what differs, each side
// Exit status 1 when the lifted C differs from the CPU in some function; 2 when a run is not what seq32.py promises:
// the CPU faults or runs on, or its run leaves the model (an exception flag but PE, a register that is not a double
// in range, the x87 stack's depth not the analysis's).
//
// Compared: EAX..EDI (ESP after the return); the flags as the function's end leaves them in AH (lahf) and AL (seto),
// but those seq32.py's analysis finds undefined there (the table's ah and of); the whole window, byte for byte; the
// x87's control word; its status word but the bits the analysis leaves undefined (sw: the exception flags, C1 but
// after fxam, C0 C2 C3 but after a compare); each register that holds a value, its 80 bits (seq32.py keeps every
// value a double in range, so the lifted C's double is the CPU's value or differs).
#include <setjmp.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <sys/time.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
#include "cpu.h"
#include LIFTED
#define FORM_TABLE 1
#define FORM_LIFTED 1
#include GLUE
#include "seq32.h"
#define COUNT (sizeof seqs / sizeof *seqs)

extern uint32_t run32_regs[8], run32_fn;
extern uint8_t run32_fx[512];
void run32(void);
void run32_segments(void);
static sigjmp_buf stop;
// 1 #DE, 4 another signal, 5 a run not ended in a second (a loop whose condition is wrong)
static void on_signal(int sig) { siglongjmp(stop, sig == SIGFPE ? 1 : sig == SIGALRM ? 5 : 4); }
static void timer(int on) { struct itimerval t; memset(&t, 0, sizeof t); t.it_value.tv_sec = on; setitimer(ITIMER_REAL, &t, 0); }
void rt_trap(u64 addr) { (void)addr; siglongjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; siglongjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_again(Cpu *c, void (*fn)(Cpu *)) { fn(c); }   // (rt/core.c's)
#ifdef GUEST_DOS
// (native32.c's: no divide error here; a `ret` reads its address, PROBE: no `int n; ret` there)
void dos_divide_error(Cpu *c, u32 ip, u32 next) { (void)c; (void)ip; (void)next; siglongjmp(stop, 2); }
void dos_ret_int(Cpu *c, u32 stub) { (void)c; (void)stub; siglongjmp(stop, 3); }
void dos_note_copy(u32 dst, u32 src, u32 bytes) { (void)dst; (void)src; (void)bytes; }
u32 dos_rt, dos_code_delta, dos_blob_delta;
int dos_budget;
void dos_poll(Cpu *c) { (void)c; }
#endif

static const char *const reg_names[8] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
static uint8_t *const win = (uint8_t *)(uintptr_t)WIN_AT;
static uint8_t before[WIN_SIZE];
static uint8_t fx_tmpl[512] __attribute__((aligned(16)));
static uint64_t seed0 = 0x9e3779b97f4a7c15ull, seed;
static unsigned k0;   // PROOFS_SEQ_K: the index the first function's states are made from (seq32.sh min)
static void reseed(unsigned k) { seed = seed0 ^ (0x632be59bd9b4e019ull * (k + 1)); }
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint32_t value(void) {
  static const uint32_t edge[] = {0, 1, 2, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff, 0xfffffffe, 0xffff8000, 0xffffff80};
  uint64_t k = rnd() % 10;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 5) return rnd() & 0xff;
  if (k < 6) return (uint32_t)(int32_t)(int8_t)rnd();
  if (k < 7) return (uint32_t)(int32_t)(int16_t)rnd();
  return (uint32_t)rnd();
}
// ---- the x87's values, as seq32.py's DATA bounds them ----
// a float, |v| in [2^-6, 2^6): a third of them of 6 bits or fewer (so that exact results come up), the others random
static float rnd_float(void) {
  float v;
  if (rnd() % 3 == 0) v = (float)(1 + rnd() % 63) / (float)(1u << (rnd() % 7));
  else { uint32_t b = (uint32_t)(121 + rnd() % 12) << 23 | (uint32_t)(rnd() & 0x7fffff); memcpy(&v, &b, 4); }
  return rnd() % 2 ? -v : v;
}
// a double of 53 bits, |v| in [2^-6, 2^6)
static double rnd_d53(void) {
  uint64_t b = (uint64_t)(1017 + rnd() % 12) << 52 | (rnd() & 0xfffffffffffffull) | (rnd() % 2) << 63;
  double v; memcpy(&v, &b, 8); return v;
}
// an integer, not 0, |v| up to 2^bits
static int32_t rnd_int(int bits) {
  int32_t v = rnd() % 4 == 0 ? (int32_t)(1 + rnd() % 100) : (int32_t)(1 + rnd() % (1u << bits));
  return rnd() % 2 ? -v : v;
}
static void put80(uint8_t b[10], double d) { long double v = d; memcpy(b, &v, 10); }
static long double get80(const uint8_t b[10]) { long double v = 0; memcpy(&v, b, 10); return v; }
// a state: the registers as native32.c's value() makes them; the x87: the function's control word, TOP and C0 C2 C3
// random, ST(0) .. ST(depth-1) floats (doubles at 53 bits), the others empty; the tables (seq32.py DATA)
static void state(const struct Seq *f, unsigned k, Seq32 *io) {
  memset(io, 0, sizeof *io); io->fn = k;
  for (int i = 0; i < 8; i++) io->r[i] = value();
  io->r[4] = ESP_IN;
  io->fcw = (uint16_t)f->fcw;
  io->fsw = (uint16_t)((rnd() % 8) << 11 | (rnd() & 0x4500));
  io->valid = (uint8_t)((1u << f->depth) - 1);
  int p24 = ((f->fcw >> 8) & 3) == 0;
  for (int i = 0; i < 8; i++) put80(io->st[i], i < (int)f->depth && p24 ? (double)rnd_float() : rnd_d53());
  uint8_t *x = io->xd;
  for (int i = 0; i < 12; i++) { float v = rnd_float(); memcpy(x + 4 * i, &v, 4); }
  for (int i = 0; i < 4; i++) { float v = rnd() % 3 == 0 ? (rnd() % 2 ? -0.0f : 0.0f) : rnd_float(); memcpy(x + 0x30 + 4 * i, &v, 4); }
  for (int i = 0; i < 8; i++) { double v = rnd_float(); memcpy(x + 0x40 + 8 * i, &v, 8); }
  for (int i = 0; i < 8; i++) { double v = rnd_d53(); memcpy(x + 0x80 + 8 * i, &v, 8); }
  for (int i = 0; i < 8; i++) { int32_t v = rnd_int(20); memcpy(x + 0xc0 + 4 * i, &v, 4); }
  for (int i = 0; i < 8; i++) { int16_t v = (int16_t)rnd_int(14); memcpy(x + 0xe0 + 2 * i, &v, 2); }
  static const uint16_t cws[8] = {0x27f, 0x07f, 0xe7f, 0xc7f, 0x67f, 0x47f, 0xa7f, 0x87f};
  memcpy(x + 0xf0, cws, 16);
}
static void start_fn(const struct Seq *f) { win_at(before, f->at); win_at(win, f->at); }
static void start_run(const Seq32 *io) { memcpy(before + (XD - WIN_AT), io->xd, XD_SIZE); memcpy(win + (XD - WIN_AT), io->xd, XD_SIZE); }

// stopped: 1 #DE, 2 rt_trap, 3 another stop, 4 another signal, 5 runs on (or a trap as wasm); same: no byte of the
// window changed, else m is the window as the run left it
typedef struct { uint32_t r[8]; int stopped, same; uint8_t m[WIN_SIZE]; uint16_t fcw, fsw; uint8_t tag; uint8_t st[8][10]; } Out;
static const uint8_t *mem_of(const Out *o) { return o->same ? before : o->m; }
static void keep(Out *o) {
  o->same = win_same(win, before);
  if (!o->same) { memcpy(o->m, win, WIN_SIZE); memcpy(win, before, WIN_SIZE); }
}
static void by_cpu(const struct Seq *f, const Seq32 *io, Out *o) {
  for (int i = 0; i < 8; i++) run32_regs[i] = io->r[i];
  run32_regs[4] = ESP_IN; run32_fn = f->at;
  unsigned top = (io->fsw >> 11) & 7; uint8_t tag = 0;
  for (unsigned i = 0; i < 8; i++) if ((io->valid >> i) & 1) tag |= (uint8_t)(1u << ((top + i) & 7));
  memcpy(run32_fx, fx_tmpl, 512); memcpy(run32_fx, &io->fcw, 2); memcpy(run32_fx + 2, &io->fsw, 2); run32_fx[4] = tag;
  for (int i = 0; i < 8; i++) { memset(run32_fx + 32 + 16 * i, 0, 16); memcpy(run32_fx + 32 + 16 * i, io->st[i], 10); }
  o->stopped = sigsetjmp(stop, 1);
  if (!o->stopped) { timer(2); run32(); timer(0); } else { timer(0); run32_segments(); }
  for (int i = 0; i < 8; i++) o->r[i] = run32_regs[i];
  memcpy(&o->fcw, run32_fx, 2); memcpy(&o->fsw, run32_fx + 2, 2); o->tag = run32_fx[4];
  for (int i = 0; i < 8; i++) memcpy(o->st[i], run32_fx + 32 + 16 * i, 10);
  memcpy(win + (ESP_IN - WIN_AT), before + (ESP_IN - WIN_AT), 4);   // (run32's own return address)
  keep(o);
}
static void by_lifted(unsigned k, const Seq32 *io, Out *o) {
  static Cpu c; memset(&c, 0, sizeof c);
  for (int i = 0; i < 8; i++) c.r[i] = io->r[i];
  c.r[4] = ESP_IN;
  x87_to_cpu(&c, io);
  o->stopped = sigsetjmp(stop, 1);
  if (!o->stopped) { timer(1); lifted_fns[k](&c); timer(0); } else timer(0);
  for (int i = 0; i < 8; i++) o->r[i] = (uint32_t)c.r[i];
  static Seq32 out; x87_from_cpu(&c, &out);
  o->fcw = out.fcw; o->fsw = out.fsw; o->tag = 0;
  memcpy(o->st, out.st, sizeof o->st);
  keep(o);
}
static FILE *wasm_results;
static Seq32 wasm_io;
static void by_wasm(unsigned k, Out *o) {
  if (fread(&wasm_io, sizeof wasm_io, 1, wasm_results) != 1) { fprintf(stderr, "seq32: seq32w.c's results end early\n"); exit(2); }
  if (wasm_io.fn != k) { fprintf(stderr, "seq32: seq32w.c's results are for other runs\n"); exit(2); }
  for (int i = 0; i < 8; i++) o->r[i] = wasm_io.r[i];
  o->stopped = (int)wasm_io.stopped; o->same = 1;
  o->fcw = wasm_io.fcw; o->fsw = wasm_io.fsw; o->tag = 0;
  memcpy(o->st, wasm_io.st, sizeof o->st);
}

// whether the CPU's run is within seq32.py's model: "" when it is, else why not
static const char *outside(const struct Seq *f, const Out *cpu) {
  static char why[160];
  if (cpu->fsw & 0x5f) { snprintf(why, sizeof why, "the status word %04x has an exception flag but PE", cpu->fsw); return why; }
  unsigned top = (cpu->fsw >> 11) & 7;
  for (unsigned i = 0; i < 8; i++) {
    int valid = (cpu->tag >> ((top + i) & 7)) & 1;
    if (valid != (i < f->end)) { snprintf(why, sizeof why, "ST(%u) %s on the CPU, the analysis says the depth is %u", i, valid ? "holds a value" : "is empty", f->end); return why; }
    if (!valid) continue;
    long double v = get80(cpu->st[i]), a = v < 0 ? -v : v;
    if (!(a == 0 || (a >= 0x1p-1022L && a <= 0x1p1000L)) || (long double)(double)v != v) {
      snprintf(why, sizeof why, "ST(%u) is %.21Lg, not a double within 2^-1022 to 2^1000", i, v); return why;
    }
  }
  return "";
}
#define D_STOP (1u << 8)
#define D_MEM (1u << 9)
#define D_FCW (1u << 10)
#define D_FSW (1u << 11)
#define D_ST(i) (1u << (16 + (i)))
static uint32_t care(const struct Seq *f, int i) { return i == 0 ? ~(f->ah << 8 | (f->of ? 1u : 0u)) : ~0u; }
// what differs: a bit per register, D_STOP a stop on one side only, D_MEM the window, the x87's words and registers
static unsigned differs(const struct Seq *f, const Out *l, const Out *cpu, int as_wasm) {
  if ((l->stopped != 0) != (cpu->stopped != 0) || l->stopped) return D_STOP;
  unsigned d = 0;
  for (int i = 0; i < 8; i++) if ((l->r[i] ^ cpu->r[i]) & care(f, i)) d |= 1u << i;
  if (as_wasm) {
    uint32_t none[1], nd = cpu->same ? 0 : win_diff(cpu->m, before, none, 0);
    if (wasm_io.nd != nd || (nd && wasm_io.hash != win_hash(cpu->m))) d |= D_MEM;
  } else if (!(l->same && cpu->same) && memcmp(mem_of(l), mem_of(cpu), WIN_SIZE)) d |= D_MEM;
  if (l->fcw != cpu->fcw) d |= D_FCW;
  if ((l->fsw ^ cpu->fsw) & f->sw) d |= D_FSW;
  for (unsigned i = 0; i < f->end; i++) if (memcmp(l->st[i], cpu->st[i], 10)) d |= D_ST(i);
  return d;
}
static const char *stop_name(int s) { return s == 1 ? "raises #DE" : s == 2 ? "stops (rt_trap)" : s == 3 ? "stops (another stop)" : s == 4 ? "faults" : s == 5 ? "runs on (no end in a second), or traps as wasm" : "goes on"; }
static void show(const struct Seq *f, const Seq32 *io, const Out *cpu, const Out *l, const char *lname, unsigned d, int as_wasm) {
  printf("  from");
  for (int i = 0; i < 8; i++) if (i != 4) printf(" %s=%x", reg_names[i], io->r[i]);
  printf("\n  x87 from: control word %04x, status word %04x, depth %u:", io->fcw, io->fsw, f->depth);
  for (unsigned i = 0; i < f->depth; i++) printf(" %.17Lg", get80(io->st[i]));
  printf("\n");
  if (d & D_STOP) { printf("  the CPU %s, %s %s\n", stop_name(cpu->stopped), lname, stop_name(l->stopped)); return; }
  for (int i = 0; i < 8; i++) if (d >> i & 1) {
    printf("  %-4s the CPU %08x  %s %08x", reg_names[i], cpu->r[i], lname, l->r[i]);
    if (i == 0) { unsigned x = ((cpu->r[0] ^ l->r[0]) & care(f, 0)) >> 8 & 0xff;
      if (x) printf("  (flags:%s%s%s%s%s)", x & 0x80 ? " SF" : "", x & 0x40 ? " ZF" : "", x & 0x10 ? " AF" : "", x & 4 ? " PF" : "", x & 1 ? " CF" : "");
      if ((cpu->r[0] ^ l->r[0]) & care(f, 0) & 1) printf("  (OF)"); }
    printf("\n");
  }
  if (d & D_FCW) printf("  control word  the CPU %04x  %s %04x\n", cpu->fcw, lname, l->fcw);
  if (d & D_FSW) printf("  status word   the CPU %04x  %s %04x  (compared: %04x)\n", cpu->fsw, lname, l->fsw, f->sw);
  for (unsigned i = 0; i < f->end; i++) if (d & D_ST(i)) printf("  ST(%u)  the CPU %.21Lg  %s %.21Lg\n", i, get80(cpu->st[i]), lname, get80(l->st[i]));
  if (d & D_MEM) {
    const uint8_t *cm = mem_of(cpu);
    if (as_wasm) {
      // (wasm's window comes back as its first 16 bytes written, and a hash of all)
      uint32_t cd[16], cn = cpu->same ? 0 : win_diff(cm, before, cd, 16);
      printf("  memory: the CPU writes %u bytes, %s %u; the first:", cn, lname, wasm_io.nd);
      for (unsigned k = 0; k < 16 && (k < cn || k < wasm_io.nd); k++) {
        printf("\n   ");
        if (k < cn) printf(" the CPU [%08x]=%02x", WIN_AT + (cd[k] >> 8), cd[k] & 0xff); else printf("%28s", "");
        if (k < wasm_io.nd) printf("  %s [%08x]=%02x", lname, WIN_AT + (wasm_io.diff[k] >> 8), wasm_io.diff[k] & 0xff);
      }
      printf("\n");
      return;
    }
    const uint8_t *lm = mem_of(l); unsigned shown = 0;
    for (uint32_t k = 0; k < WIN_SIZE; k++) {
      if (cm[k] == lm[k]) continue;
      if (shown++ == 16) { printf("  ... (more)\n"); break; }
      printf("  [%08x]  was %02x  the CPU %02x  %s %02x\n", WIN_AT + k, before[k], cm[k], lname, lm[k]);
    }
  }
}

static int one_show(const char *name, long v) {
  unsigned k = 0;
  while (k < COUNT && strcmp(seqs[k].name, name)) k++;
  if (k == COUNT) { fprintf(stderr, "seq32: no function %s\n", name); return 2; }
  const struct Seq *f = &seqs[k]; start_fn(f); reseed(k + k0);
  static Seq32 io; for (long i = 0; i <= v; i++) state(f, k, &io);
  start_run(&io);
  static Out cpu, l; by_cpu(f, &io, &cpu); by_lifted(k, &io, &l);
  unsigned d = differs(f, &l, &cpu, 0);
  printf("%s (state %ld): the lifted C %s the CPU%s%s\n", f->name, v, d ? "DIFFERS from" : "agrees with", *outside(f, &cpu) ? "; outside the model: " : "", outside(f, &cpu));
  show(f, &io, &cpu, &l, "the lifted C", d, 0);
  printf("  x87 at the end: status word the CPU %04x, the lifted C %04x; depth %u:\n", cpu.fsw, l.fsw, f->end);
  for (unsigned i = 0; i < f->end; i++) printf("  ST(%u)  the CPU %.21Lg  the lifted C %.21Lg\n", i, get80(cpu.st[i]), get80(l.st[i]));
  return 0;
}

int main(int argc, char **argv) {
  static char alt[1 << 16];
  stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt}; sigaltstack(&ss, 0);
  struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_signal; sa.sa_flags = SA_ONSTACK | SA_NODEFER;
  sigaction(SIGFPE, &sa, 0); sigaction(SIGSEGV, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGBUS, &sa, 0); sigaction(SIGALRM, &sa, 0);
  if (getenv("PROOFS_SEQ_K")) k0 = (unsigned)atoi(getenv("PROOFS_SEQ_K"));
  // the code where the programs have it, and the window. This kernel puts a process's heap anywhere in the 1 GiB
  // above its data: one time in a few hundred it was where the code goes (the heap at 0x200d9000), and then the
  // process runs itself again, its addresses not random (ADDR_NO_RANDOMIZE: the heap right after the data)
  FILE *bin = fopen(TEXT_BIN, "rb");
  if (!bin) { fprintf(stderr, "seq32: no %s\n", TEXT_BIN); return 2; }
  fseek(bin, 0, SEEK_END); long size = ftell(bin); rewind(bin);
  if (size <= 0 || size > 1 << 24) { fprintf(stderr, "seq32: %s is empty or too long\n", TEXT_BIN); return 2; }
  size_t span = ((size_t)size + 0xffff) & ~(size_t)0xffff;
  uint8_t *at = mmap((void *)(uintptr_t)TEXT_AT, span, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (at != (uint8_t *)(uintptr_t)TEXT_AT || mmap(win, WIN_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != win) {
    int p = personality(0xffffffff);
    if (p != -1 && !(p & ADDR_NO_RANDOMIZE) && personality((unsigned long)p | ADDR_NO_RANDOMIZE) != -1) { fclose(bin); execv("/proc/self/exe", argv); }
    fprintf(stderr, "seq32: cannot map the code at 0x%x and the window at 0x%x\n", TEXT_AT, WIN_AT); return 2;
  }
  if (fread(at, 1, (size_t)size, bin) != (size_t)size) { fprintf(stderr, "seq32: cannot read %s\n", TEXT_BIN); return 2; }
  fclose(bin);
  win_fill(before); memcpy(win, before, WIN_SIZE);
  __asm__ volatile("fxsave %0" : "=m"(fx_tmpl));
  { uint32_t mx = MXCSR_IN; memcpy(fx_tmpl + 24, &mx, 4); memset(fx_tmpl + 160, 0, 128); }
  if ((argc == 4 || argc == 5) && !strcmp(argv[1], "show")) { if (argc == 5) seed0 ^= strtoull(argv[4], 0, 0); return one_show(argv[2], atol(argv[3])); }
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) {
    fprintf(stderr, "usage: seq32 random <states> [seed [results]] | seq32 runs <states> [seed] | seq32 show <function> <state> [seed]\n");
    return 2;
  }
  long n = atol(argv[2]); if (argc > 3) seed0 ^= strtoull(argv[3], 0, 0);
  if (argc > 4 && !(wasm_results = fopen(argv[4], "rb"))) { perror(argv[4]); return 2; }
  if (!strcmp(argv[1], "runs")) {
    setvbuf(stdout, 0, _IOFBF, 1 << 20);
    for (unsigned k = 0; k < COUNT; k++) { reseed(k + k0); for (long v = 0; v < n; v++) { static Seq32 io; state(&seqs[k], k, &io); fwrite(&io, sizeof io, 1, stdout); } }
    return fflush(stdout) ? 2 : 0;
  }
  // can this kernel run 32-bit code (IA32 emulation)? the first function, once
  { static Seq32 io; static Out o; start_fn(&seqs[0]); reseed(k0); state(&seqs[0], 0, &io); start_run(&io); by_cpu(&seqs[0], &io, &o);
    if (o.stopped == 4) { printf("seq32: this kernel runs no 32-bit code (IA32 emulation is off)\n"); return 3; } }
  unsigned bad = 0, faults = 0, model = 0; unsigned long long runs = 0, lines = 0;
  const char *lname = wasm_results ? "as wasm" : "the lifted C";
  static Out cpu, l;
  for (unsigned k = 0; k < COUNT; k++) {
    const struct Seq *f = &seqs[k]; int first = 1;
    start_fn(f); reseed(k + k0); lines += f->lines;
    for (long v = 0; v < n; v++) {
      static Seq32 io; state(f, k, &io); start_run(&io);
      by_cpu(f, &io, &cpu);
      if (wasm_results) by_wasm(k, &l); else by_lifted(k, &io, &l);
      runs++;
      if (cpu.stopped) { if (!faults++) printf("FAULT %s: the CPU %s at state %ld (seq32.py should keep it from that)\n", f->name, stop_name(cpu.stopped), v); if (cpu.stopped == 5) break; continue; }   // (runs on: its other states would too)
      const char *why = outside(f, &cpu);
      if (*why) { if (!model++) printf("MODEL %s: at state %ld the CPU's run leaves seq32.py's model: %s\n", f->name, v, why); continue; }
      unsigned d = differs(f, &l, &cpu, wasm_results != 0);
      if (d && first) {
        first = 0; bad++;
        printf("SEQ %s: %s and the CPU differ, at state %ld\n", f->name, lname, v);
        show(f, &io, &cpu, &l, lname, d, wasm_results != 0);
      }
      if (l.stopped == 5) break;   // (the function's other states would each take their second too)
    }
  }
  printf("seq32: %u functions (%llu instructions), %llu runs; %s differs from the CPU in %u functions", (unsigned)COUNT, lines, runs, lname, bad);
  if (faults || model) printf("; the CPU faults in %u runs and leaves the model in %u (seq32.py's fault)", faults, model);
  printf("\n");
  return faults || model ? 2 : bad ? 1 : 0;
}
