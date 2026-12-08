// The aarch64 runtime (base/linux-a64): memory, registers, flags and helpers for the C the lifter makes of
// aarch64 code (crates/lifter/src/a64.rs; tools/multiisa/a2c/a2c-rt.h, which it was copied from).
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdint.h>
#include <string.h>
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
extern u8 G[];
#define LD(t, a) (*(t##_ua *)(G + (u32)(a)))
#define ST(t, a, v) (*(t##_ua *)(G + (u32)(a)) = (t)(v))
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
struct a_seg { u64 va; const unsigned char *data; u64 filesz, memsz; };
// the guest's registers: x0-x30, sp, NZCV, TPIDR_EL0, v0-v31
extern u64 X[32], SP, TPIDR; extern u32 N, Z, C, V; extern u8 VR[32][16];
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5);
_Noreturn void trap(u64 pc, const char *why);
static inline u64 ADDC64(u64 a, u64 b, u32 cin) { u64 r = a + b + cin; u128 w = (u128)a + b + cin; N = r >> 63; Z = r == 0; C = (u32)(w >> 64); V = (((a ^ r) & (b ^ r)) >> 63) & 1; return r; }
static inline u32 ADDC32(u32 a, u32 b, u32 cin) { u32 r = a + b + cin; u64 w = (u64)a + b + cin; N = r >> 31; Z = r == 0; C = (u32)(w >> 32); V = (((a ^ r) & (b ^ r)) >> 31) & 1; return r; }
#define ADDS64(a, b) ADDC64((a), (b), 0)
#define ADDS32(a, b) ADDC32((a), (b), 0)
#define SUBS64(a, b) ADDC64((a), ~(u64)(b), 1)
#define SUBS32(a, b) ADDC32((a), ~(u32)(b), 1)
static inline u64 LOG64(u64 r) { N = r >> 63; Z = r == 0; C = 0; V = 0; return r; }
static inline u32 LOG32(u32 r) { N = r >> 31; Z = r == 0; C = 0; V = 0; return r; }
static inline void NZCVI(u32 f) { N = (f >> 3) & 1; Z = (f >> 2) & 1; C = (f >> 1) & 1; V = f & 1; }
static inline void FCMP(double a, double b) { if (a != a || b != b) NZCVI(3); else if (a == b) NZCVI(6); else if (a < b) NZCVI(8); else NZCVI(2); }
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
static inline float FMAS(float a, float n, float m) {
  float r = __builtin_fmaf(n, m, a); if (r == r) return r;
  if (a != a && (FB32(a) & 0x400000u) && ((__builtin_isinf(n) && m == 0) || (n == 0 && __builtin_isinf(m)))) return BF32(0x7fc00000u);
  return NANS(3, a, n, m);
}
static inline double FMAD(double a, double n, double m) {
  double r = __builtin_fma(n, m, a); if (r == r) return r;
  if (a != a && (FB64(a) & 0x8000000000000ULL) && ((__builtin_isinf(n) && m == 0) || (n == 0 && __builtin_isinf(m)))) return BF64(0x7ff8000000000000ULL);
  return NAND(3, a, n, m);
}
// FCVT between single and double: a NaN keeps its sign and the top of its payload, quietened (FPConvertNaN)
static inline double FCVTDS(float f) { u32 a = FB32(f); if ((a & 0x7fffffffu) > 0x7f800000u) return BF64((u64)(a >> 31) << 63 | 0x7ff8000000000000ULL | (u64)(a & 0x3fffffu) << 29); return (double)f; }
static inline float FCVTSD(double d) { u64 a = FB64(d); if ((a & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL) return BF32((u32)(a >> 63) << 31 | 0x7fc00000u | (u32)(a >> 29 & 0x3fffffu)); return (float)d; }
static inline u32 FCVTZS32(double d) { if (d != d) return 0; if (d >= 2147483647.0) return 0x7fffffff; if (d <= -2147483648.0) return 0x80000000u; return (u32)(i32)d; }
static inline u64 FCVTZS64(double d) { if (d != d) return 0; if (d >= 9223372036854775807.0) return 0x7fffffffffffffffULL; if (d <= -9223372036854775808.0) return 0x8000000000000000ULL; return (u64)(i64)d; }
static inline u64 FCVTZU64(double d) { if (d != d || d <= 0) return 0; if (d >= 18446744073709551615.0) return ~0ULL; return (u64)d; }
static inline u64 RBIT64(u64 v) { u64 r = 0; for (int i = 0; i < 64; i++) r |= ((v >> i) & 1) << (63 - i); return r; }
static inline u32 RBIT32(u32 v) { u32 r = 0; for (int i = 0; i < 32; i++) r |= ((v >> i) & 1) << (31 - i); return r; }
static inline u64 REV16_64(u64 v) { return ((v & 0x00ff00ff00ff00ffULL) << 8) | ((v >> 8) & 0x00ff00ff00ff00ffULL); }
