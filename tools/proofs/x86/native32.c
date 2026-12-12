// SPDX-License-Identifier: GPL-2.0-or-later
// The test functions of gen32.py run three ways on this machine: their bytes on the CPU in 32-bit mode (call32.s),
// the specification (x86spec32.h), and the C the lifter wrote for them as a 32-bit program, compiled for this machine
// with the real rt/cpu.h. Built twice by native32.sh: once on the C of the PE32 (a Windows program), once with
// -DGUEST_DOS on the C of the LE (a DOS program: its divide error is the runtime's dos_divide_error, its `ret` reads
// the return address). A run is EAX..EDI and the memory window of run32.h, at the same address on all three sides:
// filled before each run, compared after it, and put back. The x87's state goes with it: control and status words,
// TOP and the eight registers as 80-bit images (the CPU's by fxrstor and fxsave, the lifted C's through rt/cpu.h's
// f80_load and f80_store, the specification's in x87spec.h's soft float).
//
//   native32 random <vectors per form> [seed]            as native.c
//   native32 runs <vectors per form> [seed]              the runs random makes, as wasm32.c reads them (run32.h's
//                                                        records, to stdout)
//   native32 random <n> <seed> <results>                 random, with wasm32.c's results for those runs (a file or
//                                                        a pipe) in place of the lifted C built for this machine
//   native32 case <form> <eax> ... <edi>                 one form from these registers (hex; ESP is the harness's)
//   native32 case <form> @<n> [seed]                     one form from its nth random state (the x87's too)
//   native32 classes <n> [seed [results]]                why each x87 form differs (a diagnostic: nan, range,
//                                                        int64, rc, p24, fprem, fisttp, fscale, trans, other)
// Exit status 1 when the specification and the CPU differ somewhere, 3 when this machine runs no 32-bit code.
//
// A LIFTED line names the form and the worst kind of difference among its runs, worst first: `stop` when one side
// stops and the other does not, `memory` when the window differs (no register), `result` when a register does, then
// the x87's state alone: `x87`, `x87range`, `x87dr`. The x87's registers are compared as doubles: the CPU's value
// rounded to 53 bits (its exponent kept), C1 and the exception flags masked, the tag word not compared; the
// transcendentals within 2^-50. Where a register differs, the specification runs again with each arithmetic result
// rounded as rt/cpu.h's design rounds it (a register is a double; at PC=00 a float after that: fprec): the exact
// result rounded to 53 bits, then at PC=00 to 24, as RC says. `x87dr`: a result was rounded at PC=00 (the control
// word as it stood at that instruction), and the register is that value with the x87's 15-bit exponent (the double
// rounding alone). `x87range`: it is that value with a double's exponent range (and a float's after it at PC=00),
// where the x87's exponent gives another (an overflow, a denormal). A run with both is `x87range`. Any other
// difference in the x87 is `x87`: the control or status word, a transcendental past the bound, a register that
// neither model gives.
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
#include "x87spec.h"
#define FORM_TABLE 1
#include GLUE
#define X87_CPU 1
#include "run32.h"
#define COUNT (sizeof forms / sizeof *forms)

extern uint32_t run32_regs[8], run32_fn;
extern uint8_t run32_fx[512];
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
static uint8_t pristine[WIN_SIZE];                           // win_fill's bytes
static uint8_t fx_tmpl[512] __attribute__((aligned(16)));     // the state fxrstor gives a run: the process's, MXCSR_IN, XMM0-7 zero
static uint64_t seed0 = 0x9e3779b97f4a7c15ull, seed;
static void reseed(unsigned k) { seed = seed0 ^ (0x632be59bd9b4e019ull * (k + 1)); if (!seed) seed = 1; }   // (each form's states its own)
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
// at ESI half the time, x SLOT (an x87 form's operand)
static void state_regs(const struct Form *f, uint32_t in[8]) {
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
    case 'x': in[i] = SLOT; break;
    }
  }
  for (int i = 0; i < 8; i++) if (f->set[i] == 'e' && rnd() % 2) memcpy(&in[i], &before[in[6] - WIN_AT], 4);
  in[4] = ESP_IN;
}

