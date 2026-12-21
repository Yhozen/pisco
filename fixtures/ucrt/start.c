// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit app that calls the C runtime functions Rise of the Tomb Raider's start needed and the base did not answer
// (docs/rise-of-the-tomb-raider.md): descriptors that share a file (_dup2) and a standard stream reopened on a file
// (freopen keeps its descriptor), printf's positional forms (_sprintf_p), _strlwr, a thread by _beginthread,
// swscanf, and set_terminate with the terminate() that calls its handler. It prints one line per check;
// start.txt is what each function is documented to do (Microsoft's C runtime reference), checked by hand: it was not
// run under Wine or Windows (there was neither on the machine it was written on). Its files are made in the current
// folder and removed again. The last check ends the program from the terminate handler.
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <process.h>
#include <windows.h>

typedef void (__cdecl *terminate_handler)(void);
__declspec(dllimport) terminate_handler __cdecl set_terminate(terminate_handler);
__declspec(dllimport) void __cdecl terminate(void);

// the file's bytes as text, at most 63 of them
static const char *contents(const char *name) {
  static char b[64]; FILE *f = fopen(name, "rb"); size_t n = f ? fread(b, 1, 63, f) : 0; if (f) fclose(f);
  b[n] = 0; for (size_t i = 0; i < n; i++) if (b[i] == '\n') b[i] = '|';
  return f ? b : "(no file)";
}

static void descriptors(void) {
  // a stream's descriptor duplicated: both write to the one file, which stays open while either holds it
  FILE *f = fopen("start-dup.txt", "wb"); int fd = _fileno(f);
  int r1 = _dup2(fd, 20);
  int w1 = _write(20, "abc", 3);
  fflush(f); int c1 = fclose(f);
  int w2 = _write(20, "def", 3), c2 = _close(20);
  errno = 0; int w3 = _write(20, "x", 1); int e3 = errno;
  errno = 0; int r2 = _dup2(21, 22); int e2 = errno;
  printf("_dup2 of a stream's descriptor (%s): %d; _write to the copy %d; fclose %d; _write again %d, _close %d; then _write %d (errno %d); _dup2 of a descriptor not open: %d (errno %d); the file: \"%s\"\n",
         fd >= 3 ? "3 or more" : "under 3", r1, w1, c1, w2, c2, w3, e3, r2, e2, contents("start-dup.txt"));
  // stderr reopened on a file: it keeps descriptor 2, so _write(2) goes to the file too
  FILE *e = freopen("start-err.txt", "w", stderr);
  fprintf(stderr, "by fprintf\n"); fflush(stderr);
  int w4 = _write(2, "by _write\n", 10), fd2 = _fileno(stderr);
  fclose(stderr);
  printf("freopen of stderr: %s, its descriptor %d; _write(2) %d; the file: \"%s\"\n", e == stderr ? "stderr" : "another stream", fd2, w4, contents("start-err.txt"));
  remove("start-dup.txt"); remove("start-err.txt");
}

static void positional(void) {
  char b[64]; int n1 = _sprintf_p(b, sizeof b, "%2$s %1$s %3$d", "one", "two", 3);
  char c[64]; int n2 = _sprintf_p(c, sizeof c, "[%1$*2$d] %3$.2f", 42, 6, 1.5);
  printf("_sprintf_p: \"%s\" (%d); \"%s\" (%d)\n", b, n1, c, n2);
}

static void strings(void) {
  char s[] = "MiXeD Case 123";
  printf("_strlwr: \"%s\"\n", _strlwr(s));
  unsigned v = 0, p = 0; int n1 = swscanf(L"HID\\VID_046D&PID_C52B&MI_00", L"HID\\VID_%4X&PID_%4X", &v, &p);
  wchar_t w[16] = {0}; char a[16] = {0}; wchar_t three[4] = {0};
  int n2 = swscanf(L"name: Lara Croft", L"name: %ls %hs", w, a);
  int n3 = swscanf(L"abcdef", L"%3c", three);
  int n4 = swscanf(L"VID_xyz", L"PID_%4X", &v);
  printf("swscanf: %d, VID 0x%04x PID 0x%04x; %d, \"%ls\" (wide) \"%s\" (narrow); %%3c %d, \"%ls\"; a literal that differs: %d\n", n1, v, p, n2, w, a, n3, three, n4);
}

static HANDLE ran;
static void __cdecl thread(void *arg) { if (arg == (void *)ran) SetEvent(ran); _endthread(); }
static void threads(void) {
  ran = CreateEventW(0, TRUE, FALSE, 0);
  uintptr_t h = _beginthread(thread, 0, (void *)ran);
  DWORD w = WaitForSingleObject(ran, 10000);
  printf("_beginthread: %s; the thread ran with its argument: %s\n", h != (uintptr_t)-1 ? "a handle" : "-1", w == WAIT_OBJECT_0 ? "yes" : "no");
}

static void __cdecl handler(void) { printf("terminate(): the handler ran\n"); fflush(stdout); ExitProcess(0); }
static void __cdecl other(void) {}

int main(void) {
  descriptors();
  positional();
  strings();
  threads();
  terminate_handler first = set_terminate(other), second = set_terminate(handler);
  printf("set_terminate: %s before, then the one it was given\n", !first && second == other ? "none" : "another");
  fflush(stdout);
  terminate();
  printf("terminate() returned\n");
  return 1;
}
