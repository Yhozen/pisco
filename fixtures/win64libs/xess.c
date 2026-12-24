// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that asks Intel's XeSS (libxess.dll, the C API of Intel's SDK) for a context, on a device XeSS does not
// support: the runtime's library `xess` answers (rt/windows-x64/xess.c). It asks through its imports and through
// LoadLibrary, as games do either. It prints one line per check; xess.txt is what xess.h and xess_d3d12.h document
// (0 success, -1 the device is not supported, -4 an invalid argument, -8 an invalid context), checked by hand. With the
// argument `unanswered` it calls xessD3D12Init, which nothing answers here, and the run must stop with its name
// (tests/run.sh win64libs). No C runtime of its own (build.sh): msvcrt.dll's sprintf.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int sprintf(char *, const char *, ...);
typedef struct { WORD major, minor, patch, reserved; } version;
__declspec(dllimport) int xessGetVersion(version *);
__declspec(dllimport) int xessD3D12CreateContext(void *device, void **context);
__declspec(dllimport) int xessDestroyContext(void *context);
__declspec(dllimport) int xessD3D12Init(void *context, const void *params);

static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &n, 0); }
static char line[256];
#define P(...) (sprintf(line, __VA_ARGS__), out(line))
static int unanswered(void) { const char *cl = GetCommandLineA(); int n = lstrlenA(cl); return n >= 10 && !lstrcmpA(cl + n - 10, "unanswered"); }

void start(void) {
  version v = {9, 9, 9, 9}; int r = xessGetVersion(&v), none = xessGetVersion(0);
  P("xessGetVersion: %d, %u.%u.%u, reserved %u; to nowhere: %d\n", r, v.major, v.minor, v.patch, v.reserved, none);
  void *context = &v; r = xessD3D12CreateContext(0, &context);
  P("xessD3D12CreateContext: %d, a context %s\n", r, context ? "yes" : "no");
  P("xessDestroyContext of none: %d\n", xessDestroyContext(context));
  if (unanswered()) { xessD3D12Init(context, 0); P("xessD3D12Init returned\n"); ExitProcess(1); }
  HMODULE m = LoadLibraryA("libxess.dll"); int (*create)(void *, void **) = (int (*)(void *, void **))GetProcAddress(m, "xessD3D12CreateContext"); context = &v;
  r = create ? create(0, &context) : 1;
  P("LoadLibraryA of libxess.dll: %s; its xessD3D12CreateContext: %d, a context %s\n", m ? "loaded" : "not there", r, context ? "yes" : "no");
  SetLastError(0); m = LoadLibraryA("libxess_fg.dll"); P("LoadLibraryA of libxess_fg.dll: %s (error %lu)\n", m ? "loaded" : "not there", GetLastError());
  ExitProcess(0);
}
