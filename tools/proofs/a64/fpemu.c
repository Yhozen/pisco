// SPDX-License-Identifier: GPL-2.0-or-later
// The forms of fpgen.py (floating point, vectors, their loads and stores) run on this x86-64 machine three ways: their
// words in Unicorn (QEMU's AArch64 core), the statement of a scalar floating-point form (a64fspec.h), and the C the
// lifter wrote for them (`lifter --a64-one`) with the real rt/linux-a64/a64.h. FPCR is 0 in Unicorn, as Linux starts
// a process with it.
//
//   fpemu random <vectors per form> [seed] [wasm-results]   every form from random X0-X30, SP, NZCV, V0-V31: the
//                                       statement against Unicorn, and the lifted C against Unicorn (with
//                                       wasm-results: the lifted C as wasm's, which wasm.mjs wrote, not this machine's)
//   fpemu runs <vectors per form> [seed]   the same inputs, written for fpwasm.c
// Exit status 1 when a statement and Unicorn differ somewhere.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a64.h"
#include "a64fspec.h"
#include "uc.h"
#include "ubcheck.h"
enum { DATA = 0x10000, DSIZE = 0x10000 };
u8 G[DATA + DSIZE]; u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16];
static sigjmp_buf stop;
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { (void)n; (void)a0; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; siglongjmp(stop, 3); }
_Noreturn void trap(u64 pc, const char *why) { (void)pc; (void)why; siglongjmp(stop, 2); }
u64 a_run(u64 pc) { (void)pc; siglongjmp(stop, 3); }
#if !__has_builtin(__builtin_roundeven)   // (this machine's clang may be older than wasi-sdk's: glibc has them)
double roundeven(double); float roundevenf(float);
#define __builtin_roundeven roundeven
#define __builtin_roundevenf roundevenf
#endif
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

// a state; stopped: 2 the lifted C trapped (not lifted), 3 another stop
typedef struct { u64 x[31], sp, next; unsigned nzcv; u8 v[32][16]; int stopped; u64 memsum; } St;
static u8 mem0[DSIZE], scratch[DSIZE];
static u64 fnv(const u8 *b) { u64 h = 1469598103934665603ull; for (unsigned i = 0; i < DSIZE; i++) h = (h ^ b[i]) * 1099511628211ull; return h; }
static int is_mem(const struct Form *f) { return !strcmp(f->group, "vmem"); }
static uc_engine *uc;
static const unsigned NF = sizeof forms / sizeof *forms;
static FILE *wasm_results;

