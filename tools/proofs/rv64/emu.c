// SPDX-License-Identifier: GPL-2.0-or-later
// The forms of gen.py run three ways: their bytes in Unicorn (QEMU's RISC-V core, through its C library: this
// machine is no RISC-V one), the specification (rvspec.h), and the C the lifter wrote for them, compiled for this
// machine with the real rt/linux-rv64/rv64.h. The x86 leg's native.c, with Unicorn for the CPU.
//
//   emu random <vectors per form> [seed]   every form from random registers: the specification against Unicorn
//                                          (it must agree: the proofs are only as good as it), and the lifted C
//                                          against Unicorn (what testing alone finds)
//   emu case <form> <x1> ... <x31>         one form from the registers a proof's counterexample names (hex)
//   emu runs <vectors per form> [seed]     the runs random makes, as wasm.c reads them (to stdout)
//   emu random <n> <seed> <results>        random, with wasm.c's results for those runs in place of this machine's
//                                          build of the lifted C
//
// Compared: x1-x31, f0-f31, the next pc (or the call a jump with rd = ra makes), and the data memory. A run Unicorn
// stops (an exception: a misaligned access) is counted, not compared. Exit status 1 when the specification and
// Unicorn differ somewhere.
//
// Unicorn 2.1's RISC-V core is QEMU 5.0's, from before QEMU did NaN-boxing: it writes a single-precision result's
// low 32 bits only and reads a register's low 32 bits whatever its upper ones. So against Unicorn a single result is
// compared in its low 32 bits, and a run with an input that is not boxed is compared between the lifted C and the
// specification only (the manual is clear there: rvfspec.h). QEMU 5.0's FMIN and FMAX are the F extension's before
// version 2.2 (a signalling NaN in, the canonical NaN out); a run of them with a signalling NaN in is compared the
// same way.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unicorn/unicorn.h>
#include "rv64.h"
#include "rvspec.h"
#define RV_NOMEM -1, 0, 0, 0
#include "mem.h"                              // the data memory [0, MEM): the same bytes in Unicorn, G and wasm.c's G
#define DATA 0x40000                          // a memory form's base register points near here
#define WIN (DATA - 0x1000)                   // where a memory form may write: Unicorn's memory is compared there
#define WSIZE 0xa000

u8 G[MEM];
static u8 mem0[MEM];
static unsigned char rv_byte(uint64_t a) { return G[(u32)a]; }
int exiting; u64 rv_fcsr;
static int stopped;
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { stopped = 1; return 0; }
_Noreturn void trap(u64 pc, const char *why) { fprintf(stderr, "emu: the lifted code traps at %llx: %s\n", (unsigned long long)pc, why); exit(3); }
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

// what a run leaves: the registers, the next pc, a call, and the bytes of memory that differ from mem0
typedef struct { u64 x[32], f[32], next; int call, stopped; unsigned n; u64 at[16]; u8 b[16]; } Out;
// a run's input: the registers, fcsr's rounding mode, and whether a single-precision input is not NaN-boxed
typedef struct { u64 x[32], f[32]; unsigned frm; int unboxed, ureg; } In;   // unboxed: 1 not NaN-boxed (f[ureg]), 2 FMIN/FMAX's signalling NaN
static void note(Out *o, u64 a, u8 b) { if (o->n < 16) { o->at[o->n] = a; o->b[o->n] = b; } o->n++; }

