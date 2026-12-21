// SPDX-License-Identifier: GPL-2.0-or-later
// Guest CPU state and instruction helpers for lifted x86-64 code, and for lifted 32-bit x86 code.
// Guest address == offset in wasm linear memory (the image is based below 4 GiB).
#pragma once
// The guest's width: the lifter defines GUEST_BITS 32 in the files of a 32-bit app, nothing in a 64-bit one's.
// A 32-bit guest uses r[0..7] (EAX..EDI, zero-extended), fs_base (its TEB), x87 and, when its code has it, x[0..7].
#ifndef GUEST_BITS
#define GUEST_BITS 64
#endif
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
typedef __int128 s128; typedef unsigned __int128 u128;

#define VEC(T, N) T __attribute__((vector_size(16), aligned(1), may_alias))
typedef union { VEC(u8,16) b; VEC(u16,8) w; VEC(u32,4) d; VEC(u64,2) q;
                VEC(s8,16) sb; VEC(s16,8) sw; VEC(s32,4) sd; VEC(s64,2) sq;
                VEC(float,4) ps; VEC(double,2) pd; } V;

// An x87 register. Windows code runs the x87 at 53 bits of precision, so a double is the register (what is lost is
// the exponent's range). A Linux app (-DGUEST_LINUX) runs it at its full 64 bits and its C library counts on them
// (long double: printf's digits, strtod): there a register is the module's long double (binary128, in software),
// and each result is rounded to the precision the control word selects (64 bits unless the app changed it).
#ifdef GUEST_LINUX
typedef long double fpx;
#define FXC(x) x##L
#else
typedef double fpx;
#define FXC(x) x
#endif
typedef struct { u8 cf, zf, sf, of, pf, af, df; } Flags; // df: 32-bit code only (64-bit code assumes it clear)
typedef struct Cpu {
  u64 r[16];
  V x[16];
  u64 gs_base;
  u64 fs_base;    // 32-bit guests: the thread's TEB (FS-prefixed memory operands add it)
  u32 mxcsr;
  u16 fcw, fsw;   // x87 control and status
  u32 ftop;       // x87 stack top (0..7)
  u32 eflags;     // 32-bit guests: the EFLAGS bits pushfd / popfd carry beside the function's flags (AC, ID)
  fpx st[8];      // x87 registers: doubles, or for a Linux app 64 bits of precision (fpx, below)
  struct Landing *landing; // the innermost frame an exception can resume in (rt/seh.c)
  u64 resume;     // a Linux app: the return address the function entered next goes on from (0: its entry)
  V yh[16];       // AVX: the high 128 bits of ymm0..15 (rt/avx.h)
  u64 mm[8];      // MMX's registers, apart from the x87 ones (the lifter's mmx())
  Flags jf;       // the flags a jump into another lifted function passes, when that function reads them first (the lifter's flags_in)
  u64 again, again_n, again_f;   // a loop that enters its function again (AGAIN, below): where, its next count, its flags
#ifdef GUEST_DOS
  u64 sb[6];      // a DOS app (rt/dos/): the base of each segment register's selector (ES CS SS DS FS GS; 0 for a flat one)
  u16 sel[6];     // and the selectors
#endif
} Cpu;
// A lifted function with landing pads registers one while it runs. `jb` is a jmp_buf in its frame.
typedef struct Landing { void *jb; u64 entry_rsp; u64 resume; struct Landing *prev; } Landing;
#if __has_include(<setjmp.h>)
#include <setjmp.h>
// LANDING_AT: the body entered at `at` (32-bit code: a soft entry inside a function with pads, as a catch block the
// C++ runtime calls; what the block calls may resume in this call of it).
#define LANDING_AT(body, at) do { jmp_buf jb; Landing L = {&jb, c->r[4], 0, c->landing}; c->landing = &L; \
    u64 resume_at = (at); if (setjmp(jb)) resume_at = L.resume; body(c, resume_at); c->landing = L.prev; } while (0)
#define LANDING(body) LANDING_AT(body, 0)
#else
// A freestanding lift can run without libc if none of its functions has a landing pad.
#define LANDING(body) _Static_assert(0, "lifted landing pads require setjmp.h")
#define LANDING_AT(body, at) _Static_assert(0, "lifted landing pads require setjmp.h")
#endif
// 32-bit Windows code (rt/windows-x86/seh32.c): a landing pad's own entry is a stub that resumes at the pad in the
// innermost landing whose function was entered at or above `x`, an address inside the frame to resume in
struct Cpu;
void rt_land32(struct Cpu *c, u32 pad, u32 x) __attribute__((noreturn));
void rt_land_miss(struct Cpu *c, u64 pad) __attribute__((noreturn));
// A helper that takes the function's flags is always inlined. Left to the compiler's judgement, a few thousand calls
// to add64 and sub64 stayed calls in Stockfish (4,540 in one eighth of it), and one such call in a function is enough
// for its flags to stop being values the compiler follows: they become bytes in memory, written by every instruction
// that sets them. Its search function was 27,669 WebAssembly instructions with those calls and 14,723 without.
#define FI static inline __attribute__((always_inline))
#define RESUME_FLAGS() ((void)0)   // (a machine whose runtime gives flags back at resume points redefines it)
// ---- a loop that runs long in one call of its function enters the function again ----
// A browser's engine compiles a function fast first and well later, and a call under way stays in the fast code: V8
// never moves a running loop to the better code. A program whose work is a loop in a function called once (a
// benchmark's main) ran all of it in the fast code. So such a loop counts its rounds, and those of the loops inside
// it, and at 256 the function calls itself, to go on where the loop is entered: the registers are in the Cpu, and
// the flags that instruction reads go with them. The call is one the engine's better code can take. Each such call
// doubles the count before the next, and after 19 of them no more are made: the calls nest, and a loop that never
// ends must not fill the stack. Which loops count is the lifter's choice (count_loops, rare_funcs): the loops with
// one way in, of the functions nothing shows are called often; inside one with no call, its loops count with it.
void rt_again(struct Cpu *c, void (*fn)(struct Cpu *));   // rt/core.c: fn(c), where the compiler cannot make the call the loop again
#define AGAIN_FIRST 256ll
#define AGAIN_HEAD() long long again_ = AGAIN_FIRST, again_next_ = AGAIN_FIRST * 2; (void)again_; (void)again_next_
#define AGAIN_ENTER() ({ u64 at_ = c->again, fl_ = c->again_f; c->again = 0; again_ = (long long)c->again_n; \
  again_next_ = again_ < (AGAIN_FIRST << 18) ? again_ * 2 : 0x7fffffffffffffffll; __builtin_memcpy(&f, &fl_, sizeof f); at_; })
#define AGAIN_(t, fn, keep) do { if (__builtin_expect(--again_ <= 0, 0)) { u64 fl_ = 0; \
  if (keep) __builtin_memcpy(&fl_, &f, sizeof f); c->again_f = fl_; c->again = (t); c->again_n = (u64)again_next_; rt_again(c, fn); return; } } while (0)
#define AGAIN(t, fn) AGAIN_(t, fn, 0)      // (nothing reads the flags where the loop is entered before it writes them)
#define AGAIN_F(t, fn) AGAIN_(t, fn, 1)
#define AGAIN_TICK() ((void)--again_)      // (a round of a loop inside one that counts)
#define AGAIN_NO(t, fn) ((void)0)          // (a body the lifter cut into parts)
// ---- a loop that waits for another thread by reading memory (the lifter's poll_loops) ----
// It reads memory nothing in it writes, so the compiler may read it once, before the loop, and loop forever. At the
// loop's start the memory is anyone's again: each round reads it anew.
#define REREAD() __asm__ volatile("" ::: "memory")

extern volatile u32 rt_last_pc;   // an app lifted with --trace-pc: the guest address of the block last entered
struct Cpu; void rt_pc(struct Cpu *c, u32 pc);   // --trace-pc: each block calls it (rt_last_pc, a ring of the last blocks, SW_BREAK)
#define R (c->r)
#define X (c->x)
enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI };

#define UA(T) T __attribute__((aligned(1), may_alias))
typedef UA(u8) u8a; typedef UA(u16) u16a; typedef UA(u32) u32a; typedef UA(u64) u64a;
typedef UA(float) f32a; typedef UA(double) f64a;
typedef V __attribute__((aligned(1), may_alias)) Va;
typedef __UINTPTR_TYPE__ uptr;
// guest address -> host pointer: wasm32 keeps the low 32 bits, wasm64 all 64
#define GP(a) ((uptr)(a))
// In lifted code (LIFTED_CODE, which the lifter defines), a guest access is an offset from rt_gm_base, a weak symbol
// nothing defines, so at address 0: the access is the same load or store, but the compiler sees an object of its
// own, which a `Cpu *__restrict c` cannot point into. So it keeps the guest's registers out of c->r and c->x between
// calls, past guest stores. Not in the runtime: its code reaches the same bytes through host pointers too (a record
// from calloc, written with M32), which the compiler would then take for another object. A position-independent
// module (a side module) would reach the symbol through its GOT: it keeps plain addresses.
#if defined(__wasm__) && !defined(__PIC__) && defined(LIFTED_CODE)
extern unsigned char rt_gm_base[] __attribute__((weak));
#define GM(a) (rt_gm_base + (uptr)(a))
#else
#define GM(a) ((unsigned char *)GP(a))
#endif
#define M8(a)  (*(u8a *)GM(a))
#define M16(a) (*(u16a *)GM(a))
#define M32(a) (*(u32a *)GM(a))
#define M64(a) (*(u64a *)GM(a))
#define MF32(a) (*(f32a *)GM(a))
#define MF64(a) (*(f64a *)GM(a))
#define MV(a)  (*(Va *)GM(a))
// A whole vector register copied (movdqa, movups: register to register, from memory, to memory) is written
// X[5]=VV(X[2]): its two 64-bit lanes, one typed value. A union assigned to a union is a 16-byte memcpy to the
// compiler, and no value passes through one: a register copied that way stayed in the Cpu's memory, read again by
// every instruction that used it (Stockfish's evaluation: 242 loads from the Cpu, 164 with this).
#define VV(x) ((V){.q = (x).q})
// stores as calls: the same as an assignment here; a machine's image needs to know a write (below)
#define MW8(a, v)   (M8(a) = (v))
#define MW16(a, v)  (M16(a) = (v))
#define MW32(a, v)  (M32(a) = (v))
#define MW64(a, v)  (M64(a) = (v))
#define MWF32(a, v) (MF32(a) = (v))
#define MWF64(a, v) (MF64(a) = (v))
#define MWV(a, v)   (MV(a) = (v))

void rt_trap(u64 addr) __attribute__((noreturn));
void rt_unimpl(u64 addr) __attribute__((noreturn));
void rt_call(Cpu *c, u64 target);       // each runtime's: its imports, then rt_dispatch
void rt_dispatch(Cpu *c, u64 target);   // core.c: the lifted function at that address
void rt_syscall(Cpu *c, u64 next);      // a Linux app's `syscall` instruction (rt/linux-x64/syscall.c); next: where it returns
void rt_longjmp(Cpu *c);                // a Linux app's longjmp, in place of its C library's (rt/linux-x64/jump.c)
void rt_cpuid(Cpu *c);
u64 rt_rdtsc(void);

