// SPDX-License-Identifier: GPL-2.0-or-later
// The forms of gen.py run three ways on this x86-64 machine: their words in Unicorn (QEMU's AArch64 core, as the CPU
// this host does not have), the specification (a64spec.h), and the C the lifter wrote for them (`lifter --a64-one`),
// compiled for this machine with the real rt/linux-a64/a64.h.
//
//   emu random <vectors per form> [seed]   every form from random registers and flags: the specification against
//                                          Unicorn (it must agree: the proofs are only as good as it), and the
//                                          lifted C against Unicorn (what testing alone finds)
//   emu case <form> <x0> ... <x30> <sp> <nzcv>   one form from the state a proof's counterexample names (hex): what
//                                          Unicorn, the specification and the lifted C leave
// Exit status 1 when the specification and Unicorn differ somewhere.
//
// Unicorn is called through the few functions of its C API this needs, declared here (the Python wheel ships the
// library, not its headers); uc.h (check.sh writes it from the wheel's constants) has the numbers.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a64.h"
#include "a64spec.h"
#include "uc.h"
#include "ubcheck.h"
// memory: the forms of the groups mem and atomic read and write [DATA, DATA + DSIZE), random bytes each time, the same in Unicorn
// and in G (the lifted code's memory; a64spec.h reads it through a_mem before the lifted code runs)
enum { DATA = 0x10000, DSIZE = 0x10000 };
u8 G[DATA + DSIZE]; uint8_t *a_mem = G; u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16];
static sigjmp_buf stop;
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { (void)n; (void)a0; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; siglongjmp(stop, 3); }
_Noreturn void trap(u64 pc, const char *why) { (void)pc; (void)why; siglongjmp(stop, 2); }
// a call (BLR): where it goes is the form's next pc, X30 as the form left it
static u64 called;
u64 a_run(u64 pc) { called = pc; siglongjmp(stop, 4); }
#define FORM_TABLE 1
#include GLUE

typedef struct uc_struct uc_engine;
int uc_open(int arch, int mode, uc_engine **uc);
int uc_ctl(uc_engine *uc, int control, ...);
int uc_mem_map(uc_engine *uc, uint64_t address, size_t size, uint32_t perms);
int uc_mem_write(uc_engine *uc, uint64_t address, const void *bytes, size_t size);
int uc_reg_write(uc_engine *uc, int regid, const void *value);
int uc_reg_read(uc_engine *uc, int regid, void *value);
int uc_mem_read(uc_engine *uc, uint64_t address, void *bytes, size_t size);
int uc_emu_start(uc_engine *uc, uint64_t begin, uint64_t until, uint64_t timeout, size_t count);
int uc_ctl(uc_engine *uc, int control, ...);

// a state: x0-x30, sp, nzcv (bits 3-0: N Z C V), the next pc; stopped: 2 the lifted C trapped (not lifted), 3 another stop
typedef struct { u64 x[31], sp, next; unsigned nzcv; int stopped; u64 memsum; } St;
static u8 mem0[DSIZE], scratch[DSIZE];
static u64 fnv(const u8 *b) { u64 h = 1469598103934665603ull; for (unsigned i = 0; i < DSIZE; i++) h = (h ^ b[i]) * 1099511628211ull; return h; }
static int is_mem(const struct Form *f) { return !strcmp(f->group, "mem") || !strcmp(f->group, "atomic"); }
static uc_engine *uc;
static u64 ARMPC;   // where an exclusive store's load runs: main maps it, below the forms
static const unsigned NF = sizeof forms / sizeof *forms;

