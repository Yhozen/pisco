// SPDX-License-Identifier: GPL-2.0-or-later
// What the speed work in the lifter and the runtime must keep right (docs/speed.md): each line is a value worked out
// here, and the same source built for this machine prints the same lines (expected.txt is that run). Lines that
// start "x64:" are the 64-bit program's alone, "x86:" the 32-bit program's.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tmmintrin.h>

typedef uint32_t u32; typedef uint64_t u64; typedef int32_t i32; typedef int64_t i64;
static volatile u32 seed = 0x12345;   // (nothing here is folded away by the compiler)
static u32 rnd(u32 *s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }

// ---- a loop that runs long in one call (rt/cpu.h AGAIN): its function is entered again at the loop's head ----
// The carry of one round is the next round's: the flags at the loop's head are live. The nops make the jump back
// span more than 64 bytes, so the loop counts its rounds.
#define PAD ".byte 0x0f,0x1f,0x84,0,0,0,0,0\n .byte 0x0f,0x1f,0x84,0,0,0,0,0\n .byte 0x0f,0x1f,0x84,0,0,0,0,0\n .byte 0x0f,0x1f,0x84,0,0,0,0,0\n"
__attribute__((noinline)) static u32 add_carry(u32 *x, const u32 *y, u32 n) {
  u32 carry;
  __asm__ volatile("clc\n1:\n movl (%[y]), %%eax\n adcl %%eax, (%[x])\n lea 4(%[x]), %[x]\n lea 4(%[y]), %[y]\n" PAD PAD
                   " decl %[n]\n jnz 1b\n setc %%al\n movzbl %%al, %%eax\n"
                   : "=&a"(carry), [x] "+r"(x), [y] "+r"(y), [n] "+r"(n) : : "memory", "cc");
  return carry;
}
#ifdef __i386__
// the direction flag set across the jump back (a 32-bit program's flag: 64-bit code is lifted with it clear)
__attribute__((noinline)) static void copy_back(unsigned char *to_last, const unsigned char *from_last, u32 n) {
  __asm__ volatile("std\n1:\n lodsb\n stosb\n" PAD PAD " decl %%ecx\n jnz 1b\n cld\n"
                   : "+S"(from_last), "+D"(to_last), "+c"(n) : : "eax", "memory", "cc");
}
#endif
// The same two loops with a call inside: a loop with a call counts its rounds too. What they call keeps the flags.
__asm__(".text\n .p2align 4\nloops_keep:\n ret\n");
#ifdef __x86_64__
#define OFF_RED " lea -128(%%rsp), %%rsp\n"   // (the call's return address must not land in the function's red zone)
#define ON_RED " lea 128(%%rsp), %%rsp\n"
#else
#define OFF_RED ""
#define ON_RED ""
#endif
__attribute__((noinline)) static u32 add_carry_call(u32 *x, const u32 *y, u32 n) {
  u32 carry;
  __asm__ volatile(OFF_RED "clc\n1:\n movl (%[y]), %%eax\n adcl %%eax, (%[x])\n lea 4(%[x]), %[x]\n lea 4(%[y]), %[y]\n call loops_keep\n"
                   " decl %[n]\n jnz 1b\n setc %%al\n movzbl %%al, %%eax\n" ON_RED
                   : "=&a"(carry), [x] "+r"(x), [y] "+r"(y), [n] "+r"(n) : : "memory", "cc");
  return carry;
}
#ifdef __i386__
__attribute__((noinline)) static void copy_back_call(unsigned char *to_last, const unsigned char *from_last, u32 n) {
  __asm__ volatile("std\n1:\n lodsb\n stosb\n call loops_keep\n decl %%ecx\n jnz 1b\n cld\n"
                   : "+S"(from_last), "+D"(to_last), "+c"(n) : : "eax", "memory", "cc");
}
#endif
// loops in a loop with a call (each counts for itself), and a loop that goes round through a switch
__attribute__((noinline)) static u32 bump(u32 x) { return x * 2654435761u + (x >> 15) + seed; }
__attribute__((noinline)) static u32 nest(u32 outer, u32 mid, u32 inner) {
  u32 h = seed;
  for (u32 a = 0; a < outer; a++) {
    for (u32 b = 0; b < mid; b++) { h = bump(h ^ b) + a; for (u32 k = 0; k < inner; k++) h = (h << 5 | h >> 27) ^ (h + k); }
    for (u32 k = 0; k < inner * 3; k++) h += (h >> 3) ^ k;
    h ^= bump(a);
  }
  return h;
}
__attribute__((noinline)) static u32 machine(u32 n) {
  u32 st = 0, h = seed;
  for (u32 i = 0; i < n; i++) {
    switch (st) {
      case 0: h += i; st = h & 7; break;
      case 1: h ^= h >> 3; st = (h >> 4) & 7; break;
      case 2: h = h * 5 + 1; st = (h >> 9) & 7; break;
      case 3: h = bump(h); st = h % 7; break;
      case 4: h -= i * 3; st = (h >> 2) & 7; break;
      case 5: h = (h << 9) | (h >> 23); st = (h >> 13) & 7; break;
      case 6: h ^= 0x5bd1e995u; st = (h >> 7) & 7; break;
      default: h += 0x27d4eb2fu; st = h & 3; break;
    }
  }
  return h ^ st;
}
// flags dead at the head, nested loops, and a loop in a function that calls itself
__attribute__((noinline)) static u32 mix_long(u32 n) {
  u32 h = seed, g = 1;
  for (u32 i = 0; i < n; i++) { h = (h ^ i) * 0x9e3779b1u + (h >> 7); g = (g << 5 | g >> 27) + (h ^ 0x85ebca6bu); h ^= g >> 3; g += i * 2246822519u; h = (h << 13 | h >> 19) * 5 + 0xe6546b64u; }
  return h ^ g;
}
__attribute__((noinline)) static u32 crc_rounds(const unsigned char *p, u32 n, u32 rounds) {
  u32 all = 0;
  for (u32 r = 0; r < rounds; r++) {
    u32 c = 0xffffffffu ^ r;
    for (u32 i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1))); }
    all = (all << 1 | all >> 31) ^ ~c;
  }
  return all;
}
__attribute__((noinline)) static u64 walk(int depth, u32 n) {
  u64 s = (u64)depth * 1000003u;
  for (u32 i = 0; i < n; i++) { s = s * 6364136223846793005ull + 1442695040888963407ull + i; s ^= s >> 29; if (depth && i % (n / 3 + 1) == 0) s += walk(depth - 1, n); s = (s << 7 | s >> 57) ^ (i * 0x9e3779b97f4a7c15ull); }
  return s;
}

