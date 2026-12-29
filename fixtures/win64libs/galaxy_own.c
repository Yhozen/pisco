// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that asks GOG Galaxy's SDK 1.139.2 what a game asks it at its start (Metro Exodus's nine functions of
// Galaxy64.dll), for a PC where the Galaxy client is not installed. It is run twice, with the game's own Galaxy64.dll lifted
// with it (GOG's code answers) and with the runtime's library `galaxy` (rt/windows-x64/galaxy64.c), and prints one line a
// question, so that the two can be compared (tests/run.sh galaxyown: only with the owner's DLL).
// The sign-in's answer comes later from GOG's code: ProcessData is called for up to 30 seconds, as a game's loop does.
// As galaxy.c: the SDK's C++ names (galaxy64.def), an interface's methods by their slots, no C runtime of its own.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int sprintf(char *, const char *, ...);
__declspec(dllimport) void GalaxyInit(const void *) __asm__("?Init@api@galaxy@@YAXAEBUInitOptions@12@@Z");
__declspec(dllimport) void GalaxyShutdown(void) __asm__("?Shutdown@api@galaxy@@YAXXZ");
__declspec(dllimport) void GalaxyProcessData(void) __asm__("?ProcessData@api@galaxy@@YAXXZ");
__declspec(dllimport) void *GalaxyGetError(void) __asm__("?GetError@api@galaxy@@YAPEBVIError@12@XZ");
__declspec(dllimport) void *GalaxyUser(void) __asm__("?User@api@galaxy@@YAPEAVIUser@12@XZ");
__declspec(dllimport) void *GalaxyStats(void) __asm__("?Stats@api@galaxy@@YAPEAVIStats@12@XZ");
__declspec(dllimport) void *GalaxyUtils(void) __asm__("?Utils@api@galaxy@@YAPEAVIUtils@12@XZ");
__declspec(dllimport) void *GalaxyApps(void) __asm__("?Apps@api@galaxy@@YAPEAVIApps@12@XZ");
__declspec(dllimport) void *GalaxyListenerRegistrar(void) __asm__("?ListenerRegistrar@api@galaxy@@YAPEAVIListenerRegistrar@12@XZ");

static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &n, 0); }
static char line[1024];
#define P(...) (sprintf(line, __VA_ARGS__), out(line))
#define SLOT(obj, i) ((*(void ***)(obj))[i])
typedef const char *(*Str)(void *); typedef int (*Int)(void *);
typedef struct { void **vt; int successes, failures, reason, lost; } Listener;
static void dtor(Listener *l) { (void)l; }
static void on_success(Listener *l) { l->successes++; }
static void on_failure(Listener *l, int reason) { l->failures++; l->reason = reason; }
static void on_lost(Listener *l) { l->lost++; }
static void *auth_vtable[] = {dtor, on_success, on_failure, on_lost};
static const char *np(const void *p) { return p ? "an object" : "NULL"; }
static const char *err_text(void) {
  static char s[400]; void *e = GalaxyGetError();
  if (e) sprintf(s, "%s, type %d, \"%s\"", ((Str)SLOT(e, 1))(e), ((Int)SLOT(e, 3))(e), ((Str)SLOT(e, 2))(e)); else sprintf(s, "none");
  return s;
}
void start(void) {
  P("before Init: User %s, Apps %s\n", np(GalaxyUser()), np(GalaxyApps()));
  struct { const char *client_id, *client_secret, *config_path, *storage_path; void *allocator, *thread_factory; const char *host; unsigned short port; } options = {
    "12345678901234567", "not a secret", ".", 0, 0, 0, 0, 0};
  DWORD t = GetTickCount();
  GalaxyInit(&options); P("Init: error %s\n", err_text());
  if (GetCommandLineA()[lstrlenA(GetCommandLineA()) - 1] == '+') P("(Init took %lu ms)\n", GetTickCount() - t);
  void *user = GalaxyUser(), *stats = GalaxyStats(), *utils = GalaxyUtils(), *apps = GalaxyApps(), *reg = GalaxyListenerRegistrar();
  P("User %s, Stats %s, Utils %s, Apps %s, ListenerRegistrar %s\n", np(user), np(stats), np(utils), np(apps), np(reg));
  if (!user || !apps || !reg) ExitProcess(1);
  // the languages, the game's (0) and another product's; an add-on that is not there
  typedef const char *(*Lang)(void *, unsigned long long);
  const char *l = ((Lang)SLOT(apps, 2))(apps, 0); P("GetCurrentGameLanguage(0): \"%s\"", l ? l : "NULL"); P(" (%s)\n", err_text());
  int dlc = ((int (*)(void *, unsigned long long))SLOT(apps, 1))(apps, 1) & 0xFF; P("IsDlcInstalled(1): %d", dlc); P(" (%s)\n", err_text());
  Listener global = {auth_vtable}, given = {auth_vtable};
  ((void (*)(void *, int, void *))SLOT(reg, 1))(reg, 7, &global); P("Register(AUTH): %s\n", err_text());
  int in = ((Int)SLOT(user, 1))(user) & 0xFF; P("SignedIn %d (%s)\n", in, err_text());
  t = GetTickCount();
  ((void (*)(void *, int, void *))SLOT(user, 6))(user, 0, &given); P("SignInGalaxy: error %s; answered at once %d\n", err_text(), given.failures + given.successes + global.failures + global.successes);
  while (!given.failures && !given.successes && GetTickCount() - t < 30000) { GalaxyProcessData(); Sleep(10); }
  if (GetCommandLineA()[lstrlenA(GetCommandLineA()) - 1] == '+') P("(the sign-in's answer took %lu ms)\n", GetTickCount() - t);
  P("the sign-in: its listener %d success, %d failure (reason %d); the registered one %d success, %d failure (reason %d)\n", given.successes, given.failures, given.reason, global.successes, global.failures, global.reason);
  in = ((Int)SLOT(user, 1))(user) & 0xFF; P("SignedIn %d (%s)", in, err_text());
  in = ((Int)SLOT(user, 21))(user) & 0xFF; P(", IsLoggedOn %d (%s)\n", in, err_text());
  unsigned long long id = 0x1111111111111111ull; ((unsigned long long *(*)(void *, unsigned long long *))SLOT(user, 2))(user, &id); P("GetGalaxyID: 0x%llx (%s)\n", id, err_text());
  unsigned long long nobody = 0; ((void (*)(void *, unsigned long long *, void *))SLOT(stats, 1))(stats, &nobody, 0); P("RequestUserStatsAndAchievements: %s\n", err_text());
  l = ((Lang)SLOT(apps, 2))(apps, 0); P("GetCurrentGameLanguage(0) after it: \"%s\"\n", l ? l : "NULL");
  int state = ((Int)SLOT(utils, 7))(utils); P("GetOverlayState: %d (%s)\n", state, err_text());
  ((void (*)(void *, int, void *))SLOT(reg, 2))(reg, 7, &global);
  t = GetTickCount(); GalaxyShutdown();
  if (GetCommandLineA()[lstrlenA(GetCommandLineA()) - 1] == '+') P("(Shutdown took %lu ms)\n", GetTickCount() - t);
  P("after Shutdown: User %s\n", np(GalaxyUser()));
  ExitProcess(0);
}