#define PUSH64(v) do { R[RSP] -= 8; M64(R[RSP]) = (v); } while (0)
#define POP64() (R[RSP] += 8, M64(R[RSP] - 8))
// 32-bit code: 4-byte stack slots (2-byte ones behind an operand-size prefix); ESP wraps at 4 GiB
#define PUSH32(v) do { u32 push_v_ = (v); R[RSP] = (u32)(R[RSP] - 4); M32(R[RSP]) = push_v_; } while (0)
#define POP32() (R[RSP] = (u32)(R[RSP] + 4), M32(R[RSP] - 4))
#define PUSH16(v) do { u16 push_v_ = (v); R[RSP] = (u32)(R[RSP] - 2); M16(R[RSP]) = push_v_; } while (0)
#define POP16() (R[RSP] = (u32)(R[RSP] + 2), M16(R[RSP] - 2))

#ifdef GUEST_MACHINE
// ---- a machine's image (rt/microvm-x64): guest addresses are virtual, translated by the machine's page tables ----
// Each access goes through a software TLB, one for the kernel's code and one for user code (a lifted function
// knows which it is: its locals tlb_ and ip_, the address of the instruction that runs). A hit is a load or a store
// at a host address; a miss is the MMU's slow path, which may run the kernel's page fault handler and come back.
// Outside lifted functions the runtime's code sees the fallbacks below (the kernel's TLB, no instruction).
typedef struct { u64 rtag, wtag; u32 add, pad; } TlbEntry;   // tags: the page number + 1 (0: empty)
extern TlbEntry mmu_k[4096], mmu_u[4096];
static const u64 ip_ = 0;
static TlbEntry *const tlb_ = mmu_k;
void mmu_read(struct Cpu *c, TlbEntry *t, u64 a, unsigned n, u64 ip, void *out);
void mmu_write(struct Cpu *c, TlbEntry *t, u64 a, unsigned n, u64 ip, const void *in);
uptr mmu_ptr(struct Cpu *c, TlbEntry *t, u64 a, unsigned n, u64 ip);   // a host pointer for n bytes to write (atomics)
void (*rt_resolve(struct Cpu *c, u64 t))(struct Cpu *);   // the lifted function at t, for a tail call (LIFTER_MUSTTAIL=2; tools/tabc-pisco)
// n bytes at a: a hit when the entry holds the page of the access's last byte (one that crosses pages misses)
#define MR(T, n, a) ({ u64 a_ = (u64)(a); TlbEntry *e_ = &tlb_[(a_ >> 12) & 4095]; T v_; \
  if (__builtin_expect(e_->rtag == ((a_ + (n) - 1) >> 12) + 1, 1)) v_ = *(T *)(uptr)((u32)a_ + e_->add); else mmu_read(c, tlb_, a_, (n), ip_, &v_); v_; })
#define MWR(T, n, a, v) ({ u64 a_ = (u64)(a); T w_ = (v); TlbEntry *e_ = &tlb_[(a_ >> 12) & 4095]; \
  if (__builtin_expect(e_->wtag == ((a_ + (n) - 1) >> 12) + 1, 1)) *(T *)(uptr)((u32)a_ + e_->add) = w_; else mmu_write(c, tlb_, a_, (n), ip_, &w_); (void)0; })
#ifdef GUEST_SLOW_MEM
// (a program lifted to run at once, tools/tabc-pisco's shallow lift: each access a call, far less code to compile)
#undef MR
#undef MWR
#define MR(T, n, a) ({ T v_; mmu_read(c, tlb_, (u64)(a), (n), ip_, &v_); v_; })
#define MWR(T, n, a, v) ({ T w_ = (v); mmu_write(c, tlb_, (u64)(a), (n), ip_, &w_); (void)0; })
#endif
#undef GP
#undef M8
#undef M16
#undef M32
#undef M64
#undef MF32
#undef MF64
#undef MV
#undef MW8
#undef MW16
#undef MW32
#undef MW64
#undef MWF32
#undef MWF64
#undef MWV
#define GP(a) mmu_ptr(c, tlb_, (a), 1, ip_)
#define M8(a) MR(u8a, 1, a)
#define M16(a) MR(u16a, 2, a)
#define M32(a) MR(u32a, 4, a)
#define M64(a) MR(u64a, 8, a)
#define MF32(a) MR(f32a, 4, a)
#define MF64(a) MR(f64a, 8, a)
#define MV(a) MR(Va, 16, a)
#define MW8(a, v) MWR(u8a, 1, a, v)
#define MW16(a, v) MWR(u16a, 2, a, v)
#define MW32(a, v) MWR(u32a, 4, a, v)
#define MW64(a, v) MWR(u64a, 8, a, v)
#define MWF32(a, v) MWR(f32a, 4, a, v)
#define MWF64(a, v) MWR(f64a, 8, a, v)
#define MWV(a, v) MWR(Va, 16, a, v)
#undef PUSH64
#undef POP64
#define PUSH64(v) do { u64 pv_ = (v); R[RSP] -= 8; MW64(R[RSP], pv_); } while (0)
#define POP64() ({ u64 pv_ = M64(R[RSP]); R[RSP] += 8; pv_; })   // (read first: a fault leaves RSP as it was)
#define ATOM8(a) ((u8 *)mmu_ptr(c, tlb_, (a), 1, ip_))
#define ATOM16(a) ((u16 *)mmu_ptr(c, tlb_, (a), 2, ip_))
#define ATOM32(a) ((u32 *)mmu_ptr(c, tlb_, (a), 4, ip_))
#define ATOM64(a) ((u64 *)mmu_ptr(c, tlb_, (a), 8, ip_))
// the instructions of the system (rt/microvm-x64): the CPU's state that lifted code does not hold
extern u64 mc_rflags;   // RFLAGS but its arithmetic bits (a function keeps those in its Flags): IF, IOPL, AC, ID
extern int mc_budget;   // polls left before the machine looks at its clock and its interrupts
void rt_poll(struct Cpu *c, u64 ip);
FI u64 flags_get64(const Flags *f) {
  return (u64)f->cf | 2u | (u64)f->pf << 2 | (u64)f->af << 4 | (u64)f->zf << 6 | (u64)f->sf << 7 | (u64)f->df << 10 | (u64)f->of << 11 | (mc_rflags & ~0xDD7ull);
}
void flags_set64(struct Cpu *c, Flags *f, u64 v);
#ifdef GUEST_POLL_FLAGS
// a runtime that leaves lifted code at a poll and enters it there again later (tools/tabc-pisco): the poll hands it
// the function's flags, and the function, entered at that address, takes them back (a loop's carry, live there)
// (by value, and set field by field: a function's flags whose address escaped would live in memory, not in locals)
void rt_poll_f(struct Cpu *c, u64 ip, u64 rflags);
extern u64 mc_resume_flags;
#define POLL(ip) do { if (__builtin_expect(--mc_budget < 0, 0)) rt_poll(c, (ip)); } while (0)
#define POLL_F(ip) do { if (__builtin_expect(--mc_budget < 0, 0)) rt_poll_f(c, (ip), flags_get64(&f)); } while (0)   // (where the lifter finds them live)
#undef RESUME_FLAGS
#define RESUME_FLAGS() do { u64 v_ = mc_resume_flags; f.cf = v_ & 1; f.pf = (v_ >> 2) & 1; f.af = (v_ >> 4) & 1; f.zf = (v_ >> 6) & 1; f.sf = (v_ >> 7) & 1; f.of = (v_ >> 11) & 1; } while (0)
#else
#define POLL(ip) do { if (__builtin_expect(--mc_budget < 0, 0)) rt_poll(c, (ip)); } while (0)
#define POLL_F(ip) POLL(ip)
#endif
void rt_sti(struct Cpu *c);
void rt_hlt(struct Cpu *c, u64 next);
void rt_iret(struct Cpu *c) __attribute__((noreturn));
void rt_sysret(struct Cpu *c) __attribute__((noreturn));
void rt_syscall_m(struct Cpu *c, u64 next, Flags *f);
void rt_exc(struct Cpu *c, u32 vector, u32 err, u64 rip, u64 next);
void rt_swapgs(struct Cpu *c);
void rt_wrmsr(struct Cpu *c, u64 ip);
void rt_rdmsr(struct Cpu *c, u64 ip);
void rt_wcr(struct Cpu *c, unsigned n, u64 v);
u64 rt_rcr(struct Cpu *c, unsigned n);
void rt_lgdt(struct Cpu *c, u64 a); void rt_lidt(struct Cpu *c, u64 a); void rt_sgdt(struct Cpu *c, u64 a); void rt_sidt(struct Cpu *c, u64 a);
void rt_ltr(struct Cpu *c, u16 sel); u16 rt_str(struct Cpu *c);
void rt_wseg(struct Cpu *c, unsigned seg, u16 sel); u16 rt_rseg(struct Cpu *c, unsigned seg);
void rt_invlpg(struct Cpu *c, u64 a);
u32 rt_in(struct Cpu *c, u16 port, unsigned size);
void rt_out(struct Cpu *c, u16 port, unsigned size, u32 v);
void rt_switch(struct Cpu *c, u64 rsp, u64 next);
void rt_check_return(struct Cpu *c, u64 call, u64 next, u64 sp);
void rt_static_call(struct Cpu *c, u64 tramp);
void rt_task_dying(struct Cpu *c);   // the running task ends: once it switches away, its stacks go
// a program a machine's kernel runs, lifted on its own (lifter --user): its functions, its return addresses, and
// how the machine knows it is the one in memory (the hash of each page of its code, the code's bytes only)
typedef struct ProgramDef {
  const char *name; u64 entry, lo, hi; const u64 *page_hashes; unsigned pages;
  unsigned fn_count; const u64 *fn_addrs; void (*const *fn_ptrs)(struct Cpu *);
  unsigned resume_count; const u64 *resume_at; const unsigned *resume_fn;
  // where its image was when lifted (its first segment), and how far from there it is now: the lifted code adds
  // *delta to the image's addresses (lifter rebase), the machine subtracts it from what it looks up (run.c)
  u64 base; u64 *delta;
} ProgramDef;
#endif

