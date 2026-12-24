// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that calls Tobii's Stream Engine (stream_engine.dll, its C API) as Rise of the Tomb Raider's exe
// does at its start (docs/rise-of-the-tomb-raider.md), on a PC with no eye tracker: the runtime's library `tobii`
// answers (rt/windows-x64/tobii.c). The game starts the library with no allocator and no log of its own, asks for the
// trackers connected with a receiver that sets a flag, and makes a device's context only when the flag was set.
// It prints one line per check; tobii.txt is what Stream Engine documents for each call on a PC with no tracker
// (TOBII_ERROR_NO_ERROR is 0; the receiver is called once for each tracker connected), checked by hand. With the
// argument `unanswered` it calls tobii_context_create, which nothing answers here, and the run must stop with its
// name (tests/run.sh win64libs). No C runtime of its own (build.sh): msvcrt.dll's sprintf.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int sprintf(char *, const char *, ...);
typedef void (*url_receiver)(const char *url, void *user_data);
__declspec(dllimport) int tobii_initialize(const void *custom_alloc, const void *custom_log);
__declspec(dllimport) int tobii_terminate(void);
__declspec(dllimport) int tobii_enumerate_local_device_urls(url_receiver receiver, void *user_data);
__declspec(dllimport) void *GetApi(const char *title, ...);   // tobii_gameintegration_x64.dll, a layer over it
__declspec(dllimport) int tobii_context_create(void **context, const char *url);

static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &n, 0); }
static char line[256];
#define P(...) (sprintf(line, __VA_ARGS__), out(line))

static int urls;
static void receiver(const char *url, void *user_data) { (void)url; urls++; *(char *)user_data = 1; }

void start(void) {
  P("tobii_initialize(NULL, NULL): %d\n", tobii_initialize(0, 0));
  char found = 0; int r = tobii_enumerate_local_device_urls(receiver, &found);
  P("tobii_enumerate_local_device_urls: %d, %d trackers, the flag %d\n", r, urls, found);
  const char *cl = GetCommandLineA(); int n = lstrlenA(cl);
  if (n >= 10 && !lstrcmpA(cl + n - 10, "unanswered")) { void *context = 0; tobii_context_create(&context, 0); P("tobii_context_create returned\n"); ExitProcess(1); }
  P("tobii_terminate: %d\n", tobii_terminate());
  P("GetApi of the Game Integration API: %s\n", GetApi("tobii") ? "an object" : "NULL");
  // a library this program's recipe does not name is a DLL that is not there
  SetLastError(0); HMODULE m = LoadLibraryA("libxess.dll"); P("LoadLibraryA of libxess.dll: %s (error %lu)\n", m ? "loaded" : "not there", GetLastError());
  ExitProcess(0);
}
