// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that asks GeForce Experience's SDK (GfeSDK.dll, its C API) for a connection on a PC without that
// program: the runtime's library `geforce` answers (rt/windows-x64/geforce.c). It prints one line; geforce.txt is a
// failure (an NVGSDK_RetCode below 0) and no handle. With the argument `unanswered` it calls NVGSDK_Release, which nothing
// answers here, and the run must stop with its name (tests/run.sh win64libs). No C runtime of its own (build.sh).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int sprintf(char *, const char *, ...);
__declspec(dllimport) int NVGSDK_Create(void **handle, const void *input, void *response);
__declspec(dllimport) int NVGSDK_Release(void *handle);

static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &n, 0); }
static char line[256];
#define P(...) (sprintf(line, __VA_ARGS__), out(line))
static int unanswered(void) { const char *cl = GetCommandLineA(); int n = lstrlenA(cl); return n >= 10 && !lstrcmpA(cl + n - 10, "unanswered"); }

void start(void) {
  void *handle = line; int r = NVGSDK_Create(&handle, 0, 0);
  P("NVGSDK_Create: %s, a handle %s\n", r < 0 ? "a failure" : "no failure", handle ? "yes" : "no");
  if (unanswered()) { NVGSDK_Release(handle); P("NVGSDK_Release returned\n"); ExitProcess(1); }
  ExitProcess(0);
}