#ifdef GUEST_DOS
// ---- a DOS app (rt/dos/): what a protected-mode program asks of DOS, the BIOS, its DOS extender and the hardware ----
void rt_int(struct Cpu *c, u32 n, Flags *f);          // `int n`: CF (and ZF) come back in the function's flags
u32 rt_in(struct Cpu *c, u16 port, unsigned size);
void rt_out(struct Cpu *c, u16 port, unsigned size, u32 v);
void rt_cli(struct Cpu *c); void rt_sti(struct Cpu *c); void rt_hlt(struct Cpu *c);
void rt_wseg(struct Cpu *c, unsigned seg, u16 sel); u16 rt_rseg(struct Cpu *c, unsigned seg);
// interrupts (the timer's, the keyboard's) are taken on jumps back, every so many (rt/dos/irq.c)
extern int dos_budget;
void dos_poll(struct Cpu *c);
void dos_ret_int(Cpu *c, u32 stub); void dos_iret(Cpu *c); void dos_divide_error(Cpu *c, u32 ip, u32 next); int dos_is_stub(u32 a); void dos_stub(Cpu *c, u32 a);
// a `ret` to an `int n; ret` stub (Watcom's int386x pushes the address of one and returns to it): the interrupt, then the
// stub's own return (to where the lifted caller goes on)
extern u32 dos_rt;   // where the last `ret` went (the lifter's dos_unwound)
static inline void dos_ret(Cpu *c, u32 t) { dos_rt = t; if (__builtin_expect(t < 0xFFFFFFF0u && M8(t) == 0xCD && M8(t + 2) == 0xC3, 0)) dos_ret_int(c, t); }
// code a program copies and runs where it copied it (Daggerfall's lighting: a routine patched, then copied to the
// heap, once per light): a `rep movs` from a lifted function's first byte is noted, and a call into the copy runs the
// function lifted from the original, its patched fields read from the copy (dos_code_delta: copy - original)
extern u32 dos_code_delta;
extern u32 dos_blob_delta;   // an HMI driver's patched fields: where the program loaded it - its home (rt/dos/blob.c)
void dos_note_copy(u32 dst, u32 src, u32 bytes);
int dos_call_copy(struct Cpu *c, u64 t);
void dos_call_far(struct Cpu *c, u16 sel, u32 off);   // a far call: to the program, or to a driver it loaded (rt/dos/blob.c)
#define DOS_POLL() do { if (__builtin_expect(--dos_budget < 0, 0)) dos_poll(c); } while (0)
#endif

static inline u8 parity(u64 v) { return !__builtin_parity((u8)v); }

// sub<N>(f, a, b, ci) is subz<N> when ci is the constant 0 (sub, cmp, dec, neg) and subc<N> otherwise (sbb). subz
// writes OF as SF ^ (a < b, signed), the same bit as ((a ^ b) & (a ^ r)) >> MSB: written so, the compiler makes
// `cmp; jl` one signed compare (SF != OF is a < b), 3 wasm instructions where the other form took 14 to 18. They are
// two functions because a choice by `ci` inside one is simplified before it is inlined, and then no longer folds.
#define ARITH(N, U, S, MSB) \
FI U add##N(Flags *f, U a, U b, u8 ci) { U r = a + b + ci; f->cf = ci ? r <= a : r < a; \
  f->of = (U)((a ^ r) & (b ^ r)) >> MSB; f->af = ((a ^ b ^ r) >> 4) & 1; f->zf = r == 0; f->sf = r >> MSB; f->pf = parity(r); return r; } \
FI U subc##N(Flags *f, U a, U b, u8 ci) { U r = a - b - ci; f->cf = ci ? a <= b : a < b; \
  f->of = (U)((a ^ b) & (a ^ r)) >> MSB; f->af = ((a ^ b ^ r) >> 4) & 1; f->zf = r == 0; f->sf = r >> MSB; f->pf = parity(r); return r; } \
FI U subz##N(Flags *f, U a, U b) { U r = a - b; f->cf = a < b; \
  f->of = (u8)((r >> MSB) ^ ((S)a < (S)b)); f->af = ((a ^ b ^ r) >> 4) & 1; f->zf = r == 0; f->sf = r >> MSB; f->pf = parity(r); return r; } \
FI U logic##N(Flags *f, U r) { f->cf = 0; f->of = 0; f->af = 0; f->zf = r == 0; f->sf = r >> MSB; f->pf = parity(r); return r; } \
FI U inc##N(Flags *f, U a) { u8 cf = f->cf; U r = add##N(f, a, 1, 0); f->cf = cf; return r; } \
FI U dec##N(Flags *f, U a) { u8 cf = f->cf; U r = subz##N(f, a, 1); f->cf = cf; return r; } \
FI U neg##N(Flags *f, U a) { U r = subz##N(f, 0, a); f->cf = a != 0; return r; } \
FI U shl##N(Flags *f, U a, u8 n) { n &= (N == 64 ? 63 : 31); if (!n) return a; \
  U r = n > MSB ? 0 : (U)(a << n); f->cf = n > MSB + 1 ? 0 : (a >> (MSB + 1 - n)) & 1; f->of = (r >> MSB) ^ f->cf; \
  f->zf = r == 0; f->sf = r >> MSB; f->pf = parity(r); return r; } \
FI U shr##N(Flags *f, U a, u8 n) { n &= (N == 64 ? 63 : 31); if (!n) return a; \
  U r = n > MSB ? 0 : (U)(a >> n); f->cf = n > MSB + 1 ? 0 : (a >> (n - 1)) & 1; f->of = a >> MSB; \
  f->zf = r == 0; f->sf = r >> MSB; f->pf = parity(r); return r; } \
FI U sar##N(Flags *f, U a, u8 n) { n &= (N == 64 ? 63 : 31); if (!n) return a; if (n > MSB) n = MSB + 1; \
  U r = n > MSB ? (U)((S)a < 0 ? -1 : 0) : (U)((S)a >> n); f->cf = n > MSB ? (a >> MSB) & 1 : (a >> (n - 1)) & 1; f->of = 0; \
  f->zf = r == 0; f->sf = r >> MSB; f->pf = parity(r); return r; } \
FI U rol##N(Flags *f, U a, u8 n) { n &= (N == 64 ? 63 : 31); if (!n) return a; u8 m = n & MSB; \
  U r = m ? (U)((U)(a << m) | (U)(a >> (MSB + 1 - m))) : a; f->cf = r & 1; f->of = (r >> MSB) ^ f->cf; return r; } \
FI U ror##N(Flags *f, U a, u8 n) { n &= (N == 64 ? 63 : 31); if (!n) return a; u8 m = n & MSB; \
  U r = m ? (U)((U)(a >> m) | (U)(a << (MSB + 1 - m))) : a; f->cf = r >> MSB; f->of = ((r >> MSB) ^ (r >> (MSB - 1))) & 1; return r; }
ARITH(8, u8, s8, 7) ARITH(16, u16, s16, 15) ARITH(32, u32, s32, 31) ARITH(64, u64, s64, 63)
#define SUB_(N, f, a, b, ci) (__builtin_constant_p(ci) && (ci) == 0 ? subz##N(f, a, b) : subc##N(f, a, b, ci))
#define sub8(f, a, b, ci) SUB_(8, f, a, b, ci)
#define sub16(f, a, b, ci) SUB_(16, f, a, b, ci)
#define sub32(f, a, b, ci) SUB_(32, f, a, b, ci)
#define sub64(f, a, b, ci) SUB_(64, f, a, b, ci)
// rotates through carry: the count is taken modulo the operand's bits plus one (OF as for a count of 1)
#define ROTC(N, U, MSB) \
FI U rcl##N(Flags *f, U a, u8 n) { n &= (N == 64 ? 63 : 31); if (N < 32) n %= N + 1; if (!n) return a; \
  for (u8 k = 0; k < n; k++) { u8 top = (a >> MSB) & 1; a = (U)(a << 1) | (U)f->cf; f->cf = top; } f->of = ((a >> MSB) ^ f->cf) & 1; return a; } \
FI U rcr##N(Flags *f, U a, u8 n) { n &= (N == 64 ? 63 : 31); if (N < 32) n %= N + 1; if (!n) return a; f->of = ((a >> MSB) ^ f->cf) & 1; \
  for (u8 k = 0; k < n; k++) { u8 low = a & 1; a = (U)(a >> 1) | (U)((U)f->cf << MSB); f->cf = low; } return a; }
ROTC(8, u8, 7) ROTC(16, u16, 15) ROTC(32, u32, 31) ROTC(64, u64, 63)

#define IMUL(N, U, S, W) FI U imul##N(Flags *f, U a, U b) { W p = (W)(S)a * (W)(S)b; U r = (U)p; \
  f->cf = f->of = (W)(S)r != p; return r; }
IMUL(16, u16, s16, s32) IMUL(32, u32, s32, s64)
// 64x64 -> high 64 without compiler-rt's 128-bit helpers. The carries are comparisons: written as sums of the 32-bit
// halves, clang 23 sees a 128-bit multiply in it and calls __multi3, with its result in memory.
static inline u64 mulhu64(u64 a, u64 b) { u64 al = (u32)a, ah = a >> 32, bl = (u32)b, bh = b >> 32;
  u64 lo = al * bl, m = ah * bl, n = al * bh, mid = m + n, c1 = mid < m, mid2 = mid + (lo >> 32), c2 = mid2 < mid;
  return ah * bh + (mid2 >> 32) + ((c1 + c2) << 32); }
static inline u64 mulhs64(u64 a, u64 b) { return mulhu64(a, b) - ((s64)a < 0 ? b : 0) - ((s64)b < 0 ? a : 0); }
FI u64 imul64(Flags *f, u64 a, u64 b) { u64 r = a * b; f->cf = f->of = mulhs64(a, b) != (u64)((s64)r >> 63); return r; }
FI void mul64x(Cpu *c, Flags *f, u64 b) { u64 a = c->r[0]; c->r[0] = a * b; c->r[2] = mulhu64(a, b); f->cf = f->of = c->r[2] != 0; }
FI void imul64x(Cpu *c, Flags *f, u64 b) { u64 a = c->r[0]; c->r[0] = a * b; c->r[2] = mulhs64(a, b); f->cf = f->of = c->r[2] != (u64)((s64)c->r[0] >> 63); }
// hi:lo / d, for hi < d (the quotient fits in 64 bits); the remainder in *rem
static inline u64 divu128(u64 hi, u64 lo, u64 d, u64 *rem) {
  if (!hi) { *rem = lo % d; return lo / d; }
  u64 q = 0, r = hi; for (int i = 63; i >= 0; i--) { u8 top = r >> 63; r = (r << 1) | ((lo >> i) & 1); if (top || r >= d) { r -= d; q |= 1ull << i; } }
  *rem = r; return q; }
static inline void div64x(Cpu *c, u64 d, u64 ip) { u64 hi = c->r[2], lo = c->r[0], r; if (!d || hi >= d) rt_trap(ip);
  c->r[0] = divu128(hi, lo, d, &r); c->r[2] = r; }
// RDX:RAX / d. A dividend that fits in 64 bits (RDX is RAX's sign) is one C division; another is divided by its
// magnitude. #DE (rt_trap) when d is 0 or the quotient does not fit in 64 bits, signed
static inline void idiv64x(Cpu *c, s64 d, u64 ip) { s64 lo = (s64)c->r[0]; u64 hi = c->r[2];
  if (__builtin_expect(hi == (u64)(lo >> 63), 1)) { if (!d || (d == -1 && lo == (s64)(1ull << 63))) rt_trap(ip);
    c->r[0] = (u64)(lo / d); c->r[2] = (u64)(lo % d); return; }
  u8 neg = hi >> 63, qneg = neg ^ (d < 0); u64 ml = neg ? -(u64)lo : (u64)lo, mh = neg ? ~hi + (ml == 0) : hi, md = d < 0 ? -(u64)d : (u64)d, r;
  if (mh >= md) rt_trap(ip);   // (d is 0, or the quotient needs more than 64 bits)
  u64 q = divu128(mh, ml, md, &r);
  if (q > (1ull << 63) - !qneg) rt_trap(ip);
  c->r[0] = qneg ? -q : q; c->r[2] = neg ? -r : r; }

