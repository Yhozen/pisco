// SPDX-License-Identifier: GPL-2.0-or-later
// ssemem: instructions whose memory operand is the last bytes of a mapping, the next page unmapped. A CPU reads
// only the operand's size; an emulator that reads a whole 16-byte register's worth faults. Each case runs in a
// child; prints the result's bits or the signal (compare with a native run).
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#define SCALAR(name, insn, T, n)                                                                                 \
  static uint64_t name(const char *p) { T r = 1; __asm__ volatile(insn " (%1),%0" : "+x"(r) : "r"(p)); uint64_t b = 0; memcpy(&b, &r, n); return b; }
SCALAR(k_movss, "movss", float, 4)   SCALAR(k_addss, "addss", float, 4)   SCALAR(k_subss, "subss", float, 4)
SCALAR(k_mulss, "mulss", float, 4)   SCALAR(k_divss, "divss", float, 4)   SCALAR(k_minss, "minss", float, 4)
SCALAR(k_maxss, "maxss", float, 4)   SCALAR(k_sqrtss, "sqrtss", float, 4)
SCALAR(k_movsd, "movsd", double, 8)  SCALAR(k_addsd, "addsd", double, 8)  SCALAR(k_mulsd, "mulsd", double, 8)
SCALAR(k_divsd, "divsd", double, 8)  SCALAR(k_sqrtsd, "sqrtsd", double, 8)
static uint64_t k_cvtss2sd(const char *p) { double r; __asm__ volatile("cvtss2sd (%1),%0" : "=x"(r) : "r"(p)); uint64_t b; memcpy(&b, &r, 8); return b; }
static uint64_t k_cvtsd2ss(const char *p) { float r = 0; __asm__ volatile("cvtsd2ss (%1),%0" : "+x"(r) : "r"(p)); uint32_t b; memcpy(&b, &r, 4); return b; }
static uint64_t k_comiss(const char *p) { float r = 1; uint8_t z; __asm__ volatile("comiss (%2),%1\n\tsete %0" : "=r"(z) : "x"(r), "r"(p)); return z; }
static uint64_t k_ucomisd(const char *p) { double r = 1; uint8_t z; __asm__ volatile("ucomisd (%2),%1\n\tsete %0" : "=r"(z) : "x"(r), "r"(p)); return z; }
static uint64_t k_cvttss2si(const char *p) { int r; __asm__ volatile("cvttss2si (%1),%0" : "=r"(r) : "r"(p)); return (uint32_t)r; }
static uint64_t k_movd(const char *p) { uint32_t r; __asm__ volatile("movd (%1),%%xmm0\n\tmovd %%xmm0,%0" : "=r"(r) : "r"(p) : "xmm0"); return r; }
static uint64_t k_movq(const char *p) { uint64_t r; __asm__ volatile("movq (%1),%%xmm0\n\tmovq %%xmm0,%0" : "=r"(r) : "r"(p) : "xmm0"); return r; }
static uint64_t k_vaddss(const char *p) { float r = 1; __asm__ volatile("vaddss (%1),%0,%0" : "+x"(r) : "r"(p)); uint32_t b; memcpy(&b, &r, 4); return b; }
static uint64_t k_vfmadd231ss(const char *p) { float r = 1, a = 1; __asm__ volatile("vfmadd231ss (%2),%1,%0" : "+x"(r) : "x"(a), "r"(p)); uint32_t b; memcpy(&b, &r, 4); return b; }
static uint64_t k_vbroadcastss(const char *p) { float r[8]; __asm__ volatile("vbroadcastss (%1),%%ymm0\n\tvmovups %%ymm0,(%0)\n\tvzeroupper" : : "r"(r), "r"(p) : "xmm0", "memory"); uint32_t b; memcpy(&b, &r[7], 4); return b; }
static uint64_t k_pinsrd(const char *p) { uint32_t r; __asm__ volatile("pxor %%xmm0,%%xmm0\n\tpinsrd $1,(%1),%%xmm0\n\tpextrd $1,%%xmm0,%0" : "=r"(r) : "r"(p) : "xmm0"); return r; }
static const struct { const char *name; uint64_t (*f)(const char *); int size; } cases[] = {
  { "movss", k_movss, 4 }, { "addss", k_addss, 4 }, { "subss", k_subss, 4 }, { "mulss", k_mulss, 4 },
  { "divss", k_divss, 4 }, { "minss", k_minss, 4 }, { "maxss", k_maxss, 4 }, { "sqrtss", k_sqrtss, 4 },
  { "movsd", k_movsd, 8 }, { "addsd", k_addsd, 8 }, { "mulsd", k_mulsd, 8 }, { "divsd", k_divsd, 8 },
  { "sqrtsd", k_sqrtsd, 8 }, { "cvtss2sd", k_cvtss2sd, 4 }, { "cvtsd2ss", k_cvtsd2ss, 8 }, { "comiss", k_comiss, 4 },
  { "ucomisd", k_ucomisd, 8 }, { "cvttss2si", k_cvttss2si, 4 }, { "movd", k_movd, 4 }, { "movq", k_movq, 8 },
  { "pinsrd", k_pinsrd, 4 }, { "vaddss", k_vaddss, 4 }, { "vfmadd231ss", k_vfmadd231ss, 4 },
  { "vbroadcastss", k_vbroadcastss, 4 },
};
int main(void) {
  for (unsigned c = 0; c < sizeof cases / sizeof *cases; c++) {
    pid_t pid = fork();
    if (pid == 0) {
      char *m = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      munmap(m + 4096, 4096);
      char *p = m + 4096 - cases[c].size;   // (the operand's last byte is the mapping's)
      if (cases[c].size == 4) { float v = 2.5f; memcpy(p, &v, 4); } else { double v = 2.5; memcpy(p, &v, 8); }
      printf("%-13s %016llx\n", cases[c].name, (unsigned long long)cases[c].f(p)); fflush(stdout); _exit(0);
    }
    int st; waitpid(pid, &st, 0);
    if (WIFSIGNALED(st)) printf("%-13s signal %d\n", cases[c].name, WTERMSIG(st));
    fflush(stdout);
  }
  return 0;
}
