// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// compares, conversions and the flags around them, against the real CPU: one hash per form. Built 64-bit and 32-bit.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef unsigned long W;
typedef struct { uint32_t u[4]; } V128;
static float fv[32]; static double dv[32]; static int32_t iv[32];
static uint64_t h; static void mix(uint64_t v) { h = (h ^ v) * 1099511628211ull; }
#define BEGIN h = 14695981039346656037ull; for (int r = 0; r < 400; r++) for (int i = 0; i < 32; i++) { int j = (i * 7 + r) & 31; (void)j;
#define END(name) } printf("%-24s %016llx\n", name, (unsigned long long)h);
#define FL 0x8d5   // CF PF AF ZF SF OF
// flags straight after the compare, and what five branches do with them
#define CMP(name, type, vals, load, ins) { BEGIN W f, n; type a = vals[i], b = vals[j]; \
  __asm__ volatile(load " %2, %%xmm0\n\t" load " %3, %%xmm1\n\t" ins "\n\tpushf\n\tpop %0\n\t" \
    ins "\n\tmov $0, %k1\n\tja 1f\n\tadd $1, %k1\n1:\n\t" ins "\n\tjb 2f\n\tadd $2, %k1\n2:\n\t" ins "\n\tje 3f\n\tadd $4, %k1\n3:\n\t" \
    ins "\n\tjp 4f\n\tadd $8, %k1\n4:\n\t" ins "\n\tjbe 5f\n\tadd $16, %k1\n5:" \
    : "=&r"(f), "=&r"(n) : "m"(a), "m"(b) : "xmm0", "xmm1", "cc"); mix(f & FL); mix(n); END(name) }