static int reg_id(int i) { return i < 29 ? UC_X0 + i : i == 29 ? UC_X29 : UC_X30; }
static St by_emu(const struct Form *f, const St *in) {
  St o = *in;
  for (int i = 0; i < 31; i++) uc_reg_write(uc, reg_id(i), &in->x[i]);
  u64 nz = (u64)in->nzcv << 28; uc_reg_write(uc, UC_SP, &in->sp); uc_reg_write(uc, UC_NZCV, &nz);
  if (is_mem(f)) uc_mem_write(uc, DATA, mem0, DSIZE);
  // an exclusive store: its exclusive load first (gen.py ARM, at ARMPC, below the forms), and x9 and x10 put back
  if (f->arm) {
    uc_mem_write(uc, ARMPC, &f->arm, 4);
    if (uc_emu_start(uc, ARMPC, ARMPC + 4, 0, 1)) { o.stopped = 3; return o; }
    uc_reg_write(uc, UC_X0 + 9, &in->x[9]); uc_reg_write(uc, UC_X0 + 10, &in->x[10]);
  }
  if (uc_emu_start(uc, f->addr, f->addr + 4, 0, 1)) { o.stopped = 3; return o; }
  if (is_mem(f)) { uc_mem_read(uc, DATA, scratch, DSIZE); o.memsum = fnv(scratch); }
  for (int i = 0; i < 31; i++) uc_reg_read(uc, reg_id(i), &o.x[i]);
  uc_reg_read(uc, UC_SP, &o.sp); uc_reg_read(uc, UC_NZCV, &nz); uc_reg_read(uc, UC_PC, &o.next);
  o.nzcv = (unsigned)(nz >> 28) & 15;
  return o;
}
static St by_lifted(const struct Form *f, const St *in) {
  St o = *in;
  memcpy(X, in->x, sizeof in->x); X[31] = 0; SP = in->sp;
  if (is_mem(f)) memcpy(G + DATA, mem0, DSIZE);
  N = in->nzcv >> 3 & 1; Z = in->nzcv >> 2 & 1; C = in->nzcv >> 1 & 1; V = in->nzcv & 1;
  u64 t;
  o.stopped = sigsetjmp(stop, 1); ub_in = 0;
  if (o.stopped == 4) { o.stopped = 0; t = called; }
  else if (o.stopped) return o;
  else { ub_in = 1; t = f->lifted(); ub_in = 0; }
  memcpy(o.x, X, sizeof o.x); o.sp = SP; o.nzcv = (N & 1) << 3 | (Z & 1) << 2 | (C & 1) << 1 | (V & 1);
  o.next = t == 1 ? f->addr + 4 : t;
  if (is_mem(f)) o.memsum = fnv(G + DATA);
  return o;
}
static St by_spec(const struct Form *f, const St *in) {
  A64 s; memset(&s, 0, sizeof s);
  memcpy(s.x, in->x, sizeof in->x); s.x[A_SP] = in->sp;
  s.n = in->nzcv >> 3 & 1; s.z = in->nzcv >> 2 & 1; s.c = in->nzcv >> 1 & 1; s.v = in->nzcv & 1; s.pc = f->addr; s.covered = 1;
  if (is_mem(f)) memcpy(G + DATA, mem0, DSIZE);
  f->spec(&s);
  St o; memcpy(o.x, s.x, sizeof o.x); o.sp = s.x[A_SP]; o.nzcv = s.n << 3 | s.z << 2 | s.c << 1 | s.v; o.next = s.next; o.stopped = 0; o.memsum = 0;
  if (is_mem(f)) {   // the memory before, with the stores the specification wrote down
    memcpy(scratch, mem0, DSIZE);
    for (unsigned k = 0; k < s.nst; k++) for (unsigned i = 0; i < s.st[k].n; i++) {
      u64 a = s.st[k].a + i - DATA; if (a < DSIZE) scratch[a] = (u8)(s.st[k].v >> (8 * i)); else o.stopped = 3; }
    o.memsum = fnv(scratch);
  }
  return o;
}
// what differs: bits 0-30 the registers, 31 SP, 32 NZCV, 33 the next pc, 34 a stop on one side only, 35 the memory
static u64 differs(const St *a, const St *b) {
  if (!!a->stopped != !!b->stopped) return 1ull << 34;
  if (a->stopped) return 0;
  u64 d = 0;
  for (int i = 0; i < 31; i++) if (a->x[i] != b->x[i]) d |= 1ull << i;
  if (a->sp != b->sp) d |= 1ull << 31;
  if (a->nzcv != b->nzcv) d |= 1ull << 32;
  if (a->next != b->next) d |= 1ull << 33;
  if (a->memsum != b->memsum) d |= 1ull << 35;
  return d;
}

static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t value(void) {
  static const uint64_t edge[] = {0, 1, 2, 31, 32, 63, 64, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000, 0xffffffff,
    0x100000000ull, 0x7fffffffffffffffull, 0x8000000000000000ull, 0xffffffffffffffffull, 0xfffffffffffffffeull, 0xffffffff80000000ull};
  uint64_t k = rnd() % 10;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 5) return rnd() & 0xff;
  if (k < 6) return (uint64_t)(int64_t)(int8_t)rnd();
  if (k < 7) return rnd() & 0xffffffff;
  return rnd();
}
// the accesses the manual faults on when not aligned (without FEAT_LSE2): exclusive, acquire and release, LSE's atomics,
// MTE's tag stores (a granule, 16 bytes)
static int aligned(const char *t) {
  static const char *const k[] = {"xr", "ar ", "lr ", "rh ", "xp ", "ldap", "stlur", "cas", "swp", "ldadd", "ldclr", "ldeor", "ldset", "ldsm", "ldum",
    "stadd", "stclr", "steor", "stset", "stsm", "stum", "stg", "st2g", "stz"};
  for (unsigned i = 0; i < sizeof k / sizeof *k; i++) if (strstr(t, k[i])) return 1;
  return 0;
}
static const struct Form *find(const char *name) { for (unsigned i = 0; i < NF; i++) if (!strcmp(forms[i].name, name)) return &forms[i]; return 0; }