// ---- qsort, with the program's comparison (rt/msvcrt.c: an introsort) ----
typedef struct { u32 key; char pad[5]; unsigned char tag[3]; } Item;   // 12 bytes
static int by_int(const void *a, const void *b) { i32 x = *(const i32 *)a, y = *(const i32 *)b; return x < y ? -1 : x > y; }
static int by_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static int by_key(const void *a, const void *b) { u32 x = ((const Item *)a)->key, y = ((const Item *)b)->key; return x < y ? -1 : x > y; }
static int by_int_down(const void *a, const void *b) { return by_int(b, a); }

// ---- calls through pointers (rt/core.c: the targets found last) ----
typedef u32 (*Op)(u32, u32);
#define OP(n, e) __attribute__((noinline)) static u32 op##n(u32 a, u32 b) { return e; }
OP(0, a + b) OP(1, a - b) OP(2, a * b + 1) OP(3, a ^ b) OP(4, (a << 3) | (b >> 29)) OP(5, a & ~b) OP(6, a + (b >> 1)) OP(7, (a | b) - (a & b))
OP(8, a * 3 + b) OP(9, a - b * 5) OP(10, a ^ (b << 7)) OP(11, (a >> 2) + b) OP(12, a + b + 1) OP(13, ~a + b) OP(14, a * b) OP(15, b - a)
static Op volatile ops[16] = {op0, op1, op2, op3, op4, op5, op6, op7, op8, op9, op10, op11, op12, op13, op14, op15};

