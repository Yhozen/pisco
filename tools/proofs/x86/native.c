// SPDX-License-Identifier: GPL-2.0-or-later
// The test functions of gen.py run three ways on this machine, an x86-64 one: their bytes on the CPU (call.s), the
// specification (x86spec.h, x86sse.h), and the C the lifter wrote for them, compiled for this machine with the real
// rt/cpu.h. A state is all of run.h's Run: the sixteen registers, YMM0-15 and MXCSR.
//
//   native random <vectors per form> [seed]   every form from random states: the specification against the CPU
//                                             (it must agree: the proofs are only as good as it), and the lifted
//                                             C against the CPU (what testing alone finds)
//   native runs <vectors per form> [seed]     the runs random makes, as wasm.c reads them (run.h's records, to
//                                             stdout)
//   native random <n> <seed> <results>        random, with wasm.c's results for those runs (a file or a pipe) in
//                                             place of the lifted C built for this machine
//   native show <form> <vector> [seed]        one of random's states again: what the CPU, the specification and
//                                             the lifted C built for this machine leave
//   native case <form> <r0> ... <r15>         one form from the registers a proof's counterexample names (hex):
//                                             what the CPU, the specification and the lifted C leave
// Exit status 1 when the specification and the CPU differ somewhere.
//
// A LIFTED line names the form and the kind of difference: `nan` when every lane that differs holds a NaN on both
// sides (only the NaN's sign or payload differs), `stop` when one side stops and the other does not, else `result`.
// The lifted C of a form whose vector helpers are wasm SIMD runs as wasm only (stopped 4 here: native_no_wasm).
#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define __asm__(...)   // (rt's and the lifted C's empty asm, a vector in a wasm register "+r", is nothing here)
#include "cpu.h"
#include LIFTED
#undef __asm__
#include "x86spec.h"
#define FORM_TABLE 1
#include GLUE
#include "run.h"
#define COUNT (sizeof forms / sizeof *forms)

