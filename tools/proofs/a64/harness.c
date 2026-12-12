// SPDX-License-Identifier: GPL-2.0-or-later
// The statement CBMC proves for each A64 instruction form of gen.py (tools/proofs/run.sh a64):
//
//   for every value of X0-X30, SP and NZCV, the C the lifter wrote for the form's word (`lifter --a64-one`, with the
//   real rt/linux-a64/a64.h) leaves X0-X30, SP, NZCV, the next pc and the memory as the Arm ARM says (a64spec.h), for
//   every content of the memory and every address below 4 GiB (the lifted code's memory is 32 bits; below); it does not
//   stop (trap: a form the lifter does not lift); and no step of it is undefined in C (CBMC's own checks: a signed
//   overflow, a shift by the width or more, a division by zero).
//
// Nothing here is a copy of PISCO's code.
#include "a64.h"
// Memory: one instruction reads or writes at most 32 bytes (STZ2G), so the memory is a window of 64 bytes at any
// address B_ (below 4 GiB, as the lifted code's memory is), with any content. The specification's accesses are assumed to be
// in it; one of the lifted code's outside it fails the proof (it reads or writes where the manual does not).
static u32 B_; static u8 W_[64], W0_[64];
static u8 *a_byte_(u32 a) { __CPROVER_assume((u32)(a - B_) < 64); return &W_[(u32)(a - B_)]; }
#define A_BYTE(a) (*a_byte_((u32)(a)))
static u8 *at_(u32 a, unsigned n) {
  __CPROVER_assert((u32)(a - B_) <= 64 - n, "the lifted code reads or writes memory the manual does not");
  __CPROVER_assume((u32)(a - B_) <= 64 - n); return &W_[(u32)(a - B_)];
}
#undef LD
#undef ST
#define LD(t, a) (*(t##_ua *)at_((u32)(a), sizeof(t)))
#define ST(t, a, v) (*(t##_ua *)at_((u32)(a), sizeof(t)) = (t)(v))
// the LSE atomics' (a64.h): the same window, and one thread, so a read-modify-write is one load and one store
#undef MP
#undef ARMW
#undef ACAS
#define MP(t, a) ((t *)at_((u32)(a), sizeof(t)))
#define ARMW(t, a, o, e) do { o = *MP(t, a); *MP(t, a) = (t)(e); } while (0)
#define ACAS(t, a, e, v) ({ t o_ = *MP(t, a); if (o_ == (e)) *MP(t, a) = (t)(v); int ok_ = o_ == (e); (e) = o_; ok_; })
#include "a64spec.h"
u8 G[16]; u64 X[32], SP, TPIDR, TPIDRRO, PSX; u32 N, Z, C, V; u8 VR[32][16];
u64 nondet_u64(void);
unsigned nondet_unsigned(void);
_Noreturn void trap(u64 pc, const char *why) { __CPROVER_assert(0, "the lifted code stops (trap)"); __CPROVER_assume(0); __builtin_unreachable(); }
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { __CPROVER_assert(0, "a system call"); __CPROVER_assume(0); return 0; }
u64 a_run(u64 pc) { __CPROVER_assert(0, "a call out of the form"); __CPROVER_assume(0); return 0; }

// One form: from any state (in[]: named so that a counterexample's values can be read: x0-x30, sp, nzcv), the
// lifted C against the specification. One assertion for the form; emu.c says what differs.
#define PROVE(lifted, spec, at, name) do { \
    A64 s = {0}; u64 in[33]; \
    for (int i = 0; i < 32; i++) { in[i] = nondet_u64(); } \
    in[32] = nondet_u64() & 15; \
    for (int i = 0; i < 31; i++) { X[i] = in[i]; s.x[i] = in[i]; } \
    X[31] = 0; SP = in[31]; s.x[A_SP] = in[31]; \
    N = in[32] >> 3 & 1; Z = in[32] >> 2 & 1; C = in[32] >> 1 & 1; V = in[32] & 1; \
    s.n = N; s.z = Z; s.c = C; s.v = V; s.pc = (at); s.covered = 1; \
    B_ = (u32)nondet_u64(); __CPROVER_assume(B_ <= 0xffffffffu - 63); \
    for (int i = 0; i < 64; i++) { W_[i] = (u8)nondet_u64(); W0_[i] = W_[i]; } \
    spec(&s); \
    __CPROVER_assume(s.covered); \
    for (unsigned k = 0; k < s.nst; k++) __CPROVER_assume((u32)(s.st[k].a - B_) <= 64 - s.st[k].n); \
    u64 t = lifted(); u64 next = t == 1 ? (at) + 4 : t; \
    int same = next == s.next && SP == s.x[A_SP] && N == s.n && Z == s.z && C == s.c && V == s.v; \
    for (int i = 0; i < 31; i++) same &= X[i] == s.x[i]; \
    /* the memory: the stores' bytes where the manual puts them, every other byte as it was */ \
    for (unsigned k = 0; k < s.nst; k++) for (unsigned i = 0; i < s.st[k].n; i++) W0_[(u32)(s.st[k].a + i - B_)] = (u8)(s.st[k].v >> (8 * i)); \
    for (int i = 0; i < 64; i++) same &= W_[i] == W0_[i]; \
    RESULT(same, name); \
  } while (0)
#ifdef NO_RESULT
#define RESULT(ok, name) (void)(ok)
#else
#define RESULT(ok, name) __CPROVER_assert(ok, name)
#endif
#include GLUE
