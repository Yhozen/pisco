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

static PROCESS_INFORMATION pi;
static void cat(wchar_t *to, const wchar_t *from) { while (*to) to++; while ((*to++ = *from++)) ; }
static BOOL run(const wchar_t *app, const wchar_t *args, DWORD flags, const wchar_t *dir) {
  static wchar_t line[300]; line[0] = 0; cat(line, args);
  STARTUPINFOW si; for (unsigned i = 0; i < sizeof si; i++) ((volatile char *)&si)[i] = 0; si.cb = sizeof si;
  pi.hProcess = 0; SetLastError(0);
  return CreateProcessW(app, line, 0, 0, TRUE, flags, 0, dir, &si, &pi);
}
static void full(wchar_t *out, const wchar_t *name) { GetCurrentDirectoryW(260, out); cat(out, L"\\"); cat(out, name); }
void start(void) {
  static wchar_t app[300], dir[300], gone[300]; DWORD code = 0;
  full(app, L"my child.exe"); full(dir, L"work dir"); full(gone, L"no such.exe");
  if (!run(app, L"\"my child.exe\" \"two words\" slow", 0, dir)) { say("parent: not started, error %u\n", GetLastError()); ExitProcess(1); }
  say("parent: started, a process id of its own: %u\n", pi.dwProcessId != GetCurrentProcessId() && pi.dwProcessId != 0);
  say("parent: close of the thread handle: %u\n", CloseHandle(pi.hThread));
  DWORD w = WaitForSingleObject(pi.hProcess, 0); GetExitCodeProcess(pi.hProcess, &code);
  say("parent: while it runs: wait %u, code %u\n", w, code);
  for (int i = 0; i < 2; i++) say("parent: wait %u\n", WaitForSingleObject(pi.hProcess, INFINITE));
  GetExitCodeProcess(pi.hProcess, &code); say("parent: exit code %u\n", code);
  say("parent: close of the process handle: %u\n", CloseHandle(pi.hProcess));
  BOOL ok = run(gone, L"\"no such.exe\"", 0, 0); say("parent: a missing program: %u, error %u\n", ok, GetLastError());
  full(gone, L"no module.exe");   // (on Windows it runs: pisco starts only what has a module)
  ok = run(gone, L"\"no module.exe\" undeclared", 0, 0);
  if (ok) { WaitForSingleObject(pi.hProcess, INFINITE); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
  say("parent: a program with no module: %u, error %u\n", ok, ok ? 0 : GetLastError());
  int good = 0;
  for (int i = 0; i < 100; i++) {
    if (!run(app, L"\"my child.exe\" again", 0, 0)) break;
    CloseHandle(pi.hThread); WaitForSingleObject(pi.hProcess, INFINITE); GetExitCodeProcess(pi.hProcess, &code); good += code == 37; CloseHandle(pi.hProcess);
  }
  say("parent: %u of 100 more ended with 37\n", good);
  ExitProcess(good == 100 ? 0 : 1);
}