// SSE helpers
static inline V vzero(void) { V v; v.q = (typeof(v.q)){0, 0}; return v; }
static inline V vfrom64(u64 lo) { V v; v.q = (typeof(v.q)){lo, 0}; return v; }
static inline V pshufd(V a, u8 i) { V r; r.d = (typeof(r.d)){a.d[i & 3], a.d[(i >> 2) & 3], a.d[(i >> 4) & 3], a.d[(i >> 6) & 3]}; return r; }
static inline V pshuflw(V a, u8 i) { V r = a; r.w[0] = a.w[i & 3]; r.w[1] = a.w[(i >> 2) & 3]; r.w[2] = a.w[(i >> 4) & 3]; r.w[3] = a.w[(i >> 6) & 3]; return r; }
static inline V pshufhw(V a, u8 i) { V r = a; r.w[4] = a.w[4 + (i & 3)]; r.w[5] = a.w[4 + ((i >> 2) & 3)]; r.w[6] = a.w[4 + ((i >> 4) & 3)]; r.w[7] = a.w[4 + ((i >> 6) & 3)]; return r; }
static inline V shufps(V a, V b, u8 i) { V r; r.d = (typeof(r.d)){a.d[i & 3], a.d[(i >> 2) & 3], b.d[(i >> 4) & 3], b.d[(i >> 6) & 3]}; return r; }
#define SHIFTV(NAME, FIELD, BITS, OP) static inline V NAME(V a, u64 n) { V r; if (n >= BITS) { return vzero(); } r.FIELD = a.FIELD OP (typeof(a.FIELD[0]))n; return r; }
SHIFTV(psllw, w, 16, <<) SHIFTV(pslld, d, 32, <<) SHIFTV(psllq, q, 64, <<)
SHIFTV(psrlw, w, 16, >>) SHIFTV(psrld, d, 32, >>) SHIFTV(psrlq, q, 64, >>)
static inline V psraw(V a, u64 n) { V r; r.sw = a.sw >> (s16)(n > 15 ? 15 : n); return r; }
static inline V psrad(V a, u64 n) { V r; r.sd = a.sd >> (s32)(n > 31 ? 31 : n); return r; }
static inline V pslldq(V a, u8 n) { V r = vzero(); for (int i = n; i < 16; i++) r.b[i] = a.b[i - n]; return r; }
static inline V psrldq(V a, u8 n) { V r = vzero(); for (int i = 0; i + n < 16; i++) r.b[i] = a.b[i + n]; return r; }
#define UNPACK(NAME, FIELD, N, OFF) static inline V NAME(V a, V b) { V r; for (int i = 0; i < N / 2; i++) { r.FIELD[2 * i] = a.FIELD[OFF + i]; r.FIELD[2 * i + 1] = b.FIELD[OFF + i]; } return r; }
UNPACK(punpcklbw, b, 16, 0) UNPACK(punpcklwd, w, 8, 0) UNPACK(punpckldq, d, 4, 0) UNPACK(punpcklqdq, q, 2, 0)
UNPACK(punpckhbw, b, 16, 8) UNPACK(punpckhwd, w, 8, 4) UNPACK(punpckhdq, d, 4, 2) UNPACK(punpckhqdq, q, 2, 1)
static inline u32 pmovmskb_scalar(V a) { u32 m = 0; for (int i = 0; i < 16; i++) m |= (u32)(a.b[i] >> 7) << i; return m; } // (replaced below)
static inline V pmuludq_scalar(V a, V b) { V r; r.q = (typeof(r.q)){(u64)a.d[0] * b.d[0], (u64)a.d[2] * b.d[2]}; return r; }
static inline V packuswb_scalar(V a, V b) { V r; for (int i = 0; i < 8; i++) { s16 x = a.sw[i], y = b.sw[i]; r.b[i] = x < 0 ? 0 : x > 255 ? 255 : x; r.b[8 + i] = y < 0 ? 0 : y > 255 ? 255 : y; } return r; } // (replaced below)
FI void fcmp(Flags *f, double a, double b) { f->of = f->sf = f->af = 0;
  if (a != a || b != b) { f->zf = f->pf = f->cf = 1; } else { f->zf = a == b; f->pf = 0; f->cf = a < b; } }
FI void fcmpx(Flags *f, fpx a, fpx b) { f->of = f->sf = f->af = 0;   // the x87's own compare (fcomi), at its registers' precision
  if (a != a || b != b) { f->zf = f->pf = f->cf = 1; } else { f->zf = a == b; f->pf = 0; f->cf = a < b; } }
static inline u8 fpred(u8 p, double a, double b) { switch (p & 7) { case 0: return a == b; case 1: return a < b; case 2: return a <= b;
  case 3: return a != a || b != b; case 4: return !(a == b); case 5: return !(a < b); case 6: return !(a <= b); default: return a == a && b == b; } }

// ---- atomics (lock prefix, xchg with memory) ----
#ifndef GUEST_MACHINE
#define ATOM8(a) ((u8 *)GP(a))
#define ATOM16(a) ((u16 *)GP(a))
#define ATOM32(a) ((u32 *)GP(a))
#define ATOM64(a) ((u64 *)GP(a))
#endif
// cmpxchg16b: wasm has no 16-byte atomic, so one of 64 spin locks, picked by the 16-byte line, makes it atomic against
// every other cmpxchg16b of that line (rt/core.c has the locks)
extern u32 rt_x16_locks[64];
#define X16_LOCK(a) do { u32 *l_ = &rt_x16_locks[((a) >> 4) & 63]; while (__atomic_exchange_n(l_, 1, __ATOMIC_ACQUIRE)) {} } while (0)
#define X16_UNLOCK(a) __atomic_store_n(&rt_x16_locks[((a) >> 4) & 63], 0, __ATOMIC_RELEASE)
#ifdef GUEST_DOS
// a DOS program has one thread, and its `xchg` with memory may be unaligned (a wasm atomic may not): plain accesses
#define __atomic_exchange_n(p, v, o) ({ __typeof__(p) p_ = (p); __typeof__(*p_) o_ = *p_; *p_ = (v); o_; })
#define __atomic_fetch_add(p, v, o) ({ __typeof__(p) p_ = (p); __typeof__(*p_) o_ = *p_; *p_ = o_ + (v); o_; })
#define __atomic_fetch_sub(p, v, o) ({ __typeof__(p) p_ = (p); __typeof__(*p_) o_ = *p_; *p_ = o_ - (v); o_; })
#define __atomic_fetch_and(p, v, o) ({ __typeof__(p) p_ = (p); __typeof__(*p_) o_ = *p_; *p_ = o_ & (v); o_; })
#define __atomic_fetch_or(p, v, o) ({ __typeof__(p) p_ = (p); __typeof__(*p_) o_ = *p_; *p_ = o_ | (v); o_; })
#define __atomic_fetch_xor(p, v, o) ({ __typeof__(p) p_ = (p); __typeof__(*p_) o_ = *p_; *p_ = o_ ^ (v); o_; })
#define __atomic_compare_exchange_n(p, e, d, w, s, f_) ({ __typeof__(p) p_ = (p); __typeof__(e) e_ = (e); int r_ = *p_ == *e_; if (r_) *p_ = (d); else *e_ = *p_; r_; })
#endif
// `lock` ops and xchg with memory (LK_XCHG, LK_FETCH, LK_CAS): the CPU does them at any address; wasm's atomic
// accesses must be aligned to their size (one that is not traps). An aligned operand (as a compiler lays them out) is
// the atomic; one that is not goes to lock_mis, out of line. There a 2- or 4-byte operand inside an aligned 8-byte
// word is a compare-exchange of the word, atomic against every other access to it; one across 8 bytes (and an 8-byte
// one not aligned) is a plain read and write: wasm has no atomic that covers it, and another thread's update of those
// bytes between the two is lost (on the CPU a split lock). A DOS program's are plain accesses anyway.
#ifdef GUEST_DOS
#define LK_AL(p) 1
#else
#define LK_AL(p) __builtin_expect(((__UINTPTR_TYPE__)(p) & (sizeof *(p) - 1)) == 0, 1)
#endif
enum { LK_K_xchg, LK_K_add, LK_K_sub, LK_K_and, LK_K_or, LK_K_xor, LK_K_cas };
static inline __attribute__((noinline)) u64 lock_mis(void *p, u32 n, u32 k, u64 v, u64 e) {
  __UINTPTR_TYPE__ a = (__UINTPTR_TYPE__)p, w = a & ~(__UINTPTR_TYPE__)7; u32 sh = (u32)(a - w) * 8;
  u64 m = n == 8 ? ~0ull : (1ull << (8 * n)) - 1, o, r;
#define LK_NEW(o) (k == LK_K_xchg ? v : k == LK_K_add ? o + v : k == LK_K_sub ? o - v : k == LK_K_and ? (o & v) : k == LK_K_or ? (o | v) : k == LK_K_xor ? (o ^ v) : o == (e & m) ? v : o)
  if (a - w + n <= 8) {
    u64 *q = (u64 *)w, x = __atomic_load_n(q, 5), y;
    do { o = (x >> sh) & m; r = LK_NEW(o); y = (x & ~(m << sh)) | ((r & m) << sh); } while (!__atomic_compare_exchange_n(q, &x, y, 0, 5, 5));
    return o;
  }
  o = 0; __builtin_memcpy(&o, p, n); r = LK_NEW(o); __builtin_memcpy(p, &r, n);
  return o;
#undef LK_NEW
}
#define LK_XCHG(p, v) ({ __typeof__(p) lp_ = (p); __typeof__(*lp_) lv_ = (v); LK_AL(lp_) ? __atomic_exchange_n(lp_, lv_, 5) : (__typeof__(*lp_))lock_mis(lp_, sizeof *lp_, LK_K_xchg, lv_, 0); })
#define LK_FETCH(op, p, v) ({ __typeof__(p) lp_ = (p); __typeof__(*lp_) lv_ = (v); LK_AL(lp_) ? __atomic_fetch_##op(lp_, lv_, 5) : (__typeof__(*lp_))lock_mis(lp_, sizeof *lp_, LK_K_##op, lv_, 0); })
#define LK_CAS(p, e, d) ({ __typeof__(p) lp_ = (p); __typeof__(*lp_) *le_ = (e), ld_ = (d); LK_AL(lp_) ? __atomic_compare_exchange_n(lp_, le_, ld_, 0, 5, 5) \
  : ({ __typeof__(*lp_) lo_ = (__typeof__(*lp_))lock_mis(lp_, sizeof *lp_, LK_K_cas, ld_, *le_); int lr_ = lo_ == *le_; *le_ = lo_; lr_; }); })
u64 rt_random64(void);

// ---- bit scans: the virtual CPU has no BMI1 / LZCNT, so tzcnt runs as bsf and lzcnt as bsr, as on such CPUs ----
#define BSF(N) FI u64 bsf##N(Flags *f, u64 dst, u64 src) { src &= (N == 64 ? ~0ull : (1ull << N) - 1); f->zf = src == 0; return src ? (u64)__builtin_ctzll(src) : dst; } \
               FI u64 bsr##N(Flags *f, u64 dst, u64 src) { src &= (N == 64 ? ~0ull : (1ull << N) - 1); f->zf = src == 0; return src ? (u64)(63 - __builtin_clzll(src)) : dst; }
