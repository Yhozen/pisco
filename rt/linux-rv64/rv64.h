// The riscv64 runtime (base/linux-rv64): memory, syscalls and float helpers for the C the lifter makes of
// riscv64 code (crates/lifter/src/rv64.rs).
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdint.h>
#include <math.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;
typedef u8 u8_ua __attribute__((aligned(1))); typedef u16 u16_ua __attribute__((aligned(1)));
typedef u32 u32_ua __attribute__((aligned(1))); typedef u64 u64_ua __attribute__((aligned(1)));
typedef i8 i8_ua __attribute__((aligned(1))); typedef i16 i16_ua __attribute__((aligned(1)));
typedef i32 i32_ua __attribute__((aligned(1)));
extern u8 G[];
#define LD(t, a) (*(t##_ua *)(G + (u32)(a)))
#define ST(t, a, v) (*(t##_ua *)(G + (u32)(a)) = (t)(v))
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
struct rv_seg { u64 va; const unsigned char *data; u64 filesz, memsz; };
extern int exiting;
u64 SYS(u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5);
_Noreturn void trap(u64 pc, const char *why);
extern u64 rv_fcsr;
u64 CSR_R(int csr);
void CSR_W(int csr, u64 v);
static inline i64 DIV(u64 a, u64 b) { if (!b) return -1; if ((i64)a == INT64_MIN && (i64)b == -1) return (i64)a; return (i64)a / (i64)b; }
static inline i64 REM(u64 a, u64 b) { if (!b) return (i64)a; if ((i64)a == INT64_MIN && (i64)b == -1) return 0; return (i64)a % (i64)b; }
static inline i32 DIVW(u64 a, u64 b) { i32 x = (i32)a, y = (i32)b; if (!y) return -1; if (x == INT32_MIN && y == -1) return x; return x / y; }
static inline i32 REMW(u64 a, u64 b) { i32 x = (i32)a, y = (i32)b; if (!y) return x; if (x == INT32_MIN && y == -1) return 0; return x % y; }
// a single-precision register: its low 32 bits when NaN-boxed (the upper 32 all 1), else the canonical NaN (the F
// extension, 12.2); a NaN result is the canonical NaN, whatever the inputs' or the host's (11.3)
static inline float FS(u64 r) { u32 b = (r >> 32) == 0xffffffffu ? (u32)r : 0x7fc00000u; float f; __builtin_memcpy(&f, &b, 4); return f; }
static inline double FD(u64 r) { double d; __builtin_memcpy(&d, &r, 8); return d; }
static inline u64 BOX(u32 b) { return 0xffffffff00000000ULL | b; }
static inline u64 UNBOX(u64 r) { return (r >> 32) == 0xffffffffu ? r & 0xffffffffULL : 0x7fc00000ULL; }
static inline u64 PS(float f) { u32 b; __builtin_memcpy(&b, &f, 4); return BOX(f != f ? 0x7fc00000u : b); }
static inline u64 PD(double d) { u64 b; __builtin_memcpy(&b, &d, 8); return d != d ? 0x7ff8000000000000ULL : b; }
#define FMINF(a, b) __builtin_fminf(a, b)
#define FMAXF(a, b) __builtin_fmaxf(a, b)
#define FMIND(a, b) __builtin_fmin(a, b)
#define FMAXD(a, b) __builtin_fmax(a, b)
static inline double RND(double v, int rm) {
	if (rm == 7) rm = (rv_fcsr >> 5) & 7;
	switch (rm) { case 1: return __builtin_trunc(v); case 2: return __builtin_floor(v); case 3: return __builtin_ceil(v);
	case 4: return __builtin_round(v); default: return __builtin_rint(v); }
}
static inline i64 CVT_W(double v, int rm) { if (v != v) return INT32_MAX; v = RND(v, rm); return v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : (i32)v; }
static inline i64 CVT_WU(double v, int rm) { if (v != v) return -1; v = RND(v, rm); return (i32)(v >= 4294967295.0 ? 0xffffffffu : v <= 0 ? 0u : (u32)v); }
static inline i64 CVT_L(double v, int rm) { if (v != v) return INT64_MAX; v = RND(v, rm); return v >= 9223372036854775807.0 ? INT64_MAX : v < -9223372036854775808.0 ? INT64_MIN : (i64)v; }
static inline u64 CVT_LU(double v, int rm) { if (v != v) return ~0ULL; v = RND(v, rm); return v >= 18446744073709551615.0 ? ~0ULL : v <= 0 ? 0 : (u64)v; }
static inline u64 FCLASS(double v, int single) {
	int neg = __builtin_signbit(v);
	if (__builtin_isinf(v)) return neg ? 1 : 128;
	if (v != v) return 512; // quiet NaN (signalling ones are not told apart)
	if (v == 0) return neg ? 8 : 16;
	int sub = single ? __builtin_fabs(v) < 1.17549435e-38 : __builtin_fabs(v) < 2.2250738585072014e-308;
	return neg ? (sub ? 4 : 2) : (sub ? 32 : 64);
}
