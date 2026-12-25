// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit app for MMX, as the games of 2000 to 2005 used it (Quake III's engines, Miles' mixer): every
// operation on 64-bit registers, with values that reach the edges (wrap-around, saturation, sign), the moves
// between MMX, general registers and memory, EMMS before x87 code again, and the SSE instructions that work on
// MMX registers (pshufw, pinsrw, pextrw, pmovmskb, pavgb, pminub, pmaxsw, psadbw, pmulhuw, cvtpi2ps), and SSSE3's
// (pmaddubsw and the rest: libvpx's VP8 decoder, as Shadow Warrior Classic Redux has it). Written in
// assembly: a compiler of today turns MMX's intrinsics into SSE2. It prints one line
// per check; expected.txt is what the same program prints under Wine on a real CPU:
//   tools/oracle-wine/oracle.sh run fixtures out/mmx/mmx.exe > fixtures/mmx/expected.txt
// (but its two cvtpi2ps lines, added later on a machine without Wine: they are Intel's conversion of the inputs,
// rounded to nearest, as Python's struct makes them; the line for memory is the instruction FMOD Ex's resamplers use;
// and its SSSE3 lines, which a real CPU gave without Wine: fixtures/mmx/native.sh builds this file as a Linux program,
// and its other lines are Wine's)
typedef unsigned int u32; typedef unsigned long long u64;
#ifdef _WIN32
__declspec(dllimport) void *__stdcall GetStdHandle(u32);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, u32, u32 *, void *);
__declspec(dllimport) void __stdcall ExitProcess(u32);
#else
#include <unistd.h>
static void *GetStdHandle(u32 h) { (void)h; return 0; }
static int WriteFile(void *h, const void *p, u32 n, u32 *w, void *o) { (void)h; (void)o; *w = (u32)write(1, p, n); return 1; }
#define ExitProcess(n) _exit(n)
#endif

static char line[256]; static u32 at;
static void flush(void) { u32 w; line[at++] = '\n'; WriteFile(GetStdHandle((u32)-11), line, at, &w, 0); at = 0; }
static void str(const char *s) { while (*s) line[at++] = *s++; }
static void h64(u64 v) { line[at++] = ' '; for (int i = 15; i >= 0; i--) line[at++] = "0123456789abcdef"[(v >> (4 * i)) & 15]; }
static void show(const char *name, u64 v) { str(name); h64(v); flush(); }