BSF(16) BSF(32) BSF(64)
FI u64 popcnt(Flags *f, u64 v) { f->cf = f->of = f->sf = f->af = f->pf = 0; f->zf = v == 0; return (u64)__builtin_popcountll(v); }

// ---- x87 (fpx: a register's type, above) ----
#ifdef GUEST_LINUX
long double rintl(long double); long double floorl(long double); long double ceill(long double); long double truncl(long double);
long double sqrtl(long double); long double fabsl(long double); long double scalbnl(long double, int); long double fmodl(long double, long double);
long double remainderl(long double, long double); long double frexpl(long double, int *);
#define FX_RINT rintl
#define FX_FLOOR floorl
#define FX_CEIL ceill
#define FX_TRUNC truncl
#define FX_SQRT sqrtl
#define FX_ABS fabsl
#define FX_SCALB scalbnl
#define FX_FMOD fmodl
#define FX_FREXP frexpl
// binary128 rounded to 64 bits of mantissa, to nearest even (the bits below the 63rd fraction bit go)
static inline fpx fx64(fpx v) {
  unsigned __int128 b; __builtin_memcpy(&b, &v, 16);
  unsigned long long hi = (unsigned long long)(b >> 64), lo = (unsigned long long)b; unsigned e = (hi >> 48) & 0x7FFF;
  if (e == 0x7FFF || e == 0) return v;   // infinity, NaN, zero (and binary128's own denormals, far below the x87's range)
  unsigned long long drop = lo & ((1ull << 49) - 1), half = 1ull << 48;
  lo &= ~((1ull << 49) - 1);
  if (drop > half || (drop == half && (lo & (1ull << 49)))) { lo += 1ull << 49; if (!lo) hi++; }   // (a carry out of the fraction raises the exponent)
  b = ((unsigned __int128)hi << 64) | lo; __builtin_memcpy(&v, &b, 16);
  return v;
}
#define FXR(c, v) fxr(c, v)
#else
#define FX_RINT __builtin_rint
#define FX_FLOOR __builtin_floor
#define FX_CEIL __builtin_ceil
#define FX_TRUNC __builtin_trunc
#define FX_SQRT __builtin_sqrt
#define FX_ABS __builtin_fabs
#define FX_SCALB ldexp
#define FX_FMOD fmod
#define FX_FREXP frexp
#define FXR(c, v) (v)
#endif
double log2(double); double exp2(double); double log1p(double); double expm1(double); double ldexp(double, int);
#define ST(i) (c->st[(c->ftop + (i)) & 7])
static inline void fpush(Cpu *c, fpx v) { c->ftop = (c->ftop - 1) & 7; c->st[c->ftop] = v; }
static inline void fpop(Cpu *c) { c->ftop = (c->ftop + 1) & 7; }
// The helpers that reach guest memory take the address of the instruction that runs (a machine's image raises a
// fault there: MR / MWR use ip_, and tlb_). Called by their names, they get the caller's ip_: in a lifted function
// of a machine's image its own, elsewhere the fallback.
#ifdef GUEST_MACHINE
#define MCTX_P , u64 ip_, TlbEntry *tlb_   // and the TLB of the code's privilege
#define MCTX_A , ip_, tlb_
#else
static const u64 ip_ = 0;
#define MCTX_P , u64 ip_
#define MCTX_A , ip_
#endif
#define f80_load(c, a) f80_load_((c), (a) MCTX_A)
#define f80_store(c, a, v) f80_store_((c), (a), (v) MCTX_A)
#define fstenv(c, a) fstenv_((c), (a) MCTX_A)
#define fldenv(c, a) fldenv_((c), (a) MCTX_A)
#define fsave(c, a) fsave_((c), (a) MCTX_A)
#define frstor(c, a) frstor_((c), (a) MCTX_A)
#define fxsave(c, a) fxsave_((c), (a) MCTX_A)
#define fxrstor(c, a) fxrstor_((c), (a) MCTX_A)

#ifdef GUEST_LINUX
// the 80-bit format and binary128 have the same exponent: the mantissa's bits move (its integer bit is explicit in 80 bits)
static inline fpx f80_load_(Cpu *c, u64 a MCTX_P) {
  unsigned long long m = M64(a); u16 se = M16(a + 8); unsigned e = se & 0x7FFF; fpx v;
  if (e == 0) { v = scalbnl((fpx)m, -16382 - 63); return (se >> 15) ? -v : v; }   // zero, or a denormal
  unsigned __int128 b = ((unsigned __int128)(((unsigned long long)se << 48) | ((m << 1) >> 16)) << 64) | (unsigned long long)((m << 1) << 48);
  __builtin_memcpy(&v, &b, 16);
  return v;
}
static inline void f80_store_(Cpu *c, u64 a, fpx v MCTX_P) {
  v = fx64(v);
  unsigned __int128 b; __builtin_memcpy(&b, &v, 16);
  unsigned long long hi = (unsigned long long)(b >> 64), lo = (unsigned long long)b; unsigned e = (hi >> 48) & 0x7FFF;
  unsigned long long m = ((hi & 0xFFFFFFFFFFFFull) << 15) | (lo >> 49);
  if (e) m |= 1ull << 63;   // (binary128's denormals are below the 80-bit format's: they become zero)
  else m = 0;
  MW64(a, m); MW16(a + 8, (u16)(hi >> 48));
}
// precision control: a result rounded to 24, 53 or 64 bits
static inline fpx fxr(struct Cpu *c, fpx v);
#else
static inline double f80_load_(Cpu *c, u64 a MCTX_P) {
  u64 m = M64(a); u16 se = M16(a + 8); int e = se & 0x7FFF; int neg = se >> 15; double v;
  if (e == 0 && m == 0) v = 0.0;
  else if (e == 0x7FFF) v = (m << 1) ? __builtin_nan("") : __builtin_inf();
  else v = ldexp((double)m, e - 16383 - 63);
  return neg ? -v : v;
}
static inline void f80_store_(Cpu *c, u64 a, double v MCTX_P) {
  u64 bits; __builtin_memcpy(&bits, &v, 8);
  int neg = bits >> 63; int e = (bits >> 52) & 0x7FF; u64 frac = bits & ((1ull << 52) - 1); u64 m; int ee;
  if (e == 0 && frac == 0) { m = 0; ee = 0; }
  else if (e == 0x7FF) { m = (1ull << 63) | (frac << 11); ee = 0x7FFF; }
  else if (e == 0) { int sh = __builtin_clzll(frac) - 11; m = frac << (11 + sh); ee = 1 - 1023 + 16383 - sh; }
  else { m = (1ull << 63) | (frac << 11); ee = e - 1023 + 16383; }
  MW64(a, m); MW16(a + 8, (u16)(ee | (neg << 15)));
}
#endif
static inline void fcom_sw(Cpu *c, fpx a, fpx b) {
  c->fsw &= ~0x4500;
  if (a != a || b != b) c->fsw |= 0x4500; else if (a < b) c->fsw |= 0x100; else if (a == b) c->fsw |= 0x4000;
}
static inline u16 fstsw(Cpu *c) { return (u16)((c->fsw & ~0x3800) | ((c->ftop & 7) << 11)); }
static inline fpx fround(Cpu *c, fpx v) {
  switch ((c->fcw >> 10) & 3) { case 0: return FX_RINT(v); case 1: return FX_FLOOR(v); case 2: return FX_CEIL(v); default: return FX_TRUNC(v); }
}
#ifdef GUEST_LINUX
static inline fpx fxr(Cpu *c, fpx v) { switch ((c->fcw >> 8) & 3) { case 0: return (fpx)(float)v; case 2: return (fpx)(double)v; default: return fx64(v); } }
#endif
static inline void fxam(Cpu *c) {
  fpx v = ST(0); c->fsw &= ~0x4700;
  if (__builtin_signbit(v)) c->fsw |= 0x200;
  if (v != v) c->fsw |= 0x100; else if (__builtin_isinf(v)) c->fsw |= 0x500; else if (v == 0) c->fsw |= 0x4000; else c->fsw |= 0x400;
}
// an integer for fist / fistp (r rounded by RC) and fisttp (r chopped): out of the store's range, a NaN or an
// infinity is the integer indefinite (the lowest integer of that size)
static inline s64 fint(fpx r, int bits) {
  fpx lim = bits == 64 ? 9223372036854775808.0 : bits == 32 ? 2147483648.0 : 32768.0;
  if (!(r >= -lim && r < lim)) return bits == 64 ? (s64)0x8000000000000000ull : bits == 32 ? (s64)(s32)0x80000000u : (s64)(s16)0x8000;
  return (s64)r;
}
static inline s64 fist(Cpu *c, fpx v, int bits) { return fint(fround(c, v), bits); }

