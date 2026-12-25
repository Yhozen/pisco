// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/sse41: the SSE3, SSSE3, SSE4.1, SSE4.2 (crc32) and PCLMULQDQ instructions Android's x86-64 libraries use (the lifter
// took them on for the Android runtime, docs/folded.md#microvm-removed), and movbe; and the x87's fsin, fcos and fsincos. Each result is printed; the lifted program must print what the CPU prints.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef float v4f __attribute__((vector_size(16)));
typedef double v2d __attribute__((vector_size(16)));
typedef int32_t v4i __attribute__((vector_size(16)));
static void pf(const char *n, v4f v) { printf("%s %g %g %g %g\n", n, v[0], v[1], v[2], v[3]); }
static void pd(const char *n, v2d v) { printf("%s %g %g\n", n, v[0], v[1]); }
static void pq(const char *n, v4i v) { uint64_t q[2]; memcpy(q, &v, 16); printf("%s %016llx %016llx\n", n, (unsigned long long)q[0], (unsigned long long)q[1]); }
int main(void) {
  volatile float xs[] = { 2.5f, -2.5f, 1.25f, -0.75f }; volatile double xd[] = { 3.5, -1.5 };
  v4f a = { xs[0], xs[1], xs[2], xs[3] }, b = { 10, 20, 30, 40 }; v2d c = { xd[0], xd[1] }, e = { 100, 200 };
  for (int m = 0; m < 4; m++) {
    v4f r = a; __asm__("roundps %2, %1, %0" : "=x"(r) : "x"(a), "i"(0) ); 
    switch (m) { case 0: __asm__("roundps $0, %1, %0" : "=x"(r) : "x"(a)); break; case 1: __asm__("roundps $1, %1, %0" : "=x"(r) : "x"(a)); break;
                 case 2: __asm__("roundps $2, %1, %0" : "=x"(r) : "x"(a)); break; default: __asm__("roundps $3, %1, %0" : "=x"(r) : "x"(a)); }
    pf("roundps", r);
    v2d s = c; switch (m) { case 0: __asm__("roundpd $0, %1, %0" : "=x"(s) : "x"(c)); break; case 1: __asm__("roundpd $1, %1, %0" : "=x"(s) : "x"(c)); break;
                 case 2: __asm__("roundpd $2, %1, %0" : "=x"(s) : "x"(c)); break; default: __asm__("roundpd $3, %1, %0" : "=x"(s) : "x"(c)); }
    pd("roundpd", s);
  }
  v4f t = b; __asm__("roundss $1, %1, %0" : "+x"(t) : "x"(a)); pf("roundss", t);
  v2d u = e; __asm__("roundsd $2, %1, %0" : "+x"(u) : "x"(c)); pd("roundsd", u);
  float mf = -7.5f; t = b; __asm__("roundss $3, %1, %0" : "+x"(t) : "m"(mf)); pf("roundss-m", t);
  v4f k = { -1, 1, -1, 1 }; v4f r1 = a; __asm__("movaps %2, %%xmm0; blendvps %%xmm0, %1, %0" : "+x"(r1) : "x"(b), "x"(k) : "xmm0"); pf("blendvps", r1);
  v2d kd = { 1, -1 }; v2d r2 = c; __asm__("movapd %2, %%xmm0; blendvpd %%xmm0, %1, %0" : "+x"(r2) : "x"(e), "x"(kd) : "xmm0"); pd("blendvpd", r2);
  v2d r3 = c; __asm__("blendpd $2, %1, %0" : "+x"(r3) : "x"(e)); pd("blendpd", r3);
  v4i p = { -3, 7, 5, -9 }, q = { 4, 2, -6, 1 }; v4i r4 = p; __asm__("pmuldq %1, %0" : "+x"(r4) : "x"(q)); pq("pmuldq", r4);
  { v4i w = { 0x00090007, 0x00030005, 0x00030008, 0xffff0004 }, m; __asm__("phminposuw %1, %0" : "=x"(m) : "x"(w)); pq("phminposuw", m); }
  // SSSE3's horizontal adds and subtracts, pmulhrsw and psign (swscale, Jolt and FFmpeg's avcodec use them)
  { v4i x = { 0x7fff0001, (int32_t)0x80000003, 5, -7 }, y = { (int32_t)0x80008000, 0x00027ffe, 11, 0x12345678 }, r;
    r = x; __asm__("phaddd %1, %0" : "+x"(r) : "x"(y)); pq("phaddd", r); r = x; __asm__("phsubd %1, %0" : "+x"(r) : "x"(y)); pq("phsubd", r);
    r = x; __asm__("phaddw %1, %0" : "+x"(r) : "x"(y)); pq("phaddw", r); r = x; __asm__("phsubw %1, %0" : "+x"(r) : "x"(y)); pq("phsubw", r);
    r = x; __asm__("phaddsw %1, %0" : "+x"(r) : "x"(y)); pq("phaddsw", r); r = x; __asm__("phsubsw %1, %0" : "+x"(r) : "m"(y)); pq("phsubsw", r);
    r = x; __asm__("pmulhrsw %1, %0" : "+x"(r) : "x"(y)); pq("pmulhrsw", r); r = x; __asm__("psignb %1, %0" : "+x"(r) : "x"(y)); pq("psignb", r);
    r = x; __asm__("psignw %1, %0" : "+x"(r) : "x"(y)); pq("psignw", r); r = y; __asm__("psignd %1, %0" : "+x"(r) : "x"(x)); pq("psignd", r); }
  int ex; __asm__("extractps $2, %1, %0" : "=r"(ex) : "x"(a)); printf("extractps %08x\n", ex);
  float em; __asm__("extractps $3, %1, %0" : "=m"(em) : "x"(a)); printf("extractps-m %g\n", em);
  { v4i x = { 0x11112222, 0x33334444, 0x55556666, 0x77778888 }; uint16_t m16[2] = { 0, 0 }; uint8_t m8 = 0; uint32_t m32 = 0; uint64_t m64 = 0, ra;
    // the memory forms of pextrw (SSE4.1), pextrb, pextrd and pextrq; rax must come through (Stockfish's NNUE stores two flags with pextrw)
    __asm__("mov $0x0123456789abcdef, %%rax; pextrw $1, %5, %0; pextrw $6, %5, %1; pextrb $9, %5, %2; pextrd $3, %5, %3; pextrq $1, %5, %4; mov %%rax, %6"
            : "=m"(m16[0]), "=m"(m16[1]), "=m"(m8), "=m"(m32), "=m"(m64), "+x"(x), "=r"(ra) : : "rax");
    printf("pextr-m %04x %04x %02x %08x %016llx %016llx\n", m16[0], m16[1], m8, m32, (unsigned long long)m64, (unsigned long long)ra); }
  v4f r5 = a; __asm__("insertps $0x99, %1, %0" : "+x"(r5) : "x"(b)); pf("insertps", r5);
  float im = 99; v4f r6 = a; __asm__("insertps $0x20, %1, %0" : "+x"(r6) : "m"(im)); pf("insertps-m", r6);
  v4f r7 = a; __asm__("dpps $0xf1, %1, %0" : "+x"(r7) : "x"(b)); pf("dpps", r7);
  v4f r8 = a; __asm__("dpps $0x53, %1, %0" : "+x"(r8) : "x"(b)); pf("dpps2", r8);
  v2d r9 = c; __asm__("dppd $0x31, %1, %0" : "+x"(r9) : "x"(e)); pd("dppd", r9);
  uint32_t w = 0x11223344, w2; uint64_t W = 0x0102030405060708ull, W2; uint16_t h = 0xabcd, h2;
  __asm__("movbe %1, %0" : "=r"(w2) : "m"(w)); __asm__("movbe %1, %0" : "=r"(W2) : "m"(W)); __asm__("movbe %1, %0" : "=r"(h2) : "m"(h));
  printf("movbe %08x %016llx %04x\n", w2, (unsigned long long)W2, h2);
  uint32_t st; __asm__("movbe %1, %0" : "=m"(st) : "r"(w)); printf("movbe-st %08x\n", st);
  v4f s1 = a; __asm__("movshdup %1, %0" : "=x"(s1) : "x"(a)); pf("movshdup", s1);
  __asm__("movsldup %1, %0" : "=x"(s1) : "x"(a)); pf("movsldup", s1);
  s1 = a; __asm__("haddps %1, %0" : "+x"(s1) : "x"(b)); pf("haddps", s1);
  s1 = a; __asm__("hsubps %1, %0" : "+x"(s1) : "x"(b)); pf("hsubps", s1);
  s1 = a; __asm__("addsubps %1, %0" : "+x"(s1) : "x"(b)); pf("addsubps", s1);
  v2d s2 = c; __asm__("haddpd %1, %0" : "+x"(s2) : "x"(e)); pd("haddpd", s2);
  s2 = c; __asm__("addsubpd %1, %0" : "+x"(s2) : "x"(e)); pd("addsubpd", s2);
  v4i c1 = { 0x12345678, (int)0x9abcdef0, 0x0f1e2d3c, 0x4b5a6978 }, c2 = { (int)0xdeadbeef, 0x01234567, (int)0x89abcdef, 0x76543210 };
  for (int k = 0; k < 4; k++) { v4i r = c1; switch (k) { case 0: __asm__("pclmulqdq $0x00, %1, %0" : "+x"(r) : "x"(c2)); break; case 1: __asm__("pclmulqdq $0x01, %1, %0" : "+x"(r) : "x"(c2)); break;
    case 2: __asm__("pclmulqdq $0x10, %1, %0" : "+x"(r) : "x"(c2)); break; default: __asm__("pclmulqdq $0x11, %1, %0" : "+x"(r) : "x"(c2)); } pq("pclmulqdq", r); }
  uint32_t crc = 0xffffffff; uint8_t b8 = 0x5a; uint16_t b16 = 0x1234; uint64_t b64 = 0x0123456789abcdefull; uint64_t crc64 = 7;
  __asm__("crc32b %1, %0" : "+r"(crc) : "m"(b8)); __asm__("crc32w %1, %0" : "+r"(crc) : "m"(b16)); __asm__("crc32l %1, %0" : "+r"(crc) : "r"(w));
  __asm__("crc32q %1, %0" : "+r"(crc64) : "r"(b64)); printf("crc32 %08x %016llx\n", crc, (unsigned long long)crc64);
  long z = 0, jr = 0; __asm__("mov %1, %%rcx; jrcxz 1f; mov $1, %0; jmp 2f; 1: mov $2, %0; 2:" : "=r"(jr) : "r"(z) : "rcx"); printf("jrcxz %ld\n", jr);
  // 32-bit addressing (prefix 67h) in 64-bit code, as ART's string compare loads: the address is the low 32 bits of
  // register plus displacement, whatever the register's upper half holds, the displacement negative
  static unsigned char bytes[4] = { 0x11, 0x22, 0x33, 0x44 };
  unsigned long r = (1ul << 32) | (unsigned)(unsigned long)(bytes + 2); unsigned a32;
  __asm__("movzbl -1(%k1), %0" : "=r"(a32) : "r"(r)); printf("addr32 %02x\n", a32);
  // the x87's sines and cosines, which mingw's sin and cos are in 64-bit code; fsincos leaves the cosine on top
  volatile double angles[] = { 0.5, 3, -7.25 };
  for (int i = 0; i < 3; i++) {
    double v = angles[i], s1, c1, s2, c2;
    __asm__("fldl %4\n fsin\n fstpl %0\n fldl %4\n fcos\n fstpl %1\n fldl %4\n fsincos\n fstpl %2\n fstpl %3" : "=m"(s1), "=m"(c1), "=m"(c2), "=m"(s2) : "m"(v) : "st", "st(1)");
    printf("x87 %g: fsin %.12g fcos %.12g fsincos %.12g %.12g\n", v, s1, c1, s2, c2);
  }
  return 0;
}
