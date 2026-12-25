// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that loads its Galaxy64.dll by a path, as a wrapper over several stores does (a delay import after
// LoadLibrary), and calls it with the interfaces of the SDK it was built with: 1.150's. The library `galaxy`
// (rt/windows-x64/galaxy64.c) learns the version from the file the path names. The three files here are our own and hold a
// version resource and nothing else (build.sh): sdk/1.150/Galaxy64.dll, sdk/1.151/..., sdk/1.152.10/...
// `galaxy_sdk.exe 1.150` (galaxy_sdk.txt is what GOG's pages of the API document for the calls when nobody is signed
// in); `1.152.10`: the slots that differ, as that version has them; `1.151`: a version whose interfaces the library
// does not know, which must stop the run (tests/run.sh win64libs). `beside`: by its name alone, so the file is the one beside
// the exe, of 1.150. 1.152.10's path is relative to a current folder that is another one again at Init.
// An interface's methods take `this` in RCX and the arguments after it. No C runtime of its own (build.sh).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);
static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &n, 0); }
static char line[512];
#define P(...) (sprintf(line, __VA_ARGS__), out(line))
#define SLOT(obj, i) ((*(void ***)(obj))[i])
typedef void *(*Get)(void);
typedef unsigned long long (*Any)(void *, void *, void *, void *, void *, void *, void *, void *);
typedef int (*Int)(void *); typedef const char *(*Lang)(void *, unsigned long long);
enum { LISTENER_AUTH = 7 };
typedef struct { void **vt; int successes, failures, reason, lost; } Listener;
static void dtor(Listener *l) { (void)l; }
static void on_success(Listener *l) { l->successes++; }
static void on_failure(Listener *l, int reason) { l->failures++; l->reason = reason; }
static void on_lost(Listener *l) { l->lost++; }
static void *vtable[] = {dtor, on_success, on_failure, on_lost};
static HMODULE dll; static Get get_error;
static Get accessor(const char *name) { Get f = (Get)GetProcAddress(dll, name); if (!f) P("no %s\n", name); return f; }
static int error_type(void) { void *e = get_error(); return e ? ((Int)SLOT(e, 3))(e) : -1; }   // 0: unauthorized; -1: no error
static int refused(void *obj, int first, int last) {
  int n = 0;
  for (int i = first; i <= last; i++) { unsigned long long place[7][2] = {{0}}; ((Any)SLOT(obj, i))(obj, place[0], place[1], place[2], place[3], place[4], place[5], place[6]); n += error_type() == 0; }
  return n;
}
void start(void) {
  const char *v = GetCommandLineA(), *s = v; for (; *s; s++) if (*s == ' ') v = s + 1;
  char path[200]; int now = !lstrcmpA(v, "1.152.10");
  dll = LoadLibraryA("sdk\\Galaxy64_x.dll"); P("another DLL's name: %s (error %lu)\n", dll ? "loaded" : "not there", GetLastError());
  int beside = !lstrcmpA(v, "beside");
  if (!beside) LoadLibraryA("C:\\title\\sdk\\none\\Galaxy64.dll");   // no such file: it says nothing about the version
  if (now) { SetCurrentDirectoryA("C:\\title\\sdk\\1.152.10"); dll = LoadLibraryA(".\\Galaxy64"); SetCurrentDirectoryA("C:\\title"); }
  else { sprintf(path, "C:\\title/sdk\\%s\\galaxy64.dll", v); dll = LoadLibraryA(beside ? "Galaxy64.dll" : path); }
  P("by its %s: %s; by its name the same: %d\n", beside ? "name" : "path", dll ? "loaded" : "not there", LoadLibraryA("Galaxy64.dll") == dll);
  if (!dll) ExitProcess(1);
  void (*init)(const void *) = (void (*)(const void *))accessor("?Init@api@galaxy@@YAXAEBUInitOptions@12@@Z");
  void (*process)(void) = (void (*)(void))accessor("?ProcessData@api@galaxy@@YAXXZ"), (*down)(void) = (void (*)(void))accessor("?Shutdown@api@galaxy@@YAXXZ");
  Get users = accessor("?User@api@galaxy@@YAPEAVIUser@12@XZ"); get_error = accessor("?GetError@api@galaxy@@YAPEBVIError@12@XZ");
  const void *options[8] = {"12345678901234567", "not a secret", "."};
  init(options);
  void *user = users(), *friends = accessor("?Friends@api@galaxy@@YAPEAVIFriends@12@XZ")(), *stats = accessor("?Stats@api@galaxy@@YAPEAVIStats@12@XZ")(),
       *apps = accessor("?Apps@api@galaxy@@YAPEAVIApps@12@XZ")(), *reg = accessor("?ListenerRegistrar@api@galaxy@@YAPEAVIListenerRegistrar@12@XZ")();
  // the sign-in: 1.150 has no time limit, so the listener is one argument earlier, and what follows it is whatever is there
  Listener global = {vtable}, given = {vtable};
  ((void (*)(void *, int, void *))SLOT(reg, 1))(reg, LISTENER_AUTH, &global);
  if (now) ((void (*)(void *, int, unsigned, void *))SLOT(user, 7))(user, 0, 15, &given); else ((void (*)(void *, int, void *, void *))SLOT(user, 7))(user, 0, &given, (void *)8);
  process();
  P("SignInGalaxy: its listener %d failure (reason %d), the registered one %d (reason %d), %d success\n", given.failures, given.reason, global.failures, global.reason, given.successes + global.successes);
  if (!now) { ((void (*)(void *, int, void *, void *))SLOT(user, 7))(user, 0, 0, (void *)8); process(); P("with no listener of its own: %d and %d failures\n", given.failures, global.failures); }
  int logged = now ? 25 : 24, language = now ? 3 : 2, last = now ? 37 : 34;
  int on = ((Int)SLOT(user, logged))(user) & 0xFF, error = error_type();
  P("IUser: IsLoggedOn, slot %d: %d (error %d); the tickets after it refused: %d of 2\n", logged, on, error, refused(user, logged + 1, logged + 2));
  P("IApps: GetCurrentGameLanguage, slot %d: \"%s\"\n", language, ((Lang)SLOT(apps, language))(apps, 0));
  P("IStats: %d of %d refused\n", refused(stats, 1, last), last);
  unsigned char unlocked = 1; unsigned when = 77; unsigned long long nobody = 0; char text[8] = "before";
  ((void (*)(void *, const char *, unsigned char *, unsigned *, void *))SLOT(stats, last - 27))(stats, "ACH_01", &unlocked, &when, &nobody);
  ((void (*)(void *, const char *, char *, unsigned))SLOT(stats, last - 21))(stats, "ACH_01", text, 8);
  P("GetAchievement, slot %d: unlocked %d at %u; GetAchievementDisplayNameCopy, slot %d: \"%s\"\n", last - 27, unlocked, when, last - 21, text);
  P("IFriends: RequestFriendList refused: %d\n", refused(friends, 16, 16));
  down(); P("after Shutdown: User %s\n", users() ? "an object" : "NULL");
  ExitProcess(0);
}
