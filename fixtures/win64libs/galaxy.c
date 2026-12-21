// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that calls GOG Galaxy's SDK (Galaxy64.dll) as GOG's Steam API wrapper does at a game's start (Rise
// of the Tomb Raider's steam_api64.dll, docs/rise-of-the-tomb-raider.md), on a PC where the GOG Galaxy client is not
// installed: the runtime's library `galaxy` answers (rt/windows-x64/galaxy64.c), and nobody is signed in.
// It prints one line per check; with the argument `again` only the storage's files, those of the run before; with the argument `unanswered` it calls a method nothing answers, which must stop the
// run with that method's name (tests/run.sh win64libs). galaxy.txt is what the SDK's headers (1.152) document for each call when no user is
// signed in, checked by hand; there is no Galaxy client and no Windows here to run it against.
// The SDK's functions are its C++ names (galaxy64.def); an interface's methods take `this` in RCX and the arguments
// after it, so a plain C function pointer calls them. No C runtime of its own (build.sh): msvcrt.dll's sprintf.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllimport) int sprintf(char *, const char *, ...);
__declspec(dllimport) void GalaxyInit(const void *) __asm__("?Init@api@galaxy@@YAXAEBUInitOptions@12@@Z");
__declspec(dllimport) void GalaxyShutdown(void) __asm__("?Shutdown@api@galaxy@@YAXXZ");
__declspec(dllimport) void GalaxyProcessData(void) __asm__("?ProcessData@api@galaxy@@YAXXZ");
__declspec(dllimport) void *GalaxyGetError(void) __asm__("?GetError@api@galaxy@@YAPEBVIError@12@XZ");
__declspec(dllimport) void *GalaxyUser(void) __asm__("?User@api@galaxy@@YAPEAVIUser@12@XZ");
__declspec(dllimport) void *GalaxyFriends(void) __asm__("?Friends@api@galaxy@@YAPEAVIFriends@12@XZ");
__declspec(dllimport) void *GalaxyMatchmaking(void) __asm__("?Matchmaking@api@galaxy@@YAPEAVIMatchmaking@12@XZ");
__declspec(dllimport) void *GalaxyStats(void) __asm__("?Stats@api@galaxy@@YAPEAVIStats@12@XZ");
__declspec(dllimport) void *GalaxyUtils(void) __asm__("?Utils@api@galaxy@@YAPEAVIUtils@12@XZ");
__declspec(dllimport) void *GalaxyStorage(void) __asm__("?Storage@api@galaxy@@YAPEAVIStorage@12@XZ");
__declspec(dllimport) void *GalaxyApps(void) __asm__("?Apps@api@galaxy@@YAPEAVIApps@12@XZ");
__declspec(dllimport) void *GalaxyLogger(void) __asm__("?Logger@api@galaxy@@YAPEAVILogger@12@XZ");
__declspec(dllimport) void *GalaxyListenerRegistrar(void) __asm__("?ListenerRegistrar@api@galaxy@@YAPEAVIListenerRegistrar@12@XZ");

static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &n, 0); }
static char line[512];
#define P(...) (sprintf(line, __VA_ARGS__), out(line))
#define SLOT(obj, i) ((*(void ***)(obj))[i])

enum { LISTENER_AUTH = 7, ANOTHER_TYPE = 12 };   // (ListenerType)
static const char *np(const void *p) { return p ? "an object" : "NULL"; }

// listeners: a vtable whose slot 0 is the destructor. IAuthListener: OnAuthSuccess (1), OnAuthFailure(reason) (2),
// OnAuthLost (3). Each object counts what it was told
typedef struct { void **vt; int successes, failures, reason, lost, other; } Listener;
static void dtor(Listener *l) { (void)l; }
static void on_success(Listener *l) { l->successes++; }
static void on_failure(Listener *l, int reason) { l->failures++; l->reason = reason; }
static void on_lost(Listener *l) { l->lost++; }
static void on_other(Listener *l) { l->other++; }
static void *auth_vtable[] = {dtor, on_success, on_failure, on_lost};
static void *other_vtable[] = {dtor, on_other, on_other, on_other};

