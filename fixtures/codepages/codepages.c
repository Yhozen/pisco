// SPDX-License-Identifier: GPL-2.0-or-later
// Bytes as UTF-16 and back (tests/run.sh codepages): MultiByteToWideChar with UTF-8, broken UTF-8 included, and both ways
// with a code page named by its number (32 bits), and text in a 64-bit program's own code page.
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
  static const char *const ask[] = {"caf\xC3\xA9", "\xA9 2010", "A\xE2\x82", "\xEF\xBF\xBD"};   // MB_ERR_INVALID_CHARS: is it UTF-8?
  for (int i = 0; i < 4; i++) {
    WCHAR w[32]; SetLastError(7777); int need = MultiByteToWideChar(CP_UTF8, 8, ask[i], -1, 0, 0), n = MultiByteToWideChar(CP_UTF8, 8, ask[i], -1, w, 32);
    printf("only what is UTF-8, text %d: %d %d, error %lu\n", i, need, n, GetLastError());
  }
  for (int i = 0; i < 2; i++) {
    char b[32]; SetLastError(7777); int n = WideCharToMultiByte(CP_UTF8, 0x80, i ? L"A\xd83d" L"A" : L"A\xd83d\xde00", -1, b, 32, 0, 0);
    printf("only whole pairs, text %d: %d, error %lu\n", i, n, GetLastError());
  }
  static const WCHAR *const half[] = {L"\xd83d" L"A", L"\xde00" L"A", L"A\xd83d", L"\xd83d\xd83d\xde00"};
  for (int i = 0; i < 4; i++) {
    char b[32]; int n = WideCharToMultiByte(CP_UTF8, 0, half[i], -1, b, 32, 0, 0);
    printf("half of a pair, to UTF-8: %d,", n); for (int k = 0; k < n; k++) printf(" %02x", (BYTE)b[k]); printf("\n");
  }
  static const UINT told[] = {CP_UTF8, CP_ACP, 1252};   // was a letter lost? A program may look at it without having set it
  for (int i = 0; i < 3; i++) {
    char b[32]; BOOL lost = 7; WideCharToMultiByte(told[i], 0, L"a\xe9", -1, b, 32, 0, &lost); printf("page %u, a letter it has: lost %d", told[i], lost);
    lost = 7; WideCharToMultiByte(told[i], 0, L"a\xe9", -1, 0, 0, 0, &lost); printf("; the size alone: lost %d", lost);
    lost = 7; WideCharToMultiByte(told[i], 0, L"a\xe9", -1, b, 1, 0, &lost); printf("; into 1 byte: lost %d\n", lost);
  }
  { char b[32]; BOOL lost = 7; WideCharToMultiByte(CP_UTF8, 0, L"a\xd83d", -1, b, 32, 0, &lost); printf("page 65001, half of a pair: lost %d\n", lost); }
#ifndef _WIN64   // (a 64-bit program's named pages are written as UTF-8 here, as its A functions write text)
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
#else
  // Text of a 1252 PC reads as there. "ours" lines are not Windows': UTF-8 is read as such, and nothing is lost on the way back
  static const char *const old[] = {"\xA9 2010 caf\xE9 au lait", "na\xEFve", "\xFF\xFE\xBF", "\xE9t\xE9"};
  for (int i = 0; i < 4; i++) {
    WCHAR w[40]; int n = MultiByteToWideChar(1252, 0, old[i], -1, w, 40);
    printf("1252 text: %d,", n); for (int k = 0; k < n; k++) printf(" %04x", w[k]); printf("\n");
  }
  static const UINT own[] = {CP_ACP, 1252, 932, CP_UTF8};
  for (int i = 0; i < 4; i++) {
    static const WCHAR t[] = L"caf\xe9 \x65e5 \xfffd \xd83d\xde00"; char b[40]; WCHAR w[40];
    int m = WideCharToMultiByte(own[i], 0, t, -1, b, 40, 0, 0), n = MultiByteToWideChar(own[i], 0, b, -1, w, 40);
    printf("ours: page %u, to bytes and back: %d %d, the same %d", own[i], m, n, !lstrcmpW(w, t));
    n = MultiByteToWideChar(own[i], 0, "\xED\xA0\xBD\xED\xB8\x80", -1, w, 40); printf("; a pair as two halves: %d, %04x %04x", n, w[0], w[1]);
    m = WideCharToMultiByte(own[i], 0, L"\xd83d", 1, b, 40, 0, 0); n = MultiByteToWideChar(own[i], 0, b, m, w, 40); printf("; half of one %d %d %04x, 93 %04x\n", m, n, w[0], (MultiByteToWideChar(own[i], 0, "\x93", 1, w + 1, 1), w[1]));
  }
#endif
  return 0;
}
