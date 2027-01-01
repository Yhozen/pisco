// SPDX-License-Identifier: GPL-2.0-or-later
// our own "packed" program: .secret is encrypted in the file and decrypted in place as the program starts
#include <windows.h>
#define KEY 0x5A
static void put(const char *s) { DWORD w, n = 0; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static void num(unsigned v) { char d[12]; int k = 11; d[k] = 0; do d[--k] = (char)('0' + v % 10); while (v /= 10); put(d + k); put("\n"); }
__attribute__((section(".secret"), noinline)) unsigned mix(unsigned a) { for (int i = 0; i < 1000; i++) a = a * 33 + (unsigned)i; return a; }
__attribute__((section(".secret"), noinline)) void hidden(void) { put("hidden: running, and calling what is hidden too\n"); num(mix(1)); }
__attribute__((section(".secret$z"))) const char end_marker[4] = { 'E', 'N', 'D', 0 };
void start(void) {
  unsigned char *p = (unsigned char *)&hidden, *q = (unsigned char *)&mix, *lo = p < q ? p : q;
  unsigned n = (unsigned)((const unsigned char *)end_marker - lo); DWORD old;
  VirtualProtect(lo, n, PAGE_EXECUTE_READWRITE, &old);
  for (unsigned i = 0; i < n; i++) lo[i] ^= KEY;
  put("stub: unpacked\n");
  void (*volatile go)(void) = hidden; go();
  put("stub: back\n");
  ExitProcess(0);
}