typedef const char *(*Str)(void *); typedef int (*Int)(void *);
// the last call's error by its type (0 unauthorized, 1 invalid argument, 3 runtime), "none" with no error
static const char *err_text(void) {
  static char s[4][16]; static int at; char *to = s[at++ & 3]; void *e = GalaxyGetError();
  if (e) sprintf(to, "error %d", ((Int)SLOT(e, 3))(e)); else sprintf(to, "none");
  return to;
}
// The files of the storage, on this machine. Its documents say what each call does; they do not say which error a
// missing file or a bad name gives, so those lines are what the runtime chose (rt/windows-x64/galaxy64.c)
typedef void (*Write)(void *, const char *, const void *, unsigned);
typedef unsigned (*Read)(void *, const char *, void *, unsigned);
typedef void (*Delete)(void *, const char *);
typedef unsigned (*Ask)(void *, const char *);
typedef const char *(*NameAt)(void *, unsigned);
typedef void (*CopyAt)(void *, unsigned, char *, unsigned);
#define WRITE(name, data, n) ((Write)SLOT(storage, 1))(storage, name, data, n)
#define READ(name, to, n) ((Read)SLOT(storage, 2))(storage, name, to, n)
#define REMOVE(name) ((Delete)SLOT(storage, 3))(storage, name)
#define EXISTS(name) ((int)(((Ask)SLOT(storage, 4))(storage, name) & 0xFF))
#define SIZE(name) ((Ask)SLOT(storage, 5))(storage, name)
#define TIME(name) ((Ask)SLOT(storage, 6))(storage, name)
#define COUNT() ((unsigned (*)(void *))SLOT(storage, 7))(storage)
#define NAME(i) ((NameAt)SLOT(storage, 8))(storage, i)
#define COPY(i, to, n) ((CopyAt)SLOT(storage, 9))(storage, i, to, n)
static char big[100000], back[100000];
static void files(void *storage) {
  char some[16] = {0}; unsigned n; const char *e;
  n = COUNT(); e = err_text(); P("storage: %u files (%s)", n, e);
  n = (unsigned)EXISTS("save.dat"); e = err_text(); P("; a missing one: exists %u (%s)", n, e);
  n = READ("save.dat", some, 16); e = err_text(); P(", read %u (%s)", n, e);
  n = SIZE("save.dat"); e = err_text(); P(", size %u (%s)", n, e);
  n = TIME("save.dat"); e = err_text(); P(", time %u (%s)", n, e);
  REMOVE("save.dat"); P(", deleted (%s)\n", err_text());
  WRITE("save.dat", "0123456789", 10); e = err_text(); n = SIZE("save.dat");
  P("written (%s): exists %d, size %u, time after 2000 %d", e, EXISTS("save.dat"), n, TIME("save.dat") > 946684800u);
  n = READ("save.dat", some, 16); e = err_text(); P("; read into 16: %u \"%s\" (%s)", n, some, e);
  for (int i = 0; i < 16; i++) some[i] = 0;
  n = READ("save.dat", some, 4); P("; into 4: %u \"%s\"\n", n, some);
  for (int i = 0; i < 100000; i++) big[i] = (char)(i * 7 + (i >> 8));
  WRITE("save.dat", "abc", 3); WRITE("slots/two.sav", big, 100000); WRITE("empty", 0, 0); e = err_text();
  n = READ("slots/two.sav", back, 100000); int same = 1; for (int i = 0; i < 100000; i++) same &= big[i] == back[i];
  P("written again: size %u; in a folder: %u read, equal %d; an empty one (%s): exists %d, size %u\n", SIZE("save.dat"), n, same, e, EXISTS("empty"), SIZE("empty"));
  n = COUNT(); P("%u files:", n); for (unsigned i = 0; i < n; i++) P(" \"%s\"", NAME(i));
  char name[32] = "?"; COPY(2, name, 32); e = err_text(); P("; copied, the last: \"%s\" (%s)", name, e);
  COPY(2, name, 4); e = err_text(); P(", into 4: \"%s\" (%s)", name, e);
  const char *past = NAME(3); e = err_text(); P("; past the last: \"%s\" (%s)\n", past, e);
  REMOVE("empty"); e = err_text(); P("deleted (%s): exists %d, %u files\n", e, EXISTS("empty"), COUNT());
  // names that are not a relative path of portable parts: nothing is written, nor read outside the folder
  static const char *const bad[] = {"", "../out.txt", "a/../../out.txt", "..", "./a", "/out.txt", "C:/out.txt", "a\\out.txt", "a//b", "a/", "nul.txt", "a/COM1", "dot.", "what?", "\xC3("};
  int refused = 0, all = sizeof bad / sizeof *bad;
  for (int i = 0; i < all; i++) {
    WRITE(bad[i], "x", 1); int w = !lstrcmpA(err_text(), "error 1");
    int r = !READ(bad[i], some, 16) && !lstrcmpA(err_text(), "error 1"), x = !EXISTS(bad[i]) && !lstrcmpA(err_text(), "error 1");
    if (w && r && x) refused++; else P("name %d was taken\n", i);
  }
  WRITE(0, "x", 1); const char *e1 = err_text(); WRITE("a", 0, 4); const char *e2 = err_text();
  P("names refused: %d of %d; no name (%s); no data (%s); %u files\n", refused, all, e1, e2, COUNT());
  WRITE("Kept.json", "from the first run", 18);
}
// `galaxy.exe again`: a second run finds the first one's files
static void files_again(void *storage) {
  char some[32] = {0}; unsigned n = COUNT(); P("the next run: %u files:", n);
  for (unsigned i = 0; i < n; i++) P(" \"%s\"", NAME(i));
  n = READ("Kept.json", some, 31); P("; Kept.json: %u bytes, \"%s\", time after 2000 %d\n", n, some, TIME("Kept.json") > 946684800u);
}