// ---- 32-bit code: EFLAGS as a whole, string operations with a direction, the rest of x87 ----
// pushfd / popfd. The arithmetic flags and DF are the function's; AC and ID round-trip through the CPU state
// (programs toggle them to tell a 486 from a 386 and to see whether CPUID exists).
FI u32 eflags_get(Cpu *c, const Flags *f) {
  return (u32)f->cf | 2u | (u32)f->pf << 2 | (u32)f->af << 4 | (u32)f->zf << 6 | (u32)f->sf << 7 | 0x200u | (u32)f->df << 10 | (u32)f->of << 11 | (c->eflags & 0x240000u);
}
FI void eflags_set(Cpu *c, Flags *f, u32 v) {
  f->cf = v & 1; f->pf = (v >> 2) & 1; f->af = (v >> 4) & 1; f->zf = (v >> 6) & 1; f->sf = (v >> 7) & 1; f->df = (v >> 10) & 1; f->of = (v >> 11) & 1;
  c->eflags = v & 0x240000u;
}
// rep movs / rep stos: ECX elements of `size` bytes, upwards or (DF set) downwards from ESI / EDI
static inline void rep_movs(Cpu *c, u8 df, u32 size) {
  u32 n = (u32)R[RCX], di = (u32)R[RDI], si = (u32)R[RSI], bytes = n * size;
  if (!df) {
    if (di - si >= bytes) __builtin_memmove((void *)GP(di), (void *)GP(si), bytes); // what is read is not written first
    else if (size == 1) for (u32 k = 0; k < n; k++) MW8(di + k, M8(si + k));
    else if (size == 2) for (u32 k = 0; k < n; k++) MW16(di + 2 * k, M16(si + 2 * k));
    else for (u32 k = 0; k < n; k++) MW32(di + 4 * k, M32(si + 4 * k));
    di += bytes; si += bytes;
  } else {
    if (size == 1) for (u32 k = 0; k < n; k++) MW8(di - k, M8(si - k));
    else if (size == 2) for (u32 k = 0; k < n; k++) MW16(di - 2 * k, M16(si - 2 * k));
    else for (u32 k = 0; k < n; k++) MW32(di - 4 * k, M32(si - 4 * k));
    di -= bytes; si -= bytes;
  }
  R[RCX] = 0; R[RDI] = di; R[RSI] = si;
}
static inline void rep_stos(Cpu *c, u8 df, u32 size) {
  u32 n = (u32)R[RCX], di = (u32)R[RDI], bytes = n * size;
  if (!df) {
    if (size == 1) __builtin_memset((void *)GP(di), (u8)R[0], n);
    else if (size == 2) for (u32 k = 0; k < n; k++) MW16(di + 2 * k, (u16)R[0]);
    else for (u32 k = 0; k < n; k++) MW32(di + 4 * k, (u32)R[0]);
    di += bytes;
  } else {
    if (size == 1) for (u32 k = 0; k < n; k++) MW8(di - k, (u8)R[0]);
    else if (size == 2) for (u32 k = 0; k < n; k++) MW16(di - 2 * k, (u16)R[0]);
    else for (u32 k = 0; k < n; k++) MW32(di - 4 * k, (u32)R[0]);
    di -= bytes;
  }
  R[RCX] = 0; R[RDI] = di;
}
#ifdef GUEST_DOS
// a DOS app's `rep movs` and `rep stos`: ES:EDI and the source's segment (their bases are 0 in a flat program)
static inline void dos_rep_movs(Cpu *c, u8 df, u32 size, u64 src_base) {
  u64 eb = c->sb[0];
  u32 n = (u32)R[RCX], di = (u32)R[RDI], si = (u32)R[RSI]; s32 d = df ? -(s32)size : (s32)size;
  if (!df && n * size >= 8) dos_note_copy((u32)(di + eb), (u32)(si + src_base), n * size);
  if (!eb && !src_base) { rep_movs(c, df, size); return; }
  for (u32 k = 0; k < n; k++) { u32 a = (u32)(di + eb), b = (u32)(si + src_base);
    if (size == 1) M8(a) = M8(b); else if (size == 2) M16(a) = M16(b); else M32(a) = M32(b); di += d; si += d; }
  R[RCX] = 0; R[RDI] = di; R[RSI] = si;
}
static inline void dos_rep_stos(Cpu *c, u8 df, u32 size) {
  u64 eb = c->sb[0];
  if (!eb) { rep_stos(c, df, size); return; }
  u32 n = (u32)R[RCX], di = (u32)R[RDI]; s32 d = df ? -(s32)size : (s32)size;
  for (u32 k = 0; k < n; k++) { u32 a = (u32)(di + eb); if (size == 1) M8(a) = (u8)R[0]; else if (size == 2) M16(a) = (u16)R[0]; else M32(a) = (u32)R[0]; di += d; }
  R[RCX] = 0; R[RDI] = di;
}
#endif
double sin(double); double cos(double); double tan(double); double atan2(double, double);
double fmod(double, double); double remainder(double, double); double frexp(double, int *);
// precision control: with PC = 00 (24 bits; Direct3D 9 selects it) add, sub, mul, div and sqrt round to float;
// 53 and 64 bits both stay doubles
static inline fpx fprec(Cpu *c, fpx v) { return (c->fcw & 0x300) ? v : (fpx)(float)v; }
// fprem / fprem1: where the exponents differ by less than 64 the remainder is complete (C2 = 0; C0, C3, C1 the
// quotient's low three bits); else a partial remainder, as the CPU's: ST(1) * 2^(D - N) taken out of ST(0) a whole
// number of times (chopped, for fprem1 too), N = 32 + D mod 32, C2 = 1 and C0, C3, C1 0. A program loops until
// C2 is 0. The quotient's low bits are exact: ST(0) mod 8 * ST(1), then 4, 2 and 1 times ST(1) taken out of it
// (each difference exact), rounded to nearest even for fprem1
static inline void fprem(Cpu *c, int nearest) {
  fpx a = ST(0), b = ST(1); int ea = 0, eb = 0; u32 n = 0;
  int fin = !__builtin_isnan(a + b) && !__builtin_isinf(a) && !__builtin_isinf(b) && b != 0;
  if (fin && a != 0) { (void)FX_FREXP(a, &ea); (void)FX_FREXP(b, &eb); }
  if (ea - eb >= 64) { ST(0) = FX_FMOD(a, FX_SCALB(b, ((ea - eb) & ~31) - 32)); c->fsw = (u16)((c->fsw & ~0x4700) | 0x400); return; }
  fpx m = FX_FMOD(a, b);
  if (fin) {
    fpx B = FX_ABS(b), r = FX_ABS(FX_FMOD(a, b * 8));   // (8 * ST(1) past the range: an infinity, and fmod gives ST(0))
    if (r >= 4 * B) { r -= 4 * B; n |= 4; }
    if (r >= 2 * B) { r -= 2 * B; n |= 2; }
    if (r >= B) { r -= B; n |= 1; }
    // (r is |m| now; fprem1 rounding the quotient up takes one more ST(1) out, exactly: r is at least half of it)
    if (nearest && (2 * r > B || (2 * r == B && (n & 1)))) { n++; m = a < 0 ? B - r : r - B; }
  }
  ST(0) = m;
  c->fsw = (u16)((c->fsw & ~0x4700) | ((n & 4) ? 0x100 : 0) | ((n & 2) ? 0x4000 : 0) | ((n & 1) ? 0x200 : 0));
}
static inline void fxtract(Cpu *c) {
  fpx v = ST(0); int e = 0;
  if (v == 0) { ST(0) = -__builtin_inf(); fpush(c, v); }
  else if (v != v || __builtin_isinf(v)) { ST(0) = v != v ? v : __builtin_inf(); fpush(c, v); }
  else { fpx m = FX_FREXP(v, &e); ST(0) = (fpx)(e - 1); fpush(c, m * 2); }
}
// the 28-byte environment and the 108-byte state of 32-bit protected mode. Which registers are empty is not
// tracked; the tag word says what the stack's top says of code that pushes and pops in pairs: the registers from the
// top to the last are in use (00), the ones below it empty (11), and with the top at 0 all are empty (a stack of
// eight values reads as an empty one). An engine checks its stack is empty by this word (id Tech 4, at the end of
// each frame). Instruction and operand pointers are zero.
static inline void fstenv_(Cpu *c, u64 a MCTX_P) {
  u32 tags = c->ftop & 7 ? (1u << (2 * (c->ftop & 7))) - 1 : 0xFFFFu;
  MW32(a, 0xFFFF0000u | c->fcw); MW32(a + 4, 0xFFFF0000u | fstsw(c)); MW32(a + 8, 0xFFFF0000u | tags);
  MW32(a + 12, 0); MW32(a + 16, 0); MW32(a + 20, 0); MW32(a + 24, 0xFFFF0000u);
}
static inline void fldenv_(Cpu *c, u64 a MCTX_P) { u16 sw = M16(a + 4); c->fcw = M16(a); c->fsw = sw & ~0x3800; c->ftop = (sw >> 11) & 7; }
static inline void fsave_(Cpu *c, u64 a MCTX_P) { fstenv(c, a); for (int i = 0; i < 8; i++) f80_store(c, a + 28 + 10 * i, ST(i)); c->ftop = 0; c->fcw = 0x37F; c->fsw = 0; }
static inline void frstor_(Cpu *c, u64 a MCTX_P) { fldenv(c, a); for (int i = 0; i < 8; i++) ST(i) = f80_load(c, a + 28 + 10 * i); }
// fxsave / fxrstor (64-bit layout): the x87 and SSE state in 512 bytes (the tag word abridged: all registers valid)
static inline void fxsave_(Cpu *c, u64 a MCTX_P) {
  MW16(a, c->fcw); MW16(a + 2, fstsw(c)); MW16(a + 4, 0xFF); MW16(a + 6, 0); MW64(a + 8, 0); MW64(a + 16, 0);
  MW32(a + 24, c->mxcsr); MW32(a + 28, 0xFFFF);
  for (int i = 0; i < 8; i++) { f80_store(c, a + 32 + 16 * i, ST(i)); MW16(a + 42 + 16 * i, 0); MW32(a + 44 + 16 * i, 0); }
  for (int i = 0; i < 16; i++) MWV(a + 160 + 16 * i, c->x[i]);
}
static inline void fxrstor_(Cpu *c, u64 a MCTX_P) {
  c->fcw = M16(a); u16 sw = M16(a + 2); c->fsw = sw & ~0x3800; c->ftop = (sw >> 11) & 7; c->mxcsr = M32(a + 24);
  for (int i = 0; i < 8; i++) ST(i) = f80_load(c, a + 32 + 16 * i);
  for (int i = 0; i < 16; i++) c->x[i] = MV(a + 160 + 16 * i);
}

// ---- more SSE, on WebAssembly SIMD where it has the same operation ----
#include <wasm_simd128.h>
static inline v128_t TOV(V a) { v128_t r; __builtin_memcpy(&r, &a, 16); return r; }
static inline V FROMV(v128_t a) { V r; __builtin_memcpy(&r, &a, 16); return r; }
#define SAT(T, LO, HI) static inline T sat_##T(s64 v) { return (T)(v < LO ? LO : v > HI ? HI : v); }
SAT(s8, -128, 127) SAT(u8, 0, 255) SAT(s16, -32768, 32767) SAT(u16, 0, 65535)
#define W2(NAME, OP) static inline V NAME(V a, V b) { return FROMV(OP(TOV(a), TOV(b))); }
W2(packsswb, wasm_i8x16_narrow_i16x8) W2(packssdw, wasm_i16x8_narrow_i32x4)
W2(packusdw, wasm_u16x8_narrow_i32x4)
W2(pmaddwd, wasm_i32x4_dot_i16x8)
W2(packuswb, wasm_u8x16_narrow_i16x8)
static inline u32 pmovmskb(V a) { return (u32)wasm_i8x16_bitmask(TOV(a)); }
static inline V pmuludq(V a, V b) { return FROMV(wasm_u64x2_extmul_low_u32x4(wasm_i32x4_shuffle(TOV(a), TOV(a), 0, 2, 0, 2), wasm_i32x4_shuffle(TOV(b), TOV(b), 0, 2, 0, 2))); }
W2(pminsw, wasm_i16x8_min) W2(pmaxsw, wasm_i16x8_max) W2(pminub, wasm_u8x16_min) W2(pmaxub, wasm_u8x16_max)
W2(pminsb, wasm_i8x16_min) W2(pmaxsb, wasm_i8x16_max) W2(pminuw, wasm_u16x8_min) W2(pmaxuw, wasm_u16x8_max)
W2(pminsd, wasm_i32x4_min) W2(pmaxsd, wasm_i32x4_max) W2(pminud, wasm_u32x4_min) W2(pmaxud, wasm_u32x4_max)
W2(paddsb, wasm_i8x16_add_sat) W2(psubsb, wasm_i8x16_sub_sat) W2(paddsw, wasm_i16x8_add_sat) W2(psubsw, wasm_i16x8_sub_sat)
W2(paddusb, wasm_u8x16_add_sat) W2(psubusb, wasm_u8x16_sub_sat) W2(paddusw, wasm_u16x8_add_sat) W2(psubusw, wasm_u16x8_sub_sat)
W2(pavgb, wasm_u8x16_avgr) W2(pavgw, wasm_u16x8_avgr) W2(pmulld, wasm_i32x4_mul)
W2(pcmpeqq, wasm_i64x2_eq) W2(pcmpgtq, wasm_i64x2_gt)
// the high halves of the 16-bit products: the odd 16-bit lanes of the two widening multiplies (3 operations; shifting
// each product down and narrowing was 5)
static inline V pmulhw(V a, V b) { v128_t x = TOV(a), y = TOV(b);
  return FROMV(wasm_i16x8_shuffle(wasm_i32x4_extmul_low_i16x8(x, y), wasm_i32x4_extmul_high_i16x8(x, y), 1, 3, 5, 7, 9, 11, 13, 15)); }
