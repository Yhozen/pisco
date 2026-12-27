// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that asks Steam at its start, as World of Goo does (Steamworks SDK 1.62): the runtime's library `steam`
// answers (rt/windows-x64/steam.c). It prints one line per check. Its image names Steam's app 1, which is no game and nobody
// has: Steam refuses it, and without Steam nobody can be asked (refused.txt). accepted.txt is what it prints after a
// yes, which tests/steam64.sh gives it with a stand-in for pisco-steam in a copy of the hosts. Both were checked by hand
// against the headers. With the argument `flat` it calls a function nothing answers, whose 0 would say that Steam
// started; with `unanswered` and `licence` a method nothing answers (0 would say that the app 480 is owned), and with
// `other` it asks for an interface of another version: each must stop the run with its name.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int sprintf(char *, const char *, ...);
char *strstr(const char *, const char *);
__declspec(dllimport) int SteamInternal_SteamAPI_Init(const char *versions, char *err);
__declspec(dllimport) int SteamAPI_InitFlat(char *err);
__declspec(dllimport) char SteamAPI_RestartAppIfNecessary(unsigned app);
__declspec(dllimport) void SteamAPI_Shutdown(void);
__declspec(dllimport) int SteamAPI_GetHSteamUser(void);
__declspec(dllimport) void *SteamInternal_ContextInit(void *);
__declspec(dllimport) void *SteamInternal_FindOrCreateUserInterface(int user, const char *version);
__declspec(dllimport) void SteamAPI_RegisterCallback(void *, int);
__declspec(dllimport) void SteamAPI_UnregisterCallback(void *);
__declspec(dllimport) void SteamAPI_RunCallbacks(void);

static char line[1200], err[1024];
#define P(...) do { DWORD n_; sprintf(line, __VA_ARGS__); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, lstrlenA(line), &n_, 0); } while (0)
// a method by its place in the interface's table
#define M(o, slot, ret, ...) ((ret(*)(void *, ##__VA_ARGS__))(*(void ***)(o))[slot])

// what the headers' SteamUtils() does: a function, a counter, the interface's pointer. It is no user's: user 0
static int asked;
static void utils_init(void **p) { asked++; *p = SteamInternal_FindOrCreateUserInterface(0, "SteamUtils010"); }
static void *utils_ctx[3] = {(void *)utils_init, 0, 0};
static void *SteamUtils(void) { return *(void **)SteamInternal_ContextInit(utils_ctx); }
static void *get(const char *v) { return SteamInternal_FindOrCreateUserInterface(SteamAPI_GetHSteamUser(), v); }
// CCallbackBase: its methods, the flags, the callback's number
static int ran;
static void run(void) { ran++; }
static void *callback_vt[3] = {(void *)run, (void *)run, (void *)run};
static struct { void **vt; unsigned char flags; int number; } callback = {callback_vt, 0, 0};

void start(void) {
  const char *args = GetCommandLineA();
  if (strstr(args, "flat")) { P("SteamAPI_InitFlat: %d\n", SteamAPI_InitFlat(err)); ExitProcess(0); }
  P("steam_appid.txt beside the program: %s\n", GetFileAttributesA("steam_appid.txt") == INVALID_FILE_ATTRIBUTES ? "none" : "there");
  P("to be started again by Steam: %d\n", SteamAPI_RestartAppIfNecessary(480) & 1);
  P("before: user %d, SteamUtils() %s\n", SteamAPI_GetHSteamUser(), SteamUtils() ? "an object" : "NULL");
  int r = SteamInternal_SteamAPI_Init("SteamUtils010\0SteamUser023\0", err);
  P("SteamAPI_Init: %d \"%s\"\n", r, err);
  if (r) { P("a second time: %d; user %d, SteamUtils() %s\n", SteamInternal_SteamAPI_Init(0, 0), SteamAPI_GetHSteamUser(), SteamUtils() ? "an object" : "NULL"); ExitProcess(1); }
  void *t = SteamUtils(), *u = get("SteamUser023"), *s = get("STEAMUSERSTATS_INTERFACE_VERSION013"), *a = get("STEAMAPPS_INTERFACE_VERSION008");
  P("user %d; the four interfaces: %d; SteamUtils() again the same: %d, looked up %d time(s); a user's with user 0: %s\n", SteamAPI_GetHSteamUser(), t && u && s && a, SteamUtils() == t, asked,
    SteamInternal_FindOrCreateUserInterface(0, "SteamUser023") ? "an object" : "NULL");
  if (strstr(args, "unanswered")) M(a, 6, char, unsigned)(a, 1);
  if (strstr(args, "licence")) M(u, 18, int, unsigned long long, unsigned)(u, 0, 480);
  if (strstr(args, "other")) get("SteamUser022");
  unsigned long long id = 5; int n = 7; float x = 7; char got = 3;
  void *back = M(u, 2, void *, void *)(u, &id);
  P("signed in to Steam's servers: %d; the user's id: %llu, returned in place: %d\n", M(u, 1, char)(u) & 1, id, back == &id);
  M(t, 10, void, int)(t, 1);
  P("the app: %u; on a Steam Deck: %d; its keyboard shown: %d, taken away: %d; the language: %s\n", M(t, 9, unsigned)(t), M(t, 34, char)(t) & 1, M(t, 35, char, int, int, int, int, int)(t, 0, 1, 2, 3, 4) & 1, M(t, 37, char)(t) & 1,
    M(a, 4, const char *)(a));
  P("statistics asked for: %llu; read: %d (%d) and %d (%d); set: %d and %d\n", M(s, 15, unsigned long long, unsigned long long)(s, id), M(s, 1, char, const char *, int *)(s, "S", &n) & 1, n,
    M(s, 0, char, const char *, float *)(s, "F", &x) & 1, (int)x, M(s, 3, char, const char *, int)(s, "S", 1) & 1, M(s, 2, char, const char *, float)(s, "F", 1.0f) & 1);
  P("achievement: %d (%d), given: %d, its name \"%s\"; stored: %d\n", M(s, 5, char, const char *, char *)(s, "A", &got) & 1, got, M(s, 6, char, const char *)(s, "A") & 1, M(s, 11, const char *, const char *, const char *)(s, "A", "name"),
    M(s, 9, char)(s) & 1);
  SteamAPI_RegisterCallback(&callback, 1101); int flags = callback.flags, number = callback.number;
  SteamAPI_RunCallbacks(); SteamAPI_UnregisterCallback(&callback);
  P("a callback: flags %d, number %d; ran %d time(s); flags %d after\n", flags, number, ran, callback.flags);
  P("started again while started: %d\n", SteamInternal_SteamAPI_Init(0, 0));
  SteamAPI_Shutdown();
  P("after: user %d, SteamUtils() %s\n", SteamAPI_GetHSteamUser(), SteamUtils() ? "an object" : "NULL");
  P("started again after the end: %d; user %d\n", SteamInternal_SteamAPI_Init(0, 0), SteamAPI_GetHSteamUser());
  ExitProcess(0);
}