// operands in memory, so nothing is folded; each operation is written out (a compiler of today makes SSE2 of MMX's intrinsics)
static volatile u64 A = 0x80ff7f0100fe8001ull, B = 0x7f01ff80ff0280ffull, C = 0x0123456789abcdefull, S = 0x0000000000000004ull;
#define OP2(fn, insn) static u64 fn(u64 a, u64 b) { u64 r; __asm__ volatile("movq %1, %%mm0\n\tmovq %2, %%mm1\n\t" insn " %%mm1, %%mm0\n\tmovq %%mm0, %0" : "=m"(r) : "m"(a), "m"(b) : "mm0", "mm1"); return r; }
#define OPM(fn, insn) static u64 fn(u64 a, u64 b) { u64 r; __asm__ volatile("movq %1, %%mm0\n\t" insn " %2, %%mm0\n\tmovq %%mm0, %0" : "=m"(r) : "m"(a), "m"(b) : "mm0"); return r; }
#define OPI(fn, insn, n) static u64 fn(u64 a) { u64 r; __asm__ volatile("movq %1, %%mm0\n\t" insn " $" #n ", %%mm0\n\tmovq %%mm0, %0" : "=m"(r) : "m"(a) : "mm0"); return r; }
OP2(paddb, "paddb") OP2(paddw, "paddw") OP2(paddd, "paddd") OP2(paddsb, "paddsb") OP2(paddsw, "paddsw") OP2(paddusb, "paddusb") OP2(paddusw, "paddusw")
OP2(psubb, "psubb") OP2(psubw, "psubw") OP2(psubd, "psubd") OP2(psubsb, "psubsb") OP2(psubsw, "psubsw") OP2(psubusb, "psubusb") OP2(psubusw, "psubusw")
OP2(pmullw, "pmullw") OP2(pmulhw, "pmulhw") OP2(pmaddwd, "pmaddwd") OP2(pand, "pand") OP2(pandn, "pandn") OP2(por, "por") OP2(pxor, "pxor")
OP2(pcmpeqb, "pcmpeqb") OP2(pcmpeqw, "pcmpeqw") OP2(pcmpeqd, "pcmpeqd") OP2(pcmpgtb, "pcmpgtb") OP2(pcmpgtw, "pcmpgtw") OP2(pcmpgtd, "pcmpgtd")
OP2(packsswb, "packsswb") OP2(packssdw, "packssdw") OP2(packuswb, "packuswb")
OP2(punpcklbw, "punpcklbw") OP2(punpcklwd, "punpcklwd") OP2(punpckldq, "punpckldq") OP2(punpckhbw, "punpckhbw") OP2(punpckhwd, "punpckhwd") OP2(punpckhdq, "punpckhdq")
OP2(psllw_mm, "psllw") OP2(psrlq_mm, "psrlq") OP2(psrad_mm, "psrad")
OPM(paddw_mem, "paddw") OPM(psubusb_mem, "psubusb")
OPI(psllw3, "psllw", 3) OPI(pslld9, "pslld", 9) OPI(psllq20, "psllq", 20) OPI(psrlw3, "psrlw", 3) OPI(psrld9, "psrld", 9) OPI(psrlq20, "psrlq", 20)
OPI(psraw3, "psraw", 3) OPI(psrad9, "psrad", 9) OPI(psllw16, "psllw", 16) OPI(psraw16, "psraw", 16)
OP2(pavgb, "pavgb") OP2(pminub, "pminub") OP2(pmaxsw, "pmaxsw") OP2(psadbw, "psadbw") OP2(pmulhuw, "pmulhuw")
static u64 pshufw1b(u64 a) { u64 r; __asm__ volatile("movq %1, %%mm1\n\tpshufw $0x1b, %%mm1, %%mm0\n\tmovq %%mm0, %0" : "=m"(r) : "m"(a) : "mm0", "mm1"); return r; }
static u64 pinsrw2(u64 a, u32 v) { u64 r; __asm__ volatile("movq %1, %%mm0\n\tpinsrw $2, %2, %%mm0\n\tmovq %%mm0, %0" : "=m"(r) : "m"(a), "r"(v) : "mm0"); return r; }
static u32 pextrw3(u64 a) { u32 r; __asm__ volatile("movq %1, %%mm0\n\tpextrw $3, %%mm0, %0" : "=r"(r) : "m"(a) : "mm0"); return r; }
static u32 pmovmskb(u64 a) { u32 r; __asm__ volatile("movq %1, %%mm0\n\tpmovmskb %%mm0, %0" : "=r"(r) : "m"(a) : "mm0"); return r; }
static u32 movd_out(u64 a) { u32 r; __asm__ volatile("movq %1, %%mm0\n\tmovd %%mm0, %0" : "=r"(r) : "m"(a) : "mm0"); return r; }
static u64 movd_in(u32 v) { u64 r; __asm__ volatile("pcmpeqb %%mm0, %%mm0\n\tmovd %1, %%mm0\n\tmovq %%mm0, %0" : "=m"(r) : "r"(v) : "mm0"); return r; }
// cvtpi2ps: the two 32-bit integers of an MMX register or of memory to the two low floats of an XMM register (round
// to nearest: 0x89abcdef and 0x80ff7f01 are rounded), its high half left as it was
static u64 cvtpi2ps_mm(u64 a) { u64 r; __asm__ volatile("movq %1, %%mm1\n\tcvtpi2ps %%mm1, %%xmm0\n\tmovlps %%xmm0, %0" : "=m"(r) : "m"(a) : "mm1"); return r; }
static u64 cvtpi2ps_mem(u64 a) { u64 r; __asm__ volatile("cvtpi2ps %1, %%xmm0\n\tmovlps %%xmm0, %0" : "=m"(r) : "m"(a)); return r; }
// SSSE3 on MMX registers. Each on a few pairs, then a checksum of 4,096 pairs, half of whose bytes are 00, 01, 7f, 80 or ff
OP2(pmaddubsw, "pmaddubsw") OP2(pmulhrsw, "pmulhrsw") OP2(psignb, "psignb") OP2(psignw, "psignw") OP2(psignd, "psignd") OP2(pshufb, "pshufb")
OP2(phaddw, "phaddw") OP2(phaddd, "phaddd") OP2(phaddsw, "phaddsw") OP2(phsubw, "phsubw") OP2(phsubd, "phsubd") OP2(phsubsw, "phsubsw")
OP2(pabsb, "pabsb") OP2(pabsw, "pabsw") OP2(pabsd, "pabsd") OPM(pmaddubsw_mem, "pmaddubsw") OPM(pshufb_mem, "pshufb") OPM(phaddw_mem, "phaddw")
OP2(palignr0, "palignr $0,") OP2(palignr1, "palignr $1,") OP2(palignr5, "palignr $5,") OP2(palignr8, "palignr $8,") OP2(palignr11, "palignr $11,")
OP2(palignr15, "palignr $15,") OP2(palignr16, "palignr $16,") OP2(palignr200, "palignr $200,") OPM(palignr3_mem, "palignr $3,")
static u64 pshufb_same(u64 a, u64 b) { u64 r; (void)b; __asm__ volatile("movq %1, %%mm0\n\tpshufb %%mm0, %%mm0\n\tmovq %%mm0, %0" : "=m"(r) : "m"(a) : "mm0"); return r; }
static u64 seed;
static u32 next(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (u32)(seed >> 33); }
static u64 value(void) {
  static const unsigned char edge[8] = {0x00, 0x01, 0x7f, 0x80, 0xff, 0x80, 0x7f, 0xff}; u64 v = 0;
  for (int i = 0; i < 8; i++) { u32 x = next(); v = v << 8 | (x & 0x800 ? edge[x & 7] : x >> 16 & 0xff); }
  return v;
}
static void ssse3(const char *name, u64 (*f)(u64, u64)) {
  static const u64 P[3][2] = {{0x80ff7f0100fe8001ull, 0x7f01ff80ff0280ffull}, {0x0123456789abcdefull, 0x80000000ffff0001ull}, {0xffffffff80008000ull, 0x7f7f7f7f80008000ull}};
  str(name); for (int i = 0; i < 3; i++) h64(f(P[i][0], P[i][1]));
  u64 h = 14695981039346656037ull; seed = 1;
  for (int i = 0; i < 4096; i++) { u64 a = value(), b = value(); h = (h ^ f(a, b)) * 1099511628211ull; }
  h64(h); flush();
}
#define SSSE3(f) ssse3(#f, f)
static void emms(void) { __asm__ volatile("emms"); }