// ---- comparisons, each width, signed and unsigned (rt/cpu.h: the flags of a subtraction) ----
#define CMP(T, S) __attribute__((noinline)) static u32 cmp_##T(volatile T *v, int n) { u32 h = 0; \
  for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) { T a = v[i], b = v[j]; S x = (S)a, y = (S)b; \
    u32 bits = (a < b) | (a <= b) << 1 | (a > b) << 2 | (a >= b) << 3 | (x < y) << 4 | (x <= y) << 5 | (x > y) << 6 | (x >= y) << 7 | (a == b) << 8 \
             | ((T)(a - b) > a) << 9 | ((S)(x - 1) < 0) << 10 | ((S)(a + b) < x) << 11; h = h * 31 + bits; } return h; }
CMP(uint8_t, int8_t) CMP(uint16_t, int16_t) CMP(u32, i32) CMP(u64, i64)
static volatile uint8_t v8[] = {0, 1, 2, 0x7e, 0x7f, 0x80, 0x81, 0xfe, 0xff, 0x40, 0xc0};
static volatile uint16_t v16[] = {0, 1, 2, 0x7ffe, 0x7fff, 0x8000, 0x8001, 0xfffe, 0xffff, 0x4000, 0xc000, 0xff, 0x100};
static volatile u32 v32[] = {0, 1, 2, 0x7ffffffe, 0x7fffffff, 0x80000000u, 0x80000001u, 0xfffffffeu, 0xffffffffu, 0x40000000, 0xc0000000u, 0xffff, 0x10000};
static volatile u64 v64[] = {0, 1, 2, 0x7ffffffffffffffeull, 0x7fffffffffffffffull, 0x8000000000000000ull, 0x8000000000000001ull, 0xfffffffffffffffeull, 0xffffffffffffffffull,
                             0x4000000000000000ull, 0xc000000000000000ull, 0xffffffffull, 0x100000000ull, 0x7fffffffull, 0x80000000ull};

// ---- the first lane above zero, by masks (rt/cpu.h mask_of): x > 0, and 0 > x, for each width ----
// As compilers write it: a register made zero with xorps, another copied, 16 bytes compared with the zero, the mask of
// the answer; then a loop over the next 16 with the same zero. (With the copy between, the compiler of the lifted code,
// told -enable-gvn-memdep=false, saw only at its very end that the register is zero, and there took x > 0 for x < 0.)
// The list ends with a lane that answers yes.
#define FIRST(T, CMPGT, MOVMSK) \
  __attribute__((noinline)) static u32 above_##T(const void *p, u32 *mask) { u32 m, at; const void *q; \
    __asm__ volatile("xorps %%xmm1, %%xmm1\n mov %[from], %[p]\n xorl %[at], %[at]\n movdqu (%[p]), %%xmm0\n " CMPGT " %%xmm1, %%xmm0\n " MOVMSK " %%xmm0, %[m]\n testl %[m], %[m]\n jne 2f\n" \
                     "1:\n movdqu 16(%[p]), %%xmm0\n lea 16(%[p]), %[p]\n addl $16, %[at]\n " CMPGT " %%xmm1, %%xmm0\n " MOVMSK " %%xmm0, %[m]\n testl %[m], %[m]\n je 1b\n2:\n" \
                     : [m] "=&r"(m), [at] "=&r"(at), [p] "=&r"(q) : [from] "r"(p) : "xmm0", "xmm1", "memory", "cc"); *mask = m; return at; } \
  __attribute__((noinline)) static u32 below_##T(const void *p, u32 *mask) { u32 m, at; const void *q; \
    __asm__ volatile("xorps %%xmm1, %%xmm1\n mov %[from], %[p]\n xorl %[at], %[at]\n movdqu (%[p]), %%xmm2\n movdqa %%xmm1, %%xmm0\n " CMPGT " %%xmm2, %%xmm0\n " MOVMSK " %%xmm0, %[m]\n testl %[m], %[m]\n jne 2f\n" \
                     "1:\n movdqu 16(%[p]), %%xmm2\n lea 16(%[p]), %[p]\n addl $16, %[at]\n movdqa %%xmm1, %%xmm0\n " CMPGT " %%xmm2, %%xmm0\n " MOVMSK " %%xmm0, %[m]\n testl %[m], %[m]\n je 1b\n2:\n" \
                     : [m] "=&r"(m), [at] "=&r"(at), [p] "=&r"(q) : [from] "r"(p) : "xmm0", "xmm1", "xmm2", "memory", "cc"); *mask = m; return at; } \
  static u32 check_##T(unsigned char *x, u32 n, u32 *h) { u32 bad = 0; for (int up = 0; up < 2; up++) { \
    T end = up ? 1 : -1; memcpy(x + n, &end, sizeof end); u32 at = 0, m = 0; \
    for (;; at += 16) { for (u32 k = 0; k < 16 / sizeof(T); k++) { T v; memcpy(&v, x + at + k * sizeof(T), sizeof v); m |= (u32)(up ? v > 0 : v < 0) << k; } if (m) break; } \
    u32 gm, g = up ? above_##T(x, &gm) : below_##T(x, &gm); *h = (*h * 31 + g) * 31 + gm; bad += (g != at) + (gm != m); } return bad; }