int main(void) {
  const float sf[] = {0.f, -0.f, 1.f, -1.f, 2.5f, -2.5f, 1e30f, -1e30f, __builtin_inff(), -__builtin_inff(), __builtin_nanf(""), 2147483648.f, -2147483648.f, 2147483520.f, -2147483904.f, 0.9999f};
  for (int i = 0; i < 32; i++) { fv[i] = i < 16 ? sf[i] : (float)((i * 13) % 17 - 8) * 1.7f; dv[i] = i == 13 ? 2147483647.5 : i == 14 ? -2147483648.5 : fv[i]; iv[i] = (int32_t)(i * 2654435761u) >> (i & 7); }
  iv[0] = 0x80000000; iv[1] = 0x7fffffff; iv[2] = -1; iv[3] = 16777217;
  CMP("comiss reg", float, fv, "movss", "comiss %%xmm1, %%xmm0")
  CMP("ucomiss reg", float, fv, "movss", "ucomiss %%xmm1, %%xmm0")
  CMP("comisd reg", double, dv, "movsd", "comisd %%xmm1, %%xmm0")
  CMP("ucomisd reg", double, dv, "movsd", "ucomisd %%xmm1, %%xmm0")
  CMP("comiss mem", float, fv, "movss", "comiss %3, %%xmm0")
  CMP("ucomiss mem", float, fv, "movss", "ucomiss %3, %%xmm0")
  CMP("comisd mem", double, dv, "movsd", "comisd %3, %%xmm0")
  // integer flags pending before the compare must be replaced by the compare's
  { BEGIN W f; float a = fv[i], b = fv[j]; int x = iv[i];
    __asm__ volatile("movss %2, %%xmm0\n\tmovss %3, %%xmm1\n\tmov %1, %%eax\n\tadd %%eax, %%eax\n\tcomiss %%xmm1, %%xmm0\n\tpushf\n\tpop %0" : "=&r"(f) : "r"(x), "m"(a), "m"(b) : "eax", "xmm0", "xmm1", "cc"); mix(f & FL); END("add then comiss") }
  { BEGIN W f; float a = fv[i], b = fv[j]; int x = iv[i];
    __asm__ volatile("movss %2, %%xmm0\n\tmov %1, %%eax\n\tsub %3, %%eax\n\tcomiss %4, %%xmm0\n\tpushf\n\tpop %0" : "=&r"(f) : "r"(x), "m"(a), "r"(iv[j]), "m"(b) : "eax", "xmm0", "cc"); mix(f & FL); END("sub then comiss mem") }
  // and integer flags set before it are used before it
  { BEGIN W n; float a = fv[i]; int x = iv[i];
    __asm__ volatile("movss %2, %%xmm0\n\tmov %1, %%eax\n\tmov $0, %k0\n\tadd %%eax, %%eax\n\tjc 1f\n\tadd $1, %k0\n1:\n\tcomiss %%xmm0, %%xmm0\n\tjp 2f\n\tadd $2, %k0\n2:" : "=&r"(n) : "r"(x), "m"(a) : "eax", "xmm0", "cc"); mix(n); END("add jc comiss jp") }
  // the compare's CF is used by adc; inc keeps it
  { BEGIN W s; float a = fv[i], b = fv[j];
    __asm__ volatile("movss %1, %%xmm0\n\tmov $100, %%eax\n\tcomiss %2, %%xmm0\n\tadc $0, %%eax\n\tcomiss %2, %%xmm0\n\tinc %%eax\n\tadc $10, %%eax\n\tmov %%eax, %k0" : "=r"(s) : "m"(a), "m"(b) : "eax", "xmm0", "cc"); mix(s); END("comiss adc inc adc") }
  // flags live across a block of moves, and through a loop
  { BEGIN W n; float a = fv[i], b = fv[j];
    __asm__ volatile("movss %1, %%xmm0\n\tmov $0, %k0\n\tmov $5, %%ecx\n1:\n\tcomiss %2, %%xmm0\n\tmov %%ecx, %%eax\n\tmovaps %%xmm0, %%xmm2\n\tseta %%al\n\tmovzx %%al, %%eax\n\tadd %%eax, %k0\n\tdec %%ecx\n\tjnz 1b\n\tcomiss %2, %%xmm0\n\tmovaps %%xmm0, %%xmm3\n\tsete %%al\n\tmovzx %%al, %%eax\n\tlea (%0, %0, 2), %k0\n\tadd %%eax, %k0" : "=&r"(n) : "m"(a), "m"(b) : "eax", "ecx", "xmm0", "xmm2", "xmm3", "cc"); mix(n); END("comiss in a loop") }
  { BEGIN uint32_t out[4]; int x = iv[i];
    __asm__ volatile("pcmpeqd %%xmm0, %%xmm0\n\tcvtsi2ss %1, %%xmm0\n\tmovups %%xmm0, %0" : "=m"(out) : "r"(x) : "xmm0"); for (int k = 0; k < 4; k++) mix(out[k]); END("cvtsi2ss") }
  { BEGIN uint32_t out[4]; int x = iv[i];
    __asm__ volatile("pcmpeqd %%xmm0, %%xmm0\n\tcvtsi2sd %1, %%xmm0\n\tmovups %%xmm0, %0" : "=m"(out) : "r"(x) : "xmm0"); for (int k = 0; k < 4; k++) mix(out[k]); END("cvtsi2sd") }
  { BEGIN W v; float a = fv[i]; __asm__ volatile("movss %1, %%xmm0\n\tcvttss2si %%xmm0, %k0" : "=r"(v) : "m"(a) : "xmm0"); mix(v); END("cvttss2si") }
  { BEGIN W v; double a = dv[i]; __asm__ volatile("movsd %1, %%xmm0\n\tcvttsd2si %%xmm0, %k0" : "=r"(v) : "m"(a) : "xmm0"); mix(v); END("cvttsd2si") }
  // flags pending across a conversion that writes an integer register
  { BEGIN W n; float a = fv[i]; int x = iv[i];
    __asm__ volatile("movss %2, %%xmm0\n\tmov %1, %%eax\n\tadd %%eax, %%eax\n\tcvttss2si %%xmm0, %%ecx\n\tmov $0, %k0\n\tjo 1f\n\tadd $1, %k0\n1:\n\tadd %%ecx, %k0" : "=&r"(n) : "r"(x), "m"(a) : "eax", "ecx", "xmm0", "cc"); mix(n); END("add cvtt jo") }
  // movlps to memory writes 8 bytes and no more, at any alignment
  { BEGIN unsigned char buf[24] __attribute__((aligned(16))); V128 in; memcpy(&in, &fv[i & 27], 16); int at = (i + r) & 15; memset(buf, 0xa5, sizeof buf);
    __asm__ volatile("movdqu %1, %%xmm0\n\tmovlps %%xmm0, %0" : "=m"(*(uint64_t *)(buf + at)) : "m"(in) : "xmm0", "memory"); for (int k = 0; k < 24; k++) mix(buf[k]); END("movlps store") }
  return 0;
}
