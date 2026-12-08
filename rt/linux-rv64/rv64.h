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
static inline double RND(double v, int rm) {
	if (rm == 7) rm = (rv_fcsr >> 5) & 7;
	switch (rm) { case 1: return __builtin_trunc(v); case 2: return __builtin_floor(v); case 3: return __builtin_ceil(v);
	case 4: return __builtin_round(v); default: return __builtin_rint(v); }
}
static inline i64 CVT_W(double v, int rm) { if (v != v) return INT32_MAX; v = RND(v, rm); return v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : (i32)v; }
static inline i64 CVT_WU(double v, int rm) { if (v != v) return -1; v = RND(v, rm); return (i32)(v >= 4294967295.0 ? 0xffffffffu : v <= 0 ? 0u : (u32)v); }
static inline i64 CVT_L(double v, int rm) { if (v != v) return INT64_MAX; v = RND(v, rm); return v >= 9223372036854775807.0 ? INT64_MAX : v < -9223372036854775808.0 ? INT64_MIN : (i64)v; }
static inline u64 CVT_LU(double v, int rm) { if (v != v) return ~0ULL; v = RND(v, rm); return v >= 18446744073709551615.0 ? ~0ULL : v <= 0 ? 0 : (u64)v; }
// FMIN and FMAX as the F extension 2.2 has them: -0 below +0; a NaN input gives the other input, two give a NaN (PS
// and PD make it the canonical one). Not libm's fmin: x86-64's returns either zero.
static inline float FMINF(float a, float b) { return a != a ? b : b != b ? a : a == b ? (__builtin_signbit(a) ? a : b) : a < b ? a : b; }
static inline float FMAXF(float a, float b) { return a != a ? b : b != b ? a : a == b ? (__builtin_signbit(a) ? b : a) : a > b ? a : b; }
static inline double FMIND(double a, double b) { return a != a ? b : b != b ? a : a == b ? (__builtin_signbit(a) ? a : b) : a < b ? a : b; }
static inline double FMAXD(double a, double b) { return a != a ? b : b != b ? a : a == b ? (__builtin_signbit(a) ? b : a) : a > b ? a : b; }
// FCLASS on the register's bits (a single's unboxed): a value converted to double would lose a signalling NaN
static inline u64 rvf_fclass(int neg, int e, int emax, u64 m, u64 quiet) {
	if (e == emax) return !m ? (neg ? 1 : 128) : m & quiet ? 512 : 256;
	if (e == 0) return !m ? (neg ? 8 : 16) : neg ? 4 : 32;
	return neg ? 2 : 64;
}
static inline u64 FCLASS_S(u64 b) { return rvf_fclass(b >> 31 & 1, b >> 23 & 0xff, 0xff, b & 0x7fffff, 1u << 22); }
static inline u64 FCLASS_D(u64 b) { return rvf_fclass(b >> 63, b >> 52 & 0x7ff, 0x7ff, b & 0xfffffffffffffULL, 1ULL << 51); }