// ---- the x87's values (gen32.py FPU: a kind for ST(0) to ST(3), one for SLOT) ----
static uint64_t bits_of(double d) { uint64_t v; memcpy(&v, &d, 8); return v; }
static double of_bits(uint64_t v) { double d; memcpy(&d, &v, 8); return d; }
static double rnd_unit(void) { return (double)(rnd() >> 11) * 0x1p-53; }   // [0, 1)
// a double of random bits, its exponent from lo to hi
static double rnd_double(int lo, int hi) {
  uint64_t e = (uint64_t)(lo + (int)(rnd() % (uint64_t)(hi - lo + 1)) + 1023);
  return of_bits((rnd() & 0x800fffffffffffffull) | e << 52);
}
static const uint64_t QNAN = 0x7ff8000000000000ull, INDEF = 0xfff8000000000000ull;
// d: a double of a modest size, as a program's values are: exponents within 2^-40 to 2^40 (their products and
// quotients stay within a float's range), small integers and halves for the rounding, zeros and infinities; no NaN
static double x87_d(void) {
  static const double edge[] = {0.0, -0.0, 1.0, -1.0, 0.5, -0.5, 1.5, 2.5, -2.5, 3.0, 0.1, __builtin_inf(), -__builtin_inf(), 0x1p53 + 2,
    3.141592653589793, 0x1.fffffffffffffp-1, 1e10, -1e-10};
  uint64_t k = rnd() % 20;
  if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 7) return (double)((int)(rnd() % 2001) - 1000) / (double)(1 << (rnd() % 3));
  return rnd_double(-40, 40);
}
// N: NaNs half the time (the two a program meets, the default and the indefinite, and others with a payload, quiet
// and signalling), else d
static X80 x87_nan(void) {
  uint64_t k = rnd() % 8, pay = rnd() & 0x3fffffffffffffffull;
  if (k < 4) return xf_from_bits(bits_of(x87_d()), 64);
  if (k < 6) return xf_from_bits(k == 4 ? QNAN : INDEF, 64);
  X80 v = {1ull << 63 | (k == 6 ? 1ull << 62 : 0) | (pay ? pay : 1), (uint16_t)((rnd() % 2) << 15 | 0x7fff)};
  return v;
}
// R: past what d reaches: a double's whole range, its denormals and largest, a float's limits and denormals
static double x87_range(void) {
  static const double edge[] = {1e300, -1e300, 1e-300, 0x1p-1022, -0x1p-1022, 0x1p-1074, 0x1.8p-1070, -0x1.23456p-1050, 0x1.fffffffffffffp1023,
    -0x1.fffffffffffffp1023, 0x1.fffffep127, 0x1p-126, 0x1p-130, 0x1p-149, 1e38, 1e-38, 0x1p63};
  uint64_t k = rnd() % 4;
  if (k < 1) return edge[rnd() % (sizeof edge / sizeof *edge)];
  if (k < 2) return rnd_double(-160, 160);
  return rnd_double(-1022, 1023);
}
// i: what an integer conversion meets: halves, and values at the limits of 16, 32 and 64 bits
static double x87_i(void) {
  static const double base[] = {0, 1, 2, 3, -1, -2, 32767, -32768, 32768, -32769, 65535, 2147483647.0, -2147483648.0, 2147483648.0,
    -2147483649.0, 4294967295.0, 0x1p52, 0x1p53, -0x1p53, 0x1p62, 0x1p63 - 1024, -0x1p63, 0x1p63, 0x1p64, 1e30};
  static const double frac[] = {0, 0.5, -0.5, 0.25, 0.75, -0.75, 0.4999999999999999, 0.5000000000000001};
  uint64_t k = rnd() % 10;
  if (k < 1) return rnd() % 3 == 0 ? of_bits(QNAN) : rnd() % 2 ? __builtin_inf() : -__builtin_inf();
  if (k < 6) { double b = base[rnd() % (sizeof base / sizeof *base)]; return b + frac[rnd() % (sizeof frac / sizeof *frac)]; }
  if (k < 8) return (rnd_unit() * 200 - 100);
  return rnd_double(-3, 66);
}
// the value of ST(i) for a form's kind: t a trigonometric argument (most in [-4, 4], some to 64, the edges pi and
// 2^63 and up, out of range), u [-1, 1] (f2xm1), l ST(0) above 0 and ST(1) modest (fyl2x), p ST(0) within
// 1 - sqrt(2)/2 (fyl2xp1), a a modest pair (fpatan), r a dividend and a divisor whose exponents differ by 0 to 80
// (fprem), s ST(1) a scale, most within 100 (fscale), i, R, N and d as above
static double x87_value(char kind, int st) {
  uint64_t k = rnd() % 20;
  switch (kind) {
  case 't': {
    static const double edge[] = {0.0, -0.0, 3.141592653589793, -3.141592653589793, 1.5707963267948966, 6.283185307179586,
      4.71238898038469, 0.7853981633974483, 1e-20, 0x1p62, 0x1p63, -1e19, 1e300, __builtin_inf()};
    if (k < 3) return edge[rnd() % (sizeof edge / sizeof *edge)];
    if (k < 15) return rnd_unit() * 8 - 4;
    if (k < 18) return rnd_unit() * 128 - 64;
    return rnd_double(-30, 0) * (rnd() % 2 ? 1 : -1);
  }
  case 'u': return k < 2 ? (double[]){0.0, -0.0, 1.0, -1.0, 0.5, 1e-20, -1e-20}[rnd() % 7] : k < 5 ? rnd_double(-40, -1) : rnd_unit() * 2 - 1;
  case 'l':
    if (st == 0) return k < 3 ? (double[]){1.0, 0.0, __builtin_inf(), 2.0, 0.5, 0x1p-1022, 1.0000000000000002, 0.9999999999999999}[rnd() % 8] : fabs(rnd_double(-40, 40));
    return k < 2 ? (double[]){1.0, -1.0, 0.0}[rnd() % 3] : rnd_double(-10, 10);
  case 'p':
    if (st == 0) return k < 3 ? (double[]){0.0, -0.0, 1e-20, -1e-20, 0.29, -0.29}[rnd() % 6] : k < 6 ? rnd_double(-60, -3) : rnd_unit() * 0.58 - 0.29;
    return k < 2 ? (double[]){1.0, -1.0, 0.0}[rnd() % 3] : rnd_double(-10, 10);
  case 'a': return k < 3 ? (double[]){0.0, -0.0, 1.0, -1.0, __builtin_inf(), -__builtin_inf()}[rnd() % 6] : rnd_double(-20, 20);
  case 'r':
    if (k < 2) return (double[]){0.0, -0.0, __builtin_inf(), 1.0, -1.0, 0.5}[rnd() % 6];
    return st == 0 ? rnd_double(-10, 70) : rnd_double(-10, 12);
  case 's':
    if (st == 1) {
      if (k < 3) return (double[]){0.0, -0.0, 0.5, -0.5, __builtin_inf(), -__builtin_inf(), 3000, -3000, 1e5, 1023.5}[rnd() % 10];
      if (k < 12) return (double)((int)(rnd() % 201) - 100);
      return rnd_unit() * 200 - 100;
    }
    return k < 2 ? (double[]){0.0, -0.0, __builtin_inf(), -__builtin_inf(), 0x1p-1060}[rnd() % 5] : rnd_double(-40, 40);
  case 'i': return x87_i();
  case 'R': return x87_range();
  }
  return x87_d();
}
static X80 x80_of(double d) { return xf_from_bits(bits_of(d), 64); }   // (exact; the double NaNs here are quiet)
// M: d, and a quarter of the time the default NaN or the indefinite
static X80 x87_st(char kind, int st) {
  if (kind == 'M' && rnd() % 4 == 0) return x80_of(of_bits(rnd() % 2 ? QNAN : INDEF));
  return kind == 'N' ? x87_nan() : x80_of(x87_value(kind, st));
}
// the bytes at SLOT for a form's kind: 4 a float, 8 a double, e 80 bits (a double, or 64 bits of significand), w i q
// integers of 16, 32 and 64 bits (their limits among them), c a control word (exceptions masked), n a double NaN with a
// payload, quiet or signalling; r random
static void slot_value(char kind, uint8_t slot[SLOT_SIZE]) {
  uint64_t lo = rnd(), hi = rnd(), k = rnd() % 10;
  switch (kind) {
  case '4': {
    static const uint32_t edge[] = {0, 0x80000000u, 0x3f800000u, 0x7f800000u, 0xff800000u, 0x3effffffu, 0x4b000001u, 0x3dcccccdu};
    uint32_t f = k < 3 ? edge[rnd() % (sizeof edge / sizeof *edge)] : (uint32_t)(((rnd() % 80) + 87) << 23) | (uint32_t)(rnd() & 0x807fffffu);
    lo = (lo & ~0xffffffffull) | f; break;
  }
  case '8': lo = bits_of(x87_d()); break;
  case 'e':
    if (k < 6) { X80 v = x80_of(x87_d()); lo = v.m; hi = (hi & ~0xffffull) | v.se; }
    else { lo |= 1ull << 63; hi = (hi & ~0xffffull) | (uint64_t)((rnd() % 2) << 15 | (16383 - 60 + rnd() % 120)); }
    break;
  case 'w': if (k < 3) lo = (lo & ~0xffffull) | (uint16_t)(int16_t)(double[]){0, 1, -1, 32767, -32768, 255}[rnd() % 6]; break;
  case 'i': if (k < 3) lo = (lo & ~0xffffffffull) | (uint32_t)(int32_t)(double[]){0, 1, -1, 2147483647.0, -2147483648.0, 16777217}[rnd() % 6]; else if (k < 6) lo = (lo & ~0xffffffffull) | (uint32_t)(rnd() % 2001 - 1000); break;
  case 'q': {
    static const uint64_t edge[] = {0, 1, ~0ull, 0x7fffffffffffffffull, 0x8000000000000000ull, (1ull << 53) + 1, (1ull << 53) - 1, 1ull << 53, 0xfff0000000000001ull};
    if (k < 3) lo = edge[rnd() % (sizeof edge / sizeof *edge)]; else if (k < 6) lo = rnd() % 1000000; else if (k < 8) lo = (rnd() >> 11) * (rnd() % 2 ? 1 : ~0ull);
    break;
  }
  case 'c': lo = (lo & ~0xffffull) | 0x7f | (uint64_t)(rnd() % 3 == 0 ? 0 : rnd() % 2 ? 2 : 3) << 8 | (rnd() % 4) << 10 | (rnd() % 2) << 12; break;
  case 'n': {
    uint64_t pay = rnd() & 0x7ffffffffffffull;
    lo = k < 2 ? bits_of(x87_d()) : (rnd() % 2) << 63 | 0x7ff0000000000000ull | (rnd() % 2 ? 0x8000000000000ull : 0) | (pay ? pay : 1);
    break;
  }
  }
  memcpy(slot, &lo, 8); memcpy(slot + 8, &hi, 8);
}
// a run's state: the registers, and for an x87 form the FPU and SLOT (TOP random, ST(0) to ST(3) valid, C0 to C3
// random); another form's SLOT is the window's own bytes
static void state(const struct Form *f, Run32 *io) {
  state_regs(f, io->r);
  memcpy(io->slot, pristine + (SLOT - WIN_AT), SLOT_SIZE);
  io->fcw = 0x27f; io->fsw = 0; io->valid = 0;
  for (int i = 0; i < 8; i++) { X80 z = xf_zero(0); memcpy(io->st[i], &z.m, 8); memcpy(io->st[i] + 8, &z.se, 2); }
  if (!f->fcw) return;
  io->fcw = f->fcw;
  io->fsw = (uint16_t)((rnd() % 8) << 11 | (rnd() & 0x4500));   // (C1 0: an instruction that sets it to 0 leaves it so)
  io->valid = 0x0f;
  for (int i = 0; i < 8; i++) { X80 v = i < 4 ? x87_st(f->fpu[0], i) : x80_of(x87_d()); memcpy(io->st[i], &v.m, 8); memcpy(io->st[i] + 8, &v.se, 2); }
  if (f->fpu[1] != '-') slot_value(f->fpu[1], io->slot);
}
// SLOT's bytes for this run, in the window and in what it is compared with
static void start_run(const Run32 *io) { memcpy(before + (SLOT - WIN_AT), io->slot, SLOT_SIZE); memcpy(win + (SLOT - WIN_AT), io->slot, SLOT_SIZE); }
static X80 st_of(const uint8_t b[10]) { X80 v; memcpy(&v.m, b, 8); memcpy(&v.se, b + 8, 2); return v; }