static void show(const char *who, const St *o) {
  if (o->stopped) { printf("  %-12s stops (%s)\n", who, o->stopped == 2 ? "trap: not lifted" : "fault"); return; }
}
static int one_case(const char *name, char **hex) {
  const struct Form *f = find(name);
  if (!f) { fprintf(stderr, "emu: no form %s\n", name); return 2; }
  St in; memset(&in, 0, sizeof in);
  for (int i = 0; i < 31; i++) in.x[i] = strtoull(hex[i], 0, 16);
  in.sp = strtoull(hex[31], 0, 16); in.nzcv = (unsigned)strtoul(hex[32], 0, 16) & 15;
  St e = by_emu(f, &in), s = by_spec(f, &in), l = by_lifted(f, &in);
  printf("%s: %s (%08x)\n  from", f->name, f->text, f->word);
  for (int i = 0; i < 31; i++) if (in.x[i]) printf(" x%d=%llx", i, (unsigned long long)in.x[i]);
  printf(" sp=%llx nzcv=%x\n", (unsigned long long)in.sp, in.nzcv);
  show("Unicorn", &e); show("the lifted C", &l);
  u64 d = differs(&e, &s) | differs(&l, &s) | differs(&e, &l);
  if (d >> 35 & 1) printf("  memory  Unicorn %s, the lifted C %s the manual\n", differs(&e, &s) >> 35 & 1 ? "differs from" : "agrees with", differs(&l, &s) >> 35 & 1 ? "differs from" : "agrees with");
  for (int i = 0; i < 34; i++) {
    if (!(d >> i & 1)) continue;
    const char *nm = i == 31 ? "sp" : i == 32 ? "nzcv" : i == 33 ? "next pc" : 0;
    u64 a = i < 31 ? e.x[i] : i == 31 ? e.sp : i == 32 ? e.nzcv : e.next, b = i < 31 ? s.x[i] : i == 31 ? s.sp : i == 32 ? s.nzcv : s.next,
        c = i < 31 ? l.x[i] : i == 31 ? l.sp : i == 32 ? l.nzcv : l.next;
    if (nm) printf("  %-7s", nm); else printf("  x%-6d", i);
    printf(" Unicorn %016llx  the manual %016llx  the lifted C %016llx\n", (unsigned long long)a, (unsigned long long)b, (unsigned long long)c);
  }
  printf("  Unicorn %s the manual; the lifted C %s the manual\n", differs(&e, &s) ? "DIFFERS from" : "agrees with", differs(&l, &s) ? "DIFFERS from" : "agrees with");
  return 0;
}