static int reg_id(int i) { return i < 29 ? UC_X0 + i : i == 29 ? UC_X29 : UC_X30; }
static St by_emu(const struct Form *f, const St *in) {
  St o = *in; u64 z = 0;
  for (int i = 0; i < 31; i++) uc_reg_write(uc, reg_id(i), &in->x[i]);
  for (int i = 0; i < 32; i++) uc_reg_write(uc, UC_Q0 + i, in->v[i]);
  u64 nz = (u64)in->nzcv << 28; uc_reg_write(uc, UC_SP, &in->sp); uc_reg_write(uc, UC_NZCV, &nz);
  uc_reg_write(uc, UC_FPCR, &z); uc_reg_write(uc, UC_FPSR, &z);
  if (is_mem(f)) uc_mem_write(uc, DATA, mem0, DSIZE);
  if (uc_emu_start(uc, f->addr, f->addr + 4, 0, 1)) { o.stopped = 3; return o; }
  if (is_mem(f)) { uc_mem_read(uc, DATA, scratch, DSIZE); o.memsum = fnv(scratch); }
  for (int i = 0; i < 31; i++) uc_reg_read(uc, reg_id(i), &o.x[i]);
  for (int i = 0; i < 32; i++) uc_reg_read(uc, UC_Q0 + i, o.v[i]);
  uc_reg_read(uc, UC_SP, &o.sp); uc_reg_read(uc, UC_NZCV, &nz); uc_reg_read(uc, UC_PC, &o.next);
  o.nzcv = (unsigned)(nz >> 28) & 15;
  return o;
}
static St by_lifted(const struct Form *f, const St *in) {
  St o = *in;
  memcpy(X, in->x, sizeof in->x); X[31] = 0; SP = in->sp; memcpy(VR, in->v, sizeof VR);
  if (is_mem(f)) memcpy(G + DATA, mem0, DSIZE);
  N = in->nzcv >> 3 & 1; Z = in->nzcv >> 2 & 1; C = in->nzcv >> 1 & 1; V = in->nzcv & 1;
  o.stopped = sigsetjmp(stop, 1); ub_in = 0;
  if (o.stopped) return o;
  ub_in = 1; u64 t = f->lifted(); ub_in = 0;
  memcpy(o.x, X, sizeof o.x); o.sp = SP; memcpy(o.v, VR, sizeof VR); o.nzcv = (N & 1) << 3 | (Z & 1) << 2 | (C & 1) << 1 | (V & 1);
  o.next = t == 1 ? f->addr + 4 : t;
  if (is_mem(f)) o.memsum = fnv(G + DATA);
  return o;
}
// the lifted C as wasm (fpwasm.c): its registers, flags and memory sum, in the order of the inputs
static St by_wasm(const struct Form *f, const St *in) {
  St o = *in; u32 st, nzcv;
  if (fread(&st, 4, 1, wasm_results) != 1 || fread(o.x, 8, 31, wasm_results) != 31 || fread(&o.sp, 8, 1, wasm_results) != 1 || fread(&nzcv, 4, 1, wasm_results) != 1
      || fread(o.v, 16, 32, wasm_results) != 32 || fread(&o.next, 8, 1, wasm_results) != 1 || fread(&o.memsum, 8, 1, wasm_results) != 1) { fprintf(stderr, "fpemu: short wasm results\n"); exit(2); }
  o.stopped = (int)st; o.nzcv = nzcv; if (!st && o.next == 1) o.next = f->addr + 4;
  if (!is_mem(f)) o.memsum = 0;
  return o;
}
static St by_spec(const struct Form *f, const St *in) {
  F64 s; memset(&s, 0, sizeof s);
  memcpy(s.x, in->x, sizeof in->x); s.x[32] = in->sp; memcpy(s.vr, in->v, sizeof s.vr);
  s.n = in->nzcv >> 3 & 1; s.z = in->nzcv >> 2 & 1; s.c = in->nzcv >> 1 & 1; s.v = in->nzcv & 1; s.pc = f->addr;
  f->spec(&s);
  St o = *in; memcpy(o.x, s.x, sizeof o.x); o.sp = s.x[32]; memcpy(o.v, s.vr, sizeof o.v); o.nzcv = s.n << 3 | s.z << 2 | s.c << 1 | s.v; o.next = s.next;
  o.stopped = 0; o.memsum = 0;
  return o;
}
// what differs: bits 0-30 X, 31 SP, 32 NZCV, 33 the next pc, 34 a stop on one side only, 35 memory, 36 + i Vi
static unsigned __int128 differs(const St *a, const St *b) {
  if (!!a->stopped != !!b->stopped) return (unsigned __int128)1 << 34;
  if (a->stopped) return 0;
  unsigned __int128 d = 0;
  for (int i = 0; i < 31; i++) if (a->x[i] != b->x[i]) d |= (unsigned __int128)1 << i;
  if (a->sp != b->sp) d |= (unsigned __int128)1 << 31;
  if (a->nzcv != b->nzcv) d |= (unsigned __int128)1 << 32;
  if (a->next != b->next) d |= (unsigned __int128)1 << 33;
  if (a->memsum != b->memsum) d |= (unsigned __int128)1 << 35;
  for (int i = 0; i < 32; i++) if (memcmp(a->v[i], b->v[i], 16)) d |= (unsigned __int128)1 << (36 + i);
  return d;
}
static void say(unsigned __int128 d) {
  for (int i = 0; i < 68; i++) if (d >> i & 1) {
    if (i < 31) printf(" x%d", i); else if (i == 31) printf(" sp"); else if (i == 32) printf(" nzcv"); else if (i == 33) printf(" next");
    else if (i == 34) printf(" stop"); else if (i == 35) printf(" memory"); else printf(" v%d", i - 36);
  }
}