static inline V pmulhuw(V a, V b) { v128_t x = TOV(a), y = TOV(b);
  return FROMV(wasm_i16x8_shuffle(wasm_u32x4_extmul_low_u16x8(x, y), wasm_u32x4_extmul_high_u16x8(x, y), 1, 3, 5, 7, 9, 11, 13, 15)); }
// u8 x s8, pairs summed with signed saturation: each 16-bit lane's even and odd bytes apart by shifts and a mask (no
// shuffles), each product within 16 bits (255 x -128 at most)
static inline V pmaddubsw(V a, V b) { v128_t x = TOV(a), y = TOV(b);
  v128_t xe = wasm_v128_and(x, wasm_i16x8_splat(0xff)), xo = wasm_u16x8_shr(x, 8);
  v128_t ye = wasm_i16x8_shr(wasm_i16x8_shl(y, 8), 8), yo = wasm_i16x8_shr(y, 8);
  return FROMV(wasm_i16x8_add_sat(wasm_i16x8_mul(xe, ye), wasm_i16x8_mul(xo, yo))); }
static inline V psadbw(V a, V b) { v128_t x = TOV(a), y = TOV(b);
  v128_t d = wasm_v128_or(wasm_u8x16_sub_sat(x, y), wasm_u8x16_sub_sat(y, x));
  v128_t s = wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_extadd_pairwise_u8x16(d));
  return FROMV(wasm_i64x2_make((s64)(wasm_u32x4_extract_lane(s, 0) + wasm_u32x4_extract_lane(s, 1)), (s64)(wasm_u32x4_extract_lane(s, 2) + wasm_u32x4_extract_lane(s, 3)))); }
static inline V pabs_b(V a) { return FROMV(wasm_i8x16_abs(TOV(a))); }
static inline V pabs_w(V a) { return FROMV(wasm_i16x8_abs(TOV(a))); }
static inline V pabs_d(V a) { return FROMV(wasm_i32x4_abs(TOV(a))); }
static inline V pshufb(V a, V m) { return FROMV(wasm_i8x16_swizzle(TOV(a), wasm_v128_and(TOV(m), wasm_i8x16_splat((s8)0x8F)))); }
#define LANEOP(NAME, F, T, N, EXPR) static inline V NAME(V a, V b) { V r; for (int i = 0; i < N; i++) { T x = a.F[i], y = b.F[i]; r.F[i] = (EXPR); } return r; }
LANEOP(minps, ps, float, 4, x < y ? x : y) LANEOP(maxps, ps, float, 4, x > y ? x : y)
LANEOP(minpd, pd, double, 2, x < y ? x : y) LANEOP(maxpd, pd, double, 2, x > y ? x : y)
static inline V palignr(V dst, V src, u8 n) { u8 t[32]; __builtin_memcpy(t, &src, 16); __builtin_memcpy(t + 16, &dst, 16); V r; for (int i = 0; i < 16; i++) r.b[i] = n + i < 32 ? t[n + i] : 0; return r; }
static inline V pblendw(V a, V b, u8 m) { V r; for (int i = 0; i < 8; i++) r.w[i] = (m >> i) & 1 ? b.w[i] : a.w[i]; return r; }
static inline V blendps(V a, V b, u8 m) { V r; for (int i = 0; i < 4; i++) r.d[i] = (m >> i) & 1 ? b.d[i] : a.d[i]; return r; }
static inline V pblendvb(V a, V b, V m) { return FROMV(wasm_v128_bitselect(TOV(b), TOV(a), wasm_i8x16_shr(TOV(m), 7))); }
// Rounding as MXCSR.RC says (CVTSS2SI, CVTPS2DQ and the other conversions that round; ROUNDPS with imm bit 2): to
// nearest unless the app changed RC. The other modes are out of line, so that the common case costs a test of MXCSR
// and stays as small as rint alone
#define RC_OF(mxcsr) (((mxcsr) >> 13) & 3)
__attribute__((noinline)) static double sse_rint_rc(double x, u32 mxcsr) { switch (RC_OF(mxcsr)) { case 1: return __builtin_floor(x); case 2: return __builtin_ceil(x); case 3: return __builtin_trunc(x); default: return __builtin_rint(x); } }
__attribute__((noinline)) static float sse_rintf_rc(float x, u32 mxcsr) { switch (RC_OF(mxcsr)) { case 1: return __builtin_floorf(x); case 2: return __builtin_ceilf(x); case 3: return __builtin_truncf(x); default: return __builtin_rintf(x); } }
static inline double sse_rint(double x, u32 mxcsr) { return __builtin_expect(RC_OF(mxcsr) != 0, 0) ? sse_rint_rc(x, mxcsr) : __builtin_rint(x); }
static inline float sse_rintf(float x, u32 mxcsr) { return __builtin_expect(RC_OF(mxcsr) != 0, 0) ? sse_rintf_rc(x, mxcsr) : __builtin_rintf(x); }
// SSE4.1's rounding: imm bits 1:0 to nearest even, down, up, toward zero; bit 2 as MXCSR says (the lifter passes a
// constant imm: MXCSR is read only for bit 2)
static inline double sse_round(double x, u8 m, u32 mxcsr) { if (m & 4) return sse_rint(x, mxcsr); switch (m & 3) { case 1: return __builtin_floor(x); case 2: return __builtin_ceil(x); case 3: return __builtin_trunc(x); default: return __builtin_rint(x); } }
static inline float sse_roundf(float x, u8 m, u32 mxcsr) { if (m & 4) return sse_rintf(x, mxcsr); switch (m & 3) { case 1: return __builtin_floorf(x); case 2: return __builtin_ceilf(x); case 3: return __builtin_truncf(x); default: return __builtin_rintf(x); } }
// the packed forms test MXCSR once, and their loop of rint is the one clang makes wasm SIMD of
// (on plain vector types, which wasm passes in a register: a union V goes through the stack)
typedef float sse_f4 __attribute__((vector_size(16))); typedef double sse_d2 __attribute__((vector_size(16)));
__attribute__((noinline)) static sse_f4 roundps_rc(sse_f4 a, u32 mxcsr) { for (int i = 0; i < 4; i++) a[i] = sse_rintf_rc(a[i], mxcsr); return a; }
__attribute__((noinline)) static sse_d2 roundpd_rc(sse_d2 a, u32 mxcsr) { for (int i = 0; i < 2; i++) a[i] = sse_rint_rc(a[i], mxcsr); return a; }
static inline V roundps(V a, u8 m, u32 mxcsr) {
  if (m & 4 && __builtin_expect(RC_OF(mxcsr) != 0, 0)) a.ps = roundps_rc(a.ps, mxcsr);
  V r; for (int i = 0; i < 4; i++) r.ps[i] = sse_roundf(a.ps[i], m & 3, 0); return r; }
static inline V roundpd(V a, u8 m, u32 mxcsr) {
  if (m & 4 && __builtin_expect(RC_OF(mxcsr) != 0, 0)) a.pd = roundpd_rc(a.pd, mxcsr);
  V r; for (int i = 0; i < 2; i++) r.pd[i] = sse_round(a.pd[i], m & 3, 0); return r; }
static inline V blendpd(V a, V b, u8 m) { V r; for (int i = 0; i < 2; i++) r.q[i] = (m >> i) & 1 ? b.q[i] : a.q[i]; return r; }
static inline V blendvps(V a, V b, V m) { V r; for (int i = 0; i < 4; i++) r.d[i] = m.d[i] >> 31 ? b.d[i] : a.d[i]; return r; }
static inline V blendvpd(V a, V b, V m) { V r; for (int i = 0; i < 2; i++) r.q[i] = m.q[i] >> 63 ? b.q[i] : a.q[i]; return r; }
// SSSE3's horizontal adds and subtracts: pairs of a's elements, then pairs of b's (phaddsw / phsubsw saturate)
static inline s16 sat16(int x) { return x > 32767 ? 32767 : x < -32768 ? -32768 : x; }
static inline V phaddw(V a, V b) { V r; for (int k = 0; k < 4; k++) { r.w[k] = a.w[2 * k] + a.w[2 * k + 1]; r.w[k + 4] = b.w[2 * k] + b.w[2 * k + 1]; } return r; }
static inline V phsubw(V a, V b) { V r; for (int k = 0; k < 4; k++) { r.w[k] = a.w[2 * k] - a.w[2 * k + 1]; r.w[k + 4] = b.w[2 * k] - b.w[2 * k + 1]; } return r; }
static inline V phaddsw(V a, V b) { V r; for (int k = 0; k < 4; k++) { r.sw[k] = sat16(a.sw[2 * k] + a.sw[2 * k + 1]); r.sw[k + 4] = sat16(b.sw[2 * k] + b.sw[2 * k + 1]); } return r; }
static inline V phsubsw(V a, V b) { V r; for (int k = 0; k < 4; k++) { r.sw[k] = sat16(a.sw[2 * k] - a.sw[2 * k + 1]); r.sw[k + 4] = sat16(b.sw[2 * k] - b.sw[2 * k + 1]); } return r; }
static inline V phaddd(V a, V b) { V r; r.d[0] = a.d[0] + a.d[1]; r.d[1] = a.d[2] + a.d[3]; r.d[2] = b.d[0] + b.d[1]; r.d[3] = b.d[2] + b.d[3]; return r; }
static inline V phsubd(V a, V b) { V r; r.d[0] = a.d[0] - a.d[1]; r.d[1] = a.d[2] - a.d[3]; r.d[2] = b.d[0] - b.d[1]; r.d[3] = b.d[2] - b.d[3]; return r; }
// pmulhrsw: (a * b + 0x4000) >> 15 on signed words; psign*: b's sign on a's element (0 when b's is 0)
static inline V pmulhrsw(V a, V b) { V r; for (int k = 0; k < 8; k++) r.sw[k] = (s16)((((s32)a.sw[k] * b.sw[k]) >> 14) + 1 >> 1); return r; }
static inline V psignb(V a, V b) { V r; for (int k = 0; k < 16; k++) r.sb[k] = b.sb[k] < 0 ? (s8)-a.sb[k] : b.sb[k] ? a.sb[k] : 0; return r; }
static inline V psignw(V a, V b) { V r; for (int k = 0; k < 8; k++) r.sw[k] = b.sw[k] < 0 ? (s16)-a.sw[k] : b.sw[k] ? a.sw[k] : 0; return r; }
static inline V psignd(V a, V b) { V r; for (int k = 0; k < 4; k++) r.sd[k] = b.sd[k] < 0 ? (s32)(0u - (u32)a.sd[k]) : b.sd[k] ? a.sd[k] : 0; return r; }
static inline V pmuldq(V a, V b) { V r; r.sq[0] = (s64)a.sd[0] * b.sd[0]; r.sq[1] = (s64)a.sd[2] * b.sd[2]; return r; }
// phminposuw: the smallest of the eight unsigned words, and its index (the first, when several are)
static inline V phminposuw(V a) { unsigned m = 0; for (int k = 1; k < 8; k++) if (a.w[k] < a.w[m]) m = k; V r = {0}; r.w[0] = a.w[m]; r.w[1] = m; return r; }
static inline V insertps(V a, u32 v, u8 m) { V r = a; r.d[(m >> 4) & 3] = v; for (int i = 0; i < 4; i++) if ((m >> i) & 1) r.d[i] = 0; return r; }
// dpps, dppd: the products the immediate picks (else +0.0), summed as the manual pairs them, (p0 + p1) + (p2 + p3):
// a running sum from 0 rounds otherwise and turns a sum of -0.0s into +0.0
static inline V dpps(V a, V b, u8 m) { float p[4]; for (int i = 0; i < 4; i++) p[i] = (m >> (4 + i)) & 1 ? a.ps[i] * b.ps[i] : 0.0f;
  float s = (p[0] + p[1]) + (p[2] + p[3]); V r; for (int i = 0; i < 4; i++) r.ps[i] = (m >> i) & 1 ? s : 0.0f; return r; }