int main(int argc, char **argv) {
  if (uc_open(UC_ARCH_ARM64_, UC_MODE_ARM_, &uc)) { fprintf(stderr, "emu: uc_open failed\n"); return 2; }
  // (QEMU's max CPU: the arm64e and RCpc forms; its pointer authentication keys are not enabled, as kwemu's)
  if (uc_ctl(uc, UC_CTL_CPU_MODEL_W, UC_CPU_A64_MAX)) { fprintf(stderr, "emu: uc_ctl (the CPU model) failed\n"); return 2; }
  // (with room around the forms for where their branches go: Unicorn fetches the target)
  u64 lo = (forms[0].addr & ~0xfffull) - 0x10000, hi = ((forms[NF - 1].addr + 0x1000) & ~0xfffull) + 0x10000;
  uc_mem_map(uc, lo, hi - lo, UC_PROT_ALL_);
  ARMPC = lo;
  for (unsigned i = 0; i < NF; i++) uc_mem_write(uc, forms[i].addr, &forms[i].word, 4);
  uc_mem_map(uc, DATA, DSIZE, UC_PROT_ALL_);
  if (argc == 36 && !strcmp(argv[1], "case")) return one_case(argv[2], argv + 3);
  if (argc < 3 || strcmp(argv[1], "random")) { fprintf(stderr, "usage: emu random <vectors per form> [seed] | emu case <form> <x0..x30 sp nzcv, hex>\n"); return 2; }
  long n = atol(argv[2]); if (argc > 3) seed ^= strtoull(argv[3], 0, 0);
  unsigned spec_bad = 0, lifted_bad = 0, unlifted = 0, ub = 0, uwrong = 0; unsigned long long vectors = 0, uwrong_seen = 0;
  for (unsigned k = 0; k < NF; k++) {
    ub_what = 0;
    const struct Form *f = &forms[k]; long spec_at = -1, lifted_at = -1; St spec_in, lifted_in; int trapped = 0;
    for (long v = 0; v < n; v++) {
      St in; memset(&in, 0, sizeof in);
      for (int i = 0; i < 31; i++) in.x[i] = value();
      in.sp = value(); in.nzcv = (unsigned)rnd() & 15;
      if (is_mem(f)) {   // the base registers in the middle of the data, an index small (and negative only where it is sign-extended)
        for (unsigned i = 0; i < DSIZE; i++) mem0[i] = (u8)rnd();
        // (aligned for the accesses the manual faults on otherwise: a64spec.h a_aligned)
        in.x[4] = DATA + 0x2000 + (rnd() % 0x200) * (!strncmp(f->name, "lse_", 4) || aligned(f->text) ? 16 : rnd() & 1 ? 8 : 1); in.sp = DATA + 0x2000 + (rnd() % 0x200) * 16;
        in.x[5] = strstr(f->text, "sxt") ? (u64)(int64_t)((int)(rnd() % 128) - 64) : rnd() % 64;
      }
      // CAS and CASP: half the time the values compared are the memory's, so that the store happens
      if (!strncmp(f->text, "cas", 3) && rnd() % 2) {
        u64 a = in.x[4] - DATA, v0, v1; memcpy(&v0, mem0 + a, 8); memcpy(&v1, mem0 + a + (f->text[5] == 'w' || strstr(f->text, " w2") ? 4 : 8), 8);
        if (!strncmp(f->text, "casp", 4)) { in.x[2] = v0; in.x[3] = v1; } else in.x[3] = v0;
      }
      // a branch to a register: to one of the forms (Unicorn fetches there), or by X30
      if (!strcmp(f->group, "ibranch")) { in.x[4] = forms[rnd() % NF].addr; in.x[30] = forms[rnd() % NF].addr; }
      // XPAC*: a pointer with no code in it (bits 63:48 as bit 47, and so bit 55)
      if (!strncmp(f->text, "xpac", 4)) { in.x[3] = (u64)((int64_t)(in.x[3] << 16) >> 16); in.x[30] = (u64)((int64_t)(in.x[30] << 16) >> 16); }
      St e = by_emu(f, &in), s = by_spec(f, &in), l = by_lifted(f, &in);
      vectors++;
      // (where Unicorn is known wrong, gen.py UNICORN_WRONG: the specification stands in for it)
      if (f->unicorn_wrong) { uwrong_seen += differs(&e, &s) != 0; e = s; }
      if (differs(&e, &s) && spec_at < 0) { spec_at = v; spec_in = in; }
      if (l.stopped == 2) { trapped = 1; break; }
      if (differs(&e, &l) && lifted_at < 0) { lifted_at = v; lifted_in = in; }
    }
    uwrong += f->unicorn_wrong;
    if (trapped) { unlifted++; printf("UNLIFTED %s: the lifter does not lift it (it traps)\n", f->name); }
    if (ub_what) { ub++; printf("UB %s: the lifted C's behaviour is undefined in C (%s)\n", f->name, ub_what); }
    if (spec_at >= 0) {
      spec_bad++; printf("SPEC %s: the specification and Unicorn differ, first at vector %ld:", f->name, spec_at);
      for (int i = 0; i < 31; i++) printf(" %llx", (unsigned long long)spec_in.x[i]);
      printf(" %llx %x\n", (unsigned long long)spec_in.sp, spec_in.nzcv);
    }
    if (lifted_at >= 0) {
      lifted_bad++; printf("LIFTED %s: the lifted C and Unicorn differ, first at vector %ld:", f->name, lifted_at);
      for (int i = 0; i < 31; i++) printf(" %llx", (unsigned long long)lifted_in.x[i]);
      printf(" %llx %x\n", (unsigned long long)lifted_in.sp, lifted_in.nzcv);
    }
  }
  printf("emu: %u forms, %llu vectors; the specification differs from Unicorn in %u forms; the lifted C differs from Unicorn in %u forms, and does not lift %u; its behaviour is undefined in C in %u forms; "
    "%u forms against the specification where Unicorn is wrong or lacks the instruction (it differed in %llu vectors)\n", NF, vectors, spec_bad, lifted_bad, unlifted, ub, uwrong, uwrong_seen);
  return spec_bad ? 1 : 0;
}