void run_native(uint64_t *regs, void (*fn)(void));   // call.s: regs is a Run's r, the vector registers and MXCSR after it
static sigjmp_buf stop;
static void on_fpe(int sig) { (void)sig; siglongjmp(stop, 1); }
void rt_trap(u64 addr) { (void)addr; siglongjmp(stop, 2); }
void rt_unimpl(u64 addr) { (void)addr; siglongjmp(stop, 3); }
void rt_call(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
void rt_dispatch(Cpu *c, u64 t) { (void)c; (void)t; siglongjmp(stop, 3); }
// every function of the stub wasm_simd128.h (native.sh lift): a helper of rt/cpu.h that is wasm SIMD has no body
// for this machine, and the lifted C that reaches one runs as wasm only
void native_no_wasm(void) { siglongjmp(stop, 4); }

static const char *const reg_names[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
// each form's states come from a sequence of their own (the seed and the form's index): `native show` makes one
// again, and a form added to the list changes no other form's states
static uint64_t seed0 = 0x9e3779b97f4a7c15ull, seed;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static void reseed(unsigned k) { seed = seed0 ^ (0xd1b54a32d192ed03ull * (k + 1)); if (!seed) seed = 1; for (int i = 0; i < 4; i++) rnd(); }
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
// a float's bits: the values IEEE arithmetic turns on (zeros, infinities, quiet and signalling NaNs with payloads,
// denormals, the largest and smallest normals, the integer limits a conversion meets, halves for rounding), small
// numbers, numbers near 1, or any
static const uint32_t f32_edge[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x3f000000, 0x3fc00000, 0x40200000, 0xc0200000, 0x3f400000,
  0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x7fc12345, 0xffe00001, 0x7f800001, 0x7fa00000, 0xff812345, 0x7fbfffff,
  0x00000001, 0x007fffff, 0x80000010, 0x00400000, 0x00800000, 0x80800000, 0x7f7fffff, 0xff7fffff, 0x7e800000, 0x7effffff, 0x00800001,
  0x4effffff, 0x4f000000, 0xcf000000, 0xcf000001, 0x5effffff, 0x5f000000, 0xdf000000, 0xdf000001, 0x4b400001, 0x4b000000, 0xcb7fffff,
  0x477fff00, 0x47000000, 0xc7000080, 0x437f0000, 0x43000000};
static const uint64_t f64_edge[] = {0, 0x8000000000000000ull, 0x3ff0000000000000ull, 0xbff0000000000000ull, 0x3fe0000000000000ull,
  0x3ff8000000000000ull, 0x4004000000000000ull, 0xc004000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
  0x7ff8000000000000ull, 0xfff8000000000000ull, 0x7ff8000000012345ull, 0x7ff0000000000001ull, 0x7ff4000000000000ull, 0xfff0000123456789ull,
  0x0000000000000001ull, 0x000fffffffffffffull, 0x8000000000000010ull, 0x0010000000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
  0x41dfffffffc00000ull, 0x41e0000000000000ull, 0xc1e0000000000000ull, 0xc1e0000000200000ull, 0x41dfffffffffffffull, 0xc1e00000001fffffull,
  0x43dfffffffffffffull, 0x43e0000000000000ull, 0xc3e0000000000000ull, 0xc3e0000000000001ull, 0x47efffffe0000000ull, 0x47efffffffffffffull,
  0x36a0000000000000ull, 0x3690000000000001ull, 0x380fffffffffffffull, 0x4330000000000001ull};
static uint32_t f32_value(void) {
  uint64_t k = rnd() % 10;
  if (k < 4) return f32_edge[rnd() % (sizeof f32_edge / sizeof *f32_edge)];
  if (k < 6) { float v = (float)((int)(rnd() % 81) - 40) / (rnd() % 2 ? 1.0f : 4.0f); uint32_t b; memcpy(&b, &v, 4); return b; }
  if (k < 9) return (uint32_t)(rnd() & 0x807fffff) | (uint32_t)(127 - 40 + rnd() % 80) << 23;
  return (uint32_t)rnd();
}
static uint64_t f64_value(void) {
  uint64_t k = rnd() % 10;
  if (k < 4) return f64_edge[rnd() % (sizeof f64_edge / sizeof *f64_edge)];
  if (k < 6) { double v = (double)((int)(rnd() % 81) - 40) / (rnd() % 2 ? 1.0 : 4.0); uint64_t b; memcpy(&b, &v, 8); return b; }
  if (k < 9) return (rnd() & 0x800fffffffffffffull) | (1023 - 80 + rnd() % 160) << 52;
  return rnd();
}
// a vector register's 16 bytes: random; floats or doubles as above; integer lanes of one width at their edges; small
// numbers (shift counts, shuffle indices, a byte's high bit set now and then); or a few values, so that lanes are equal
static void vector(uint8_t v[16]) {
  static const uint64_t ints[] = {0, 1, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000, 0xffffffff, 0x7fffffffffffffffull,
    0x8000000000000000ull, 0xffffffffffffffffull, 0xff80, 0x8080, 0x00ff00ff, 0x0101};
  static const uint32_t few[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7fc00000, 0x7f800000, 0xff800000, 0x00000001, 0x7f800001};
  unsigned k = (unsigned)(rnd() % 7), w = 1u << (rnd() % 4);
  for (unsigned i = 0; i < 16;) {
    uint64_t x; unsigned n;
    switch (k) {
    case 0: x = rnd(); n = 8; break;
    case 1: x = f32_value(); n = 4; break;
    case 2: x = f64_value(); n = 8; break;
    case 3: x = rnd() % 3 ? ints[rnd() % (sizeof ints / sizeof *ints)] : rnd(); n = w; break;
    case 4: x = rnd() % 5 ? rnd() % 70 : (rnd() & 0xff) | 0x80; n = w; break;
    case 5: x = few[rnd() % (sizeof few / sizeof *few)]; n = 4; break;
    default: x = (uint64_t)f32_value() << 32 | f32_value(); n = 8; break;
    }
    memcpy(v + i, &x, n); i += n;
  }
}
// the state a run starts from: random registers; vector registers as vector() makes them, XMM2 now and then equal to
// XMM1 (whole, or lane for lane) and XMM3 to XMM2; MXCSR as the form says (else as at reset: 0x1f80, every exception
// masked, round to nearest)
static Run state(const struct Form *f, unsigned k) {
  Run io; memset(&io, 0, sizeof io); io.form = k; io.mxcsr = f->mxcsr ? f->mxcsr : 0x1f80;
  for (int i = 0; i < 16; i++) io.r[i] = value();
  for (int i = 0; i < 16; i++) { vector(io.x[i]); vector(io.yh[i]); }
  if (rnd() % 8 == 0) { memcpy(io.x[2], io.x[1], 16); memcpy(io.yh[2], io.yh[1], 16); }
  if (rnd() % 8 == 0) { memcpy(io.x[3], io.x[2], 16); memcpy(io.yh[3], io.yh[2], 16); }
  if (rnd() % 8 == 0) for (int b = 0; b < 16; b += 4) if (rnd() % 2) memcpy(io.x[2] + b, io.x[1] + b, 4);
  for (int i = 1; i <= 2; i++) if (rnd() % 4 == 0) memset(io.x[i] + 2 * (rnd() % 8), 0, 2);   // a string's end
  return io;
}

typedef Run Out;   // stopped: 1 #DE on the CPU, 2 rt_trap, 3 another stop of lifted code, 4 lifted C that is wasm SIMD
static Out by_cpu(const struct Form *f, const Run *in) {
  Out o = *in; o.stopped = (u32)sigsetjmp(stop, 1);
  if (!o.stopped) { run_native(o.r, f->native); o.r[4] = in->r[4] + 8; }   // (the test function's ret, on a stack of its own in the other two)
  else { unsigned m = 0x1f80; __asm__ volatile("ldmxcsr %0" : : "m"(m)); }   // (a #DE leaves the state's MXCSR)
  return o;
}
static Out by_lifted(const struct Form *f, const Run *in) {
  static Cpu c;   // (static: what the lifted C wrote before a stop is kept)
  Out o = *in; memset(&c, 0, sizeof c); run_to_cpu(in, &c); o.stopped = (u32)sigsetjmp(stop, 1);
  if (!o.stopped) f->lifted(&c);
  cpu_to_run(&c, &o); return o;
}
// the lifted C's run as wasm.c's build made it (native random ... <results>): the same Out
static FILE *wasm_results;
static Out by_wasm(unsigned k) {
  Run io;
  if (fread(&io, sizeof io, 1, wasm_results) != 1) { fprintf(stderr, "native: wasm.c's results end early\n"); exit(2); }
  if (io.form != k) { fprintf(stderr, "native: wasm.c's results are for other runs\n"); exit(2); }
  return io;
}
static X86 by_spec(const struct Form *f, const Run *in) {
  X86 s; memset(&s, 0, sizeof s); memcpy(s.r, in->r, sizeof s.r);
  for (int i = 0; i < 16; i++) { memcpy(s.x[i], in->x[i], 16); memcpy(s.x[i] + 16, in->yh[i], 16); }
  s.mxcsr = in->mxcsr; f->spec(&s); return s;
}

// ---- comparing ----
// MXCSR's six exception flags (IE DE ZE OE UE PE, bits 0-5) are sticky status that the lifted code does not keep and
// x86sse.h does not compute: they are not compared. The rest of MXCSR is.
#define MXCSR_CARE (~0x3fu)
static uint8_t vbyte(const Run *o, int i, unsigned b) { return b < 16 ? o->x[i][b] : o->yh[i][b - 16]; }
static uint64_t vlane(const Run *o, int i, unsigned bytes, unsigned k) { uint64_t v = 0; for (unsigned b = 0; b < bytes; b++) v |= (uint64_t)vbyte(o, i, k * bytes + b) << 8 * b; return v; }
static uint64_t slane(const X86 *s, int i, unsigned bytes, unsigned k) { uint64_t v = 0; memcpy(&v, &s->x[i][k * bytes], bytes); return v; }
static int is_nan(uint64_t v, unsigned bytes) {
  return bytes == 4 ? (v & 0x7f800000) == 0x7f800000 && (v & 0x7fffff) : (v & 0x7ff0000000000000ull) == 0x7ff0000000000000ull && (v & 0xfffffffffffffull);
}
// within the bound RCPPS and RSQRTPS promise, |relative error| <= 1.5 * 2^-12, of the exact value the specification
// gives; zeros and infinities exactly, a NaN for a NaN
static int near32(uint32_t want, uint32_t got) {
  if (is_nan(want, 4)) return is_nan(got, 4);
  float w, g; memcpy(&w, &want, 4); memcpy(&g, &got, 4);
  if (w == 0 || w - w != 0) return want == got;
  if ((want ^ got) >> 31) return 0;
  return fabs((double)g - (double)w) <= 0x1.8p-12 * fabs((double)w);
}
// how a vector register of a run differs: 0 not; 1 only in NaNs' bits (a NaN on both sides in each lane that differs,
// lanes of the format xfp names); 2 otherwise. Against `other` (the lifted C against the CPU), or the specification
// when other is 0; the specification says which bits are undefined and which lanes are approximate either way
static int vdiff(const Run *o, const Run *other, const X86 *s, int i) {
  if (!s->approx[i] && !memcmp(o->x[i], other ? other->x[i] : s->x[i], 16) && !memcmp(o->yh[i], other ? other->yh[i] : s->x[i] + 16, 16)) return 0;
  unsigned fb = s->xfp[i] / 8, lb = fb ? fb : 1; int kind = 0;
  for (unsigned k = 0; k < 32 / lb; k++) {
    int differs = 0;
    for (unsigned b = k * lb; b < (k + 1) * lb; b++) {
      uint8_t want = other ? vbyte(other, i, b) : s->x[i][b];
      if (!(s->approx[i] >> (b / 4) & 1) && ((vbyte(o, i, b) ^ want) & ~s->xany[i][b])) differs = 1;
    }
    if (differs) kind = kind > 1 || !fb || !is_nan(vlane(o, i, fb, k), fb) || !is_nan(other ? vlane(other, i, fb, k) : slane(s, i, fb, k), fb) ? 2 : 1;
  }
  for (unsigned k = 0; k < 8; k++)   // (an approximate lane is compared with the specification's, from either side)
    if (s->approx[i] >> k & 1 && !near32((uint32_t)slane(s, i, 4, k), (uint32_t)vlane(o, i, 4, k))) kind = 2;
  return kind;
}
// what differs between a run and the specification, outside the bits the manual leaves undefined: a bit per register
// (0-15), bit 16 for a fault on one side only, 17 MXCSR, 32 and up the vector registers
static uint64_t differs(const Out *o, const X86 *s) {
  if ((o->stopped != 0) != (s->fault != 0)) return 1ull << 16;
  if (s->fault) return 0;
  uint64_t d = 0; for (int i = 0; i < 16; i++) if ((o->r[i] ^ s->r[i]) & ~s->any[i]) d |= 1ull << i;
  for (int i = 0; i < 16; i++) if (vdiff(o, 0, s, i)) d |= 1ull << (32 + i);
  if ((o->mxcsr ^ s->mxcsr) & MXCSR_CARE) d |= 1ull << 17;
  return d;
}
// the lifted C against the CPU, on what the manual defines (a run that stops is compared by its stopping): 0 the
// same; 1 different in NaNs' bits only; 2 otherwise. *which: the registers, as differs() numbers them
static int lifted_differs(const Out *l, const Out *cpu, const X86 *s, uint64_t *which) {
  *which = 0;
  if ((l->stopped != 0) != (cpu->stopped != 0)) { *which = 1ull << 16; return 2; }
  if (cpu->stopped) return 0;
  int kind = 0;
  for (int i = 0; i < 16; i++) if ((l->r[i] ^ cpu->r[i]) & ~s->any[i]) { *which |= 1ull << i; kind = 2; }
  for (int i = 0; i < 16; i++) { int k = vdiff(l, cpu, s, i); if (k) { *which |= 1ull << (32 + i); if (k > kind) kind = k; } }
  if ((l->mxcsr ^ cpu->mxcsr) & MXCSR_CARE) { *which |= 1ull << 17; kind = 2; }
  return kind;
}

// ---- showing a run ----
// a vector register as hex, its highest lane first, in lanes of its format (32 bits for integers); with `wide`, the
// upper half of YMM before a `|`
static void print_lanes(const Run *o, const X86 *s, int i, int wide) {
  unsigned lb = s->xfp[i] ? s->xfp[i] / 8 : 4;
  for (int k = (int)((wide ? 32 : 16) / lb) - 1; k >= 0; k--) {
    uint64_t v = o ? vlane(o, i, lb, (unsigned)k) : slane(s, i, lb, (unsigned)k);
    printf("%s%0*llx", wide && k == (int)(16 / lb) - 1 ? "|" : k == (int)((wide ? 32 : 16) / lb) - 1 ? "" : "_", (int)lb * 2, (unsigned long long)v);
  }
}
// the XMM0-3 a run starts from (where the forms keep their operands) and its MXCSR, then each register that differs:
// as the CPU leaves it, as `second` does (0: no second), and as the specification says
static void show(const Run *in, const Out *cpu, const Out *second, const char *second_name, const X86 *s, uint64_t which) {
  printf("  from");
  for (int i = 0; i < 4; i++) { X86 t; memset(&t, 0, sizeof t); t.xfp[i] = s->xfp[i]; printf(" xmm%d=", i); print_lanes(in, &t, i, 0); }
  if (in->mxcsr != 0x1f80) printf(" mxcsr=%x", in->mxcsr);
  printf("\n");
  for (int i = 0; i < 16; i++) if (which >> i & 1) {
    printf("  %-5s the CPU %016llx", reg_names[i], (unsigned long long)cpu->r[i]);
    if (second) printf("  %s %016llx", second_name, (unsigned long long)second->r[i]);
    printf("  the manual %016llx\n", (unsigned long long)s->r[i]);
  }
  if (which >> 16 & 1) printf("  the CPU %s, the manual %s%s%s\n", cpu->stopped ? "raises #DE" : "goes on", s->fault ? "says #DE" : "says no fault",
    second ? ", " : "", second ? (second->stopped ? "the lifted C stops" : "the lifted C goes on") : "");
  if (which >> 17 & 1) { printf("  mxcsr the CPU %x", cpu->mxcsr); if (second) printf("  %s %x", second_name, second->mxcsr); printf("  the manual %x\n", s->mxcsr); }
  for (int i = 0; i < 16; i++) if (which >> (32 + i) & 1) {
    int wide = memcmp(cpu->yh[i], s->x[i] + 16, 16) || (second && memcmp(cpu->yh[i], second->yh[i], 16));
    printf("  xmm%-2d the CPU ", i); print_lanes(cpu, s, i, wide);
    if (second) { printf("  %s ", second_name); print_lanes(second, s, i, wide); }
    printf("  the manual "); print_lanes(0, s, i, wide); printf("\n");
  }
}

static const struct Form *form_named(const char *name) {
  for (unsigned i = 0; i < COUNT; i++) if (!strcmp(forms[i].name, name)) return &forms[i];
  fprintf(stderr, "native: no form %s\n", name); return 0;
}
static int one_case(const char *name, char **hex) {
  const struct Form *f = form_named(name);
  if (!f) return 2;
  Run in; memset(&in, 0, sizeof in); in.mxcsr = 0x1f80;
  for (int i = 0; i < 16; i++) in.r[i] = strtoull(hex[i], 0, 16);
  X86 s = by_spec(f, &in); Out cpu = by_cpu(f, &in), lifted = by_lifted(f, &in);
  printf("%s: %s\n  from", f->name, f->text);
  for (int i = 0; i < 16; i++) if (i != 4 && in.r[i]) printf(" %s=%llx", reg_names[i], (unsigned long long)in.r[i]);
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
  uint64_t a = differs(&cpu, &s), b = differs(&lifted, &s);
  printf("  the CPU %s the manual; the lifted C %s the manual\n", a ? "DIFFERS from" : "agrees with", b ? "DIFFERS from" : "agrees with");
  return 0;
}
// `native show <form> <vector> [seed]`: random's state <vector> of the form, and what each side leaves
static int one_show(const char *name, long v) {
  const struct Form *f = form_named(name);
  if (!f) return 2;
  unsigned k = (unsigned)(f - forms); reseed(k);
  Run io; for (long i = 0; i <= v; i++) io = state(f, k);
  X86 s = by_spec(f, &io); Out cpu = by_cpu(f, &io), lifted = by_lifted(f, &io);
  printf("%s: %s (vector %ld)\n", f->name, f->text, v);
  uint64_t which;
  if (lifted.stopped == 4) { printf("  (its lifted C is wasm SIMD: not run here)\n"); which = differs(&cpu, &s); show(&io, &cpu, 0, "", &s, which); }
  else { lifted_differs(&lifted, &cpu, &s, &which); which |= differs(&cpu, &s) | differs(&lifted, &s); show(&io, &cpu, &lifted, "the lifted C", &s, which); }
  printf("  the CPU %s the manual\n", differs(&cpu, &s) ? "DIFFERS from" : "agrees with");
  return 0;
}

int main(int argc, char **argv) {
  signal(SIGFPE, on_fpe);
  if (argc == 19 && !strcmp(argv[1], "case")) return one_case(argv[2], argv + 3);
  if ((argc == 4 || argc == 5) && !strcmp(argv[1], "show")) { if (argc == 5) seed0 ^= strtoull(argv[4], 0, 0); return one_show(argv[2], atol(argv[3])); }
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) {
    fprintf(stderr, "usage: native random <vectors per form> [seed [results]] | native runs <vectors per form> [seed] | native show <form> <vector> [seed]"
      " | native case <form> <16 registers, hex>\n");
    return 2;
  }
  long n = atol(argv[2]); if (argc > 3) seed0 ^= strtoull(argv[3], 0, 0);
  if (argc > 4 && !(wasm_results = fopen(argv[4], "rb"))) { perror(argv[4]); return 2; }
  if (!strcmp(argv[1], "runs")) {
    setvbuf(stdout, 0, _IOFBF, 1 << 20);
    for (unsigned k = 0; k < COUNT; k++) { reseed(k); for (long v = 0; v < n; v++) { Run io = state(&forms[k], k); fwrite(&io, sizeof io, 1, stdout); } }
    return fflush(stdout) ? 2 : 0;
  }
  static const char *const kinds[] = {"", "nan", "result", "stop"};
  unsigned spec_bad = 0, lifted_bad = 0, nan_only = 0, wasm_only = 0; unsigned long long vectors = 0, faults = 0;
  for (unsigned k = 0; k < COUNT; k++) {
    const struct Form *f = &forms[k]; long spec_at = -1, lifted_at = -1; int worst = 0, skipped = 0;
    static Run spec_in, lifted_in; static Out spec_cpu, l_cpu, l_out; static X86 spec_s, l_s; uint64_t spec_which = 0, l_which = 0;
    reseed(k);
    for (long v = 0; v < n; v++) {
      Run io = state(f, k);
      X86 s = by_spec(f, &io); Out cpu = by_cpu(f, &io);
      vectors++; faults += cpu.stopped != 0;
      uint64_t d = differs(&cpu, &s);
      if (d && spec_at < 0) { spec_at = v; spec_in = io; spec_cpu = cpu; spec_s = s; spec_which = d; }
      Out lifted = wasm_results ? by_wasm(k) : by_lifted(f, &io);
      if (lifted.stopped == 4) { skipped = 1; continue; }
      uint64_t w; int kind = lifted_differs(&lifted, &cpu, &s, &w);
      if (kind == 2 && w == 1ull << 16) kind = 3;
      if (kind > worst && !(worst == 3 && kind == 2)) { worst = kind; lifted_at = v; lifted_in = io; l_cpu = cpu; l_out = lifted; l_s = s; l_which = w; }
    }
    wasm_only += skipped;
    if (spec_at >= 0) {
      spec_bad++; printf("SPEC %s: the specification and the CPU differ, first at vector %ld:", f->name, spec_at);
      for (int i = 0; i < 16; i++) printf(" %llx", (unsigned long long)spec_in.r[i]);
      printf("\n"); if (f->vec) show(&spec_in, &spec_cpu, 0, "", &spec_s, spec_which);
    }
    if (lifted_at >= 0) {
      lifted_bad++; nan_only += worst == 1;
      printf("LIFTED %s %s: the lifted C%s and the CPU differ, at vector %ld:", f->name, kinds[worst], wasm_results ? " as wasm" : "", lifted_at);
      for (int i = 0; i < 16; i++) printf(" %llx", (unsigned long long)lifted_in.r[i]);
      printf("\n"); if (f->vec) show(&lifted_in, &l_cpu, &l_out, wasm_results ? "as wasm" : "the lifted C", &l_s, l_which);
    }
  }
  printf("native: %u forms, %llu vectors (%llu raise #DE); the specification differs from the CPU in %u forms; the lifted C%s differs from the CPU in %u forms (%u in NaNs' bits only)",
    (unsigned)COUNT, vectors, faults, spec_bad, wasm_results ? " as wasm" : "", lifted_bad, nan_only);
  if (wasm_only) printf("; %u forms' lifted C is wasm SIMD, run as wasm only", wasm_only);
  printf("\n");
  return spec_bad ? 1 : 0;
}