// the values that differ, Unicorn's then the other's (the first few)
static void values(const St *e, const St *l, unsigned __int128 d) {
  int k = 0;
  for (int i = 0; i < 68 && k < 3; i++) if (d >> i & 1) {
    k++;
    if (i < 31) printf(" x%d %llx/%llx", i, (unsigned long long)e->x[i], (unsigned long long)l->x[i]);
    else if (i == 32) printf(" nzcv %x/%x", e->nzcv, l->nzcv);
    else if (i == 33) printf(" next %llx/%llx", (unsigned long long)e->next, (unsigned long long)l->next);
    else if (i >= 36) { u64 a[2], b[2]; memcpy(a, e->v[i - 36], 16); memcpy(b, l->v[i - 36], 16);
      printf(" v%d %016llx%016llx/%016llx%016llx", i - 36, (unsigned long long)a[1], (unsigned long long)a[0], (unsigned long long)b[1], (unsigned long long)b[0]); }
  }
}
static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t value(void) {
  static const uint64_t edge[] = {0, 1, 2, 31, 32, 63, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000, 0xffffffff,
    0x7fffffffffffffffull, 0x8000000000000000ull, 0xffffffffffffffffull, 0xffffffff80000000ull};
  uint64_t k = rnd() % 10;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 5) return rnd() & 0xff;
  if (k < 6) return (uint64_t)(int64_t)(int8_t)rnd();
  if (k < 7) return rnd() & 0xffffffff;
  return rnd();
}
// a single's or a double's bits near the edges: zeros, ones, halves (ties), infinities, NaNs quiet and signalling
// with payloads, the largest, subnormals, the integer types' limits
static u32 fbits(void) {
  static const u32 e[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x3f000000, 0x3fc00000, 0x40200000, 0xc0200000, 0x7f800000, 0xff800000,
    0x7fc00000, 0xffc00000, 0x7fc12345, 0x7f800001, 0xffa00000, 0x7fbfffff, 0x7f7fffff, 0xff7fffff, 0x00800000, 0x00000001, 0x807fffff,
    0x4f000000, 0x4effffff, 0xcf000000, 0xcf000001, 0x4f800000, 0x5f000000, 0xdf000000, 0x5f800000, 0x3effffff, 0x4b000001, 0x3f7fffff};
  u32 k = rnd() % 8;
  if (k < 4) return e[rnd() % (sizeof e / sizeof *e)];
  if (k < 6) { float f = (float)((int)(rnd() % 4001) - 2000) / (1 << (rnd() % 4)); u32 b; memcpy(&b, &f, 4); return b; }
  return (u32)rnd();
}
static u64 dbits(void) {
  static const u64 e[] = {0, 0x8000000000000000ull, 0x3ff0000000000000ull, 0xbff0000000000000ull, 0x3fe0000000000000ull, 0x3ff8000000000000ull,
    0x4004000000000000ull, 0xc004000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000000000000ull,
    0x7ff8000012345678ull, 0x7ff0000000000001ull, 0xfff4000000000000ull, 0x7fefffffffffffffull, 0x0010000000000000ull, 0x0000000000000001ull,
    0x41dfffffffc00000ull, 0x41e0000000000000ull, 0xc1e0000000000000ull, 0xc1e0000000200000ull, 0x41efffffffe00000ull, 0x41f0000000000000ull,
    0x43e0000000000000ull, 0x43dfffffffffffffull, 0xc3e0000000000000ull, 0x43f0000000000000ull, 0x3fdfffffffffffffull, 0x4330000000000001ull,
    0x47efffffe0000000ull, 0x47effffff0000000ull, 0x36a0000000000000ull, 0x3810000000000000ull, 0x380fffffffffffffull};
  u64 k = rnd() % 8;
  if (k < 4) return e[rnd() % (sizeof e / sizeof *e)];
  if (k < 6) { double d = (double)((int)(rnd() % 4001) - 2000) / (1 << (rnd() % 4)); u64 b; memcpy(&b, &d, 8); return b; }
  return rnd();
}
// a half's bits near the edges: zeros, ones, ties, the largest, the smallest normal and subnormals, infinities, NaNs
// quiet and signalling with payloads
static u16 hbits(void) {
  static const u16 e[] = {0, 0x8000, 0x3c00, 0xbc00, 0x3800, 0x3e00, 0x4100, 0xc100, 0x7c00, 0xfc00, 0x7e00, 0xfe00, 0x7e55, 0x7c01, 0xfd00,
    0x7dff, 0x7bff, 0xfbff, 0x0400, 0x0001, 0x83ff, 0x03ff, 0x3bff, 0x3c01, 0x5bff, 0x6800, 0x7800, 0x7a00, 0x1400, 0x0200, 0x5640, 0xd640};
  u32 k = rnd() % 8;
  if (k < 4) return e[rnd() % (sizeof e / sizeof *e)];
  return (u16)rnd();
}
// a double near JavaScript's ToInt32's edges: 2^31 and 2^32 and their neighbours, beyond 2^53, 2^63, 2^84 (no low
// 32 bits left), fractions both sides of zero, -0, a subnormal
static u64 jsbits(void) {
  static const double e[] = {2147483647.0, 2147483648.0, -2147483648.0, -2147483649.0, 2147483647.5, -2147483648.5, 4294967295.0, 4294967296.0,
    4294967301.0, -4294967301.0, 9007199254740993.0, 1e19, -1e19, 9223372036854775808.0, 19342813113834066795298816.0, 0.5, -0.5, -1.5, 1.5,
    -0.0, 0x1p-1074, 1e300, 3.0, -7.0, 123456789.75};
  u32 k = rnd() % 4;
  if (k < 2) { u64 b; memcpy(&b, &e[rnd() % (sizeof e / sizeof *e)], 8); return b; }
  if (k < 3) { double d = (double)(i64)rnd() / (double)(1ull << (rnd() % 40)); u64 b; memcpy(&b, &d, 8); return b; }
  return dbits();
}
static void state(const struct Form *f, St *in) {
  memset(in, 0, sizeof *in);
  for (int i = 0; i < 31; i++) in->x[i] = value();
  in->sp = value(); in->nzcv = (unsigned)rnd() & 15;
  for (int r = 0; r < 32; r++) for (int h = 0; h < 2; h++) {
    u64 k = rnd() % 3, b;
    if (k == 0) b = dbits(); else if (k == 1) b = (u64)fbits() << 32 | fbits(); else b = value();
    memcpy(in->v[r] + 8 * h, &b, 8);
  }
  if (is_mem(f)) {
    for (unsigned i = 0; i < DSIZE; i++) mem0[i] = (u8)rnd();
    in->x[4] = DATA + 0x4000 + rnd() % 0x800; in->x[5] = rnd() % 64;
  }
  if (!strcmp(f->group, "half")) {   // halves in every lane of every register; an integer to convert near a half's ties and its largest
    static const u64 ie[] = {2049, 2051, 4097, 65504, 65519, 65520, 0x7fffffff, 0x80000001, 0xffffffffffff0000ull, 0x8010000000000001ull, 0x0000080100000000ull};
    for (int r = 0; r < 32; r++) for (int l = 0; l < 8; l++) { u16 h = hbits(); memcpy(in->v[r] + 2 * l, &h, 2); }
    if (rnd() % 2) in->x[4] = rnd() % 2 ? ie[rnd() % (sizeof ie / sizeof *ie)] : (u64)-(i64)ie[rnd() % (sizeof ie / sizeof *ie)];
  }
  if (!strcmp(f->group, "sat") && rnd() % 2) {   // lanes at saturation's edges, of a size drawn: the smallest, the largest, -1, 0, 1
    int es = 1 << (rnd() % 4); u64 e[] = {1ull << (8 * es - 1), (1ull << (8 * es - 1)) - 1, ~0ull, 0, 1};
    for (int r = 3; r <= 5; r++) for (int l = 0; l < 16 / es; l++) memcpy(in->v[r] + es * l, &e[rnd() % 5], es);
  }
  if (!strncmp(f->text, "fmulx", 5) && rnd() % 2) {   // zeros and infinities (FMULX's 2), as singles or as doubles
    static const u32 es[] = {0, 0x80000000u, 0x7f800000u, 0xff800000u, 0x40000000u};
    static const u64 ed[] = {0, 0x8000000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x4000000000000000ull};
    int d = rnd() % 2;
    for (int r = 4; r <= 5; r++) for (int l = 0; l < (d ? 2 : 4); l++) { if (d) memcpy(in->v[r] + 8 * l, &ed[rnd() % 5], 8); else memcpy(in->v[r] + 4 * l, &es[rnd() % 5], 4); }
  }
  if (!strcmp(f->group, "js")) { u64 b = jsbits(); memcpy(in->v[4], &b, 8); b = jsbits(); memcpy(in->v[31], &b, 8); }
}
static void show(const St *in) {
  for (int i = 0; i < 31; i++) printf(" %llx", (unsigned long long)in->x[i]);
  printf(" sp=%llx nzcv=%x", (unsigned long long)in->sp, in->nzcv);
  for (int r = 3; r <= 6; r++) { u64 lo, hi; memcpy(&lo, in->v[r], 8); memcpy(&hi, in->v[r] + 8, 8); printf(" v%d=%016llx%016llx", r, (unsigned long long)hi, (unsigned long long)lo); }
  printf("\n");
}

