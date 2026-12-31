// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit program that asks Steam at its start, as Shadow Warrior Classic Redux does (Steamworks SDK 1.62): the runtime's
// library `steam` answers (rt/windows-x86/steam.c). It prints one line per check. Its image names Steam's app 1, which
// is no game and nobody has: Steam refuses it, and without Steam nobody can be asked (refused.txt). accepted.txt is what
// it prints after a yes, which tests/steam.sh gives it with a stand-in for pisco-steam in a copy of the hosts. Both
// were checked by hand against the headers. With the argument `unanswered` it calls a method nothing answers, and with
// `other` it asks for an interface of another version: each must stop the run with its name.
// With `2014` it asks as Duke Nukem 3D: Megaton Edition does, by the functions of an SDK of that year: refused-2014.txt and
// accepted-2014.txt, and with `2014 unanswered` a method nothing answers there. With `2015`, as Volgarr the Viking does (an SDK
// of 2015): refused-2015.txt and accepted-2015.txt. Which versions those functions give, the steam_api.dll beside the exe
// says: the program puts one of the lists sdk-2014.txt and sdk-2015.txt there. With `2014 nofile` it puts none,
// and with `2014 two` a file that names two versions of one interface: each must stop the run too.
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
// the SDK of 2014
__declspec(dllimport) char SteamAPI_Init(void);
__declspec(dllimport) void SteamAPI_RegisterCallback(void *, int);
__declspec(dllimport) void SteamAPI_UnregisterCallback(void *);
__declspec(dllimport) void *SteamUser(void), *SteamFriends(void), *SteamUserStats(void), *SteamRemoteStorage(void), *SteamUGC(void), *SteamUtils(void), *SteamNetworking(void), *SteamMatchmaking(void);
__declspec(dllimport) void *SteamScreenshots(void);
__declspec(dllimport) char SteamAPI_RestartAppIfNecessary(unsigned);
__declspec(dllimport) void SteamAPI_SetMiniDumpComment(const char *);
__declspec(dllimport) void SteamAPI_WriteMiniDump(unsigned, void *, unsigned);

static char line[1200], err[1024];
#define P(...) do { DWORD n_; sprintf(line, __VA_ARGS__); WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, lstrlenA(line), &n_, 0); } while (0)
// a method by its place in the interface's table; `this` in ECX
#define M(o, slot, ret, ...) ((ret(__thiscall *)(void *, ##__VA_ARGS__))(*(void ***)(o))[slot])
// the same for one that returns 64 bits: EDX holds something else before it, so that a result of 32 bits shows
void *method;
extern char dirty[];
__asm__(".globl _dirty\n_dirty:\n movl $0x7777, %edx\n jmp *_method\n");
#define M64(o, slot, ...) (method = (*(void ***)(o))[slot], (unsigned long long(__thiscall *)(void *, ##__VA_ARGS__))dirty)

// what the headers' SteamUser() does: a function, a counter, the interface's pointer
static int asked;
static void user_init(void **p) { asked++; *p = SteamInternal_FindOrCreateUserInterface(SteamAPI_GetHSteamUser(), "SteamUser023"); }
static void *user_ctx[3] = {(void *)user_init, 0, 0};
static void *user023(void) { return *(void **)SteamInternal_ContextInit(user_ctx); }
// (and the header's SteamUtils(), whose interface is no user's: 0 in place of SteamAPI_GetHSteamUser())
static void utils_init(void **p) { *p = SteamInternal_FindOrCreateUserInterface(0, "SteamUtils010"); }
static void *utils_ctx[3] = {(void *)utils_init, 0, 0};
static void *utils010(void) { return *(void **)SteamInternal_ContextInit(utils_ctx); }
static void *get(const char *v) { return SteamInternal_FindOrCreateUserInterface(SteamAPI_GetHSteamUser(), v); }

