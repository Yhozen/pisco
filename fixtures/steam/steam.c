// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit program that asks Steam at its start, as Shadow Warrior Classic Redux does (Steamworks SDK 1.62): the runtime's
// library `steam` answers (rt/windows-x86/steam.c). It prints one line per check. Its image names Steam's app 1, which
// is no game and nobody has: Steam refuses it, and without Steam nobody can be asked (refused.txt). accepted.txt is what
// it prints after a yes, which tests/steam.sh gives it with a stand-in for pisco-steam in a copy of the hosts. Both
// were checked by hand against the headers. With the argument `unanswered` it calls a method nothing answers, and with
// `other` it asks for an interface of another version: each must stop the run with its name.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int sprintf(char *, const char *, ...);
char *strstr(const char *, const char *);
__declspec(dllimport) int SteamInternal_SteamAPI_Init(const char *versions, char *err);
__declspec(dllimport) void SteamAPI_Shutdown(void);
__declspec(dllimport) int SteamAPI_GetHSteamUser(void);
__declspec(dllimport) void *SteamInternal_ContextInit(void *);
__declspec(dllimport) void *SteamInternal_FindOrCreateUserInterface(int user, const char *version);
__declspec(dllimport) void SteamAPI_RegisterCallResult(void *, unsigned long long);
__declspec(dllimport) void SteamAPI_UnregisterCallResult(void *, unsigned long long);
__declspec(dllimport) void SteamAPI_RunCallbacks(void);

static char line[1200], err[1024];
#define P(...) do { DWORD n_; sprintf(line, __VA_ARGS__); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, lstrlenA(line), &n_, 0); } while (0)
// a method by its place in the interface's table; `this` in ECX
#define M(o, slot, ret, ...) ((ret(__thiscall *)(void *, ##__VA_ARGS__))(*(void ***)(o))[slot])

// what the headers' SteamUser() does: a function, a counter, the interface's pointer
static int asked;
static void user_init(void **p) { asked++; *p = SteamInternal_FindOrCreateUserInterface(SteamAPI_GetHSteamUser(), "SteamUser023"); }
static void *user_ctx[3] = {(void *)user_init, 0, 0};
static void *SteamUser(void) { return *(void **)SteamInternal_ContextInit(user_ctx); }
// (and its SteamUtils(), whose interface is no user's: 0 in place of SteamAPI_GetHSteamUser())
static void utils_init(void **p) { *p = SteamInternal_FindOrCreateUserInterface(0, "SteamUtils010"); }
static void *utils_ctx[3] = {(void *)utils_init, 0, 0};
static void *SteamUtils(void) { return *(void **)SteamInternal_ContextInit(utils_ctx); }
static void *get(const char *v) { return SteamInternal_FindOrCreateUserInterface(SteamAPI_GetHSteamUser(), v); }

void __cdecl start(void) {
  const char *args = GetCommandLineA();
  // a file beside the program names no app here: it is Steam's own way for a developer, and would be a way round
  P("steam_appid.txt beside the program: %s\n", GetFileAttributesA("steam_appid.txt") == INVALID_FILE_ATTRIBUTES ? "none" : "there");
  P("before: user %d, SteamUser() %s\n", SteamAPI_GetHSteamUser(), SteamUser() ? "an object" : "NULL");
  int r = SteamInternal_SteamAPI_Init(0, err);
  P("SteamAPI_Init: %d \"%s\"\n", r, err);
  if (r) { P("a second time: %d; user %d, SteamUser() %s\n", SteamInternal_SteamAPI_Init(0, 0), SteamAPI_GetHSteamUser(), SteamUser() ? "an object" : "NULL"); ExitProcess(1); }
  void *u = SteamUser(), *f = get("SteamFriends017"), *s = get("STEAMUSERSTATS_INTERFACE_VERSION013"), *c = get("STEAMREMOTESTORAGE_INTERFACE_VERSION016"), *g = get("STEAMUGC_INTERFACE_VERSION020"), *t = SteamUtils();
  P("user %d; the six interfaces: %d; SteamUser() again the same: %d, looked up %d time(s)\n", SteamAPI_GetHSteamUser(), u && f && s && c && g && t, SteamUser() == u, asked);
  P("SteamUtils() for the user: the same object: %d, for another user: %s; SteamUser() for no user: %s, for another: %s\n", get("SteamUtils010") == t, SteamInternal_FindOrCreateUserInterface(2, "SteamUtils010") ? "an object" : "NULL",
    SteamInternal_FindOrCreateUserInterface(0, "SteamUser023") ? "an object" : "NULL", SteamInternal_FindOrCreateUserInterface(2, "SteamUser023") ? "an object" : "NULL");
  if (strstr(args, "unanswered")) M(g, 40, int)(g);
  if (strstr(args, "other")) get("SteamUser022");
  unsigned long long id = 5; int n = 7; char b[4] = "abc";
  void *back = M(u, 2, void *, void *)(u, &id);
  P("signed in to Steam's servers: %d; the user's id: %llu, returned in place: %d\n", M(u, 1, char)(u) & 1, id, back == &id);
  P("achievement: %d; its progress: %d; stat set: %d, read: %d (%d); stored: %d\n", M(s, 6, char, const char *)(s, "A") & 1, M(s, 12, char, const char *, int, int)(s, "A", 1, 2) & 1,
    M(s, 3, char, const char *, int)(s, "S", 1) & 1, M(s, 1, char, const char *, int *)(s, "S", &n) & 1, n, M(s, 9, char)(s) & 1);
  P("cloud for the account: %d, for the app: %d; written: %d, there: %d, its size: %d, read: %d (%s), removed: %d\n", M(c, 21, char)(c) & 1, M(c, 22, char)(c) & 1, M(c, 0, char, const char *, const void *, int)(c, "f", "x", 1) & 1,
    M(c, 13, char, const char *)(c, "f") & 1, M(c, 15, int, const char *)(c, "f"), M(c, 1, int, const char *, void *, int)(c, "f", b, 3), b, M(c, 6, char, const char *)(c, "f") & 1);
  M(f, 30, void, const char *, int)(f, "https://example.com/", 0); M(t, 10, void, int)(t, 1);
  SteamAPI_RegisterCallResult(&n, 1); SteamAPI_RunCallbacks(); SteamAPI_UnregisterCallResult(&n, 1);
  P("the overlay and the callbacks: nothing\n");
  P("started again while started: %d\n", SteamInternal_SteamAPI_Init(0, 0));
  SteamAPI_Shutdown();
  P("after: user %d, SteamUser() %s\n", SteamAPI_GetHSteamUser(), SteamUser() ? "an object" : "NULL");
  ExitProcess(0);
}
