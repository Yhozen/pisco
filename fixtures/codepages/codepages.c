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
    memset(w, 0, sizeof w); SetLastError(7777); n = MultiByteToWideChar(pages[i], 0, s, -1, w, 3); printf("  into 3 characters: %d, error %lu, there %04x %04x %04x %04x\n", n, GetLastError(), w[0], w[1], w[2], w[3]);
    memset(b, 0, sizeof b); SetLastError(7777); n = WideCharToMultiByte(pages[i], 0, L"viking", -1, b, 3, 0, 0); printf("  into 3 bytes: %d, error %lu, there %s\n", n, GetLastError(), b);
    BOOL lost = 7; m = WideCharToMultiByte(pages[i], 0, L"a\x65e5" L"b", -1, b, 32, "_", &lost); printf("  with a letter of the caller's: %d, %s, lost %d", m, b, lost);
    lost = 7; m = WideCharToMultiByte(pages[i], 0, L"a\x65e5" L"b", -1, 0, 0, "_", &lost); printf("; the size alone %d, lost %d", m, lost);
    lost = 7; m = WideCharToMultiByte(pages[i], 0, L"caf\xe9", -1, b, 32, "_", &lost); printf("; none lacking %d, lost %d\n", m, lost);
  }
  static const WCHAR *const half[] = {L"\xd83d" L"A", L"\xde00" L"A", L"A\xd83d", L"\xd83d\xd83d\xde00"};
  for (int i = 0; i < 4; i++) {
    char b[32]; int n = WideCharToMultiByte(CP_UTF8, 0, half[i], -1, b, 32, 0, 0);
    printf("half of a pair, to UTF-8: %d,", n); for (int k = 0; k < n; k++) printf(" %02x", (BYTE)b[k]); printf("\n");
  }
#ifdef _WIN64   // (a 32-bit program's 1252 is Latin-1 here, as its A functions read text)
  {
    char h[33], b[40]; WCHAR w[40]; BOOL lost = 7; for (int k = 0; k < 32; k++) h[k] = (char)(0x80 + k); h[32] = 0;
    int n = MultiByteToWideChar(1252, 0, h, -1, w, 40), m = WideCharToMultiByte(1252, 0, w, -1, b, 40, 0, &lost);
    printf("1252 from 80 to 9f: %d,", n); for (int k = 0; k < n; k++) printf(" %04x", w[k]); printf("; back %d, the same %d, lost %d\n", m, !strcmp(b, h), lost);
    n = WideCharToMultiByte(1252, 0, L"\x80\x92\x9f", -1, b, 40, "_", &lost); printf("  no letters of it: %d, %s, lost %d\n", n, b, lost);
  }
#endif
  return 0;
}