typedef signed char i8;
FIRST(i8, "pcmpgtb", "pmovmskb") FIRST(i32, "pcmpgtd", "movmskps") FIRST(i64, "pcmpgtq", "movmskpd")

int main(void) {
  u32 s = seed;
  // 1. the carry through 100,000 words: all ones plus one is all zeros and a carry out, and a random sum
  enum { N = 100000 };
  static u32 a[N], b[N], c[N];
  for (int i = 0; i < N; i++) { a[i] = 0xffffffffu; b[i] = 0; } b[0] = 1;
  u32 carry = add_carry(a, b, N), nz = 0; for (int i = 0; i < N; i++) nz += a[i] != 0;
  printf("carry %u nonzero %u\n", carry, nz);
  u32 h = 0; for (int i = 0; i < N; i++) { a[i] = rnd(&s) << 8 | (rnd(&s) & 0xff); b[i] = ~a[i] + (i % 7 == 0); c[i] = a[i]; }
  carry = add_carry(c, b, N); for (int i = 0; i < N; i++) h = h * 33 + c[i];
  printf("sum %08x carry %u\n", h, carry);
#ifdef __i386__
  { static unsigned char from[20000], to[20000]; for (int i = 0; i < 20000; i++) from[i] = (unsigned char)(i * 7 + 3);
    copy_back(to + 19999, from + 19999, 20000); printf("x86: backwards copy %s\n", memcmp(from, to, 20000) ? "differs" : "equal"); }
#endif
  // the same with a call in the loop
  { static u32 d[N]; u32 hc = 0; for (int i = 0; i < N; i++) { c[i] = 0xffffffffu; d[i] = 0; } d[0] = 1;
    carry = add_carry_call(c, d, N); nz = 0; for (int i = 0; i < N; i++) nz += c[i] != 0;
    printf("with a call: carry %u nonzero %u\n", carry, nz);
    for (int i = 0; i < N; i++) c[i] = a[i];
    carry = add_carry_call(c, b, N); for (int i = 0; i < N; i++) hc = hc * 33 + c[i];
    printf("with a call: sum %08x carry %u\n", hc, carry); }
#ifdef __i386__
  { static unsigned char from[20000], to[20000]; for (int i = 0; i < 20000; i++) from[i] = (unsigned char)(i * 11 + 5);
    copy_back_call(to + 19999, from + 19999, 20000); printf("x86: backwards copy with a call %s\n", memcmp(from, to, 20000) ? "differs" : "equal"); }
#endif
  // 2. long loops
  printf("mix %08x\n", mix_long(6000000));
  { static unsigned char buf[4096]; for (int i = 0; i < 4096; i++) buf[i] = (unsigned char)(i * 13 + (i >> 5)); printf("crc %08x\n", crc_rounds(buf, 4096, 300)); }
  { u64 w = walk(3, 30000); printf("walk %08x%08x\n", (u32)(w >> 32), (u32)w); }
  printf("nest %08x machine %08x\n", nest(300, 700, 9), machine(3000000));
  // 3. qsort: 4-byte, 8-byte and 12-byte items (keys all different: the order of equal items is not qsort's to promise)
  { enum { K = 5000 }; static i32 v[K]; for (int i = 0; i < K; i++) v[i] = (i32)((u32)i * 2654435761u);
    qsort(v, K, 4, by_int); u32 bad = 0, hh = 0; for (int i = 0; i < K; i++) { if (i && v[i - 1] >= v[i]) bad++; hh = hh * 31 + (u32)v[i]; }
    printf("qsort int %08x out of order %u\n", hh, bad);
    qsort(v, K, 4, by_int_down); bad = 0; for (int i = 1; i < K; i++) bad += v[i - 1] <= v[i]; printf("qsort down %d %d out of order %u\n", v[0], v[K - 1], bad);
    qsort(v, K, 4, by_int_down); qsort(v, 1, 4, by_int); qsort(v, 0, 4, by_int); qsort(v, 2, 4, by_int); qsort(v + 2, 3, 4, by_int); printf("qsort small %d %d %d %d %d\n", v[0] < v[1], v[2] < v[3], v[3] < v[4], v[5] > v[6], v[K - 2] > v[K - 1]); }
  { enum { K = 700 }; static double d[K]; for (int i = 0; i < K; i++) d[i] = (double)(i32)((u32)i * 2246822519u) / 65536.0;
    qsort(d, K, 8, by_double); u32 bad = 0; double sum = 0; for (int i = 0; i < K; i++) { if (i && d[i - 1] >= d[i]) bad++; sum += d[i] * (i + 1); }
    printf("qsort double %.3f out of order %u\n", sum, bad); }
  { enum { K = 333 }; static Item it[K]; for (int i = 0; i < K; i++) { it[i].key = (u32)i * 40503u % 65521u; it[i].tag[0] = (unsigned char)i; it[i].tag[1] = (unsigned char)(i >> 8); it[i].tag[2] = (unsigned char)(it[i].key * 3); memset(it[i].pad, i & 15, 5); }
    qsort(it, K, sizeof(Item), by_key); u32 bad = 0, hh = 0; for (int i = 0; i < K; i++) { if (i && it[i - 1].key >= it[i].key) bad++; if (it[i].tag[2] != (unsigned char)(it[i].key * 3) || it[i].pad[4] != ((it[i].tag[0] | it[i].tag[1] << 8) & 15)) bad += 1000; hh = hh * 31 + it[i].tag[0] + it[i].tag[1] * 256u; }
    printf("qsort items %08x out of order %u\n", hh, bad); }
  // 4. calls through pointers: 16 targets, 300,000 calls
  { u32 x = 1, y = 2; for (u32 i = 0; i < 300000; i++) { u32 k = rnd(&s) & 15; x = ops[k](x, y); y = ops[(k * 5 + i) & 15](y, x) + i; } printf("calls %08x %08x\n", x, y); }
  // 5. comparisons
  printf("cmp8 %08x cmp16 %08x cmp32 %08x cmp64 %08x\n", cmp_uint8_t(v8, 11), cmp_uint16_t(v16, 13), cmp_u32(v32, 13), cmp_u64(v64, 15));
  // 6. the high half of a product (64-bit code: one instruction; rt/cpu.h mulhu64)
#ifdef __x86_64__
  { u64 hh = 0; for (int i = 0; i < 15; i++) for (int j = 0; j < 15; j++) { unsigned __int128 p = (unsigned __int128)v64[i] * v64[j]; __int128 q = (__int128)(i64)v64[i] * (i64)v64[j];
      hh = hh * 1099511628211ull + (u64)(p >> 64); hh = hh * 1099511628211ull + (u64)((unsigned __int128)q >> 64); }
    for (int i = 0; i < 20000; i++) { u64 x = (u64)rnd(&s) << 40 ^ (u64)rnd(&s) << 20 ^ rnd(&s), y = (u64)rnd(&s) << 40 ^ (u64)rnd(&s) << 20 ^ rnd(&s); if (i & 1) x |= 0xffffffff00000000ull; if (i & 2) y |= 0xffffffffull;
      hh = hh * 1099511628211ull + (u64)(((unsigned __int128)x * y) >> 64); }
    printf("x64: mulh %08x%08x\n", (u32)(hh >> 32), (u32)hh); }
#endif
  // 7. SSE: the 8-bit multiply-add and the high halves of 16-bit products, against sums worked out one lane at a time
  s = seed ^ 0x5eed;   // (the 64-bit program drew numbers the 32-bit one did not)
  { u32 bad = 0, hh = 0; unsigned char edge[6] = {0, 1, 0x7f, 0x80, 0xff, 0x81};
    for (int i = 0; i < 40000; i++) { union { __m128i v; unsigned char b[16]; uint16_t w[8]; int16_t sw[8]; } x, y, r, m, u;
      for (int k = 0; k < 16; k++) { u32 p = rnd(&s), q = rnd(&s); x.b[k] = p % 5 == 0 ? edge[p >> 8 & 3 ? p >> 12 & 3 : 4 + (p >> 16 & 1)] : (unsigned char)p; y.b[k] = q % 5 == 0 ? edge[(q >> 8) % 6] : (unsigned char)q; }
      r.v = _mm_maddubs_epi16(x.v, y.v); m.v = _mm_mulhi_epi16(x.v, y.v); u.v = _mm_mulhi_epu16(x.v, y.v);
      for (int k = 0; k < 8; k++) { int t = (int)x.b[2 * k] * (signed char)y.b[2 * k] + (int)x.b[2 * k + 1] * (signed char)y.b[2 * k + 1]; t = t > 32767 ? 32767 : t < -32768 ? -32768 : t;
        bad += r.sw[k] != t; bad += m.sw[k] != (int16_t)(((int)x.sw[k] * y.sw[k]) >> 16); bad += u.w[k] != (uint16_t)(((u32)x.w[k] * y.w[k]) >> 16); hh = hh * 31 + r.w[k] + m.w[k] * 3u + u.w[k] * 7u; } }
    // a register copied to a register and to memory and back (movdqa, movdqu), then used a lane at a time
    __m128i acc = _mm_set_epi32(4, 3, 2, 1); static unsigned char mem[64 + 3];
    for (int i = 0; i < 1000; i++) { __m128i t = acc; _mm_storeu_si128((__m128i *)(mem + 1 + (i & 31)), t); __m128i back = _mm_loadu_si128((const __m128i *)(mem + 1 + (i & 31)));
      acc = _mm_add_epi32(_mm_shuffle_epi32(back, 0x39), _mm_xor_si128(t, _mm_set1_epi32(i))); acc = _mm_insert_epi16(acc, i, 3); }
    union { __m128i v; u32 d[4]; } o; o.v = acc;
    printf("sse %08x differ %u copies %08x %08x %08x %08x\n", hh, bad, o.d[0], o.d[1], o.d[2], o.d[3]); }
  // 8. the first lane above and below zero, against each lane looked at by itself
  { u32 bad = 0, hh = 0; static unsigned char bytes[96], *volatile hidden = bytes; unsigned char *x = hidden;   // (an address the compiler does not know)
    for (int i = 0; i < 4000; i++) { for (int k = 0; k < 80; k++) { u32 r = rnd(&s); x[k] = r & (i & 1 ? 0x700 : 0x7f00) ? 0 : (unsigned char)(r >> 16); }
      memset(x + 80, 0, 16); bad += check_i8(x, 80, &hh) + check_i32(x, 80, &hh) + check_i64(x, 80, &hh); }
    printf("above zero %08x differ %u\n", hh, bad); }
  // code no program runs, as data read as code looks: a far call and a far jump through memory. The lifter makes a stop
  // of each, so the program links (it wrote an access of 48 bits, which nothing defines)
  { volatile int never = 0; if (never) __asm__ volatile("lcall *(%0)\n ljmp *(%0)\n" : : "r"(&never) : "memory"); }
  printf("done\n");
  return 0;
}