static void sdk2014(const char *args) {
  struct { void **table; unsigned char flags; int number; } back = {0, 0, 0};
  if (strstr(args, "two")) {
    HANDLE h = CreateFileA("steam_api.dll", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); DWORD n;
    WriteFile(h, "SteamUser017 SteamUser018\n", 26, &n, 0); CloseHandle(h);
  } else if (!strstr(args, "nofile")) CopyFileA("sdk-2014.txt", "steam_api.dll", FALSE);
  SteamAPI_RegisterCallback(&back, 1021);
  P("before: a callback registered: %d, number %d; SteamUser() %s\n", back.flags, back.number, SteamUser() ? "an object" : "NULL");
  int r = SteamAPI_Init() & 0xFF;
  P("SteamAPI_Init: %d\n", r);
  void *u = SteamUser(), *f = SteamFriends(), *s = SteamUserStats(), *c = SteamRemoteStorage(), *g = SteamUGC(), *t = SteamUtils(), *n = SteamNetworking(), *m = SteamMatchmaking();
  P("the eight interfaces: %d\n", !!u + !!f + !!s + !!c + !!g + !!t + !!n + !!m);
  if (!r) { SteamAPI_UnregisterCallback(&back); P("the callback: %d\n", back.flags); ExitProcess(1); }
  if (strstr(args, "unanswered")) M(g, 4, char, unsigned long long)(g, 1);
  unsigned long long id = 5, call; int v = 7; unsigned size = 9; char b[4] = "abc";
  void *to = M(u, 2, void *, void *)(u, &id);
  P("signed in to Steam's servers: %d; the user's id: %llu, returned in place: %d\n", M(u, 1, char)(u) & 1, id, to == &id);
  P("achievement: %d; its progress: %d; stat set: %d, read: %d (%d); stored: %d\n", M(s, 7, char, const char *)(s, "A") & 1, M(s, 13, char, const char *, int, int)(s, "A", 1, 2) & 1,
    M(s, 4, char, const char *, int)(s, "S", 1) & 1, M(s, 2, char, const char *, int *)(s, "S", &v) & 1, v, M(s, 10, char)(s) & 1);
  P("cloud for the account: %d, for the app: %d; written: %d, there: %d, its size: %d, read: %d (%s), removed: %d\n", M(c, 18, char)(c) & 1, M(c, 19, char)(c) & 1, M(c, 0, char, const char *, const void *, int)(c, "f", "x", 1) & 1,
    M(c, 10, char, const char *)(c, "f") & 1, M(c, 12, int, const char *)(c, "f"), M(c, 1, int, const char *, void *, int)(c, "f", b, 3), b, M(c, 3, char, const char *)(c, "f") & 1);
  int sent = M(n, 0, char, unsigned long long, const void *, unsigned, int, int)(n, 1, "x", 1, 0, 0) & 1, there = M(n, 1, char, unsigned *, int)(n, &size, 0) & 1;
  P("a packet sent: %d, one there: %d (%u bytes), read: %d, ended: %d\n", sent, there, size, M(n, 2, char, void *, unsigned, unsigned *, void *, int)(n, b, 3, &size, &id, 0) & 1, M(n, 4, char, unsigned long long)(n, 1) & 1);
  call = M64(m, 4)(m); P("the lobbies asked for: call %llu", call);
  call = M64(m, 13, int, int)(m, 2, 8); P(", one made: call %llu\n", call);
  P("the player's name: \"%s\", a friend's: \"%s\"\n", M(f, 0, const char *)(f), M(f, 7, const char *, unsigned long long)(f, 1));
  M(f, 22, void, const char *)(f, "Friends"); M(f, 24, void, const char *)(f, "https://example.com/"); M(t, 10, void, int)(t, 1);
  SteamAPI_RunCallbacks(); SteamAPI_UnregisterCallback(&back);
  P("the overlay and the callbacks: nothing; the callback: %d\n", back.flags);
  SteamAPI_Shutdown();
  P("after: SteamUser() %s\n", SteamUser() ? "an object" : "NULL");
  ExitProcess(0);
}