void start(void) {
  u64 a = A, b = B, c = C, s = S;
  show("paddb", paddb(a, b)); show("paddw", paddw(a, b)); show("paddd", paddd(a, b));
  show("paddsb", paddsb(a, b)); show("paddsw", paddsw(a, b)); show("paddusb", paddusb(a, b)); show("paddusw", paddusw(a, b));
  show("psubb", psubb(a, b)); show("psubw", psubw(a, b)); show("psubd", psubd(a, b));
  show("psubsb", psubsb(a, b)); show("psubsw", psubsw(a, b)); show("psubusb", psubusb(a, b)); show("psubusw", psubusw(a, b));
  show("pmullw", pmullw(a, c)); show("pmulhw", pmulhw(a, c)); show("pmaddwd", pmaddwd(a, c));
  show("pand", pand(a, c)); show("pandn", pandn(a, c)); show("por", por(a, c)); show("pxor", pxor(a, c));
  show("pcmpeqb", pcmpeqb(a, a)); show("pcmpeqw", pcmpeqw(a, b)); show("pcmpeqd", pcmpeqd(c, c));
  show("pcmpgtb", pcmpgtb(a, b)); show("pcmpgtw", pcmpgtw(a, b)); show("pcmpgtd", pcmpgtd(a, b));
  show("packsswb", packsswb(a, c)); show("packssdw", packssdw(a, c)); show("packuswb", packuswb(a, c));
  show("punpcklbw", punpcklbw(a, c)); show("punpcklwd", punpcklwd(a, c)); show("punpckldq", punpckldq(a, c));
  show("punpckhbw", punpckhbw(a, c)); show("punpckhwd", punpckhwd(a, c)); show("punpckhdq", punpckhdq(a, c));
  show("psllw 3", psllw3(a)); show("pslld 9", pslld9(a)); show("psllq 20", psllq20(a));
  show("psrlw 3", psrlw3(a)); show("psrld 9", psrld9(a)); show("psrlq 20", psrlq20(a));
  show("psraw 3", psraw3(a)); show("psrad 9", psrad9(a)); show("psllw 16", psllw16(c)); show("psraw 16", psraw16(a));
  show("psllw mm", psllw_mm(c, s)); show("psrlq mm", psrlq_mm(c, s)); show("psrad mm", psrad_mm(a, s));
  show("paddw mem", paddw_mem(a, c)); show("psubusb mem", psubusb_mem(a, b));
  show("movd out", movd_out(c)); show("movd in", movd_in(0x89abcdefu));
  show("pshufw", pshufw1b(c)); show("pinsrw", pinsrw2(c, 0xbeef)); show("pextrw", pextrw3(c)); show("pmovmskb", pmovmskb(a));
  show("pavgb", pavgb(a, b)); show("pminub", pminub(a, b)); show("pmaxsw", pmaxsw(a, b)); show("psadbw", psadbw(a, b)); show("pmulhuw", pmulhuw(a, c));
  show("cvtpi2ps mm", cvtpi2ps_mm(c)); show("cvtpi2ps mem", cvtpi2ps_mem(a));
  SSSE3(pmaddubsw); SSSE3(pmulhrsw); SSSE3(psignb); SSSE3(psignw); SSSE3(psignd); SSSE3(pshufb); SSSE3(pshufb_same);
  SSSE3(phaddw); SSSE3(phaddd); SSSE3(phaddsw); SSSE3(phsubw); SSSE3(phsubd); SSSE3(phsubsw); SSSE3(pabsb); SSSE3(pabsw); SSSE3(pabsd);
  SSSE3(palignr0); SSSE3(palignr1); SSSE3(palignr5); SSSE3(palignr8); SSSE3(palignr11); SSSE3(palignr15); SSSE3(palignr16); SSSE3(palignr200);
  SSSE3(pmaddubsw_mem); SSSE3(pshufb_mem); SSSE3(phaddw_mem); SSSE3(palignr3_mem);
  emms();
  // the x87 after EMMS: its registers are its own again
  volatile double x = 1.5, y = 2.25; double z = x * y + 0.125;
  u64 zb; __builtin_memcpy(&zb, &z, 8); show("x87 after emms", zb);
  ExitProcess(0);
}
#ifndef _WIN32
int main(void) { start(); }
#endif
