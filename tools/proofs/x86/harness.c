// SPDX-License-Identifier: GPL-2.0-or-later
// The statement CBMC proves for each instruction form of gen.py (tools/proofs/run.sh x86):
//
//   for every value of the sixteen registers, the C function the lifter wrote for the form's bytes (LIFTED: the
//   lifter's own output for an ELF made of the test functions, with the real rt/cpu.h) leaves in the registers what
//   Intel's manual says (x86spec.h), every bit of it except the ones the manual calls undefined; it stops (rt_trap)
//   exactly where the CPU would raise #DE; and no step of it is undefined in C (CBMC's own checks: a signed
//   overflow, a shift by the width or more, a division by zero).
//
// Nothing here is a copy of PISCO's code. The flags are the function's own (Flags f, zero at its start): a test
// function sets them all first and writes them to registers last (gen.py).
// the compiler's builtin CBMC has no body for (run.sh names it so): 1 when an odd number of bits are set (GCC's manual)
int pisco_parity(unsigned v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return (int)(v & 1); }
#include "cpu.h"
#include LIFTED
#include "x86spec.h"

u64 nondet_u64(void);
static int cpu_faults;   // what the specification says of the run under way
void rt_trap(u64 addr) { __CPROVER_assert(cpu_faults, "the lifted code stops where the CPU does not fault"); __CPROVER_assume(0); }
void rt_unimpl(u64 addr) { __CPROVER_assert(0, "an instruction the lifter did not lift"); __CPROVER_assume(0); }
void rt_call(Cpu *c, u64 target) { __CPROVER_assert(0, "a call out of the test function"); __CPROVER_assume(0); }
void rt_dispatch(Cpu *c, u64 target) { __CPROVER_assert(0, "a call out of the test function"); __CPROVER_assume(0); }

// One form: from any registers (in[]: named so that a counterexample's values can be read), the lifted function
// against the specification. One assertion for the form; tools/proofs/x86/native.c says which register differs.
#define PROVE(lifted, spec, name) do { \
    Cpu c = {0}; X86 s = {0}; u64 in[16]; \
    for (int i = 0; i < 16; i++) { in[i] = nondet_u64(); c.r[i] = in[i]; s.r[i] = in[i]; } \
    spec(&s); cpu_faults = s.fault; \
    lifted(&c); \
    __CPROVER_assert(!s.fault, name " goes-on"); /* the lifted code came back: the CPU must not have faulted */ \
    int same = 1; \
    for (int i = 0; i < 16; i++) same &= ((c.r[i] ^ s.r[i]) & ~s.any[i]) == 0; \
    RESULT(s.fault || same, name); \
  } while (0)
// -DNO_RESULT: everything but the registers' values (where the code stops, what C leaves undefined), for a form whose
// values the solver does not finish
#ifdef NO_RESULT
#define RESULT(ok, name) (void)(ok)
#else
#define RESULT(ok, name) __CPROVER_assert(ok, name)
#endif
#include GLUE
