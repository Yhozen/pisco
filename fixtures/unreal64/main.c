// SPDX-License-Identifier: GPL-2.0-or-later
// unreal64.exe <part>: a 64-bit program that calls the Windows functions Unreal Engine 5 asks for up to its first frame and
// the 64-bit runtime lacked. One line per check. expected-<part>.txt is what each function is documented to answer on
// Windows 10 for a PC with one display, no network, no controller and no input method; where this runtime does less than
// Windows (no text drawn, no hook called) the line says what it answers instead. The lines were checked by hand against
// the documentation; the program was not run on Windows or under Wine (there was neither on the machine it was written on).
#include "unreal64.h"
int __stdio_common_vsprintf(unsigned long long options, char *out, size_t n, const char *fmt, void *locale, va_list ap);
void line(const char *fmt, ...) {
  char b[1024]; va_list ap; va_start(ap, fmt); int n = __stdio_common_vsprintf(1, b, sizeof b - 1, fmt, 0, ap); va_end(ap);
  if (n < 0) n = 0; b[n++] = '\n'; DWORD done; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &done, 0);
}
const char *narrow(const wchar_t *w) { static char b[4][300]; static int k; char *o = b[k = (k + 1) & 3]; int i = 0; for (; w && w[i] && i < 299; i++) o[i] = w[i] < 128 ? (char)w[i] : '?'; o[i] = 0; return o; }
void copy(wchar_t *to, const wchar_t *from) { while ((*to++ = *from++)) {} }
void *memset(void *d, int v, size_t n) { for (size_t i = 0; i < n; i++) ((volatile char *)d)[i] = (char)v; return d; }
void *memcpy(void *d, const void *s, size_t n) { for (size_t i = 0; i < n; i++) ((volatile char *)d)[i] = ((const char *)s)[i]; return d; }
int memcmp(const void *a, const void *b, size_t n) { for (size_t i = 0; i < n; i++) { int d = ((const unsigned char *)a)[i] - ((const unsigned char *)b)[i]; if (d) return d; } return 0; }
int same(const void *a, const void *b, size_t n) { for (size_t i = 0; i < n; i++) if (((const char *)a)[i] != ((const char *)b)[i]) return 0; return 1; }
#define PART(name) void part_##name(void);
#include "parts.h"
#undef PART
static int asked(const char *part) { // whether the command line ends in the part's name
  const char *l = GetCommandLineA(); int n = lstrlenA(l), k = lstrlenA(part);
  while (n && l[n - 1] == ' ') n--;
  return n > k && l[n - k - 1] == ' ' && same(l + n - k, part, k);
}
void start(void) {
#define PART(name) if (asked(#name)) { part_##name(); ExitProcess(0); }
#include "parts.h"
#undef PART
  line("unreal64: no such part"); ExitProcess(2);
}