// The rounding mode: rm, or frm when rm is 7 (dyn). 0, to nearest (ties to even), is the host's own and the only
// one wasm has. For 1 (toward zero), 2 (down), 3 (up) and 4 (to nearest, ties away) an operation rounds to nearest
// and then moves its result one step if the exact result says so (rvf_dir). What decides is the sign of the exact
// result less the rounded one, and whether that is a tie the host broke toward zero; both are found exactly, from a
// sum of doubles (rvf_xsign). A single's operations are exact in double; a double's sum by TwoSum, its products by
// fma, on mantissas (frexp) so that nothing overflows or underflows.
#define RV_COLD __attribute__((cold, noinline, unused))   // (the other modes: out of the way)
static inline int RV_RM(int rm) { return rm == 7 ? (int)(rv_fcsr >> 5 & 7) : rm; }
// the sign of t[0] + ... + t[n-1], exactly: Shewchuk's grow-expansion (TwoSum), then its largest nonzero term
static RV_COLD int rvf_xsign(const double *t, int n) {
	double e[8]; int k = 0;
	for (int i = 0; i < n; i++) {
		double q = t[i];
		for (int j = 0; j < k; j++) { double s = q + e[j], v = s - q; e[j] = (q - (s - v)) + (e[j] - v); q = s; }
		e[k++] = q;
	}
	while (k--) if (e[k] != 0) return e[k] > 0 ? 1 : -1;
	return 0;
}
// r rounded to nearest; s the sign of the exact result less r; away: the exact result is r and half a step, away
// from zero (a tie the host broke toward zero)
static RV_COLD double rvf_dir(double r, int s, int away, int m) {
	int step = m == 1 ? (r > 0 && s < 0) || (r < 0 && s > 0) : m == 2 ? s < 0 : m == 3 ? s > 0 : m == 4 && away;
	return step ? __builtin_nextafter(r, s > 0 ? __builtin_inf() : -__builtin_inf()) : r;
}
static RV_COLD float rvf_dirf(float r, int s, int away, int m) {
	int step = m == 1 ? (r > 0 && s < 0) || (r < 0 && s > 0) : m == 2 ? s < 0 : m == 3 ? s > 0 : m == 4 && away;
	return step ? __builtin_nextafterf(r, s > 0 ? __builtin_inff() : -__builtin_inff()) : r;
}
// r's step away from zero, with r's sign (infinite past the largest value)
static inline double rvf_step(double r) { double a = __builtin_fabs(r), d = __builtin_nextafter(a, __builtin_inf()) - a; return r < 0 ? -d : d; }
static inline double rvf_stepf(float r) { float a = __builtin_fabsf(r), d = __builtin_nextafterf(a, __builtin_inff()) - a; return r < 0 ? -(double)d : d; }
// t[0..n-1]: the exact result less r, times k (all scaled alike); s the sign of the exact result less r; h: half r's
// step. Is the exact result r + h, a tie away from zero?
static RV_COLD int rvf_tie(double *t, int n, int s, double h, double k) {
	if (!s || !__builtin_isfinite(h) || (s > 0) != (h > 0)) return 0;
	t[n] = -h * k; return rvf_xsign(t, n + 1) == 0;
}
// an infinite or NaN input gives an exact result; a result that is not finite from finite inputs is an overflow,
// and the exact result finite (s toward zero). An exact zero sum is -0 rounding down, but for +0 plus +0 (IEEE 754
// 6.3; rvf_zero, of the two addends x and y)
#define RV_NOTFIN(dir, r, fin) if (!(fin)) return r; if (!__builtin_isfinite(r)) return dir(r, r > 0 ? -1 : 1, 0, m);
static inline int rvf_zero(double x, double y) { return !(x == 0 && y == 0 && !__builtin_signbit(x) && !__builtin_signbit(y)); }