static uc_engine *uc;
static int ureg[32];
static Out by_unicorn(unsigned k, const In *in) {
  const struct Form *f = &forms[k]; Out o; memset(&o, 0, sizeof o); u64 x[32], fr[32], fcsr = (u64)in->frm << 5;
  if (f->mb >= 0) uc_mem_write(uc, WIN, mem0 + WIN, WSIZE);
  memcpy(x, in->x, sizeof x); memcpy(fr, in->f, sizeof fr);
  for (int i = 1; i < 32; i++) uc_reg_write(uc, UC_RISCV_REG_X0 + i, &x[i]);
  if (form_fp[k]) { for (int i = 0; i < 32; i++) uc_reg_write(uc, UC_RISCV_REG_F0 + i, &fr[i]); uc_reg_write(uc, UC_RISCV_REG_FCSR, &fcsr); }
  uc_err e = form_jumps[k] ? uc_emu_start(uc, f->addr, 0, 0, form_ins[k]) : uc_emu_start(uc, f->addr, f->addr + f->size, 0, 0);
  // a jump to where nothing is mapped: Unicorn stops fetching there, its pc the target (compared, as the jump is done)
  if (e != UC_ERR_OK && !(form_jumps[k] && e == UC_ERR_FETCH_UNMAPPED)) { o.stopped = 1; return o; }
  for (int i = 1; i < 32; i++) uc_reg_read(uc, UC_RISCV_REG_X0 + i, &o.x[i]);
  if (form_fp[k]) for (int i = 0; i < 32; i++) uc_reg_read(uc, UC_RISCV_REG_F0 + i, &o.f[i]); else memcpy(o.f, in->f, sizeof o.f);
  uc_reg_read(uc, UC_RISCV_REG_PC, &o.next);
  if (f->mb >= 0) {
    static u8 m[WSIZE]; uc_mem_read(uc, WIN, m, WSIZE);
    for (u64 p = 0; p < WSIZE; p += 256) if (memcmp(m + p, mem0 + WIN + p, 256))
      for (u64 i = p; i < p + 256; i++) if (m[i] != mem0[WIN + i]) note(&o, WIN + i, m[i]);
  }
  return o;
}
static Out by_spec(unsigned k, const In *in) {
  const struct Form *f = &forms[k]; Out o; memset(&o, 0, sizeof o);
  RV s; memset(&s, 0, sizeof s); memcpy(s.x, in->x, sizeof s.x); memcpy(s.f, in->f, sizeof s.f); s.frm = in->frm;
  s.x[0] = 0; s.pc = f->addr; s.next = f->addr + f->size;
  f->spec(&s);
  memcpy(o.x, s.x, sizeof o.x); memcpy(o.f, s.f, sizeof o.f); o.next = s.next; o.call = s.call;
  if (s.st) for (unsigned i = 0; i < s.st_size; i++) { u8 b = (u8)(s.st_val >> 8 * i); if (b != mem0[s.st_addr + i]) note(&o, s.st_addr + i, b); }
  return o;
}
static Out by_lifted(unsigned k, const In *in) {
  const struct Form *f = &forms[k]; Out o; memset(&o, 0, sizeof o); u64 X[32], F[32], pc;
  memcpy(X, in->x, sizeof X); memcpy(F, in->f, sizeof F); X[0] = 0; called = 0; stopped = 0; rv_fcsr = (u64)in->frm << 5;
  f->lifted(X, F, &pc);
  memcpy(o.x, X, sizeof o.x); memcpy(o.f, F, sizeof o.f); o.x[0] = 0;
  o.call = called; o.next = called ? called_to : pc == 1 ? f->addr + f->size : pc; o.stopped = stopped;
  // (a form with no memory operand has no ST in its C: only the others can write)
  if (f->mb >= 0) for (u64 p = 0; p < MEM; p += 4096) if (memcmp(G + p, mem0 + p, 4096)) {
    for (u64 i = p; i < p + 4096; i++) if (G[i] != mem0[i]) note(&o, i, G[i]);
    memcpy(G + p, mem0 + p, 4096);
  }
  return o;
}
// the lifted C's run as wasm.c's build made it (emu random ... <results>): the same Out
static FILE *wasm_results;
static Out by_wasm(unsigned k, const In *in) {
  Out o; memset(&o, 0, sizeof o); u64 v[32 + 32 + 4 + 16];
  if (fread(v, 8, sizeof v / 8, wasm_results) != sizeof v / 8) { fprintf(stderr, "emu: wasm.c's results end early\n"); exit(2); }
  memcpy(o.x, v, 256); memcpy(o.f, v + 32, 256); o.next = v[64]; o.call = (int)v[65]; o.stopped = (int)v[66]; o.n = (unsigned)v[67];
  for (unsigned i = 0; i < o.n && i < 16; i++) { o.at[i] = v[68 + i] >> 8; o.b[i] = (u8)v[68 + i]; }
  (void)k; (void)in; return o;
}

