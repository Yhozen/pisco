// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/win-child: our own two programs (no C runtime), one starting the other (docs/spec/platforms/windows.md)
#include <windows.h>
// %s and %u, all these programs need
static void say(const char *f, ...) {
  char o[600]; unsigned n = 0; DWORD w; __builtin_va_list a; __builtin_va_start(a, f);
  for (; *f; f++) {
    if (*f != '%') { o[n++] = *f; continue; }
    if (*++f == 's') { for (const char *t = __builtin_va_arg(a, const char *); *t; t++) o[n++] = *t; continue; }
    unsigned v = __builtin_va_arg(a, unsigned); char d[10]; int k = 0; do d[k++] = (char)('0' + v % 10); while (v /= 10); while (k) o[n++] = d[--k];
  }
  __builtin_va_end(a); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), o, n, &w, 0);
}

// "my child.exe" <word> [slow]: says what it was given and ends with 37
void start(void) {
  const char *line = GetCommandLineA(); char cwd[300]; GetCurrentDirectoryA(sizeof cwd, cwd);
  const char *s = line + (*line == '"'); while (*s && *s != (*line == '"' ? '"' : ' ')) s++; if (*s == '"') s++; while (*s == ' ') s++;
  const char *last = cwd; for (const char *p = cwd; *p; p++) if (*p == '\\') last = p + 1;
  say("child: arguments [%s], folder [%s]\n", s, last);
  if (lstrcmpA(s + lstrlenA(s) - 4 * (lstrlenA(s) >= 4), "slow") == 0) Sleep(2000);
  ExitProcess(37);
}
