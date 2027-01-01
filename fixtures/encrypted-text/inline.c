// SPDX-License-Identifier: GPL-2.0-or-later
// our own program: functions encrypted on disk inside .text, decrypted as it starts, then called directly
#include <windows.h>
#define KEY 0x5A
static void put(const char *s) { DWORD w, n = 0; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static void num(unsigned v) { char d[12]; int k = 11; d[k] = 0; do d[--k] = (char)('0' + v % 10); while (v /= 10); put(d + k); put("\n"); }
__attribute__((section(".text$yc"), noinline, naked)) void begin_mark(void) { __asm__(".ascii \"<secret>\""); }
__attribute__((section(".text$yc"), noinline)) unsigned mix(unsigned a) { for (int i = 0; i < 1000; i++) a = a * 33 + (unsigned)i; return a; }
__attribute__((section(".text$yc"), noinline)) void hidden(void) { put("hidden: running\n"); num(mix(1)); }
__attribute__((section(".text$yc"), noinline, naked)) void end_mark(void) { __asm__(".ascii \"</secret\""); }
void start(void) {
  unsigned char *lo = (unsigned char *)begin_mark + 8, *hi = (unsigned char *)end_mark; DWORD old;
  __asm__("" : "+r"(lo), "+r"(hi));
  VirtualProtect(lo, hi - lo, PAGE_EXECUTE_READWRITE, &old);
  for (unsigned char *p = lo; p < hi; p++) *p ^= KEY;
  put("stub: unpacked\n"); hidden(); put("stub: back\n"); ExitProcess(0);
}