// what differs: a bit per x register (bit 0: the next pc), bit 32 memory, bit 33 a stop on one side, bits 34 on an
// f register (f10 to f13 only: the forms write f10 at most). low32: f10 compared in its low 32 bits (Unicorn's single)
static u64 differs(const Out *a, const Out *b, int low32) {
  if (a->stopped != b->stopped) return 1ull << 33;
  u64 d = a->next != b->next;
  for (int i = 1; i < 32; i++) if (a->x[i] != b->x[i]) d |= 1ull << i;
  if (a->n != b->n || memcmp(a->at, b->at, sizeof a->at) || memcmp(a->b, b->b, sizeof a->b)) d |= 1ull << 32;
  for (int i = 0; i < 32; i++) if ((a->f[i] ^ b->f[i]) & (low32 && i == 10 ? 0xffffffffull : ~0ull)) d |= 1ull << (34 + (i >= 10 && i <= 13 ? i - 10 : 4));
  return d;
}
static void say(u64 d) {
  if (d >> 33 & 1) printf(" stopped");
  if (d & 1) printf(" next");
  for (int i = 1; i < 32; i++) if (d >> i & 1) printf(" x%d", i);
  if (d >> 32 & 1) printf(" memory");
  for (int i = 0; i < 5; i++) if (d >> (34 + i) & 1) printf(i < 4 ? " f%d" : " another f", 10 + i);
}

static u64 seed = 0x9e3779b97f4a7c15ull;
static u64 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static u64 value(void) {
  static const u64 edge[] = {0, 1, 2, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000ull,
    0x7fffffffffffffffull, 0x8000000000000000ull, 0xffffffffffffffffull, 0xfffffffffffffffeull, 0xffffffff80000000ull,
    0xffffffff7fffffffull, 0x80000001};
  u64 k = rnd() % 10;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 5) return rnd() & 0xff;                       // small: shift counts, divisors
  if (k < 6) return (u64)(i64)(i8)rnd();                // a byte sign-extended
  if (k < 7) return rnd() & 0xffffffff;
  return rnd();
}
// a floating-point value of the precision asked: one an operation turns on, or any bits
static u64 fvalue(int single) {
  static const double edge[] = {0.0, -0.0, 1.0, -1.0, 0.5, 1.5, 2.5, -2.5, 3.0, 1e10, -1e-10, 2147483647.0, 2147483647.5, 2147483648.0, -2147483648.0,
    -2147483648.5, -2147483649.0, 4294967295.0, 4294967295.5, 4294967296.0, 9223372036854775807.0, -9223372036854775808.0, 18446744073709551615.0,
    -0.5, -0.7, 0.7, 1e-310, -1e-310, 1e300, 1e38, 1e-40};
  u64 k = rnd() % 12;
  if (single) {
    u32 b;
    if (k < 5) { float f = (float)edge[rnd() % (sizeof edge / sizeof *edge)]; memcpy(&b, &f, 4); }
    else if (k < 6) b = (u32[]){0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffc00000u, 0x7f800001u, 0x7fa00000u, 0x00000001u, 0x807fffffu, 0x7f7fffffu}[rnd() % 9];
    else if (k < 8) { float f = (float)(int32_t)rnd() / (float)(1 << (rnd() % 24)); memcpy(&b, &f, 4); }
    else b = (u32)rnd();
    return 0xffffffff00000000ull | b;
  }
  if (k < 5) { double d = edge[rnd() % (sizeof edge / sizeof *edge)]; u64 b; memcpy(&b, &d, 8); return b; }
  if (k < 6) return (u64[]){0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull, 0x7ff0000000000001ull,
    0x7ff4000000000000ull, 1, 0x800fffffffffffffull, 0x7fefffffffffffffull}[rnd() % 9];
  if (k < 8) { double d = (double)(int64_t)rnd() / (double)(1ull << (rnd() % 53)); u64 b; memcpy(&b, &d, 8); return b; }
  return rnd();
}
static void state(unsigned k, In *in) {
  const struct Form *f = &forms[k];
  memset(in, 0, sizeof *in);
  for (int i = 1; i < 32; i++) in->x[i] = value();
  int fp = form_fp[k] & 3;
  for (int i = 0; i < 32; i++) in->f[i] = fp ? fvalue(fp == 1) : rnd();
  // a single-precision input that is not NaN-boxed, now and then (the manual reads it as the canonical NaN)
  if (fp == 1 && rnd() % 10 == 0) { int r = 11 + rnd() % 3; in->f[r] = rnd() << 32 | (u32)in->f[r]; if ((in->f[r] >> 32) == 0xffffffffu) in->f[r] ^= 1ull << 40; in->unboxed = 1; in->ureg = r; }
  if (form_fp[k] & 8) in->frm = rnd() % 4;
  if (form_fp[k] & 32) for (int r = 11; r <= 12; r++) {
    u64 v = in->f[r]; int snan = fp == 1 ? (v & 0x7fc00000u) == 0x7f800000u && (v & 0x3fffff) : (v & 0x7ff8000000000000ull) == 0x7ff0000000000000ull && (v & 0x7ffffffffffffull);
    if (snan && !in->unboxed) in->unboxed = 2;
  }
  if (f->mb >= 0) {   // the bytes it touches in the data memory: aligned when it must be, and most of the time else
    u64 align = f->al || rnd() % 10 < 7 ? f->ms : 1;
    u64 ea = DATA + rnd() % (0x8000 / align) * align;
    in->x[f->mb] = ea - (u64)f->mo;
  }
}