// the operations: o 0 a+b, 1 a*b, 2 a/b, 3 the square root of a, 4 a*b+c (a root is never a tie; a
// quotient only when it is subnormal)
static RV_COLD float rvf_fops(int o, float a, float b, float c, float r, int m) {
	RV_NOTFIN(rvf_dirf, r, __builtin_isfinite(a) && __builtin_isfinite(b) && __builtin_isfinite(c) && !(o == 2 && b == 0))
	double t[4], R = r, p; int n, k = 1;
	switch (o) {
	case 0: t[0] = a; t[1] = b; t[2] = -R; n = 3; break;
	case 1: p = (double)a * b; t[0] = p; t[1] = -R; n = 2; break;
	case 2: p = R * b; t[0] = a; t[1] = -p; n = 2; k = b < 0 ? -1 : 1; break;   // a/b - r has the sign of (a - r*b)*b
	case 3: p = R * R; t[0] = a; t[1] = -p; n = 2; break;
	default: p = (double)a * b; t[0] = p; t[1] = c; t[2] = -R; n = 3; break;
	}
	int s = k * rvf_xsign(t, n);
	if (!s && r == 0 && m == 2 && (o == 0 || o == 4) && rvf_zero(o ? (double)a * b : a, o ? c : b)) return -0.0f;
	return rvf_dirf(r, s, m == 4 && o != 3 && rvf_tie(t, n, s, rvf_stepf(r) * 0.5, o == 2 ? b : 1), m);
}
static RV_COLD void rvf_prod(double x, double y, double *p, double *pe) { *p = x * y; *pe = __builtin_fma(x, y, -*p); }
static RV_COLD double rvf_dops(int o, double a, double b, double c, double r, int m) {
	RV_NOTFIN(rvf_dir, r, __builtin_isfinite(a) && __builtin_isfinite(b) && __builtin_isfinite(c) && !(o == 2 && b == 0))
	double t[6], ma, mb; int n, s, ea, eb, ec, E;
	switch (o) {
	case 0:   // a sum's error is exact at any size
		t[0] = a; t[1] = b; t[2] = -r; s = rvf_xsign(t, 3);
		if (!s && r == 0 && m == 2 && rvf_zero(a, b)) return -0.0;
		return rvf_dir(r, s, m == 4 && rvf_tie(t, 3, s, rvf_step(r) * 0.5, 1), m);
	case 2:   // a/b - r has the sign of (a - r*b)*b; a/b = (ma/mb)*2^(ea-eb)
		ma = __builtin_frexp(a, &ea); mb = __builtin_frexp(b, &eb);
		rvf_prod(__builtin_ldexp(r, eb - ea), mb, &t[1], &t[2]); t[0] = ma; t[1] = -t[1]; t[2] = -t[2];
		s = (b < 0 ? -1 : 1) * rvf_xsign(t, 3);
		return rvf_dir(r, s, m == 4 && rvf_tie(t, 3, s, __builtin_ldexp(rvf_step(r), eb - ea - 1), mb), m);
	case 3:   // sqrt(a) - r has the sign of a - r*r; a = ma*2^ea, ea even
		ma = __builtin_frexp(a, &ea); if (ea & 1) { ma *= 2; ea--; }
		{ double q = __builtin_ldexp(r, -ea / 2); rvf_prod(q, q, &t[1], &t[2]); }
		t[0] = ma; t[1] = -t[1]; t[2] = -t[2];
		return rvf_dir(r, rvf_xsign(t, 3), 0, m);
	}
	if (a == 0 || b == 0) return o == 4 && r == 0 && m == 2 && rvf_zero(a * b, c) ? -0.0 : r;   // (a*0 + c is c, exactly)
	ma = __builtin_frexp(a, &ea); mb = __builtin_frexp(b, &eb); E = ea + eb;   // a*b = ma*mb*2^E
	rvf_prod(ma, mb, &t[0], &t[1]);
	if (o == 4 && c != 0) {
		__builtin_frexp(c, &ec);
		if (ec - E > 1000) return rvf_dir(r, r != c ? (c > r ? 1 : -1) : (a < 0) != (b < 0) ? -1 : 1, 0, m);   // a*b below c's last bit
		if (ec - E < -1000) {   // c below the product's last bit: it decides only when the product is r exactly
			t[2] = -__builtin_ldexp(r, -E); s = rvf_xsign(t, 3);
			return rvf_dir(r, s ? s : c > 0 ? 1 : -1, 0, m);
		}
	}
	t[2] = o == 4 ? __builtin_ldexp(c, -E) : 0; t[3] = -__builtin_ldexp(r, -E); n = 4; s = rvf_xsign(t, n);
	if (!s && r == 0 && m == 2 && o == 4) return -0.0;   // (a*b is not 0: an exact zero sum of two nonzero addends)
	return rvf_dir(r, s, m == 4 && rvf_tie(t, n, s, __builtin_ldexp(rvf_step(r), -E - 1), 1), m);
}
// the operations as the lifter writes them (rm a constant: with 0 they are the host's operation and nothing more)
#define RV_OP(name, T, f, e, ...) static inline T name(__VA_ARGS__, int rm) { T r = (e); int m = RV_RM(rm); return UNLIKELY(m) ? f : r; }
RV_OP(FADD_S, float, rvf_fops(0, a, b, 0, r, m), a + b, float a, float b)
RV_OP(FSUB_S, float, rvf_fops(0, a, -b, 0, r, m), a - b, float a, float b)
RV_OP(FMUL_S, float, rvf_fops(1, a, b, 0, r, m), a * b, float a, float b)
RV_OP(FDIV_S, float, rvf_fops(2, a, b, 0, r, m), a / b, float a, float b)
RV_OP(FSQRT_S, float, rvf_fops(3, a, 0, 0, r, m), __builtin_sqrtf(a), float a)
RV_OP(FMA_S, float, rvf_fops(4, a, b, c, r, m), __builtin_fmaf(a, b, c), float a, float b, float c)
RV_OP(FADD_D, double, rvf_dops(0, a, b, 0, r, m), a + b, double a, double b)
RV_OP(FSUB_D, double, rvf_dops(0, a, -b, 0, r, m), a - b, double a, double b)
RV_OP(FMUL_D, double, rvf_dops(1, a, b, 0, r, m), a * b, double a, double b)
RV_OP(FDIV_D, double, rvf_dops(2, a, b, 0, r, m), a / b, double a, double b)
RV_OP(FSQRT_D, double, rvf_dops(3, a, 0, 0, r, m), __builtin_sqrt(a), double a)
RV_OP(FMA_D, double, rvf_dops(4, a, b, c, r, m), __builtin_fma(a, b, c), double a, double b, double c)
// the conversions that round: an integer to a single (or a 64-bit one to a double), a double to a single
static RV_COLD float rvf_cvts(__int128 x, float r, int m) {
	__int128 d = x - (__int128)r; int s = d > 0 ? 1 : d < 0 ? -1 : 0;
	float a = __builtin_fabsf(r);
	return rvf_dirf(r, s, m == 4 && s && (d > 0) == (r > 0) && 2 * (d < 0 ? -d : d) == (__int128)__builtin_nextafterf(a, __builtin_inff()) - (__int128)a, m);
}
static RV_COLD double rvf_cvtd(__int128 x, double r, int m) {
	__int128 d = x - (__int128)r; int s = d > 0 ? 1 : d < 0 ? -1 : 0;
	double a = __builtin_fabs(r);
	return rvf_dir(r, s, m == 4 && s && (d > 0) == (r > 0) && 2 * (d < 0 ? -d : d) == (__int128)__builtin_nextafter(a, __builtin_inf()) - (__int128)a, m);
}
static RV_COLD float rvf_narrow(double x, float r, int m) {
	RV_NOTFIN(rvf_dirf, r, __builtin_isfinite(x))
	double d = x - (double)r; int s = d > 0 ? 1 : d < 0 ? -1 : 0;   // (exact)
	return rvf_dirf(r, s, m == 4 && s && (d > 0) == (r > 0) && __builtin_fabs(d) == __builtin_fabs(rvf_stepf(r)) * 0.5, m);
}
RV_OP(CVT_S_L, float, rvf_cvts(x, r, m), (float)x, i64 x)
RV_OP(CVT_S_LU, float, rvf_cvts(x, r, m), (float)x, u64 x)
RV_OP(CVT_D_L, double, rvf_cvtd(x, r, m), (double)x, i64 x)
RV_OP(CVT_D_LU, double, rvf_cvtd(x, r, m), (double)x, u64 x)
RV_OP(CVT_S_D, float, rvf_narrow(x, r, m), (float)x, double x)
