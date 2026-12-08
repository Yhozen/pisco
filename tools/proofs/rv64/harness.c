// SPDX-License-Identifier: GPL-2.0-or-later
// The statement CBMC proves for each instruction form of gen.py (tools/proofs/run.sh rv64):
//
//   for every value of the 31 registers (and of every byte of memory), the C the lifter's RV64 front end wrote for
//   the form's bytes (lifter --rv64-one: crates/lifter/src/rv64.rs, with the real rt/linux-rv64/rv64.h) leaves the
//   registers the RISC-V manual says (rvspec.h), goes to the pc it says (or makes the call it says: rv_call), reads
//   and writes only the bytes of memory the manual names, and writes the values it says; and no step of it is undefined in C (CBMC's own checks: a signed
//   overflow, a shift by the width or more, a division by zero).
//
// For a form that touches memory, its bytes are assumed to lie below 4 GiB (G is a wasm memory), and aligned for
// the atomic ones (gen.py says why).
//
// Memory. rv64.h's LD(t, a) and ST(t, a, v) load and store the sizeof(t) bytes at G + (u32)a, little-endian: a
// memory of 4 GiB, more than CBMC can turn into a formula. Here they mean the same on a window of 24 bytes around
// the form's operand (W, at wbase), every byte of it any value; an access outside the window fails the proof: the
// lifted code touches no byte the manual does not name. These two lines stand in for rv64.h's; the rest is its own.
#include <string.h>
#include "rv64.h"
#define RV_NOMEM -1, 0, 0, 0
#define WSZ 24
static u8 W[WSZ]; static u64 wbase;
static u8 *window(u64 a, unsigned n) {
  u64 x = (u32)a;
  __CPROVER_assert(x >= wbase && x + n <= wbase + WSZ, "the lifted code touches only the bytes the manual names");
  return W + (x - wbase);
}
#undef LD
#undef ST
#define LD(t, a) ({ u8 *p_ = window((a), sizeof(t)); u64 r_ = 0; for (unsigned k_ = 0; k_ < sizeof(t); k_++) r_ |= (u64)p_[k_] << 8 * k_; (t)r_; })
#define ST(t, a, v) do { u64 v_ = (u64)(t)(v); u8 *p_ = window((a), sizeof(t)); for (unsigned k_ = 0; k_ < sizeof(t); k_++) p_[k_] = (u8)(v_ >> 8 * k_); } while (0)
#define RV_NO_FP   // (the floating-point forms are not proved: check.sh runs them)
#include "rvspec.h"
static unsigned char rv_byte(uint64_t a) { return a >= wbase && a < wbase + WSZ ? W[a - wbase] : 0; }

u8 G[1];
int exiting; u64 rv_fcsr;
u64 nondet_u64(void);
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { __CPROVER_assert(0, "a system call in a form"); __CPROVER_assume(0); return 0; }
_Noreturn void trap(u64 pc, const char *why) { __CPROVER_assert(0, "the lifted code traps"); __CPROVER_assume(0); for (;;) {} }
u64 CSR_R(int csr) { __CPROVER_assert(0, "a CSR in a form"); return 0; }
void CSR_W(int csr, u64 v) { __CPROVER_assert(0, "a CSR in a form"); }
// a call (jal or jalr with rd = ra) is a nested run of the callee until it returns to ret: noted, and returned at once
static int called; static u64 called_to;
u64 rv_call(u64 pc, u64 ret, u64 sp) { called = 1; called_to = pc; return ret; }
#define SAVEC
#define LOADC

// One form: from any registers (in[]: named so that a counterexample's values can be read) and any memory.
// mb, mo, ms, al: the form's memory operand (base register, offset, bytes, aligned), mb -1 for none.
#define PROVE_(lifted, spec, addr, size, mb, mo, ms, al, name) do { \
    RV s = {0}; u64 X[32], in[32]; \
    for (int i = 0; i < 32; i++) in[i] = i ? nondet_u64() : 0; \
    /* the operand's bytes at wbase + 8: the base register is what puts them there (any value of it that does) */ \
    wbase = 0; \
    if (mb >= 0) { wbase = nondet_u64(); __CPROVER_assume(wbase <= (1ull << 32) - 8 - (ms)); if (al) __CPROVER_assume((wbase + 8) % (ms) == 0); \
      in[mb] = wbase + 8 - (u64)(mo); } \
    for (int i = 0; i < 32; i++) { X[i] = in[i]; s.x[i] = in[i]; } \
    u8 before[WSZ]; for (int i = 0; i < WSZ; i++) { W[i] = (u8)nondet_u64(); before[i] = W[i]; } \
    s.pc = addr; s.next = addr + size; \
    spec(&s); \
    called = 0; u64 pc, F[32] = {0}; \
    lifted(X, F, &pc); \
    int same = 1; \
    for (int i = 1; i < 32; i++) same &= X[i] == s.x[i]; \
    RESULT(same, name " registers"); \
    if (s.call) __CPROVER_assert(called && called_to == s.next, name " next"); \
    else __CPROVER_assert(!called && (pc == 1 ? addr + size : pc) == s.next, name " next"); \
    /* the window as the manual leaves it: as before, with the store's bytes (if one) in it */ \
    u8 want[WSZ]; for (int i = 0; i < WSZ; i++) want[i] = before[i]; \
    if (s.st) { __CPROVER_assert(s.st_addr >= wbase && s.st_addr + s.st_size <= wbase + WSZ, name " the store in the window"); \
      for (unsigned k = 0; k < 8; k++) if (k < s.st_size) want[s.st_addr - wbase + k] = (u8)(s.st_val >> 8 * k); } \
    int mem = 1; for (int i = 0; i < WSZ; i++) mem &= W[i] == want[i]; \
    __CPROVER_assert(mem, name " memory"); \
  } while (0)
#define PROVE(...) PROVE_(__VA_ARGS__)
// -DNO_RESULT: everything but the registers' values (where it goes, memory, what C leaves undefined), for a form
// whose values the solver does not finish
#ifdef NO_RESULT
#define RESULT(ok, text) (void)(ok)
#else
#define RESULT(ok, text) __CPROVER_assert(ok, text)
#endif
#include GLUE