static void setup(void) {
  mem_fill(mem0);
  memcpy(G, mem0, MEM);
  if (uc_open(UC_ARCH_RISCV, UC_MODE_RISCV64, &uc) != UC_ERR_OK) { fprintf(stderr, "emu: Unicorn has no RISC-V 64\n"); exit(2); }
  u64 ms; uc_reg_read(uc, UC_RISCV_REG_MSTATUS, &ms); ms |= 3 << 13; uc_reg_write(uc, UC_RISCV_REG_MSTATUS, &ms);   // (the F unit on: FS dirty)
  uc_mem_map(uc, 0, MEM, UC_PROT_ALL); uc_mem_write(uc, 0, mem0, MEM);
  u64 lo = forms[0].addr, hi = forms[COUNT - 1].addr + 0x40;
  uc_mem_map(uc, lo & ~0xfffull, ((hi - (lo & ~0xfffull)) + 0xfff) & ~0xfffull, UC_PROT_ALL);
  for (unsigned i = 0; i < sizeof words / sizeof *words; i++) uc_mem_write(uc, words[i].addr, &words[i].word, words[i].size);
}

static int one_case(const char *name, char **hex, char **fp) {
  unsigned k = 0; while (k < COUNT && strcmp(forms[k].name, name)) k++;
  if (k == COUNT) { fprintf(stderr, "emu: no form %s\n", name); return 2; }
  In in; memset(&in, 0, sizeof in); for (int i = 1; i < 32; i++) in.x[i] = strtoull(hex[i - 1], 0, 16);
  if (fp) { in.frm = (unsigned)strtoul(fp[0] + (strncmp(fp[0], "frm=", 4) ? 0 : 4), 0, 0); for (int i = 0; i < 3; i++) in.f[11 + i] = strtoull(strchr(fp[1 + i], '=') ? strchr(fp[1 + i], '=') + 1 : fp[1 + i], 0, 16); }
  Out u = by_unicorn(k, &in), s = by_spec(k, &in), l = by_lifted(k, &in);
  printf("%s: %s\n  from", forms[k].name, forms[k].text);
  for (int i = 1; i < 32; i++) if (in.x[i]) printf(" x%d=%llx", i, (unsigned long long)in.x[i]);
  printf("\n");
  if (u.stopped) { printf("  Unicorn stops (an exception)\n"); return 0; }
  for (int i = 1; i < 32; i++) if (u.x[i] != s.x[i] || u.x[i] != l.x[i])
    printf("  x%-2d Unicorn %016llx  the manual %016llx  the lifted C %016llx\n", i, (unsigned long long)u.x[i], (unsigned long long)s.x[i], (unsigned long long)l.x[i]);
  for (int i = 0; i < 32; i++) if (u.f[i] != s.f[i] || u.f[i] != l.f[i])
    printf("  f%-2d Unicorn %016llx  the manual %016llx  the lifted C %016llx\n", i, (unsigned long long)u.f[i], (unsigned long long)s.f[i], (unsigned long long)l.f[i]);
  if (u.next != s.next || u.next != l.next)
    printf("  next pc: Unicorn %llx  the manual %llx  the lifted C %llx%s\n", (unsigned long long)u.next, (unsigned long long)s.next, (unsigned long long)l.next, l.call ? " (a call)" : "");
  if (differs(&u, &s, 0) >> 32 & 1 || differs(&u, &l, 0) >> 32 & 1) {
    const Out *side[3] = {&u, &s, &l}; const char *who[3] = {"Unicorn", "the manual", "the lifted C"};
    for (int j = 0; j < 3; j++) { printf("  %s writes", who[j]); for (unsigned i = 0; i < side[j]->n && i < 16; i++) printf(" %llx=%02x", (unsigned long long)side[j]->at[i], side[j]->b[i]); printf("\n"); }
  }
  u64 a = differs(&u, &s, 0), b = differs(&u, &l, 0);
  printf("  Unicorn %s the manual; the lifted C %s Unicorn", a ? "DIFFERS from" : "agrees with", b ? "DIFFERS from" : "agrees with");
  if (b) { printf(" ("); say(b); printf(" )"); }
  printf("\n");
  return 0;
}