static void sdk2015(void) {
  static char b2[4] = "abc";
  struct { void **table; unsigned char flags; int number; } back = {0, 0, 0};
  CopyFileA("sdk-2015.txt", "steam_api.dll", FALSE);
  SteamAPI_RegisterCallback(&back, 331);
  int again = SteamAPI_RestartAppIfNecessary(480) & 0xFF, r;   // (480: an app everyone has, and not the image's)
  P("to be started again by Steam: %d; SteamUser() %s\n", again, SteamUser() ? "an object" : "NULL");
  r = SteamAPI_Init() & 0xFF;
  P("SteamAPI_Init: %d\n", r);
  void *u = SteamUser(), *f = SteamFriends(), *s = SteamUserStats(), *p = SteamScreenshots();
  P("the four interfaces: %d\n", !!u + !!f + !!s + !!p);
  if (!r) ExitProcess(1);
  unsigned long long id = 5, call[6]; char got = 7; int entry[8] = {0};
  void *to = M(u, 2, void *, void *)(u, &id);
  P("the user's id: %llu, returned in place: %d; the name: \"%s\"\n", id, to == &id, M(f, 7, const char *, unsigned long long)(f, id));
  int read = M(s, 6, char, const char *, char *)(s, "A", &got) & 1, set = M(s, 7, char, const char *)(s, "A") & 1;
  P("achievement read: %d (%d), set: %d; stored: %d\n", read, got, set, M(s, 10, char)(s) & 1);
  call[0] = M64(s, 22, const char *, int, int)(s, "L", 2, 1);
  call[1] = M64(s, 23, const char *)(s, "L");
  call[2] = M64(s, 28, unsigned long long, int, int, int)(s, 1, 0, 1, 10);
  call[3] = M64(s, 29, unsigned long long, void *, int)(s, 1, &id, 1);
  call[4] = M64(s, 31, unsigned long long, int, int, const int *, int)(s, 1, 1, 100, 0, 0);
  call[5] = M64(s, 16, unsigned long long)(s, 1);
  P("leaderboards: calls %llu %llu %llu %llu %llu; entries: %d, one read: %d\n", call[0], call[1], call[2], call[3], call[4],
    M(s, 25, int, unsigned long long)(s, 1), M(s, 30, char, unsigned long long, int, void *, int *, int)(s, 1, 0, entry, 0, 0) & 1);
  P("a player's statistics asked for: call %llu\n", call[5]);
  P("a screenshot written: %d\n", M(p, 0, int, void *, unsigned, int, int)(p, b2, 3, 1, 1));
  M(p, 3, void, int)(p, 1); M(f, 29, void, const char *, unsigned long long)(f, "steamid", 1);
  SteamAPI_SetMiniDumpComment("text"); SteamAPI_WriteMiniDump(0, 0, 1);
  SteamAPI_RunCallbacks(); SteamAPI_UnregisterCallback(&back);
  P("the overlay, the screenshots' key and a crash's report: nothing; the callback: %d\n", back.flags);
  SteamAPI_Shutdown();
  P("after: SteamUser() %s\n", SteamUser() ? "an object" : "NULL");
  ExitProcess(0);
}

void __cdecl start(void) {
  const char *args = GetCommandLineA();
  if (strstr(args, "2014")) sdk2014(args);
  if (strstr(args, "2015")) sdk2015();
  // a file beside the program names no app here: it is Steam's own way for a developer, and would be a way round
  P("steam_appid.txt beside the program: %s\n", GetFileAttributesA("steam_appid.txt") == INVALID_FILE_ATTRIBUTES ? "none" : "there");
  P("before: user %d, SteamUser() %s\n", SteamAPI_GetHSteamUser(), user023() ? "an object" : "NULL");
  int r = SteamInternal_SteamAPI_Init(0, err);
  P("SteamAPI_Init: %d \"%s\"\n", r, err);
  if (r) { P("a second time: %d; user %d, SteamUser() %s\n", SteamInternal_SteamAPI_Init(0, 0), SteamAPI_GetHSteamUser(), user023() ? "an object" : "NULL"); ExitProcess(1); }
  void *u = user023(), *f = get("SteamFriends017"), *s = get("STEAMUSERSTATS_INTERFACE_VERSION013"), *c = get("STEAMREMOTESTORAGE_INTERFACE_VERSION016"), *g = get("STEAMUGC_INTERFACE_VERSION020"), *t = utils010();
  P("user %d; the six interfaces: %d; SteamUser() again the same: %d, looked up %d time(s)\n", SteamAPI_GetHSteamUser(), u && f && s && c && g && t, user023() == u, asked);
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
  P("after: user %d, SteamUser() %s\n", SteamAPI_GetHSteamUser(), user023() ? "an object" : "NULL");
  ExitProcess(0);
}