int main(int argc, char **argv) {
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) { fprintf(stderr, "usage: fpemu random|runs <vectors per form> [seed] [wasm-results]\n"); return 2; }
  long n = atol(argv[2]); if (argc > 3) seed ^= strtoull(argv[3], 0, 0);
  if (!strcmp(argv[1], "runs")) {   // fpwasm.c's input: the form's index, then its state and memory (mem forms)
    for (unsigned k = 0; k < NF; k++) for (long v = 0; v < n; v++) {
      St in; state(&forms[k], &in); u32 kk = k;
      fwrite(&kk, 4, 1, stdout); fwrite(in.x, 8, 31, stdout); fwrite(&in.sp, 8, 1, stdout); fwrite(&in.nzcv, 4, 1, stdout); fwrite(in.v, 16, 32, stdout);
      if (is_mem(&forms[k])) fwrite(mem0, 1, DSIZE, stdout);
    }
    return 0;
  }
  if (argc > 4 && !(wasm_results = fopen(argv[4], "rb"))) { perror(argv[4]); return 2; }
  if (uc_open(UC_ARCH_ARM64_, UC_MODE_ARM_, &uc)) { fprintf(stderr, "fpemu: uc_open failed\n"); return 2; }
  // (QEMU's max CPU: the arm64e and RCpc forms; its pointer authentication keys are not enabled, as kwemu's)
  if (uc_ctl(uc, UC_CTL_CPU_MODEL_W, UC_CPU_A64_MAX)) { fprintf(stderr, "emu: uc_ctl (the CPU model) failed\n"); return 2; }
  u64 lo = (forms[0].addr & ~0xfffull) - 0x10000, hi = ((forms[NF - 1].addr + 0x1000) & ~0xfffull) + 0x10000;
  uc_mem_map(uc, lo, hi - lo, UC_PROT_ALL_);
  for (unsigned i = 0; i < NF; i++) uc_mem_write(uc, forms[i].addr, &forms[i].word, 4);
  uc_mem_map(uc, DATA, DSIZE, UC_PROT_ALL_);
  unsigned spec_bad = 0, lifted_bad = 0, unlifted = 0, ub = 0, untested = 0, specs = 0; unsigned long long vectors = 0, ustops = 0, stood = 0;
  for (unsigned k = 0; k < NF; k++) {
    ub_what = 0;
    const struct Form *f = &forms[k]; long spec_at = -1, lifted_at = -1; St spec_in, lifted_in, lifted_e, lifted_l; unsigned __int128 spec_d = 0, lifted_d = 0; int trapped = 0, lifted_stmt = 0; long compared = 0;
    specs += f->spec != 0;
    for (long v = 0; v < n; v++) {
      St in; state(f, &in); int by_stmt = 0;
      St e = by_emu(f, &in), l = wasm_results ? by_wasm(f, &in) : by_lifted(f, &in);
      vectors++;
      // where Unicorn stops (an instruction its CPU model lacks: I8MM), a form's statement stands in for it
      if (e.stopped && f->spec) { e = by_spec(f, &in); stood++; by_stmt = 1; }
      else if (e.stopped) { ustops++; continue; }
      compared++;
      if (f->spec) { St s = by_spec(f, &in); unsigned __int128 d = differs(&e, &s); if (d && spec_at < 0) { spec_at = v; spec_in = in; spec_d = d; } }
      if (l.stopped == 2) { trapped = 1; continue; }
      unsigned __int128 d = differs(&e, &l);
      if (d && lifted_at < 0) { lifted_at = v; lifted_in = in; lifted_d = d; lifted_e = e; lifted_l = l; lifted_stmt = by_stmt; }
    }
    if (trapped) { unlifted++; printf("UNLIFTED %s: %s: the lifter does not lift it (it traps)\n", f->name, f->text); }
    if (ub_what) { ub++; printf("UB %s: %s: the lifted C's behaviour is undefined in C (%s)\n", f->name, f->text, ub_what); }
    // a form Unicorn stops on in every vector is compared with nothing: check.sh fails it unless known.txt lists it
    if (n > 0 && !compared) { untested++; printf("UNTESTED %s: %s: Unicorn stops on it in every vector, so nothing was compared\n", f->name, f->text); }
    if (spec_at >= 0) { spec_bad++; printf("SPEC %s: %s: the statement and Unicorn differ (", f->name, f->text); say(spec_d); printf(" ):"); show(&spec_in); }
    if (lifted_at >= 0 && !trapped) { lifted_bad++; printf("LIFTED %s: %s: the lifted C and %s differ (", f->name, f->text, lifted_stmt ? "the statement (Unicorn stopped)" : "Unicorn"); say(lifted_d); printf(" ):"); values(&lifted_e, &lifted_l, lifted_d); printf(" from"); show(&lifted_in); }
  }
  printf("a64 fp%s: %u forms (%u with a statement), %llu vectors (%llu stopped by Unicorn, %llu more where a statement stood in for it); the statements differ from Unicorn in %u forms; the lifted C differs from Unicorn in %u forms, and does not lift %u; its behaviour is undefined in C in %u forms; %u forms are compared with nothing\n",
    wasm_results ? " (the lifted C as wasm)" : "", NF, specs, vectors, ustops, stood, spec_bad, lifted_bad, unlifted, ub, untested);
  return spec_bad ? 1 : 0;
}