// how the lifted C differs from the CPU in a run, the worse the larger (the LIFTED line's kind: above)
enum { K_SAME, K_DR, K_RANGE, K_X87, K_RESULT, K_MEMORY, K_STOP };
static const char *const kinds[] = {"", "x87dr", "x87range", "x87", "result", "memory", "stop"};

// stopped: 1 #DE on the CPU, 2 rt_trap, 3 another stop, 4 another signal, 5 a trap as wasm; same: no byte of the
// window changed (m not kept), else m is the window as the run left it
typedef struct { uint64_t r[8]; int stopped, same; uint8_t m[WIN_SIZE]; uint16_t fcw, fsw; uint8_t tag; X80 st[8]; } Out;   // (tag: R0..R7, the CPU's)
static const uint8_t *mem_of(const Out *o) { return o->same ? before : o->m; }
// after a run: the window as it was left, put back as it was
static void keep(Out *o) {
  o->same = win_same(win, before);
  if (!o->same) { memcpy(o->m, win, WIN_SIZE); memcpy(win, before, WIN_SIZE); }
}
static void by_cpu(const struct Form *f, const Run32 *io, Out *o) {
  for (int i = 0; i < 8; i++) run32_regs[i] = io->r[i];
  run32_regs[4] = ESP_IN; run32_fn = f->at;
  // the FPU as fxrstor takes it: the abridged tag word has a bit for each physical register R0..R7
  unsigned top = (io->fsw >> 11) & 7; uint8_t tag = 0;
  for (unsigned i = 0; i < 8; i++) if ((io->valid >> i) & 1) tag |= (uint8_t)(1u << ((top + i) & 7));
  memcpy(run32_fx, fx_tmpl, 512); memcpy(run32_fx, &io->fcw, 2); memcpy(run32_fx + 2, &io->fsw, 2); run32_fx[4] = tag;
  for (int i = 0; i < 8; i++) { memset(run32_fx + 32 + 16 * i, 0, 16); memcpy(run32_fx + 32 + 16 * i, io->st[i], 10); }
  o->stopped = sigsetjmp(stop, 1);
  if (!o->stopped) run32(); else run32_segments();
  for (int i = 0; i < 8; i++) o->r[i] = run32_regs[i];
  memcpy(&o->fcw, run32_fx, 2); memcpy(&o->fsw, run32_fx + 2, 2); o->tag = run32_fx[4];
  for (int i = 0; i < 8; i++) o->st[i] = st_of(run32_fx + 32 + 16 * i);
  memcpy(win + (ESP_IN - WIN_AT), before + (ESP_IN - WIN_AT), 4);   // (run32's own return address)
  keep(o);
}
static void by_lifted(const struct Form *f, const Run32 *io, Out *o) {
  static Cpu c; memset(&c, 0, sizeof c);   // (static: what the lifted C wrote before a stop is kept)
  for (int i = 0; i < 8; i++) c.r[i] = io->r[i];
  c.r[4] = ESP_IN;
  x87_to_cpu(&c, io);
  o->stopped = sigsetjmp(stop, 1);
  if (!o->stopped) f->lifted(&c);
  for (int i = 0; i < 8; i++) o->r[i] = c.r[i];
  static Run32 out; x87_from_cpu(&c, &out);
  o->fcw = out.fcw; o->fsw = out.fsw; o->tag = 0;
  for (int i = 0; i < 8; i++) o->st[i] = st_of(out.st[i]);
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
  o->fcw = wasm_io.fcw; o->fsw = wasm_io.fsw; o->tag = 0;
  for (int i = 0; i < 8; i++) o->st[i] = st_of(wasm_io.st[i]);
}
// wasm32.c's window against one: K_MEMORY when they differ
static int wasm_differs_m(const uint8_t *m) {
  uint32_t none[1], nd = win_diff(m, before, none, 0);
  return wasm_io.nd != nd || (nd && wasm_io.hash != win_hash(m)) ? K_MEMORY : K_SAME;
}
static int wasm_differs(const Out *cpu) { return cpu->same ? (wasm_io.nd ? K_MEMORY : K_SAME) : wasm_differs_m(cpu->m); }
static uint8_t spec_m[WIN_SIZE];
static X86 by_spec(const struct Form *f, const Run32 *io) {
  X86 s; memset(&s, 0, sizeof s); for (int i = 0; i < 8; i++) s.r[i] = io->r[i];
  s.r[4] = ESP_IN; memcpy(spec_m, before, WIN_SIZE); x32_m = spec_m; x32_m_at = WIN_AT; x32_m_size = WIN_SIZE; x32_m_out = 0;
  memset(&xf, 0, sizeof xf);
  xf.cw = io->fcw; xf.sw = io->fsw & ~0x3800; xf.top = (io->fsw >> 11) & 7; xf.sw_any = 0x027f;   // (C1 and the exception flags)
  for (unsigned i = 0; i < 8; i++) { unsigned p = (xf.top + i) & 7; xf.r[p] = st_of(io->st[i]); xf.valid[p] = (io->valid >> i) & 1; }
  f->spec(&s); return s;
}
// ---- the x87 compared: the control word, the status word but what the specification leaves (sw_any), and each
// register that holds a value, by the CPU's tag word ----
static int x80_same(X80 a, X80 b) { return a.m == b.m && a.se == b.se; }
// within 2^-bits of the larger, for a transcendental (both finite)
static int x80_close(X80 a, X80 b, int bits) {
  if (x80_same(a, b)) return 1;
  int ca = xf_class(a), cb = xf_class(b);
  if ((ca != XF_NORM && ca != XF_DEN) || (cb != XF_NORM && cb != XF_DEN)) return 0;
  long double x = xf_ld(a), y = xf_ld(b), m = fabsl(x) > fabsl(y) ? fabsl(x) : fabsl(y);
  return fabsl(x - y) <= ldexpl(m, -bits);
}
// the CPU's register as the lifted C's double would hold it: rounded to 53 bits (to nearest), its exponent kept (so a
// value beyond a double's range differs); a NaN's significand cut to 53 bits
static X80 x80_at53(X80 v) {
  int c = xf_class(v);
  if (c == XF_NAN) { v.m &= ~0x7ffull; return v; }
  if (c != XF_NORM && c != XF_DEN) return v;
  int32_t e; uint64_t m; xf_unpack(v, &e, &m);
  return xf_pack80(xf_round(xf_sign(v), e, (xu128)m << 64, 53, 0, -16382, 16383), 53);
}
static int x87_spec_differs(const struct Form *f, const Out *o) {
  if (!f->fcw || o->stopped) return 0;
  if (o->fcw != xf.cw || ((o->fsw ^ xf_sw()) & ~xf.sw_any)) return 1;
  for (unsigned p = 0; p < 8; p++) {
    if (((o->tag >> p) & 1) != xf.valid[p]) return 1;
    if (!xf.valid[p] || xf.loose[p] == 2) continue;
    X80 c = o->st[(p - xf.top) & 7];
    if (xf.loose[p] ? !x80_close(c, xf.r[p], XF_LOOSE) : !x80_same(c, xf.r[p])) return 1;
  }
  return 0;
}
// ---- why the lifted C's x87 differs: the specification run again with its arithmetic's results rounded as
// rt/cpu.h's design rounds them (x87spec.h xf_reg_as): from the exact result to a double, then at PC=00 to a float
// (fprec). Its inputs are the CPU's: a form whose operands a double cannot hold (80 bits, 64-bit integers) is not
// modelled, and differs as `x87` ----
// a rounded value in the 80-bit format, whatever range it was rounded in (a double's or a float's denormal is a
// normal value there, as f80_store makes it)
static X80 x80_of_xr(XR r, unsigned prec) {
  if (r.inf) return xf_inf(r.sign);
  if (!r.n) return xf_zero(r.sign);
  int msb = 63 - __builtin_clzll(r.n);   // (r.n * 2^(r.e - prec + 1))
  X80 v = {r.n << (63 - msb), (uint16_t)(r.sign << 15 | (r.e - (int32_t)prec + 1 + msb + 16383))};
  return v;
}
static int as_narrow;   // 0: the x87's exponents (15 bits); 1: a double's, then a float's
static int as_p24;      // set when a result was rounded at PC=00, as the control word stood then
// sig * 2^(e - 127) rounded to 53 bits, then at PC=00 to 24, each as the CPU's RC says. (rt/cpu.h rounds to nearest
// whatever RC says, which is a class of its own, listed by form: under another RC this is not the lifted C's
// rounding, and a form there gives no x87dr or x87range)
static X80 reg_as_lifted(int sign, int32_t e, xu128 sig) {
  if (!sig) return xf_zero(sign);
  int z = xf_clz128(sig); sig <<= z; e -= z;
  XR r = xf_round(sign, e, sig, 53, xf_rc(), as_narrow ? -1022 : -16382, as_narrow ? 1023 : 16383);
  if (xf_prec() == 24) as_p24 = 1;
  if (xf_prec() != 24 || r.inf || !r.n) return x80_of_xr(r, 53);
  int msb = 63 - __builtin_clzll(r.n);   // (r.n * 2^(r.e - 52), as sig * 2^(e - 127) with sig's bit 127 set)
  r = xf_round(sign, r.e - 52 + msb, (xu128)r.n << (127 - msb), 24, xf_rc(), as_narrow ? -126 : -16382, as_narrow ? 127 : 16383);
  return x80_of_xr(r, 24);
}
// ST(0) to ST(7) as the specification leaves them with reg_as_lifted; the manual's run (xf, the window the
// specification wrote) kept. Returns whether a result was rounded at PC=00 (the control word as it stood at that
// instruction, not only the form's first)
static int spec_as_lifted(const struct Form *f, const Run32 *io, int narrow, X80 st[8]) {
  static __typeof__(xf) manual; static uint8_t m[WIN_SIZE]; int out = x32_m_out;
  manual = xf; memcpy(m, spec_m, WIN_SIZE);
  as_narrow = narrow; as_p24 = 0; xf_reg_as = reg_as_lifted; (void)by_spec(f, io); xf_reg_as = 0;
  for (unsigned i = 0; i < 8; i++) st[i] = xf.r[(xf.top + i) & 7];
  xf = manual; memcpy(spec_m, m, WIN_SIZE); x32_m_out = out;
  return as_p24;
}
// the lifted C's against the CPU's, as doubles (a transcendental within LIFTED_LOOSE bits): K_SAME, or the worst of
// the registers that differ: K_DR, K_RANGE or K_X87 (above). wide, narrow: ST(0) to ST(7) as rt/cpu.h's design gives
// them, with the x87's exponents and with a double's and a float's (filled when a register differs)
#define LIFTED_LOOSE 50
static int x87_lifted_differs(const struct Form *f, const Run32 *io, const Out *l, const Out *cpu, X80 wide[8], X80 narrow[8]) {
  if (!f->fcw) return K_SAME;
  if (l->fcw != cpu->fcw || ((l->fsw ^ cpu->fsw) & ~xf.sw_any)) return K_X87;
  unsigned top = (cpu->fsw >> 11) & 7; int k = K_SAME, p24 = 0, modelled = 0;
  for (unsigned i = 0; i < 8; i++) {
    unsigned p = (top + i) & 7;
    if (!((cpu->tag >> p) & 1) || xf.loose[p] == 2) continue;
    X80 c = x80_at53(cpu->st[i]);
    if (xf.loose[p] ? x80_close(l->st[i], c, LIFTED_LOOSE) : x80_same(l->st[i], c)) continue;
    if (xf.loose[p]) return K_X87;
    if (!modelled++) { p24 = spec_as_lifted(f, io, 0, wide); spec_as_lifted(f, io, 1, narrow); }
    // (only at PC=00 does the lifted C round twice; at PC=10 the model with the x87's exponents is the CPU's value)
    if (p24 && x80_same(l->st[i], wide[i])) { if (k < K_DR) k = K_DR; }
    else if (x80_same(l->st[i], narrow[i]) && !x80_same(narrow[i], wide[i])) k = K_RANGE;
    else return K_X87;
  }
  return k;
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
// the lifted C against the CPU: K_SAME, the x87 alone (K_DR, K_RANGE, K_X87), K_RESULT a register, K_MEMORY the
// window, K_STOP a stop on one side only (or a stop that is not #DE)
static X80 st_wide[8], st_narrow[8];   // (x87_lifted_differs's)
static int lifted_differs(const struct Form *f, const Run32 *io, const Out *l, const Out *cpu, const X86 *s, int as_wasm) {
  if ((l->stopped != 0) != (cpu->stopped != 0) || l->stopped > 2) return K_STOP;
  if (cpu->stopped) return K_SAME;
  for (int i = 0; i < 8; i++) if ((l->r[i] ^ cpu->r[i]) & ~s->any[i]) return K_RESULT;
  int m = as_wasm ? wasm_differs(cpu) : l->same && cpu->same ? K_SAME : memcmp(mem_of(l), mem_of(cpu), WIN_SIZE) ? K_MEMORY : K_SAME;
  return m ? m : x87_lifted_differs(f, io, l, cpu, st_wide, st_narrow);
}
static const char *stop_name(int s) { return s == 1 ? "raises #DE" : s == 2 ? "stops (#DE)" : s == 3 ? "stops (another stop)" : s == 4 ? "faults (a signal not #DE)" : s == 5 ? "traps (wasm)" : "goes on"; }
static const struct Form *form_named(const char *name) { for (unsigned i = 0; i < COUNT; i++) if (!strcmp(forms[i].name, name)) return &forms[i]; return 0; }
static void start_form(const struct Form *f) { win_at(before, f->at); win_at(win, f->at); }

static void show_x80(const char *who, X80 v, int mark) {
  printf("  %-13s %04x %016llx  %-26.19Lg%s\n", who, v.se, (unsigned long long)v.m, xf_ld(v), mark ? "  <" : "");
}
// one state: the registers given (hex; an x87 form's FPU and SLOT as its first state has them), or @<n> [seed]: the
// form's n-th state from the seed (as a LIFTED line says "at vector n"; random's seed, default 0)
static int one_case(const char *name, char **arg, int nargs) {
  const struct Form *f = form_named(name);
  if (!f) { fprintf(stderr, "native32: no form %s\n", name); return 2; }
  start_form(f); reseed((unsigned)(f - forms));
  static Run32 io; memset(&io, 0, sizeof io);
  long nth = nargs <= 2 && arg[0][0] == '@' ? atol(arg[0] + 1) : 0;
  for (long v = 0; v <= nth; v++) state(f, &io);
  if (nargs == 8) for (int i = 0; i < 8; i++) io.r[i] = (uint32_t)strtoull(arg[i], 0, 16);
  io.r[4] = ESP_IN;
  start_run(&io);
  static Out cpu, lifted; X86 s = by_spec(f, &io); by_cpu(f, &io, &cpu); by_lifted(f, &io, &lifted);
  printf("%s: %s\n  from", f->name, f->text);
  for (int i = 0; i < 8; i++) if (i != 4) printf(" %s=%x", reg_names[i], io.r[i]);
  printf("\n  the CPU %s, the manual %s, the lifted C %s\n", stop_name(cpu.stopped), s.fault ? "says #DE" : "says no fault", stop_name(lifted.stopped));
  for (int i = 0; i < 8; i++) {
    uint64_t care = ~s.any[i];
    printf("  %-3s  the CPU %08llx  the manual %08llx  the lifted C %08llx%s\n", reg_names[i], (unsigned long long)cpu.r[i], (unsigned long long)s.r[i],
      (unsigned long long)lifted.r[i], ((cpu.r[i] ^ s.r[i]) & care) || ((lifted.r[i] ^ s.r[i]) & care) ? "  <" : "");
  }
  printf("  (EAX: AH the flags SF ZF - AF - PF - CF, AL OF; EBP: EAX after the instruction, or the branch taken)\n");
  if (f->fcw) {
    printf("  x87 in: control word %04x, status word %04x (TOP %u), ST(0) to ST(3) hold values\n", io.fcw, io.fsw, (io.fsw >> 11) & 7);
    for (int i = 0; i < 4; i++) { char w[16]; snprintf(w, sizeof w, "ST(%d)", i); show_x80(w, st_of(io.st[i]), 0); }
    printf("  x87 out: control word  the CPU %04x  the manual %04x  the lifted C %04x\n", cpu.fcw, xf.cw, lifted.fcw);
    printf("           status word   the CPU %04x  the manual %04x  the lifted C %04x  (not compared: %04x)\n", cpu.fsw, xf_sw(), lifted.fsw, xf.sw_any);
    unsigned top = (cpu.fsw >> 11) & 7, modelled = 0; X80 wide[8], narrow[8];
    spec_as_lifted(f, &io, 0, wide); spec_as_lifted(f, &io, 1, narrow);
    for (unsigned i = 0; i < 8; i++) {
      unsigned p = (top + i) & 7;
      if (!((cpu.tag >> p) & 1) && !xf.valid[(xf.top + i) & 7]) continue;
      X80 m = xf.r[(xf.top + i) & 7]; int loose = xf.loose[(xf.top + i) & 7];
      printf("  ST(%u)%s%s\n", i, (cpu.tag >> p) & 1 ? "" : " (empty on the CPU)", loose == 1 ? " (within the bound)" : loose == 2 ? " (undefined)" : "");
      show_x80("the CPU", cpu.st[i], 0);
      show_x80("the manual", m, (cpu.tag >> p) & 1 && loose != 2 && (loose ? !x80_close(cpu.st[i], m, XF_LOOSE) : !x80_same(cpu.st[i], m)));
      show_x80("the CPU at 53", x80_at53(cpu.st[i]), 0);
      int bad = (cpu.tag >> p) & 1 && loose != 2 && (loose ? !x80_close(lifted.st[i], x80_at53(cpu.st[i]), LIFTED_LOOSE) : !x80_same(lifted.st[i], x80_at53(cpu.st[i])));
      show_x80("the lifted C", lifted.st[i], bad);
      // (where the lifted C differs: what rt/cpu.h's design gives, x87_lifted_differs)
      if (bad && !loose) { show_x80("rt/cpu.h's", wide[i], 0); show_x80("  narrower", narrow[i], 0); modelled = 1; }
    }
    if (modelled) printf("  (rt/cpu.h's: the manual's exact result rounded to 53 bits, then at PC=00 to 24; narrower: so with a double's exponents, then a float's)\n");
    if (xf.oom) printf("  the manual's model was left: a stack fault, or an underflow below the 80-bit format's normals\n");
  }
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
  unsigned d1 = differs(&cpu, &s) || x87_spec_differs(f, &cpu);
  int d2 = lifted_differs(f, &io, &lifted, &cpu, &s, 0);
  printf("  the CPU %s the manual; the lifted C %s the CPU%s%s%s\n", d1 ? "DIFFERS from" : "agrees with", d2 ? "DIFFERS from" : "agrees with",
    d2 ? " (" : "", kinds[d2], d2 ? ")" : "");
  return 0;
}

// native32 classes: why the lifted C's x87 differs from the CPU's in a run, the first reason that fits (a guess for
// the list's reasons, not a test): a NaN on either side or in the operands; a value past a double's range (a float's
// at 24 bits); 64-bit integers past 2^53; the rounding control other than to nearest; 24 bits; then by the form
static const char *const why_names[] = {"nan", "range", "int64", "rc", "p24", "fprem", "fisttp", "fscale", "trans", "other"};
enum { W_NAN, W_RANGE, W_INT64, W_RC, W_P24, W_FPREM, W_FISTTP, W_FSCALE, W_TRANS, W_OTHER, W_N };
static int out_of(X80 v, int p24) {
  int c = xf_class(v);
  if (c != XF_NORM && c != XF_DEN) return 0;
  int32_t e; uint64_t m; xf_unpack(v, &e, &m);
  return p24 ? e > 127 || e < -126 : e > 1023 || e < -1022;
}
static int why(const struct Form *f, const Run32 *io, const Out *l, const Out *cpu) {
  int p24 = ((f->fcw >> 8) & 3) == 0, nan = 0, range = 0, regs = 0;
  // the registers that differ
  unsigned top = (cpu->fsw >> 11) & 7;
  for (unsigned i = 0; i < 8; i++) {
    unsigned p = (top + i) & 7;
    if (!((cpu->tag >> p) & 1) || xf.loose[p] == 2 || x80_same(l->st[i], x80_at53(cpu->st[i]))) continue;
    regs = 1; nan |= xf_class(cpu->st[i]) == XF_NAN || xf_class(l->st[i]) == XF_NAN; range |= out_of(cpu->st[i], p24);
  }
  // else what went in: ST(0) and SLOT
  char k = f->fpu[1]; uint64_t sv; memcpy(&sv, io->slot, 8);
  if (!regs) {
    X80 v = st_of(io->st[0]); nan |= xf_class(v) == XF_NAN; range |= out_of(v, 0);
    if (k == '8' || k == 'n') nan |= ((sv >> 52) & 0x7ff) == 0x7ff && (sv << 12);
    if (k == '4') nan |= ((sv >> 23) & 0xff) == 0xff && (sv & 0x7fffff);
    if (k == 'e') { X80 e = st_of(io->slot); nan |= xf_class(e) == XF_NAN; range |= out_of(e, 0) || (e.m & 0x7ff); }
  }
  if (nan) return W_NAN;
  if (range) return W_RANGE;
  if (k == 'q') return W_INT64;
  if (strstr(f->name, "fprem")) return W_FPREM;
  if (strstr(f->name, "fisttp")) return W_FISTTP;
  if (strstr(f->name, "fscale")) return W_FSCALE;
  if (!strcmp(f->group, "x87trans")) return W_TRANS;
  if ((f->fcw >> 10) & 3) return W_RC;
  if (p24) return W_P24;
  return W_OTHER;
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
  win_fill(before); memcpy(win, before, WIN_SIZE); memcpy(pristine, before, WIN_SIZE);
  // what fxrstor gives a run beside the FPU: this process's state, MXCSR as the lifted C has it, XMM0-7 zero
  __asm__ volatile("fxsave %0" : "=m"(fx_tmpl));
  { uint32_t mx = MXCSR_IN; memcpy(fx_tmpl + 24, &mx, 4); memset(fx_tmpl + 160, 0, 128); }
  // can this kernel run 32-bit code at all (IA32 emulation)? the first form, once
  { static Run32 io; static Out o; start_form(&forms[0]); io.fcw = 0x27f; by_cpu(&forms[0], &io, &o);
    if (o.stopped == 4) { printf("native32: this kernel runs no 32-bit code (IA32 emulation is off)\n"); return 3; } }
  if (argc == 5 && !strcmp(argv[1], "case") && argv[3][0] == '@') seed0 ^= strtoull(argv[4], 0, 0);
  if ((argc == 11 || argc == 4 || (argc == 5 && argv[3][0] == '@')) && !strcmp(argv[1], "case")) return one_case(argv[2], argv + 3, argc - 3);
  int classes = argc > 1 && !strcmp(argv[1], "classes");
  if (classes) argv[1] = "random";
  if (argc < 3 || (strcmp(argv[1], "random") && strcmp(argv[1], "runs"))) {
    fprintf(stderr, "usage: native32 random <vectors per form> [seed [results]] | native32 runs <vectors per form> [seed] | native32 case <form> <8 registers, hex> | native32 case <form> @<vector> [seed]\n");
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
        Run32 io; memset(&io, 0, sizeof io); io.form = k; state(&forms[k], &io);
        fwrite(&io, sizeof io, 1, stdout);
#ifdef GUEST_DOS
        start_run(&io);
        X86 s = by_spec(&forms[k], &io);
        if (s.fault) { io.resume = 1; fwrite(&io, sizeof io, 1, stdout); }
#endif
      }
    }
    return fflush(stdout) ? 2 : 0;
  }
  unsigned spec_bad = 0, lifted_bad = 0, outside = 0; unsigned long long vectors = 0, faults = 0;
  static Out cpu, lifted;
  for (unsigned k = 0; k < COUNT; k++) {
    const struct Form *f = &forms[k]; long spec_at = -1, lifted_at = -1; int worst = 0; uint32_t spec_in[8], lifted_in[8];
    start_form(f); reseed(k);
    long why_n[W_N] = {0}, why_at[W_N];
    for (long v = 0; v < n; v++) {
      static Run32 io; state(f, &io); start_run(&io);
      const uint32_t *in = io.r;
      X86 s = by_spec(f, &io); by_cpu(f, &io, &cpu);
      vectors++; faults += cpu.stopped != 0;
      if (x32_m_out || xf.oom) outside++;
      if ((cpu.stopped > 1 || x32_m_out || xf.oom || differs(&cpu, &s) || x87_spec_differs(f, &cpu)) && spec_at < 0) { spec_at = v; memcpy(spec_in, in, sizeof spec_in); }
      if (wasm_results) by_wasm(k, 0, &lifted); else by_lifted(f, &io, &lifted);
      int kind = lifted_differs(f, &io, &lifted, &cpu, &s, wasm_results != 0);
      if (kind > worst) { worst = kind; lifted_at = v; memcpy(lifted_in, in, sizeof lifted_in); }
      if (classes && kind && f->fcw) { int w = why(f, &io, &lifted, &cpu); if (!why_n[w]++) why_at[w] = v; }
#ifdef GUEST_DOS
      // the divide error's handler resumes after the instruction: the specification of a fault changes nothing, and
      // the test function's end runs from there
      if (s.fault) {
        dos_resume = 1;
        if (wasm_results) by_wasm(k, 1, &lifted); else by_lifted(f, &io, &lifted);
        dos_resume = 0;
        int bad = lifted.stopped != 0 ? K_STOP : K_SAME;
        for (int i = 0; i < 8; i++) if (!bad && ((lifted.r[i] ^ s.r[i]) & ~s.any[i])) bad = K_RESULT;
        if (!bad && (wasm_results ? wasm_differs_m(spec_m) : memcmp(mem_of(&lifted), spec_m, WIN_SIZE) != 0)) bad = K_MEMORY;
        if (bad > worst) { worst = bad; lifted_at = v; memcpy(lifted_in, in, sizeof lifted_in); }
      }
#endif
    }
    if (spec_at >= 0) { spec_bad++; printf("SPEC %s: the specification and the CPU differ, first at vector %ld:", f->name, spec_at); for (int i = 0; i < 8; i++) printf(" %x", spec_in[i]); printf("\n"); }
    if (lifted_at >= 0) {
      lifted_bad++;
      printf("LIFTED %s %s: the lifted C%s and the CPU differ, at vector %ld:", f->name, kinds[worst], wasm_results ? " as wasm" : "", lifted_at);
      for (int i = 0; i < 8; i++) printf(" %x", lifted_in[i]);
      printf("\n");
      if (classes) for (int w = 0; w < W_N; w++) if (why_n[w]) printf("  %s: %ld runs, first @%ld\n", why_names[w], why_n[w], why_at[w]);
    }
  }
  if (outside) printf("native32: the specification reached outside the memory window or its x87 model in %u runs: a form's registers or values are wrong\n", outside);
  printf("native32: %u forms, %llu vectors (%llu raise #DE", (unsigned)COUNT, vectors, faults);
#ifdef GUEST_DOS
  printf(", run again with the handler resuming after the instruction");
#endif
  printf("); the specification differs from the CPU in %u forms; the lifted C%s differs from the CPU in %u forms\n", spec_bad, wasm_results ? " as wasm" : "", lifted_bad);
  return spec_bad ? 1 : 0;
}
