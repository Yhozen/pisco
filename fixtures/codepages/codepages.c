// SPDX-License-Identifier: GPL-2.0-or-later
// Bytes as UTF-16 and back (tests/run.sh codepages): MultiByteToWideChar with UTF-8, broken UTF-8 included, and both ways
// with a code page named by its number. The lines are the same for 32 and 64 bits.
#include <windows.h>
#include <stdio.h>

static void utf8(const char *t, int len) {
  WCHAR w[32]; int need = MultiByteToWideChar(CP_UTF8, 0, t, len, 0, 0), n = MultiByteToWideChar(CP_UTF8, 0, t, len, w, 32);
  printf("UTF-8"); for (int k = 0; len < 0 ? t[k] != 0 : k < len; k++) printf(" %02x", (BYTE)t[k]);
  printf("%s: %d %d,", len < 0 ? " and a zero" : "", need, n); for (int k = 0; k < n; k++) printf(" %04x", w[k]); printf("\n");
}
int main(void) {
  static const char *const t[] = {"caf\xE9 au lait", "caf\xE9", "\xE2\x82" "A", "\xE2\x82", "\xF0\x9F\x98" "A", "\xF0\x9F" "\xC3\xA9", "\x82\x82" "A", "\xC0\x80" "A", "\xE0\x80\x80" "A", "\xED\xA0\x80" "A",
    "\xF0\x8F\xBF\xBF" "A", "\xF4\x90\x80\x80" "A", "\xF5\x80" "A", "\xFF" "A", "\xF0\x9F\x98\x80\xE2\x82\xAC\xC3\xA9"};
  for (int i = 0; i < (int)(sizeof t / sizeof *t); i++) utf8(t[i], -1);
  utf8("caf\xE9", 4); utf8("\xE2\x82\xAC", 2); utf8("\xE2\x82\xAC", 3); utf8("\xE0\x80\x80", 2);   // the text ends before the sequence does
  static const UINT pages[] = {1252, 28591};
  for (int i = 0; i < 2; i++) {
    char b[32]; WCHAR w[32]; const char *s = "\xA9 caf\xE9 \xC3\xA9";
    int n = MultiByteToWideChar(pages[i], 0, s, -1, w, 32), m = WideCharToMultiByte(pages[i], 0, w, -1, b, 32, 0, 0);
    printf("code page %u: %d,", pages[i], n); for (int k = 0; k < n; k++) printf(" %04x", w[k]); printf("; back %d, the same %d\n", m, !strcmp(b, s));
    n = MultiByteToWideChar(pages[i], 0, "caf\xE9 au lait", 4, w, 32); m = WideCharToMultiByte(pages[i], 0, L"a\x65e5" L"b", -1, b, 32, 0, 0);
    printf("  the first 4 bytes: %d, the last %04x; a letter it lacks: %d, %s\n", n, w[3], m, b);
    SetLastError(7777); n = MultiByteToWideChar(pages[i], 0, s, -1, w, 3); printf("  into 3 characters: %d, error %lu\n", n, GetLastError());
  }
  return 0;
}
