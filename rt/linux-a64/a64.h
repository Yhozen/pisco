// The aarch64 runtime (base/linux-a64): memory, registers, flags and helpers for the C the lifter makes of
// aarch64 code (crates/lifter/src/a64.rs; tools/multiisa/a2c/a2c-rt.h, which it was copied from).
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdint.h>
#include <string.h>
#include <time.h>
// build-app.sh compiles lifted code -ffreestanding (no builtins): the many small fixed-size copies of the vector
// registers and flags have to stay inline loads and stores, not calls to libc's memcpy (CoreMark 10.3k it/s → 15k)
#define memcpy(d, s, n) __builtin_memcpy(d, s, n)
#define memset(d, c, n) __builtin_memset(d, c, n)
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;
typedef unsigned __int128 u128; typedef __int128 i128;
typedef u8 u8_ua __attribute__((aligned(1))); typedef u16 u16_ua __attribute__((aligned(1)));
typedef u32 u32_ua __attribute__((aligned(1))); typedef u64 u64_ua __attribute__((aligned(1)));
typedef i8 i8_ua __attribute__((aligned(1))); typedef i16 i16_ua __attribute__((aligned(1)));
typedef i32 i32_ua __attribute__((aligned(1))); typedef i64 i64_ua __attribute__((aligned(1)));
// A_FIXED: the guest's memory and its registers at fixed addresses, not as symbols: a lifted module loaded into a
// running JIT that already keeps them there (tools/aotjit/live.sh). Its own flags and the rest stay its own
#ifdef A_FIXED
#define G ((u8 *)A_FIXED_G)
#else
extern u8 G[];
#endif
#define LD(t, a) (*(t##_ua *)(G + (u32)(a)))
#define ST(t, a, v) (*(t##_ua *)(G + (u32)(a)) = (t)(v))
// LSE atomics: the memory at a as a t; a read-modify-write of it (o gets the old value; e, of o, is the new one), a
// compare-and-swap loop; and a compare-and-swap (e, the expected value, gets the old one). tools/proofs/a64/harness.c has
// all three on its window of memory, as plain loads and stores (CBMC's own compare-and-swap took 85 s and 5 GB a form)
// (aligned to its size, as an A64 atomic must be, else it faults; wasm's traps. Without the assumption clang takes G's
// alignment, 1, and calls __atomic_load and __atomic_compare_exchange, which wasm has not got: the link fails)
#define MP(t, a) ((t *)__builtin_assume_aligned(G + (u32)(a), sizeof(t)))
#define ARMW(t, a, o, e) do o = __atomic_load_n(MP(t, a), __ATOMIC_SEQ_CST); while (!ACAS(t, a, o, e))
#define ACAS(t, a, e, v) __atomic_compare_exchange_n(MP(t, a), &(e), (t)(v), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
struct a_seg { u64 va; const unsigned char *data; u64 filesz, memsz; };
// the guest's registers: x0-x30, sp, NZCV, TPIDR_EL0, TPIDRRO_EL0 (Darwin's thread pointer: SVC80's platform call sets it), v0-v31
#ifdef A_FIXED
#define X (*(u64 (*)[32])A_FIXED_X)
#define SP (*(u64 *)(A_FIXED_X + 248))
#define VR (*(u8 (*)[32][16])A_FIXED_VR)
extern u64 TPIDR, TPIDRRO; extern u32 N, Z, C, V;
#else
extern u64 X[32], SP, TPIDR, TPIDRRO; extern u32 N, Z, C, V; extern u8 VR[32][16];
#endif
// PSTATE's DIT (bit 24), SSBS (bit 12) and TCO (bit 25), as MRS reads them
extern u64 PSX;
// svc #0x80: a Darwin system call, its number in X16 (this runtime is Linux's: sys.c stops the program)
void SVC80(u64 pc);
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5);
_Noreturn void trap(u64 pc, const char *why);
// LIFTER_A64_XREGS=scalar (crates/lifter/src/a64.rs): the lifted code keeps x0-x30 and xzr's slot in 32 globals, X_0 to
// X_31, instead of the array X, so the C compiler need not count on a store to one register leaving the others as they
// were. On wasm each becomes a global of its own, which the engine keeps out of linear memory (fixtures/a64bench:
// docs/speed.md). X stays what the runtime reads: a_run loads the 32 from it and stores them back, and so does the
// lifted code round a_jit and SVC80, which read and write X
#define A_X32(m) m(0) m(1) m(2) m(3) m(4) m(5) m(6) m(7) m(8) m(9) m(10) m(11) m(12) m(13) m(14) m(15) m(16) m(17) m(18) m(19) m(20) m(21) m(22) m(23) m(24) m(25) m(26) m(27) m(28) m(29) m(30) m(31)
#ifdef A_XREGS_SCALAR
#define A_XR(n) X_##n
#define A_XDECL(n) extern u64 X_##n;
#define A_XDEF(n) u64 X_##n;
#define A_XSAVE1(n) X[n] = X_##n;
#define A_XLOAD1(n) X_##n = X[n];
A_X32(A_XDECL)
static inline void a_xsave(void) { A_X32(A_XSAVE1) }
static inline void a_xload(void) { A_X32(A_XLOAD1) }
#define SVC80(pc) (a_xsave(), SVC80(pc), a_xload())
#else
#define A_XR(n) X[n]
#endif
#ifndef A_FLAGS_ABI
static inline u64 ADDC64(u64 a, u64 b, u32 cin) { u64 r = a + b + cin; u128 w = (u128)a + b + cin; N = r >> 63; Z = r == 0; C = (u32)(w >> 64); V = (((a ^ r) & (b ^ r)) >> 63) & 1; return r; }
static inline u32 ADDC32(u32 a, u32 b, u32 cin) { u32 r = a + b + cin; u64 w = (u64)a + b + cin; N = r >> 31; Z = r == 0; C = (u32)(w >> 32); V = (((a ^ r) & (b ^ r)) >> 31) & 1; return r; }
#else
// LIFTER_A64_FLAGS=abi (crates/lifter/src/a64.rs) keeps the flags in each function's own copies (A_FLAGS_LOCAL), which the
// AAPCS64 allows: NZCV are not kept across a call, and no function may count on them at its entry. Such a function
// writes them back (A_FLAGS_OUT) when a branch leaves it for another chunk, which may be the same guest function's next
// part. The flags are then set by macros, which write whichever N, Z, C and V are in scope
static inline u32 a_gN(void) { return N; } static inline u32 a_gZ(void) { return Z; }
static inline u32 a_gC(void) { return C; } static inline u32 a_gV(void) { return V; }
#define A_FLAGS_LOCAL u32 N = a_gN(), Z = a_gZ(), C = a_gC(), V = a_gV(); (void)N; (void)Z; (void)C; (void)V
static inline void a_sF(u32 n, u32 z, u32 c, u32 v) { N = n; Z = z; C = c; V = v; }
#define A_FLAGS_OUT a_sF(N, Z, C, V)
#define ADDC64(x_, y_, c_) ({ u64 F_a = (x_), F_b = (y_); u32 F_c = (c_); u64 F_r = F_a + F_b + F_c; u128 F_w = (u128)F_a + F_b + F_c; N = F_r >> 63; Z = F_r == 0; C = (u32)(F_w >> 64); V = (((F_a ^ F_r) & (F_b ^ F_r)) >> 63) & 1; F_r; })
#define ADDC32(x_, y_, c_) ({ u32 F_a = (x_), F_b = (y_); u32 F_c = (c_); u32 F_r = F_a + F_b + F_c; u64 F_w = (u64)F_a + F_b + F_c; N = F_r >> 31; Z = F_r == 0; C = (u32)(F_w >> 32); V = (((F_a ^ F_r) & (F_b ^ F_r)) >> 31) & 1; F_r; })
#endif
#define ADDS64(a, b) ADDC64((a), (b), 0)
#define ADDS32(a, b) ADDC32((a), (b), 0)
#define SUBS64(a, b) ADDC64((a), ~(u64)(b), 1)
#define SUBS32(a, b) ADDC32((a), ~(u32)(b), 1)
#ifndef A_FLAGS_ABI
static inline u64 LOG64(u64 r) { N = r >> 63; Z = r == 0; C = 0; V = 0; return r; }
static inline u32 LOG32(u32 r) { N = r >> 31; Z = r == 0; C = 0; V = 0; return r; }
static inline void NZCVI(u32 f) { N = (f >> 3) & 1; Z = (f >> 2) & 1; C = (f >> 1) & 1; V = f & 1; }
static inline void FCMP(double a, double b) { if (a != a || b != b) NZCVI(3); else if (a == b) NZCVI(6); else if (a < b) NZCVI(8); else NZCVI(2); }
#else
#define LOG64(x_) ({ u64 F_r = (x_); N = F_r >> 63; Z = F_r == 0; C = 0; V = 0; F_r; })
#define LOG32(x_) ({ u32 F_r = (x_); N = F_r >> 31; Z = F_r == 0; C = 0; V = 0; F_r; })
#define NZCVI(x_) do { u32 F_f = (x_); N = (F_f >> 3) & 1; Z = (F_f >> 2) & 1; C = (F_f >> 1) & 1; V = F_f & 1; } while (0)
#define FCMP(x_, y_) do { double F_x = (x_), F_y = (y_); if (F_x != F_x || F_y != F_y) NZCVI(3); else if (F_x == F_y) NZCVI(6); else if (F_x < F_y) NZCVI(8); else NZCVI(2); } while (0)
#endif
#define C_EQ (Z) 
#define C_NE (!Z)
#define C_HS (C)
#define C_LO (!C)
#define C_MI (N)
#define C_PL (!N)
#define C_VS (V)
#define C_VC (!V)
#define C_HI (C && !Z)
#define C_LS (!(C && !Z))
#define C_GE (N == V)
#define C_LT (N != V)
#define C_GT (!Z && N == V)
#define C_LE (!(!Z && N == V))
#define C_AL (1)
static inline u64 CLZ64(u64 v) { return v ? (u64)__builtin_clzll(v) : 64; }
static inline u32 CLZ32(u32 v) { return v ? (u32)__builtin_clz(v) : 32; }
static inline u64 ROR64(u64 v, unsigned s) { s &= 63; return s ? (v >> s) | (v << (64 - s)) : v; }
static inline u32 ROR32(u32 v, unsigned s) { s &= 31; return s ? (v >> s) | (v << (32 - s)) : v; }
// vector registers as bytes
static inline double FD(int r) { double d; memcpy(&d, VR[r], 8); return d; }
static inline void SETD(int r, double d) { memset(VR[r], 0, 16); memcpy(VR[r], &d, 8); }
static inline u64 VD(int r) { u64 v; memcpy(&v, VR[r], 8); return v; }
static inline void SETV64(int r, u64 v) { memset(VR[r], 0, 16); memcpy(VR[r], &v, 8); }
static inline void SETV32(int r, u32 v) { memset(VR[r], 0, 16); memcpy(VR[r], &v, 4); }
static inline u64 FCVTZU32(double d) { if (d != d || d <= 0) return 0; if (d >= 4294967295.0) return 0xffffffffu; return (u32)d; }
static inline u64 VGET(int r, int es, int i) { u64 v = 0; memcpy(&v, VR[r] + i * es, es); return v; }
static inline i64 VGETS(int r, int es, int i) { u64 v = VGET(r, es, i); int s = 64 - 8 * es; return (i64)(v << s) >> s; }
static inline float FS(int r) { float f; memcpy(&f, VR[r], 4); return f; }
static inline void SETS(int r, float f) { u32 b; memcpy(&b, &f, 4); SETV32(r, b); }
// Arm's NaNs (FPProcessNaNs, FPDefaultNaN, FPCR 0): of the NaN operands, the first signalling one quietened, else the
// first quiet one, in operand order; a NaN made of numbers (0*inf, inf-inf, sqrt(-1)) is the default NaN, positive.
// The host's bits differ (x86's default NaN is negative and takes its own operand order; wasm's are not fixed).
static inline u32 FB32(float f) { u32 b; memcpy(&b, &f, 4); return b; }
static inline float BF32(u32 b) { float f; memcpy(&f, &b, 4); return f; }
static inline u64 FB64(double d) { u64 b; memcpy(&b, &d, 8); return b; }
static inline double BF64(u64 b) { double d; memcpy(&d, &b, 8); return d; }
static inline float NANS(int k, float a, float b, float c) {
  u32 o[3] = {FB32(a), FB32(b), FB32(c)};
  for (int i = 0; i < k; i++) if ((o[i] & 0x7fffffffu) > 0x7f800000u && !(o[i] & 0x400000u)) return BF32(o[i] | 0x400000u);
  for (int i = 0; i < k; i++) if ((o[i] & 0x7fffffffu) > 0x7f800000u) return BF32(o[i]);
  return BF32(0x7fc00000u);
}
static inline double NAND(int k, double a, double b, double c) {
  u64 o[3] = {FB64(a), FB64(b), FB64(c)};
  for (int i = 0; i < k; i++) if ((o[i] & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL && !(o[i] & 0x8000000000000ULL)) return BF64(o[i] | 0x8000000000000ULL);
  for (int i = 0; i < k; i++) if ((o[i] & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL) return BF64(o[i]);
  return BF64(0x7ff8000000000000ULL);
}
// r, the host's result of the operation on a (and b): itself if a number, else Arm's NaN
static inline float FOP1S(float r, float a) { return r == r ? r : NANS(1, a, a, a); }
static inline double FOP1D(double r, double a) { return r == r ? r : NAND(1, a, a, a); }
static inline float FOPS(float r, float a, float b) { return r == r ? r : NANS(2, a, b, b); }
static inline double FOPD(double r, double a, double b) { return r == r ? r : NAND(2, a, b, b); }
// FPMulAdd(addend, op1, op2): its NaNs in that order; a quiet NaN addend with an infinity times a zero is the default NaN
// A64_WASM_RELAXED_FMA (wasm built with -mrelaxed-simd): the engine's relaxed multiply-add, which is the host's
// fused one where it has one (x86 with FMA3, every arm64) and a multiply and an add where not, so a page loads that
// build only once it has checked (tests/a64fma/probe.mjs; else the default build). wasm has no fma of its own: the
// default calls libm's fmaf and fma, in software (the float workload of fixtures/a64bench: 282 ms default, 157
// relaxed); FMAS and FMAD, the FMLA and FMADD forms of single and double precision
#if defined(A64_WASM_RELAXED_FMA) && defined(__wasm_relaxed_simd__)
typedef float a_v4f __attribute__((vector_size(16)));
typedef double a_v2d __attribute__((vector_size(16)));
static inline float A_FMAF(float n, float m, float a) { a_v4f N = {n}, M = {m}, A = {a}; return __builtin_wasm_relaxed_madd_f32x4(N, M, A)[0]; }
static inline double A_FMA(double n, double m, double a) { a_v2d N = {n}, M = {m}, A = {a}; return __builtin_wasm_relaxed_madd_f64x2(N, M, A)[0]; }
#elif defined(A64_WASM_RELAXED_FMA)
#error "A64_WASM_RELAXED_FMA needs wasm with relaxed SIMD (-msimd128 -mrelaxed-simd)"
#else
#define A_FMAF __builtin_fmaf
#define A_FMA __builtin_fma
#endif
static inline float FMAS(float a, float n, float m) {
  float r = A_FMAF(n, m, a); if (r == r) return r;
  if (a != a && (FB32(a) & 0x400000u) && ((__builtin_isinf(n) && m == 0) || (n == 0 && __builtin_isinf(m)))) return BF32(0x7fc00000u);
  return NANS(3, a, n, m);
}
static inline double FMAD(double a, double n, double m) {
  double r = A_FMA(n, m, a); if (r == r) return r;
  if (a != a && (FB64(a) & 0x8000000000000ULL) && ((__builtin_isinf(n) && m == 0) || (n == 0 && __builtin_isinf(m)))) return BF64(0x7ff8000000000000ULL);
  return NAND(3, a, n, m);
}
// FCVT between single and double: a NaN keeps its sign and the top of its payload, quietened (FPConvertNaN)
static inline double FCVTDS(float f) { u32 a = FB32(f); if ((a & 0x7fffffffu) > 0x7f800000u) return BF64((u64)(a >> 31) << 63 | 0x7ff8000000000000ULL | (u64)(a & 0x3fffffu) << 29); return (double)f; }
static inline float FCVTSD(double d) { u64 a = FB64(d); if ((a & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL) return BF32((u32)(a >> 63) << 31 | 0x7fc00000u | (u32)(a >> 29 & 0x3fffffu)); return (float)d; }
static inline u32 FCVTZS32(double d) { if (d != d) return 0; if (d >= 2147483647.0) return 0x7fffffff; if (d <= -2147483648.0) return 0x80000000u; return (u32)(i32)d; }
// LIFTER_A64_HLE: guest library routines the host does (crates/lifter/src/a64.rs): x0, x1, x2 as the AAPCS64 passes
// them; x0 is left as it came, the routines' result. On wasm, -mbulk-memory makes these memory.copy and memory.fill
// (fixtures/a64copy, 1 MB copies: 62.6 ms lifted, 30.5 with these; docs/speed.md)
static inline void A_HLE_memmove(void) { __builtin_memmove(G + (u32)A_XR(0), G + (u32)A_XR(1), A_XR(2)); }
static inline void A_HLE_memcpy(void) { A_HLE_memmove(); }
static inline void A_HLE_memset(void) { memset(G + (u32)A_XR(0), (int)(u8)A_XR(1), A_XR(2)); }
static inline void A_HLE_bzero(void) { memset(G + (u32)A_XR(0), 0, A_XR(1)); }
// CNTVCT_EL0, the virtual counter, at Apple's 24 MHz (CNTFRQ_EL0), from the host's monotonic clock
static inline u64 CNTVCT(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 24000000ULL + (u64)t.tv_nsec * 3 / 125; }
// PACGA with the key 0 (kwemu runs with the pointer authentication keys off): ComputePAC, QARMA-64, as the Arm ARM
// and QEMU's target/arm/pauth_helper.c have it; the result's top 32 bits, the bottom 32 zero
static inline u64 PAC_NIB(u64 i, int b) { return (i >> b) & 0xf; }
static inline u64 PAC_SHUF(u64 i, const unsigned char *p) { u64 o = 0; for (int k = 0; k < 16; k++) o |= PAC_NIB(i, p[k] * 4) << (k * 4); return o; }
static inline u64 PAC_SUB(u64 i, const unsigned char *s) { u64 o = 0; for (int b = 0; b < 64; b += 4) o |= (u64)s[(i >> b) & 0xf] << b; return o; }
static inline int PAC_ROT(int c, int n) { c |= c << 4; return (c >> (4 - n)) & 0xf; }
static inline u64 PAC_MULT(u64 i) {
	u64 o = 0;
	for (int b = 0; b < 16; b += 4) {
		int i0 = PAC_NIB(i, b), i4 = PAC_NIB(i, b + 16), i8 = PAC_NIB(i, b + 32), ic = PAC_NIB(i, b + 48);
		o |= (u64)(PAC_ROT(ic, 1) ^ PAC_ROT(i8, 2) ^ PAC_ROT(i4, 1)) << b;
		o |= (u64)(PAC_ROT(ic, 2) ^ PAC_ROT(i8, 1) ^ PAC_ROT(i0, 1)) << (b + 16);
		o |= (u64)(PAC_ROT(ic, 1) ^ PAC_ROT(i4, 1) ^ PAC_ROT(i0, 2)) << (b + 32);
		o |= (u64)(PAC_ROT(i8, 1) ^ PAC_ROT(i4, 2) ^ PAC_ROT(i0, 1)) << (b + 48);
	}
	return o;
}
static inline u64 PAC_TWK(u64 i, int inv) {
	static const unsigned char p[16] = {4, 5, 6, 7, 11, 2, 3, 8, 12, 13, 14, 15, 0, 1, 10, 9}, r[16] = {0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 1, 1, 0, 1, 1};
	static const unsigned char q[16] = {12, 13, 5, 6, 0, 1, 2, 3, 7, 15, 14, 4, 8, 9, 10, 11}, s[16] = {1, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 0, 0, 0, 1};
	u64 o = 0;
	for (int k = 0; k < 16; k++) {
		u64 c = PAC_NIB(i, (inv ? q : p)[k] * 4);
		if (!inv && r[k]) c = (c >> 1) | (((c ^ (c >> 1)) & 1) << 3);
		if (inv && s[k]) c = ((c << 1) & 0xf) | ((c & 1) ^ (c >> 3));
		o |= c << (k * 4);
	}
	return o;
}
static inline u64 PACGA(u64 data, u64 mod) {
	static const u64 RC[5] = {0, 0x13198A2E03707344ULL, 0xA4093822299F31D0ULL, 0x082EFA98EC4E6C89ULL, 0x452821E638D01377ULL};
	static const unsigned char sh[16] = {13, 6, 11, 0, 7, 12, 1, 10, 8, 3, 14, 5, 2, 9, 4, 15}, ish[16] = {3, 6, 12, 9, 14, 11, 1, 4, 8, 13, 7, 2, 5, 0, 10, 15};
	static const unsigned char sb[16] = {0xb, 0x6, 0x8, 0xf, 0xc, 0x0, 0x9, 0xe, 0x3, 0x7, 0x4, 0x5, 0xd, 0x2, 0x1, 0xa};
	static const unsigned char isb[16] = {0x5, 0xe, 0xd, 0x8, 0xa, 0xb, 0x1, 0x9, 0x2, 0x6, 0xf, 0x0, 0x4, 0xc, 0x7, 0x3};
	u64 w = data, m = mod; // key0 = key1 = modk0 = 0
	for (int i = 0; i <= 4; i++) { w ^= m ^ RC[i]; if (i) w = PAC_MULT(PAC_SHUF(w, sh)); w = PAC_SUB(w, sb); m = PAC_TWK(m, 0); }
	w ^= m; w = PAC_SUB(PAC_MULT(PAC_SHUF(w, sh)), sb); w = PAC_MULT(PAC_SHUF(w, sh));
	w = PAC_SHUF(PAC_MULT(PAC_SUB(PAC_SHUF(w, ish), isb)), ish); w ^= m;
	for (int i = 0; i <= 4; i++) { w = PAC_SUB(w, isb); if (i < 4) w = PAC_SHUF(PAC_MULT(w), ish); m = PAC_TWK(m, 1); w ^= RC[4 - i] ^ m ^ 0xC0AC29B7C97C50DDULL; }
	return w & 0xffffffff00000000ULL;
}
// CRC32/CRC32C: the reflected CRC (polynomial p, 0xedb88320 or 0x82f63b78) of the low n bytes of v into c, as
// the instructions compute it (no inversion before or after)
static inline u32 CRC32(u32 c, u64 v, int n, u32 p) { for (int i = 0; i < 8 * n; i++) c = (c >> 1) ^ (((c ^ (u32)(v >> i)) & 1) ? p : 0); return c; }
// FJCVTZS: JavaScript's ToInt32 of the double with bits b (truncated, modulo 2^32; NaN, infinities and zeros 0), in
// the low 32 bits; bit 32 set where it was not exact (a fraction dropped, out of the i32 range, NaN, an infinity,
// a denormal or -0.0), the clear Z of the instruction. As QEMU's helper_fjcvtzs, with denormals not flushed.
static inline u64 FJCVTZS(u64 b) {
  u32 sg = (u32)(b >> 63), e = (u32)(b >> 52) & 0x7ff, inx = 1; u64 f = b & 0xfffffffffffffULL;
  if (e == 0) return (u64)(sg | (f != 0)) << 32;
  if (e == 0x7ff) return 1ULL << 32;
  int te = (int)e - 1023, sh = te - 52; f |= 1ULL << 52;
  if (sh >= 0) { inx = 0; f = sh >= 64 ? 0 : f << sh; }
  else if (sh > -64) { inx = (f << (64 + sh)) != 0; f >>= -sh; }
  else f = 0;
  if (te > 31 || f > (sg ? 0x80000000ULL : 0x7fffffffULL)) inx = 1;
  if (sg) f = 0 - f;
  return (u64)(u32)f | (u64)inx << 32;
}
static inline u64 FCVTZS64(double d) { if (d != d) return 0; if (d >= 9223372036854775807.0) return 0x7fffffffffffffffULL; if (d <= -9223372036854775808.0) return 0x8000000000000000ULL; return (u64)(i64)d; }
static inline u64 FCVTZU64(double d) { if (d != d || d <= 0) return 0; if (d >= 18446744073709551615.0) return ~0ULL; return (u64)d; }
// Half precision (FEAT_FP16's scalar forms, FCVT to and from a half): a half is its 16 bits, h0-h31 the low 2 bytes of V.
// The arithmetic is done in single precision and rounded to half once, which for + - * / and sqrt is the half result
// (24 >= 2*11+2 bits: the double rounding is harmless); a multiply-add in double (the product exact, the sum rounded
// once). NaNs as for single and double: Arm's (FPProcessNaNs, the default NaN 0x7e00, FPConvertNaN).
static inline u16 HB(int r) { u16 h; memcpy(&h, VR[r], 2); return h; }
static inline void SETH(int r, u16 h) { memset(VR[r], 0, 16); memcpy(VR[r], &h, 2); }
static inline int HNAN(u16 h) { return (h & 0x7fff) > 0x7c00; }
// a half's value, exact (a NaN's bits: only that it is a NaN is used)
static inline float H2F(u16 h) {
  u32 s = (u32)(h >> 15) << 31, e = h >> 10 & 31, m = h & 0x3ff;
  if (e == 31) return BF32(s | 0x7f800000u | m << 13);
  if (e == 0) { float f = (float)m * 0x1p-24f; return s ? -f : f; }
  return BF32(s | (e + 112) << 23 | m << 13);
}
static inline double H2D(u16 h) { return (double)H2F(h); }
// the half nearest (ties to even) to (-1)^neg * mag * 2^e
static inline u16 HRND(u32 neg, u64 mag, int e) {
  u16 s = (u16)(neg ? 0x8000 : 0);
  if (!mag) return s;
  int p = 63 - __builtin_clzll(mag);
  if (p + e > 15) return s | 0x7c00;
  int drop = p - 10; if (drop < -24 - e) drop = -24 - e;   // the bits below a half's last place (2^-24 at least)
  u64 q;
  if (drop <= 0) q = mag << -drop;
  else if (drop > 64) q = 0;
  else {
    u64 rem = drop == 64 ? mag : mag & ((1ULL << drop) - 1), half = 1ULL << (drop - 1);
    q = drop == 64 ? 0 : mag >> drop;
    if (rem > half || (rem == half && (q & 1))) q++;
  }
  u32 b = (u32)((e + drop + 24) << 10) + (u32)q;   // q of 2^10 or more: a normal half, the carry into the exponent too
  return s | (u16)(b >= 0x7c00 ? 0x7c00 : b);
}
static inline u16 D2H(double d) {
  u64 b = FB64(d); u32 neg = (u32)(b >> 63), e = (u32)(b >> 52) & 0x7ff; u64 m = b & 0xfffffffffffffULL;
  if (e == 0x7ff) return (u16)(neg << 15 | (m ? 0x7e00 | (m >> 42 & 0x1ff) : 0x7c00));
  return e ? HRND(neg, m | 1ULL << 52, (int)e - 1075) : HRND(neg, m, -1074);
}
static inline u16 F2H(float f) {
  u32 b = FB32(f);
  if ((b & 0x7fffffffu) > 0x7f800000u) return (u16)((b >> 31) << 15 | 0x7e00 | (b >> 13 & 0x1ff));
  return D2H((double)f);
}
static inline float FCVTSH(u16 h) { return HNAN(h) ? BF32((u32)(h >> 15) << 31 | 0x7fc00000u | (u32)(h & 0x1ff) << 13) : H2F(h); }
static inline double FCVTDH(u16 h) { return HNAN(h) ? BF64((u64)(h >> 15) << 63 | 0x7ff8000000000000ULL | (u64)(h & 0x1ff) << 42) : H2D(h); }
static inline u16 HNANS(int k, u16 a, u16 b, u16 c) {
  u16 o[3] = {a, b, c};
  for (int i = 0; i < k; i++) if (HNAN(o[i]) && !(o[i] & 0x200)) return o[i] | 0x200;
  for (int i = 0; i < k; i++) if (HNAN(o[i])) return o[i];
  return 0x7e00;
}
// r, the single-precision result of the operation on a (and b): rounded to half if a number, else Arm's NaN
static inline u16 HOP1(float r, u16 a) { return HNAN(a) ? HNANS(1, a, a, a) : r == r ? F2H(r) : 0x7e00; }
static inline u16 HOP2(float r, u16 a, u16 b) { return HNAN(a) || HNAN(b) ? HNANS(2, a, b, b) : r == r ? F2H(r) : 0x7e00; }
static inline u16 HFMA(u16 a, u16 n, u16 m) {
  int zn = !(n & 0x7fff), zm = !(m & 0x7fff), in = (n & 0x7fff) == 0x7c00, im = (m & 0x7fff) == 0x7c00;
  if (HNAN(a) && (a & 0x200) && ((in && zm) || (zn && im))) return 0x7e00;
  if (HNAN(a) || HNAN(n) || HNAN(m)) return HNANS(3, a, n, m);
  double r = __builtin_fma(H2D(n), H2D(m), H2D(a));
  return r == r ? D2H(r) : 0x7e00;
}
// AdvSIMD and scalar floating point on a lane's bits (es 4: single, 8: double; FMM es 2 too: a half). LFOP's op: 0 add, 1 sub, 2 mul, 3 div,
// 4 max, 5 min, 6 maxnm, 7 minnm, 8 abd (|a-b|: FPAbs clears even a NaN's sign), 9 nmul (FPNeg: a NaN's too)
static inline u64 FMM(int op, int es, u64 a, u64 b) {
  u64 sg = 1ULL << (8 * es - 1), inf = es == 2 ? 0x7c00ULL : es == 4 ? 0x7f800000ULL : 0x7ff0000000000000ULL, q = es == 2 ? 0x200ULL : es == 4 ? 0x400000ULL : 0x8000000000000ULL;
  int na = (a & ~sg) > inf, nb = (b & ~sg) > inf;
  if (op >= 6) { if (na && !nb && (a & q)) return b; if (nb && !na && (b & q)) return a; }   // (a quiet NaN against a number: the number)
  if (na || nb) return es == 2 ? HNANS(2, (u16)a, (u16)b, (u16)b) : es == 4 ? FB32(NANS(2, BF32((u32)a), BF32((u32)b), BF32((u32)b))) : FB64(NAND(2, BF64(a), BF64(b), BF64(b)));
  double x = es == 2 ? H2D((u16)a) : es == 4 ? (double)BF32((u32)a) : BF64(a), y = es == 2 ? H2D((u16)b) : es == 4 ? (double)BF32((u32)b) : BF64(b);
  if (x == y) return (op & 1) ? (a | b) : (a & b);   // (+0 and -0: max +0, min -0; else the same bits)
  return ((op & 1) ? x < y : x > y) ? a : b;
}
static inline u64 LFOP(int op, int es, u64 a, u64 b) {
  if (op >= 4 && op <= 7) return FMM(op, es, a, b);
  if (es == 4) {
    float x = BF32((u32)a), y = BF32((u32)b), r;
    switch (op) { case 0: r = FOPS(x + y, x, y); break; case 1: case 8: r = FOPS(x - y, x, y); break; case 2: case 9: r = FOPS(x * y, x, y); break; default: r = FOPS(x / y, x, y); }
    return op == 8 ? FB32(r) & 0x7fffffffu : op == 9 ? FB32(r) ^ 0x80000000u : FB32(r);
  }
  double x = BF64(a), y = BF64(b), r;
  switch (op) { case 0: r = FOPD(x + y, x, y); break; case 1: case 8: r = FOPD(x - y, x, y); break; case 2: case 9: r = FOPD(x * y, x, y); break; default: r = FOPD(x / y, x, y); }
  return op == 8 ? FB64(r) & 0x7fffffffffffffffULL : op == 9 ? FB64(r) ^ 0x8000000000000000ULL : FB64(r);
}
// FMLA, FMLS on a lane: FPMulAdd(d, n, m), n negated for FMLS
static inline u64 LFMA(int es, u64 d, u64 n, u64 m) { return es == 4 ? FB32(FMAS(BF32((u32)d), BF32((u32)n), BF32((u32)m))) : FB64(FMAD(BF64(d), BF64(n), BF64(m))); }
// FRINT* on a lane (k: 0 n, 1 p, 2 m, 3 z, 4 a, 5 x, 6 i)
static inline double RINTD(int k, double x) { switch (k) { case 0: return __builtin_rint(x);   // (to nearest, ties to even: rint in the default rounding mode)
   case 1: return __builtin_ceil(x); case 2: return __builtin_floor(x); case 3: return __builtin_trunc(x); case 4: return __builtin_round(x); case 5: return __builtin_rint(x); default: return __builtin_nearbyint(x); } }
static inline float RINTS(int k, float x) { switch (k) { case 0: return __builtin_rintf(x); case 1: return __builtin_ceilf(x); case 2: return __builtin_floorf(x); case 3: return __builtin_truncf(x); case 4: return __builtin_roundf(x); case 5: return __builtin_rintf(x); default: return __builtin_nearbyintf(x); } }
static inline u64 LRINT(int k, int es, u64 a) { if (es == 2) return HOP1(RINTS(k, H2F((u16)a)), (u16)a); if (es == 4) { float x = BF32((u32)a); return FB32(FOP1S(RINTS(k, x), x)); } double x = BF64(a); return FB64(FOP1D(RINTD(k, x), x)); }
// FCVT{N,P,M,Z,A}{S,U} of a value: rounded (k as RINT), then converted with saturation (bits 16, 32 or 64; sg signed)
static inline u64 FCVTI(int k, double d, int bits, int sg) {
  d = RINTD(k == 5 ? 3 : k, d);
  if (bits == 16) { if (d != d) return 0; if (sg) return (u16)(d >= 32767 ? 32767 : d <= -32768 ? -32768 : (i32)d); return d >= 65535 ? 65535 : d <= 0 ? 0 : (u64)d; }
  return sg ? (bits == 32 ? FCVTZS32(d) : FCVTZS64(d)) : (bits == 32 ? FCVTZU32(d) : FCVTZU64(d));
}
// FCMEQ, FCMGE, FCMGT on a lane (k: 0 eq, 1 ge, 2 gt, 3 le, 4 lt): all ones or zero; a NaN compares false
static inline u64 LFCM(int k, int es, u64 a, u64 b) {   // (k 5, 6: FACGE, FACGT, on magnitudes; es 2: halves)
  double x = es == 2 ? H2D((u16)a) : es == 4 ? (double)BF32((u32)a) : BF64(a), y = es == 2 ? H2D((u16)b) : es == 4 ? (double)BF32((u32)b) : BF64(b);
  if (k >= 5) { x = __builtin_fabs(x); y = __builtin_fabs(y); k -= 4; }
  int r = k == 0 ? x == y : k == 1 ? x >= y : k == 2 ? x > y : k == 3 ? x <= y : x < y;
  return r ? ~0ULL : 0;
}
// FMULX on a lane (es 4, 8): FMUL, but zero times infinity is 2, its sign the operands' signs' exclusive or
static inline u64 LFMULX(int es, u64 a, u64 b) {
  u64 s = 1ULL << (8 * es - 1), m = s - 1, inf = es == 4 ? 0x7f800000ULL : 0x7ff0000000000000ULL;
  u64 x = a & m, y = b & m;
  if ((x == inf && y == 0) || (x == 0 && y == inf)) return ((a ^ b) & s) | (es == 4 ? 0x40000000ULL : 0x4000000000000000ULL);
  return LFOP(2, es, a, b);
}
// FCVTXN: a double to a single rounded to odd (toward zero, then the last bit set if that was inexact)
static inline u32 FCVTXN(u64 a) {
  double d = BF64(a); if (d != d) return FB32(FCVTSD(d));
  float t = (float)d; u32 b = FB32(t);
  if (__builtin_fabs((double)t) > __builtin_fabs(d)) b--;
  if ((double)BF32(b) != d) b |= 1;
  return b;
}
// SLI, SRI on a lane of b bits: the shifted value, and the bits of d it does not reach
static inline u64 LSLI(int b, u64 d, u64 x, int k) { u64 m = b == 64 ? ~0ULL : (1ULL << b) - 1; u64 keep = k ? (k >= 64 ? ~0ULL : (1ULL << k) - 1) : 0; return ((x << k) & m) | (d & keep); }
static inline u64 LSRI(int b, u64 d, u64 x, int k) { u64 m = b == 64 ? ~0ULL : (1ULL << b) - 1; u64 ins = k >= 64 ? 0 : (x & m) >> k; u64 reach = k >= b ? 0 : m >> k; return ins | (d & m & ~reach); }
// Saturation to a lane of es bytes, signed or unsigned
static inline u64 SSAT(i128 v, int es) { i128 hi = ((i128)1 << (8 * es - 1)) - 1, lo = -hi - 1; return (u64)(v > hi ? hi : v < lo ? lo : v); }
static inline u64 USAT(i128 v, int es) { i128 hi = ((i128)1 << (8 * es)) - 1; return (u64)(v > hi ? hi : v < 0 ? 0 : v); }
static inline i128 LEXT(u64 x, int es, int sg) { int s = 64 - 8 * es; return sg ? (i128)((i64)(x << s) >> s) : (i128)(es == 8 ? x : x & ((1ULL << (8 * es)) - 1)); }
// a lane x of es bytes (sg: signed) shifted by s (left when positive, right when negative; rnd: rounded), then
// saturated to oes bytes (sat 1 signed, 2 unsigned) or cut to them (sat 0): SSHL, SRSHL, SQSHL, SQRSHRN, ...
static inline u64 LSHL(int es, int oes, int sg, int rnd, int sat, u64 xb, int s) {
  i128 x = LEXT(xb, es, sg), r;
  if (s >= 0) {
    if (s >= 8 * es) r = x == 0 ? 0 : (sat == 0 ? 0 : (x < 0 ? -((i128)1 << 126) : ((i128)1 << 126)));
    else r = x * ((i128)1 << s);
  } else {
    int k = -s;
    if (k > 126) r = rnd ? 0 : (x < 0 ? -1 : 0);
    else r = (x + (rnd ? (i128)1 << (k - 1) : 0)) >> k;
  }
  return sat == 1 ? SSAT(r, oes) : sat == 2 ? USAT(r, oes) : (u64)r;
}
// SQDMULH, SQRDMULH, SQRDMLAH, SQRDMLSH on lanes of es bytes (signed): (acc<<b +- 2*a*m (+ the rounding)) >> b, saturated
static inline u64 LQDMULH(int es, int rnd, int acc, u64 db, u64 ab, u64 mb) {
  int b = 8 * es; i128 p = 2 * LEXT(ab, es, 1) * LEXT(mb, es, 1);
  if (acc) p = LEXT(db, es, 1) * ((i128)1 << b) + (acc > 0 ? p : -p);   // (a multiply: a negative value shifted left is undefined in C)
  if (rnd) p += (i128)1 << (b - 1);
  return SSAT(p >> b, es);
}
// AES (FIPS 197): the state's byte i at row i%4, column i/4
static const u8 AES_S[256] = {
  0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
  0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
  0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
  0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
  0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
  0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
  0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
  0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};
static inline u8 AES_XT(u8 a) { return (u8)((a << 1) ^ ((a >> 7) * 0x1b)); }
static inline u8 AES_MUL(u8 a, u8 b) { u8 r = 0; while (b) { if (b & 1) r ^= a; a = AES_XT(a); b >>= 1; } return r; }
static inline u8 AES_SI(u8 v) { for (int i = 0; i < 256; i++) if (AES_S[i] == v) return (u8)i; return 0; }
// AESE, AESD: the round key added, the rows shifted, the bytes substituted (inverse for AESD); AESMC, AESIMC: the columns mixed
static inline void AESED(int d, int n, int inv) {
  u8 s[16], r[16];
  for (int i = 0; i < 16; i++) s[i] = VR[d][i] ^ VR[n][i];
  for (int c = 0; c < 4; c++) for (int row = 0; row < 4; row++) {
    if (!inv) r[row + 4 * c] = AES_S[s[row + 4 * ((c + row) & 3)]];
    else r[row + 4 * ((c + row) & 3)] = AES_SI(s[row + 4 * c]);
  }
  memcpy(VR[d], r, 16);
}
static inline void AESMIX(int d, int n, int inv) {
  u8 s[16], r[16]; memcpy(s, VR[n], 16);
  static const u8 f[2][4] = {{2, 3, 1, 1}, {14, 11, 13, 9}};
  for (int c = 0; c < 4; c++) for (int row = 0; row < 4; row++) {
    u8 v = 0; for (int k = 0; k < 4; k++) v ^= AES_MUL(s[4 * c + k], f[inv][(k - row) & 3]);
    r[4 * c + row] = v;
  }
  memcpy(VR[d], r, 16);
}
// PMULL: the carry-less product of two 64-bit polynomials (128 bits), or of two bytes
static inline u128 CLMUL(u64 a, u64 b, int bits) { u128 r = 0; for (int i = 0; i < bits; i++) if (b >> i & 1) r ^= (u128)a << i; return r; }
// SHA-1, SHA-256 and SHA-512 (the Arm ARM's SHA1C/P/M, SHA1H, SHA1SU0/1, SHA256H/H2, SHA256SU0/1, SHA512H/H2, SHA512SU0/1)
static inline u32 ROL32(u32 v, int s) { return (v << s) | (v >> (32 - s)); }
static inline u32 SHA_CH(u32 x, u32 y, u32 z) { return ((y ^ z) & x) ^ z; }
static inline u32 SHA_MAJ(u32 x, u32 y, u32 z) { return (x & y) | ((x | y) & z); }
static inline void SHA1HASH(int d, int n, int m, int k) {
  u32 x[4], w[4], y; memcpy(x, VR[d], 16); memcpy(w, VR[m], 16); memcpy(&y, VR[n], 4);
  for (int e = 0; e < 4; e++) {
    u32 t = k == 0 ? SHA_CH(x[1], x[2], x[3]) : k == 1 ? x[1] ^ x[2] ^ x[3] : SHA_MAJ(x[1], x[2], x[3]);
    y = y + ROL32(x[0], 5) + t + w[e]; x[1] = ROL32(x[1], 30);
    u32 ny = x[3]; x[3] = x[2]; x[2] = x[1]; x[1] = x[0]; x[0] = y; y = ny;
  }
  memcpy(VR[d], x, 16);
}
static inline void SHA1SU0(int d, int n, int m) {
  u64 a[2], b[2], c[2], r[2]; memcpy(a, VR[d], 16); memcpy(b, VR[n], 16); memcpy(c, VR[m], 16);
  r[0] = a[1] ^ a[0] ^ c[0]; r[1] = b[0] ^ a[1] ^ c[1]; memcpy(VR[d], r, 16);
}
static inline void SHA1SU1(int d, int n) {
  u32 x[4], y[4], t[4], r[4]; memcpy(x, VR[d], 16); memcpy(y, VR[n], 16);
  for (int i = 0; i < 4; i++) t[i] = x[i] ^ (i < 3 ? y[i + 1] : 0);
  for (int i = 0; i < 4; i++) r[i] = ROL32(t[i], 1);
  r[3] ^= ROL32(t[0], 2); memcpy(VR[d], r, 16);
}
static inline u32 SHA_S0(u32 x) { return ROR32(x, 2) ^ ROR32(x, 13) ^ ROR32(x, 22); }
static inline u32 SHA_S1(u32 x) { return ROR32(x, 6) ^ ROR32(x, 11) ^ ROR32(x, 25); }
static inline void SHA256HASH(int d, int n, int m, int part1) {
  u32 x[4], y[4], w[4]; memcpy(part1 ? x : y, VR[d], 16); memcpy(part1 ? y : x, VR[n], 16); memcpy(w, VR[m], 16);
  for (int e = 0; e < 4; e++) {
    u32 chs = SHA_CH(y[0], y[1], y[2]), maj = SHA_MAJ(x[0], x[1], x[2]);
    u32 t = y[3] + SHA_S1(y[0]) + chs + w[e];
    x[3] = t + x[3]; y[3] = t + SHA_S0(x[0]) + maj;
    u32 x3 = x[3], y3 = y[3];
    x[3] = x[2]; x[2] = x[1]; x[1] = x[0]; x[0] = y3;
    y[3] = y[2]; y[2] = y[1]; y[1] = y[0]; y[0] = x3;
  }
  memcpy(VR[d], part1 ? x : y, 16);
}
static inline void SHA256SU0(int d, int n) {
  u32 a[4], b[4], r[4]; memcpy(a, VR[d], 16); memcpy(b, VR[n], 16);
  for (int e = 0; e < 4; e++) { u32 t = e < 3 ? a[e + 1] : b[0]; r[e] = (ROR32(t, 7) ^ ROR32(t, 18) ^ (t >> 3)) + a[e]; }
  memcpy(VR[d], r, 16);
}
static inline void SHA256SU1(int d, int n, int m) {
  u32 a[4], b[4], c[4], r[4], t0[4]; memcpy(a, VR[d], 16); memcpy(b, VR[n], 16); memcpy(c, VR[m], 16);
  for (int e = 0; e < 4; e++) t0[e] = e < 3 ? b[e + 1] : c[0];
  for (int e = 0; e < 4; e++) { u32 t = e < 2 ? c[e + 2] : r[e - 2]; r[e] = (ROR32(t, 17) ^ ROR32(t, 19) ^ (t >> 10)) + a[e] + t0[e]; }
  memcpy(VR[d], r, 16);
}
static inline void SHA512H(int d, int n, int m) {
  u64 x[2], y[2], w[2], v[2]; memcpy(x, VR[n], 16); memcpy(y, VR[m], 16); memcpy(w, VR[d], 16);
  u64 s1 = ROR64(y[1], 14) ^ ROR64(y[1], 18) ^ ROR64(y[1], 41);
  v[1] = ((y[1] & x[0]) ^ (~y[1] & x[1])) + s1 + w[1];
  u64 t = v[1] + y[0]; s1 = ROR64(t, 14) ^ ROR64(t, 18) ^ ROR64(t, 41);
  v[0] = ((t & y[1]) ^ (~t & x[0])) + s1 + w[0];
  memcpy(VR[d], v, 16);
}
static inline void SHA512H2(int d, int n, int m) {
  u64 x[2], y[2], w[2], v[2]; memcpy(x, VR[n], 16); memcpy(y, VR[m], 16); memcpy(w, VR[d], 16);
  u64 s0 = ROR64(y[0], 28) ^ ROR64(y[0], 34) ^ ROR64(y[0], 39);
  v[1] = ((x[0] & y[1]) ^ (x[0] & y[0]) ^ (y[1] & y[0])) + s0 + w[1];
  s0 = ROR64(v[1], 28) ^ ROR64(v[1], 34) ^ ROR64(v[1], 39);
  v[0] = ((v[1] & y[0]) ^ (v[1] & y[1]) ^ (y[1] & y[0])) + s0 + w[0];
  memcpy(VR[d], v, 16);
}
static inline void SHA512SU0(int d, int n) {
  u64 a[2], b[2], v[2]; memcpy(a, VR[n], 16); memcpy(b, VR[d], 16);
  v[0] = b[0] + (ROR64(b[1], 1) ^ ROR64(b[1], 8) ^ (b[1] >> 7));
  v[1] = b[1] + (ROR64(a[0], 1) ^ ROR64(a[0], 8) ^ (a[0] >> 7));
  memcpy(VR[d], v, 16);
}
static inline void SHA512SU1(int d, int n, int m) {
  u64 a[2], b[2], c[2], v[2]; memcpy(a, VR[n], 16); memcpy(b, VR[m], 16); memcpy(c, VR[d], 16);
  v[1] = c[1] + (ROR64(a[1], 19) ^ ROR64(a[1], 61) ^ (a[1] >> 6)) + b[1];
  v[0] = c[0] + (ROR64(a[0], 19) ^ ROR64(a[0], 61) ^ (a[0] >> 6)) + b[0];
  memcpy(VR[d], v, 16);
}
// FRECPS, FRSQRTS: 2 - a*b and (3 - a*b)/2, fused (one rounding: halving whichever operand halves exactly, or when
// neither does a*b is far below 3 and halving the sum is exact); an infinity times a zero gives 2 and 1.5; a NaN's sign as -a's
static inline u64 LRSTEP(int es, int sq, u64 a, u64 b) {
  if (es == 2) {   // (halves: a*b is exact in a double, and 2 or 3 minus it too; one rounding)
    u16 x = (u16)a ^ 0x8000, y = (u16)b;
    if (HNAN(x) || HNAN(y)) return HNANS(2, x, y, y);
    int ix = (x & 0x7fff) == 0x7c00, iy = (y & 0x7fff) == 0x7c00, zx = !(x & 0x7fff), zy = !(y & 0x7fff);
    if ((ix && zy) || (zx && iy)) return sq ? 0x3e00 : 0x4000;
    double r = H2D(x) * H2D(y) + (sq ? 3.0 : 2.0); return D2H(sq ? r / 2 : r);
  }
  u64 sg = es == 4 ? 0x80000000ULL : 0x8000000000000000ULL, inf = es == 4 ? 0x7f800000ULL : 0x7ff0000000000000ULL; a ^= sg;
  int na = (a & ~sg) > inf, nb = (b & ~sg) > inf;
  if (na || nb) return es == 4 ? FB32(NANS(2, BF32((u32)a), BF32((u32)b), BF32((u32)b))) : FB64(NAND(2, BF64(a), BF64(b), BF64(b)));
  int ia = (a & ~sg) == inf, ib = (b & ~sg) == inf, za = !(a & ~sg), zb = !(b & ~sg);
  if ((ia && zb) || (za && ib)) return es == 4 ? FB32(sq ? 1.5f : 2.0f) : FB64(sq ? 1.5 : 2.0);
  int sh = es == 4 ? 23 : 52, xa = (int)((a & ~sg) >> sh), xb = (int)((b & ~sg) >> sh), h = sq ? (xa > 1 ? 1 : xb > 1 ? 2 : 3) : 0;
  if (es == 4) {
    float fa = BF32((u32)a), fb = BF32((u32)b);
    return FB32(h == 1 ? __builtin_fmaf(fa / 2, fb, 1.5f) : h == 2 ? __builtin_fmaf(fa, fb / 2, 1.5f) : h == 3 ? __builtin_fmaf(fa, fb, 3.0f) / 2 : __builtin_fmaf(fa, fb, 2.0f));
  }
  double da = BF64(a), db = BF64(b);
  return FB64(h == 1 ? __builtin_fma(da / 2, db, 1.5) : h == 2 ? __builtin_fma(da, db / 2, 1.5) : h == 3 ? __builtin_fma(da, db, 3.0) / 2 : __builtin_fma(da, db, 2.0));
}
// FRECPE, FRSQRTE: the Arm ARM's estimates (RecipEstimate, RecipSqrtEstimate: 8 bits), FPCR 0
static inline u64 LRECPE(int es, int sq, u64 x) {
  int N = es * 8; u64 sg = 1ULL << (N - 1), inf = es == 2 ? 0x7c00ULL : es == 4 ? 0x7f800000ULL : 0x7ff0000000000000ULL; u32 sign = (u32)(x >> (N - 1));
  if ((x & ~sg) > inf) return es == 2 ? HNANS(1, (u16)x, (u16)x, (u16)x) : es == 4 ? FB32(NANS(1, BF32((u32)x), 0, 0)) : FB64(NAND(1, BF64(x), 0, 0));
  if (!(x & ~sg)) return (sign ? sg : 0) | inf;
  if (sq && sign) return es == 2 ? 0x7e00ULL : es == 4 ? 0x7fc00000ULL : 0x7ff8000000000000ULL;
  if ((x & ~sg) == inf) return sq ? 0 : (sign ? sg : 0);
  u64 frac; int exp;
  if (es == 2) { frac = (x & 0x3ff) << 42; exp = (int)(x >> 10 & 0x1f); } else if (es == 4) { frac = (x & 0x7fffff) << 29; exp = (int)(x >> 23 & 0xff); } else { frac = x & 0xfffffffffffffULL; exp = (int)(x >> 52 & 0x7ff); }
  if (!sq) {
    if ((x & ~sg) < (es == 2 ? 0x0100ULL : es == 4 ? 0x00200000ULL : 0x0004000000000000ULL)) return (sign ? sg : 0) | inf;   // (below 2^-16, 2^-128, 2^-1024: overflows)
    if (exp == 0) { if (!(frac >> 51 & 1)) { exp = -1; frac = (frac & ((1ULL << 50) - 1)) << 2; } else frac = (frac & ((1ULL << 51) - 1)) << 1; }
    int a = (int)(256 | (frac >> 44 & 0xff)); a = a * 2 + 1; int b = (1 << 19) / a; int est = (b + 1) / 2;
    int rexp = (es == 2 ? 29 : es == 4 ? 253 : 2045) - exp;
    frac = (u64)(est & 0xff) << 44;
    if (rexp == 0) frac = (1ULL << 51) | (frac >> 1);
    else if (rexp == -1) { frac = (1ULL << 50) | (frac >> 2); rexp = 0; }
    if (es == 2) return (u64)sign << 15 | (u64)(rexp & 0x1f) << 10 | frac >> 42;
    return es == 4 ? (u64)sign << 31 | (u64)(rexp & 0xff) << 23 | frac >> 29 : (u64)sign << 63 | (u64)(rexp & 0x7ff) << 52 | frac;
  }
  if (exp == 0) { while (!(frac >> 51 & 1)) { frac = (frac << 1) & 0xfffffffffffffULL; exp--; } frac = (frac << 1) & 0xfffffffffffffULL; }
  int a = (exp & 1) ? (int)(128 | (frac >> 45 & 0x7f)) : (int)(256 | (frac >> 44 & 0xff));
  if (a < 256) a = a * 2 + 1; else { a = (a >> 1) << 1; a = (a + 1) * 2; }
  int b = 512; while ((u64)a * (u64)(b + 1) * (u64)(b + 1) < (1ULL << 28)) b++;
  int est = (b + 1) / 2;
  int rexp = ((es == 2 ? 44 : es == 4 ? 380 : 3068) - exp) / 2;
  if (es == 2) return (u64)(rexp & 0x1f) << 10 | (u64)(est & 0xff) << 2;
  return es == 4 ? (u64)(rexp & 0xff) << 23 | (u64)(est & 0xff) << 15 : (u64)(rexp & 0x7ff) << 52 | (u64)(est & 0xff) << 44;
}
// SM3 and SM4 (Arm's FEAT_SM3, FEAT_SM4; GB/T 32905, GB/T 32907) on a register's four words, as the Arm ARM writes them
static const u8 SM4_S[256] = {
  0xd6,0x90,0xe9,0xfe,0xcc,0xe1,0x3d,0xb7,0x16,0xb6,0x14,0xc2,0x28,0xfb,0x2c,0x05,0x2b,0x67,0x9a,0x76,0x2a,0xbe,0x04,0xc3,0xaa,0x44,0x13,0x26,0x49,0x86,0x06,0x99,
  0x9c,0x42,0x50,0xf4,0x91,0xef,0x98,0x7a,0x33,0x54,0x0b,0x43,0xed,0xcf,0xac,0x62,0xe4,0xb3,0x1c,0xa9,0xc9,0x08,0xe8,0x95,0x80,0xdf,0x94,0xfa,0x75,0x8f,0x3f,0xa6,
  0x47,0x07,0xa7,0xfc,0xf3,0x73,0x17,0xba,0x83,0x59,0x3c,0x19,0xe6,0x85,0x4f,0xa8,0x68,0x6b,0x81,0xb2,0x71,0x64,0xda,0x8b,0xf8,0xeb,0x0f,0x4b,0x70,0x56,0x9d,0x35,
  0x1e,0x24,0x0e,0x5e,0x63,0x58,0xd1,0xa2,0x25,0x22,0x7c,0x3b,0x01,0x21,0x78,0x87,0xd4,0x00,0x46,0x57,0x9f,0xd3,0x27,0x52,0x4c,0x36,0x02,0xe7,0xa0,0xc4,0xc8,0x9e,
  0xea,0xbf,0x8a,0xd2,0x40,0xc7,0x38,0xb5,0xa3,0xf7,0xf2,0xce,0xf9,0x61,0x15,0xa1,0xe0,0xae,0x5d,0xa4,0x9b,0x34,0x1a,0x55,0xad,0x93,0x32,0x30,0xf5,0x8c,0xb1,0xe3,
  0x1d,0xf6,0xe2,0x2e,0x82,0x66,0xca,0x60,0xc0,0x29,0x23,0xab,0x0d,0x53,0x4e,0x6f,0xd5,0xdb,0x37,0x45,0xde,0xfd,0x8e,0x2f,0x03,0xff,0x6a,0x72,0x6d,0x6c,0x5b,0x51,
  0x8d,0x1b,0xaf,0x92,0xbb,0xdd,0xbc,0x7f,0x11,0xd9,0x5c,0x41,0x1f,0x10,0x5a,0xd8,0x0a,0xc1,0x31,0x88,0xa5,0xcd,0x7b,0xbd,0x2d,0x74,0xd0,0x12,0xb8,0xe5,0xb4,0xb0,
  0x89,0x69,0x97,0x4a,0x0c,0x96,0x77,0x7e,0x65,0xb9,0xf1,0x09,0xc5,0x6e,0xc6,0x84,0x18,0xf0,0x7d,0xec,0x3a,0xdc,0x4d,0x20,0x79,0xee,0x5f,0x3e,0xd7,0xcb,0x39,0x48};
static inline void SMGET(u32 *w, int r) { memcpy(w, VR[r], 16); }
static inline void SMSET(int r, const u32 *w) { memcpy(VR[r], w, 16); }
static inline u32 SM4T(u32 x) { return (u32)SM4_S[x & 255] | (u32)SM4_S[x >> 8 & 255] << 8 | (u32)SM4_S[x >> 16 & 255] << 16 | (u32)SM4_S[x >> 24] << 24; }
static inline void SM3SS1(int d, int n, int m, int a) {
  u32 N_[4], M_[4], A_[4], r[4] = {0}; SMGET(N_, n); SMGET(M_, m); SMGET(A_, a);
  r[3] = ROL32(ROL32(N_[3], 12) + M_[3] + A_[3], 7); SMSET(d, r);
}
// SM3TT1A, SM3TT1B (b 1), SM3TT2A, SM3TT2B (two 1): a round of the compression, Vm's word i
static inline void SM3TT(int d, int n, int m, int i, int two, int b) {
  u32 D_[4], N_[4], M_[4], r[4]; SMGET(D_, d); SMGET(N_, n); SMGET(M_, m);
  u32 w = M_[i], t;
  if (!two) {
    u32 ss2 = N_[3] ^ ROL32(D_[3], 12);
    t = b ? ((D_[3] & D_[2]) | (D_[3] & D_[1]) | (D_[2] & D_[1])) : (D_[1] ^ D_[3] ^ D_[2]);
    t = t + D_[0] + ss2 + w;
    r[0] = D_[1]; r[1] = ROL32(D_[2], 9); r[2] = D_[3]; r[3] = t;
  } else {
    t = b ? ((D_[3] & D_[2]) | (~D_[3] & D_[1])) : (D_[1] ^ D_[3] ^ D_[2]);
    t = t + D_[0] + N_[3] + w;
    r[0] = D_[1]; r[1] = ROL32(D_[2], 19); r[2] = D_[3]; r[3] = t ^ ROL32(t, 9) ^ ROL32(t, 17);
  }
  SMSET(d, r);
}
static inline void SM3PARTW1(int d, int n, int m) {
  u32 D_[4], N_[4], M_[4], r[4]; SMGET(D_, d); SMGET(N_, n); SMGET(M_, m);
  for (int i = 0; i < 3; i++) r[i] = (D_[i] ^ N_[i]) ^ ROL32(M_[i + 1], 15);
  for (int i = 0; i < 4; i++) {
    if (i == 3) r[3] = (D_[3] ^ N_[3]) ^ ROL32(r[0], 15);
    r[i] = r[i] ^ ROL32(r[i], 15) ^ ROL32(r[i], 23);
  }
  SMSET(d, r);
}
static inline void SM3PARTW2(int d, int n, int m) {
  u32 D_[4], N_[4], M_[4], t[4], r[4]; SMGET(D_, d); SMGET(N_, n); SMGET(M_, m);
  for (int i = 0; i < 4; i++) { t[i] = N_[i] ^ ROL32(M_[i], 7); r[i] = D_[i] ^ t[i]; }
  u32 t2 = ROL32(t[0], 15); t2 = t2 ^ ROL32(t2, 15) ^ ROL32(t2, 23);
  r[3] ^= t2; SMSET(d, r);
}
// SM4E (key 0: four rounds with Vn's round keys) and SM4EKEY (key 1: four round keys from Vn and Vm's constants)
static inline void SM4R(int d, int n, int m, int key) {
  u32 R_[4], K_[4]; SMGET(R_, key ? n : d); SMGET(K_, key ? m : n);
  for (int k = 0; k < 4; k++) {
    u32 v = SM4T(R_[3] ^ R_[2] ^ R_[1] ^ K_[k]);
    v = key ? v ^ ROL32(v, 13) ^ ROL32(v, 23) : v ^ ROL32(v, 2) ^ ROL32(v, 10) ^ ROL32(v, 18) ^ ROL32(v, 24);
    v ^= R_[0]; R_[0] = R_[1]; R_[1] = R_[2]; R_[2] = R_[3]; R_[3] = v;
  }
  SMSET(d, R_);
}
// FP16 lanes (AdvSIMD's FEAT_FP16). HLOP's op as LFOP's (0 add .. 9 nmul) and 10 FMULX (an infinity times a zero:
// 2 with their signs' xor); computed in single precision, rounded to half once
static inline u64 HLOP(int op, u64 a, u64 b) {
  u16 x = (u16)a, y = (u16)b;
  if (op >= 4 && op <= 7) return FMM(op, 2, x, y);
  if (op == 10) {
    if (!HNAN(x) && !HNAN(y) && ((((x & 0x7fff) == 0x7c00) && !(y & 0x7fff)) || (!(x & 0x7fff) && (y & 0x7fff) == 0x7c00))) return ((x ^ y) & 0x8000) | 0x4000;
    op = 2;
  }
  float fx = H2F(x), fy = H2F(y), r = op == 0 ? fx + fy : (op == 1 || op == 8) ? fx - fy : (op == 2 || op == 9) ? fx * fy : fx / fy;
  u16 h = HOP2(r, x, y); return op == 8 ? h & 0x7fff : op == 9 ? h ^ 0x8000 : h;
}
// FRECPX on a half: the exponent's complement (a zero or subnormal's: the largest finite), the fraction zero
static inline u64 HRECPX(u64 a) {
  u16 x = (u16)a; if (HNAN(x)) return HNANS(1, x, x, x);
  u32 e = x >> 10 & 0x1f; return (x & 0x8000) | (e ? (~e & 0x1f) : 0x1e) << 10;
}
// FRECPX on a lane (es 4, 8; HRECPX: 2): the exponent's complement (a zero or subnormal's: the largest finite), the
// fraction zero
static inline u64 LRECPX(int es, u64 a) {
  if (es == 2) return HRECPX(a);
  int fb = es == 4 ? 23 : 52; u64 emax = es == 4 ? 0xff : 0x7ff, e = a >> fb & emax, f = a & ((1ULL << fb) - 1);
  if (e == emax && f) return es == 4 ? FB32(NANS(1, BF32((u32)a), 0, 0)) : FB64(NAND(1, BF64(a), 0, 0));
  return (a & (1ULL << (8 * es - 1))) | (e ? ~e & emax : emax - 1) << fb;
}
// FCMLA (rot 0-3: 0, 90, 180, 270 degrees) on a pair of lanes (es 2, 4, 8): FPMulAdd(d, e2, e1) and (d', e4, e3),
// with e1 e2 e3 e4 as the Arm ARM chooses and negates them (FPNeg: a NaN's sign too)
static inline u64 LFMAE(int es, u64 d, u64 n, u64 m) { return es == 2 ? HFMA((u16)d, (u16)n, (u16)m) : LFMA(es, d, n, m); }
static inline void LFCMLA(int es, int rot, u64 d0, u64 d1, u64 n0, u64 n1, u64 m0, u64 m1, u64 *r0, u64 *r1) {
  u64 s = 1ULL << (8 * es - 1), e1, e2, e3;
  switch (rot) { case 0: e1 = m0; e2 = n0; e3 = m1; break; case 1: e1 = m1 ^ s; e2 = n1; e3 = m0; break;
                 case 2: e1 = m0 ^ s; e2 = n0; e3 = m1 ^ s; break; default: e1 = m1; e2 = n1; e3 = m0 ^ s; }
  *r0 = LFMAE(es, d0, e2, e1); *r1 = LFMAE(es, d1, e2, e3);
}
// FCADD (rot 1: 90 degrees, 3: 270) on a pair of lanes: n0 - m1, n1 + m0, or n0 + m1, n1 - m0
static inline void LFCADD(int es, int rot, u64 n0, u64 n1, u64 m0, u64 m1, u64 *r0, u64 *r1) {
  u64 s = 1ULL << (8 * es - 1);
  if (rot == 1) m1 ^= s; else m0 ^= s;
  *r0 = es == 2 ? HLOP(0, n0, m1) : LFOP(0, es, n0, m1); *r1 = es == 2 ? HLOP(0, n1, m0) : LFOP(0, es, n1, m0);
}
// FMLAL, FMLSL (FEAT_FHM): a single's lane plus the product of two halves, fused (FPMulAddH: the halves widened
// exactly, a NaN's payload too, then FPMulAdd on singles)
static inline u32 HWID(u16 h) { return HNAN(h) ? (u32)(h >> 15) << 31 | 0x7f800000u | (u32)(h & 0x3ff) << 13 : FB32(H2F(h)); }
static inline u64 LFMLAL(u64 d, u64 n, u64 m) { return LFMA(4, d, HWID((u16)n), HWID((u16)m)); }
// FRINT32Z, FRINT32X, FRINT64Z, FRINT64X (FEAT_FRINTTS): rounded (k 3 toward zero, 0 to nearest) to an integral value
// that fits in bits; a NaN, an infinity or one too large gives -2^(bits-1)
static inline u64 LRINTN(int es, int k, int bits, u64 a) {
  double x = es == 4 ? (double)BF32((u32)a) : BF64(a), lim = bits == 32 ? 2147483648.0 : 9223372036854775808.0, r = RINTD(k, x);
  if (x != x || r >= lim || r < -lim) return es == 4 ? FB32(-(float)lim) : FB64(-lim);
  return es == 4 ? FB32((float)r) : FB64(r);
}
// the ID registers Linux lets a program read (it answers the trap: op0 3, op1 0, CRn 0, CRm 0-7), saying what this
// lifter runs: ID_AA64ISAR0 AES with PMULL, SHA-1, SHA-256/512, CRC32, LSE, RDM, SHA-3, SM3, SM4, DotProd, FHM, FlagM2,
// RNDR; ISAR1 DC CVADP, PAuth (keys off), JSCVT, FCMA, LRCPC2, PACGA, FRINTTS, SB, I8MM; PFR0 EL0 and EL1 in AArch64,
// FP and AdvSIMD with FP16, DIT; PFR1 SSBS, MTE's instructions without tags (1); MMFR2 LSE2. No SVE, SME, BF16
#define ID_AA64ISAR0 0x1021111110212120ULL
#define ID_AA64ISAR1 0x10001110211102ULL
#define ID_AA64PFR0 0x1000000110011ULL
#define ID_AA64PFR1 0x120ULL
#define ID_AA64MMFR2 0x100000000ULL
#define MPIDR 0x80000000ULL
// MIDR_EL1, which Linux lets a program read (it answers the trap): a generic Armv8 core's (Arm's Cortex-A72 r0p3)
#define MIDR 0x410fd083ULL
// RNDR, RNDRRS: the host's random numbers (sys.c)
u64 RNDR(void);
static inline u64 RBIT64(u64 v) { u64 r = 0; for (int i = 0; i < 64; i++) r |= ((v >> i) & 1) << (63 - i); return r; }
static inline u32 RBIT32(u32 v) { u32 r = 0; for (int i = 0; i < 32; i++) r |= ((v >> i) & 1) << (31 - i); return r; }
static inline u64 REV16_64(u64 v) { return ((v & 0x00ff00ff00ff00ffULL) << 8) | ((v >> 8) & 0x00ff00ff00ff00ffULL); }