static DWORD WINAPI other_thread(void *p) { *(void **)p = GalaxyGetError(); return 0; }

void start(void) {
  P("before Init: User %s, Apps %s, ListenerRegistrar %s\n", np(GalaxyUser()), np(GalaxyApps()), np(GalaxyListenerRegistrar()));
  // InitOptions: clientID, clientSecret, configFilePath, storagePath, allocator, thread factory, host, port
  struct { const char *client_id, *client_secret, *config_path, *storage_path; void *allocator, *thread_factory; const char *host; unsigned short port; } options = {
    "12345678901234567", "not a secret", ".", 0, 0, 0, 0, 0};
  GalaxyInit(&options);
  void *user = GalaxyUser(), *friends = GalaxyFriends(), *matchmaking = GalaxyMatchmaking(), *stats = GalaxyStats(), *utils = GalaxyUtils(),
       *storage = GalaxyStorage(), *apps = GalaxyApps(), *logger = GalaxyLogger(), *reg = GalaxyListenerRegistrar();
  P("after Init: nine interfaces %d; GetError %s\n", user && friends && matchmaking && stats && utils && storage && apps && logger && reg, np(GalaxyGetError()));

  const char *cl = GetCommandLineA(); int cn = lstrlenA(cl);
  if (cn >= 5 && !lstrcmpA(cl + cn - 5, "again")) { files_again(storage); ExitProcess(0); }

  // the wrapper's order: a global AUTH listener registered, then the sign-in through the client with a listener of its own
  typedef void (*Reg)(void *, int, void *);
  typedef int (*Bool0)(void *);
  typedef void (*SignIn)(void *, int, unsigned, void *);
  Listener global = {auth_vtable}, given = {auth_vtable}, other = {other_vtable};
  ((Reg)SLOT(reg, 1))(reg, LISTENER_AUTH, &global);
  ((Reg)SLOT(reg, 1))(reg, ANOTHER_TYPE, &other);
  ((SignIn)SLOT(user, 7))(user, 0, 15000, &given);
  P("SignInGalaxy: answered at once %d; SignedIn %d\n", global.failures + given.failures + global.successes + given.successes, ((Bool0)SLOT(user, 1))(user) & 0xFF);
  GalaxyProcessData();
  P("ProcessData: the sign-in's listener: %d failure (reason %d), %d success; the registered one: %d failure (reason %d), %d success; another kind of listener: %d calls\n",
    given.failures, given.reason, given.successes, global.failures, global.reason, global.successes, other.other);
  GalaxyProcessData();
  P("ProcessData again: failures %d and %d; SignedIn %d; GetError %s\n", given.failures, global.failures, ((Bool0)SLOT(user, 1))(user) & 0xFF, np(GalaxyGetError()));

  // GetGalaxyID returns a GalaxyID: through a pointer to the result, which comes back
  typedef unsigned long long *(*GetID)(void *, unsigned long long *);
  unsigned long long id = 0x1111111111111111ull; unsigned long long *back = ((GetID)SLOT(user, 2))(user, &id);
  P("GetGalaxyID: 0x%llx, the result's own address back %d\n", id, back == &id);

  typedef const char *(*Lang)(void *, unsigned long long);
  P("GetCurrentGameLanguage(0): \"%s\"\n", ((Lang)SLOT(apps, 3))(apps, 0));

  // statistics need a signed-in user: the call fails with an IUnauthorizedAccessError, on this thread only
  typedef void (*Request)(void *, unsigned long long *, void *);
  unsigned long long nobody = 0;
  ((Request)SLOT(stats, 1))(stats, &nobody, 0);
  void *err = GalaxyGetError(), *elsewhere = (void *)1;
  if (err) P("RequestUserStatsAndAchievements: GetError \"%s\", \"%s\", type %d\n", ((Str)SLOT(err, 1))(err), ((Str)SLOT(err, 2))(err), ((Int)SLOT(err, 3))(err));
  else P("RequestUserStatsAndAchievements: no error\n");
  HANDLE t = CreateThread(0, 0, other_thread, &elsewhere, 0, 0); WaitForSingleObject(t, INFINITE); CloseHandle(t);
  int still = GalaxyGetError() == err; GalaxyUser();
  P("the same error: still there %d, on another thread %s; after the next call (User) %s\n", still, np(elsewhere), np(GalaxyGetError()));

  // a user's name, the player's and another's: there is no user, so an empty name and the unauthorized error
  typedef const char *(*Named)(void *, unsigned long long *);
  P("IsLoggedOn %d; GetError %s\n", ((Bool0)SLOT(user, 25))(user) & 0xFF, np(GalaxyGetError()));
  const char *name = ((Str)SLOT(friends, 5))(friends); void *e1 = GalaxyGetError();
  unsigned long long someone = 1; const char *other_name = ((Named)SLOT(friends, 8))(friends, &someone); void *e2 = GalaxyGetError();
  P("GetPersonaName \"%s\", GetError type %d; GetFriendPersonaName \"%s\", GetError type %d\n", name, e1 ? ((Int)SLOT(e1, 3))(e1) : -1, other_name, e2 ? ((Int)SLOT(e2, 3))(e2) : -1);

  // what a game asks of a signed-in user (achievements, statistics, friends, rich presence, lobbies, tickets), each with
  // places for whatever it writes: every one refused with the unauthorized error, and nothing given. A store that is
  // refused is told so by that error alone: no listener hears of it, neither its own nor a registered one
  {
    typedef unsigned long long (*Any)(void *, void *, void *, void *, void *, void *, void *, void *);
    static const unsigned char of_friends[] = {3, 4, 5, 7, 8, 10, 13, 17, 18, 19, 27, 29, 30, 31, 33, 34, 37, 38}, of_lobbies[] = {1, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24, 25, 27, 31, 32, 33}, of_user[] = {26, 27};
    static unsigned char of_stats[37]; for (int i = 0; i < 37; i++) of_stats[i] = (unsigned char)(i + 1);
    struct { const char *name; void *obj; const unsigned char *slots; int n; } all[] = {{"IStats", stats, of_stats, 37}, {"IFriends", friends, of_friends, sizeof of_friends}, {"IMatchmaking", matchmaking, of_lobbies, sizeof of_lobbies}, {"IUser", user, of_user, 2}};
    for (int k = 0; k < 4; k++) {
      int refused = 0; for (int i = 0; i < all[k].n; i++) {
        unsigned long long place[7][2] = {{0}}; ((Any)SLOT(all[k].obj, all[k].slots[i]))(all[k].obj, place[0], place[1], place[2], place[3], place[4], place[5], place[6]);
        void *e = GalaxyGetError(); refused += e && ((Int)SLOT(e, 3))(e) == 0;
      }
      P("%s: %d of %d refused\n", all[k].name, refused, all[k].n);
    }
    Listener mine = {other_vtable}, everyones = {other_vtable}; ((Reg)SLOT(reg, 1))(reg, 12, &everyones);   // STATS_AND_ACHIEVEMENTS_STORE
    unsigned char unlocked = 1; unsigned when = 77; char text[8] = "before"; float f = ((float (*)(void *, const char *, void *))SLOT(stats, 3))(stats, "METERS", &nobody);
    ((void (*)(void *, const char *, unsigned char *, unsigned *, void *))SLOT(stats, 10))(stats, "ACH_01", &unlocked, &when, &nobody);
    ((void (*)(void *, const char *, char *, unsigned))SLOT(stats, 16))(stats, "ACH_01", text, 8);
    ((void (*)(void *, void *))SLOT(stats, 13))(stats, &mine); void *e = GalaxyGetError(); int type = e ? ((Int)SLOT(e, 3))(e) : -1; GalaxyProcessData();
    P("a statistic %d, an achievement unlocked %d at %u, its name \"%s\"; StoreStatsAndAchievements: GetError type %d, listeners told %d and %d\n", (int)f, unlocked, when, text, type, mine.other, everyones.other);
    int w = 5, h = 5; ((void (*)(void *, unsigned, int *, int *))SLOT(utils, 1))(utils, 1, &w, &h); const char *e3 = err_text();
    int state = ((Int)SLOT(utils, 7))(utils); ((void (*)(void *, const char *))SLOT(utils, 5))(utils, "https://example.com");
    P("an image %d x %d (%s); the overlay's state %d, a web page in it (%s)\n", w, h, e3, state, err_text());
    ((void (*)(void *, const char *, ...))SLOT(logger, 5))(logger, "%s", "a line of the app's log"); P("logged (%s); the language's code \"%s\"\n", err_text(), ((Lang)SLOT(apps, 5))(apps, 0));
  }

  // unregistered, the global listener hears of no later sign-in; a sign-in with no listener of its own fails quietly
  ((Reg)SLOT(reg, 2))(reg, LISTENER_AUTH, &global);
  ((SignIn)SLOT(user, 7))(user, 0, 15000, 0); GalaxyProcessData();
  P("unregistered, another sign-in: failures still %d and %d\n", given.failures, global.failures);

  // `galaxy.exe unanswered`: a method the runtime does not answer, which must stop the run with its name
  if (cn >= 10 && !lstrcmpA(cl + cn - 10, "unanswered")) { ((Bool0)SLOT(friends, 40))(friends); P("IFriends' slot 40 returned\n"); ExitProcess(1); }

  files(storage);

  GalaxyShutdown();
  P("after Shutdown: User %s, ListenerRegistrar %s\n", np(GalaxyUser()), np(GalaxyListenerRegistrar()));
  ExitProcess(0);
}