// why a run of the lifted C differs, for a floating-point form, the first that holds: 4 a rounding mode other than to
// nearest (frm or the instruction's own), 2 the result a NaN on both sides with other bits (the manual's is
// canonical), 1 an input not NaN-boxed, 8 something else
static int nan_of(u64 v, int single) { return single ? (v & 0x7f800000u) == 0x7f800000u && (v & 0x7fffff) : (v & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (v & 0xfffffffffffffull); }
static unsigned cause(unsigned k, const In *in, const Out *ref, const Out *l, u64 d) {
  int single = form_fp[k] >> 2 & 1;
  unsigned rm = (unsigned)(words[form_first[k]].word >> 12 & 7);
  if (in->unboxed == 1) {   // (not NaN-boxed when the manual's result is not the same with the register boxed)
    In b = *in; b.f[in->ureg] |= 0xffffffff00000000ull; Out s = by_spec(k, &b); s.f[in->ureg] = ref->f[in->ureg];   // (rd is fa0, never the input)
    if (differs(&s, ref, 0)) return 1;
  }
  if (in->frm || (rm != 7 && rm != 0 && strstr(forms[k].name, "_r"))) return 4;
  if (!strncmp(forms[k].name, "fclass", 6)) return 8;   // (FCLASS: a signalling NaN, the one kind it gets wrong)
  if (d == 1ull << 34 && nan_of(ref->f[10], single) && nan_of(l->f[10], single)) return 2;
  return 8;
}
static const char *const causes[] = {"not NaN-boxed", "NaN bits", "rounding mode", "other"};

// a run's input on one line: x1-x31 (hex), then for a floating-point form frm and fa1-fa3 (f11-f13)
static void show(const In *in, unsigned fp) {
  for (int i = 1; i < 32; i++) printf(" %llx", (unsigned long long)in->x[i]);
  if (fp) printf(" frm=%u fa1=%llx fa2=%llx fa3=%llx", in->frm, (unsigned long long)in->f[11], (unsigned long long)in->f[12], (unsigned long long)in->f[13]);
  printf("\n");
}

int main(int argc, char **argv) {
  for (int i = 0; i < 32; i++) ureg[i] = UC_RISCV_REG_X0 + i;
  setup();
  if ((argc == 34 || argc == 38) && !strcmp(argv[1], "case")) return one_case(argv[2], argv + 3, argc == 38 ? argv + 34 : 0);
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) { fprintf(stderr, "usage: emu random <vectors per form> [seed] | emu case <form> <x1..x31, hex> [frm=<n> fa1=<hex> fa2=<hex> fa3=<hex>]\n"); return 2; }
  long n = atol(argv[2]); if (argc > 3) seed ^= strtoull(argv[3], 0, 0);
  if (argc > 4 && !(wasm_results = fopen(argv[4], "rb"))) { perror(argv[4]); return 2; }
  if (!strcmp(argv[1], "runs")) {
    for (unsigned k = 0; k < COUNT; k++) for (long v = 0; v < n; v++) {
      In in; state(k, &in); u32 kk = k, frm = in.frm;
      fwrite(&kk, 4, 1, stdout); fwrite(in.x, 8, 32, stdout); fwrite(in.f, 8, 32, stdout); fwrite(&frm, 4, 1, stdout);
    }
    return 0;
  }
  unsigned spec_bad = 0, lifted_bad = 0; unsigned long long runs = 0, ustops = 0, unboxed = 0;
  for (unsigned k = 0; k < COUNT; k++) {
    unsigned long long stops0 = ustops, by_cause[4] = {0}; int spec_at = 0, lifted_at = 0, low32 = form_fp[k] >> 2 & 1; In spec_in, lifted_in; u64 spec_d = 0, lifted_d = 0;
    In cause_in[4]; unsigned seen = 0;
    const char *lifted_vs = "Unicorn";
    for (long v = 0; v < n; v++) {
      In in; state(k, &in);
      Out s = by_spec(k, &in), l = wasm_results ? by_wasm(k, &in) : by_lifted(k, &in);
      if (in.unboxed) {   // (Unicorn reads it as it is, not as the manual: the lifted C against the manual only)
        unboxed++; runs++;
        u64 d = differs(&s, &l, 0);
        if (d) { unsigned c = cause(k, &in, &s, &l, d), i = c == 2 ? 1 : c == 4 ? 2 : c == 8 ? 3 : 0; by_cause[i]++; if (!(seen & c)) { seen |= c; cause_in[i] = in; } }
        if (d && !lifted_at) { lifted_at = 1; lifted_d = d; lifted_in = in; lifted_vs = form_fp[k] & 32 ? "the specification (a signalling NaN in, or an input not NaN-boxed)" : "the specification (an input not NaN-boxed)"; }
        continue;
      }
      Out u = by_unicorn(k, &in);
      if (u.stopped) { ustops++; continue; }
      runs++;
      u64 d = differs(&u, &s, low32);
      if (d && !spec_at) { spec_at = 1; spec_d = d; spec_in = in; }
      // the lifted C: against Unicorn, and in the upper half of a single result (which Unicorn does not write) against the manual
      d = differs(&u, &l, low32) | (low32 ? differs(&s, &l, 0) & (1ull << 34) : 0);
      if (d && form_fp[k]) { unsigned c = cause(k, &in, &s, &l, d), i = c == 2 ? 1 : c == 4 ? 2 : c == 8 ? 3 : 0; by_cause[i]++; if (!(seen & c)) { seen |= c; cause_in[i] = in; } }
      if (d && !lifted_at) { lifted_at = 1; lifted_d = d; lifted_in = in; lifted_vs = "Unicorn"; }
    }
    if (ustops > stops0) printf("STOPPED %s: Unicorn stops %llu of %ld runs\n", forms[k].name, ustops - stops0, n);
    if (spec_at) { spec_bad++; printf("SPEC %s: the specification and Unicorn differ (", forms[k].name); say(spec_d); printf(" ):"); show(&spec_in, form_fp[k]); }
    if (lifted_at) { lifted_bad++; printf("LIFTED %s: the lifted C and %s differ (", forms[k].name, lifted_vs); say(lifted_d); printf(" ):"); show(&lifted_in, form_fp[k]); }
    for (int i = 0; i < 4; i++) if (by_cause[i]) { printf("CAUSE %s: %s, %llu of %ld runs, e.g.", forms[k].name, causes[i], by_cause[i], n); show(&cause_in[i], form_fp[k]); }
  }
  printf("rv64%s: %u forms, %llu runs (%llu stopped by Unicorn, not compared; %llu against the specification only: an input not NaN-boxed, or a signalling NaN into FMIN or FMAX); "
    "the specification differs from Unicorn in %u forms; the lifted C differs from Unicorn in %u forms\n",
    wasm_results ? " (the lifted C as wasm)" : "", (unsigned)COUNT, runs, ustops, unboxed, spec_bad, lifted_bad);
  return spec_bad ? 1 : 0;
}