static inline V dppd(V a, V b, u8 m) { double p0 = m & 0x10 ? a.pd[0] * b.pd[0] : 0.0, p1 = m & 0x20 ? a.pd[1] * b.pd[1] : 0.0, s = p0 + p1;
  V r; for (int i = 0; i < 2; i++) r.pd[i] = (m >> i) & 1 ? s : 0.0; return r; }
// A training run (PISCO_PROFILE, tools/build-side.sh): each lifted function says once that it ran (rt_prof_fn), so
// that a library can be lifted again with only the functions that run (lifter --only)
#ifdef PISCO_PROFILE
void rt_prof_fn(const char *module, u64 at);
#ifndef PROF_NAME
#define PROF_NAME "app"
#endif
#define PROF_FN(a) do { static unsigned char seen_; if (!seen_) { seen_ = 1; rt_prof_fn(PROF_NAME, a); } } while (0)
#else
#define PROF_FN(a) ((void)0)
#endif
// SSE3
static inline V movshdup(V a) { V r; r.d[0] = r.d[1] = a.d[1]; r.d[2] = r.d[3] = a.d[3]; return r; }
static inline V movsldup(V a) { V r; r.d[0] = r.d[1] = a.d[0]; r.d[2] = r.d[3] = a.d[2]; return r; }
static inline V haddps(V a, V b) { V r; r.ps[0] = a.ps[0] + a.ps[1]; r.ps[1] = a.ps[2] + a.ps[3]; r.ps[2] = b.ps[0] + b.ps[1]; r.ps[3] = b.ps[2] + b.ps[3]; return r; }
static inline V hsubps(V a, V b) { V r; r.ps[0] = a.ps[0] - a.ps[1]; r.ps[1] = a.ps[2] - a.ps[3]; r.ps[2] = b.ps[0] - b.ps[1]; r.ps[3] = b.ps[2] - b.ps[3]; return r; }
static inline V haddpd(V a, V b) { V r; r.pd[0] = a.pd[0] + a.pd[1]; r.pd[1] = b.pd[0] + b.pd[1]; return r; }
static inline V hsubpd(V a, V b) { V r; r.pd[0] = a.pd[0] - a.pd[1]; r.pd[1] = b.pd[0] - b.pd[1]; return r; }
static inline V addsubps(V a, V b) { V r; r.ps[0] = a.ps[0] - b.ps[0]; r.ps[1] = a.ps[1] + b.ps[1]; r.ps[2] = a.ps[2] - b.ps[2]; r.ps[3] = a.ps[3] + b.ps[3]; return r; }
static inline V addsubpd(V a, V b) { V r; r.pd[0] = a.pd[0] - b.pd[0]; r.pd[1] = a.pd[1] + b.pd[1]; return r; }
// PCLMULQDQ: the carry-less product of a quadword of each (imm bit 0: a's high one, bit 4: b's)
static inline V pclmulqdq(V a, V b, u8 m) {
  u64 x = a.q[m & 1], y = b.q[(m >> 4) & 1], lo = 0, hi = 0;
  for (int i = 0; i < 64; i++) if ((y >> i) & 1) { lo ^= x << i; if (i) hi ^= x >> (64 - i); }
  V r; r.q[0] = lo; r.q[1] = hi; return r;
}
// SSE4.2's CRC32 (the Castagnoli polynomial, reflected), a byte at a time
static inline u32 crc32c(u32 c, u64 v, int bytes) {
  for (int k = 0; k < bytes; k++) { c ^= (u8)(v >> (8 * k)); for (int i = 0; i < 8; i++) c = c & 1 ? (c >> 1) ^ 0x82F63B78u : c >> 1; }
  return c;
}
static inline V shufpd(V a, V b, u8 i) { V r; r.q[0] = a.q[i & 1]; r.q[1] = b.q[(i >> 1) & 1]; return r; }
static inline V vlow64(u64 lo) { return vfrom64(lo); }
#define PMOVX(NAME, OP) static inline V NAME(V s) { return FROMV(OP(TOV(s))); }
PMOVX(pmovsxbw, wasm_i16x8_extend_low_i8x16) PMOVX(pmovsxwd, wasm_i32x4_extend_low_i16x8) PMOVX(pmovsxdq, wasm_i64x2_extend_low_i32x4)
PMOVX(pmovzxbw, wasm_u16x8_extend_low_u8x16) PMOVX(pmovzxwd, wasm_u32x4_extend_low_u16x8) PMOVX(pmovzxdq, wasm_u64x2_extend_low_u32x4)
static inline V pmovsxbd(V s) { return pmovsxwd(pmovsxbw(s)); }
static inline V pmovsxbq(V s) { return pmovsxdq(pmovsxwd(pmovsxbw(s))); }
static inline V pmovsxwq(V s) { return pmovsxdq(pmovsxwd(s)); }
static inline V pmovzxbd(V s) { return pmovzxwd(pmovzxbw(s)); }
static inline V pmovzxbq(V s) { return pmovzxdq(pmovzxwd(pmovzxbw(s))); }
static inline V pmovzxwq(V s) { return pmovzxdq(pmovzxwd(s)); }
static inline u32 movmskps(V a) { return (u32)wasm_i32x4_bitmask(TOV(a)); }
static inline u32 movmskpd(V a) { return (u32)wasm_i64x2_bitmask(TOV(a)); }
// SSE4.2 string compares (pcmp[ei]str[im]), Intel SDM vol. 2 "PCMPxSTRx": the intermediate result IntRes2 as a
// bit mask, flags set. la / lb: explicit lengths (absolute value, saturated), or -1 for implicit (up to a zero element).
static inline s64 pcmp_elem(V v, int i, int fmt) { switch (fmt) { case 0: return v.b[i]; case 1: return v.w[i]; case 2: return v.sb[i]; default: return v.sw[i]; } }
static inline u32 pcmpstr(Flags *f, V a, V b, s64 la, s64 lb, u8 imm) {
  int fmt = imm & 3, n = fmt & 1 ? 8 : 16, agg = (imm >> 2) & 3, pol = (imm >> 4) & 3;
  if (la < 0) { la = 0; while (la < n && pcmp_elem(a, (int)la, fmt)) la++; } else { if (la < 0) la = -la; if (la > n) la = n; }
  if (lb < 0) { lb = 0; while (lb < n && pcmp_elem(b, (int)lb, fmt)) lb++; } else { if (lb < 0) lb = -lb; if (lb > n) lb = n; }
  u32 r = 0;
  for (int j = 0; j < n; j++) {
    int bit = 0, vb = j < lb;
    switch (agg) {
    case 0: for (int i = 0; i < la && vb && !bit; i++) bit = pcmp_elem(a, i, fmt) == pcmp_elem(b, j, fmt); break;     // equal any
    case 1: for (int i = 0; i + 1 < la && vb && !bit; i += 2) bit = pcmp_elem(b, j, fmt) >= pcmp_elem(a, i, fmt) && pcmp_elem(b, j, fmt) <= pcmp_elem(a, i + 1, fmt); break; // ranges
    case 2: { int va = j < la; bit = va && vb ? pcmp_elem(a, j, fmt) == pcmp_elem(b, j, fmt) : !va && !vb; break; } // equal each
    default: bit = 1; for (int k = 0; k < n - j && bit; k++) { int va = k < la, vbk = j + k < lb; if (!va) break; bit = vbk && pcmp_elem(a, k, fmt) == pcmp_elem(b, j + k, fmt); } // equal ordered
    }
    r |= (u32)bit << j;
  }
  u32 valid = lb >= 32 ? 0xFFFFFFFFu : (1u << lb) - 1, all = (1u << n) - 1;
  if (pol == 1) r = ~r & all; else if (pol == 3) r ^= valid;
  f->cf = r != 0; f->zf = lb < n; f->sf = la < n; f->of = r & 1; f->af = f->pf = 0;
  return r;
}
static inline u32 pcmpstri(u32 r, u8 imm) { int n = imm & 1 ? 8 : 16; return !r ? (u32)n : imm & 0x40 ? 31 - (u32)__builtin_clz(r) : (u32)__builtin_ctz(r); }
static inline V pcmpstrm(u32 r, u8 imm) {
  V m; m.q[0] = m.q[1] = 0;
  if (!(imm & 0x40)) { m.d[0] = r; return m; }
  for (int j = 0; j < (imm & 1 ? 8 : 16); j++) if (r >> j & 1) { if (imm & 1) m.w[j] = 0xFFFF; else m.b[j] = 0xFF; }
  return m;
}
FI void ptest(Flags *f, V a, V b) { f->zf = ((a.q[0] & b.q[0]) | (a.q[1] & b.q[1])) == 0; f->cf = ((~a.q[0] & b.q[0]) | (~a.q[1] & b.q[1])) == 0; f->of = f->sf = f->af = f->pf = 0; }
static inline s32 cvt_f2i32(double v) { return (v >= -2147483648.0 && v < 2147483648.0) ? (s32)v : (s32)0x80000000; }
static inline s64 cvt_f2i64(double v) { return (v >= -9223372036854775808.0 && v < 9223372036854775808.0) ? (s64)v : (s64)0x8000000000000000ull; }
// CVTPS2DQ, CVTPD2DQ: rounded as MXCSR says, tested once (the loop of rint and the range check are wasm SIMD)
static inline V cvtps2dq(V s, u32 mxcsr) {
  V r; if (__builtin_expect(RC_OF(mxcsr) != 0, 0)) s.ps = roundps_rc(s.ps, mxcsr);
  for (int k = 0; k < 4; k++) r.sd[k] = cvt_f2i32(__builtin_rintf(s.ps[k])); return r; }
static inline V cvtpd2dq(V s, u32 mxcsr) {
  V r = vzero(); if (__builtin_expect(RC_OF(mxcsr) != 0, 0)) s.pd = roundpd_rc(s.pd, mxcsr);
  r.sd[0] = cvt_f2i32(__builtin_rint(s.pd[0])); r.sd[1] = cvt_f2i32(__builtin_rint(s.pd[1])); return r; }
#include "avx.h"
