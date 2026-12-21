// SPDX-License-Identifier: GPL-2.0-or-later
// GOG Galaxy's SDK for 64-bit programs (Galaxy64.dll) on a PC where the GOG Galaxy client is not installed, for apps
// whose recipe names the library (`galaxy`) and says the runtime answers for the DLL ([dll] "galaxy64.dll" = "builtin").
// As the 32-bit one (rt/windows-x86/galaxy.c): it never signs anyone in. There is no client to ask, no account, no
// licence, no achievements, and no answer about ownership. An app built on the SDK is told so the way the SDK tells it,
// and a DRM-free game then runs as it does on such a PC.
// The functions are the thirteen that GOG's 64-bit Steam API wrapper (steam_api64.dll) imports. Of the interfaces
// they return, only the methods that wrapper calls at a game's start with nobody signed in are answered
// (docs/rise-of-the-tomb-raider.md). Every other method is a named slot that stops the run when it is called
// ("galaxy64.dll!IFriends_#6"), since nothing here knows its arguments. fixtures/win64libs/galaxy.c calls them
// (tests/run.sh win64libs).
// From the SDK (1.152, Rise of the Tomb Raider's). The slot counts are those of the interfaces' own vtables in the
// shipped DLL: IUser 38, IFriends 41, IMatchmaking 34, IStats 38, IUtils 10, IStorage 20, IApps 7, ILogger 7,
// IListenerRegistrar 3.
// - galaxy::api::Init(const InitOptions &), ProcessData(), Shutdown(), and the accessors (User(), Friends(), ...): the
//   accessors answer NULL until Init and after Shutdown. GetError(): the error of the last call on this thread, NULL
//   when there was none (Init has none: the SDK starts without a client, and only a sign-in fails).
// - An interface's methods take `this` in RCX and the arguments after it, as any x64 call.
// - IListenerRegistrar: ~, Register(ListenerType, IGalaxyListener *), Unregister(the same). AUTH is type 7. A listener
//   derived from GlobalListener registers itself in its constructor, so a sign-in's answer reaches it with no
//   listener given to the sign-in.
// - IAuthListener: ~, OnAuthSuccess(), OnAuthFailure(FailureReason), OnAuthLost().
//   FAILURE_REASON_GALAXY_SERVICE_NOT_AVAILABLE is 1: "Galaxy Service is not installed properly or fails to start".
// - IUser: ~, SignedIn(), GetGalaxyID() (the GalaxyID through a pointer to the result, which comes back), ..., and
//   slot 7 SignInGalaxy(bool requireOnline, uint32_t timeout, IAuthListener *): the wrapper calls it with these three.
//   A sign-in answers later, from ProcessData, on the thread that calls it. Slot 25 IsLoggedOn(): "a user that is not
//   signed in is also not logged on".
// - IFriends: ~, ..., slot 5 GetPersonaName(): the user's nickname; slot 8 GetFriendPersonaName(GalaxyID): another
//   user's. There is no user, so both give an empty name and the unauthorized error. The SDK does not document what the
//   call returns beside the error; an empty string is what a caller that does not look at the error can still read.
// - Errors: a call that needs a signed-in user fails with an IUnauthorizedAccessError ("calling Galaxy interfaces while
//   the user is not signed in"), which GetError() then answers on that thread until the next call. IError: ~,
//   GetName(), GetMsg(), GetType() (UNAUTHORIZED_ACCESS is 0).
// - IApps: ~, IsDlcInstalled(ProductID), ..., slot 3 GetCurrentGameLanguage(ProductID): the language of the installed
//   game, "english" when the SDK cannot tell (the wrapper calls it with product 0, the game itself). Not done, as in
//   the 32-bit one: the goggame-<id>.info beside the game is not read.
// - IStats: ~, RequestUserStatsAndAchievements(GalaxyID userID, IUserStatsAndAchievementsRetrieveListener *), ...: a
//   GalaxyID by value is a pointer to a copy.
#include "../rt.h"

enum { LISTENER_AUTH = 7, FAILURE_SERVICE_NOT_AVAILABLE = 1, LISTENERS = 64 };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int initialised, signing_in;
static u64 sign_in_listener;                             // the listener a sign-in was given, besides the registered ones
static struct { u32 type; u64 listener; } listeners[LISTENERS];
static __thread u64 last_error;                         // GetError()'s, for this thread
static u64 unauthorized_obj, error_name, error_msg, language, empty_name;
static u64 user_obj, friends_obj, matchmaking_obj, stats_obj, utils_obj, storage_obj, apps_obj, logger_obj, registrar_obj;

// An object of `iface` with `slots` methods: the named ones are the runtime's (IMP(galaxy64, <iface>_<name>)), the
// rest stop ("galaxy64.dll!<iface>_#<slot>")
static u64 object(const char *iface, unsigned slots, const char *const *names) {
  static const char *const none[64];
  char prefix[48]; snprintf(prefix, sizeof prefix, "%s_", iface);
  u64 *o = calloc(2, 8); o[0] = rt_com_vtable("galaxy64", prefix, names ? names : none, slots);
  return (uptr)o;
}
static void objects(void) {
  if (user_obj) return;
  static const char *const user[38] = {[1] = "SignedIn", [2] = "GetGalaxyID", [7] = "SignInGalaxy", [25] = "IsLoggedOn"};
  static const char *const friends[41] = {[5] = "GetPersonaName", [8] = "GetFriendPersonaName"};
  static const char *const registrar[3] = {[1] = "Register", [2] = "Unregister"};
  static const char *const stats[38] = {[1] = "RequestUserStatsAndAchievements"};
  static const char *const error[4] = {[1] = "GetName", [2] = "GetMsg", [3] = "GetType"};
  static const char *const apps[7] = {[3] = "GetCurrentGameLanguage"};
  unauthorized_obj = object("IError", 4, error);
  char *t = malloc(32); strcpy(t, "UnauthorizedAccessError"); error_name = (uptr)t;
  t = malloc(32); strcpy(t, "The user is not signed in"); error_msg = (uptr)t;
  t = malloc(8); strcpy(t, "english"); language = (uptr)t;
  t = malloc(1); t[0] = 0; empty_name = (uptr)t;
  friends_obj = object("IFriends", 41, friends); matchmaking_obj = object("IMatchmaking", 34, 0); stats_obj = object("IStats", 38, stats);
  utils_obj = object("IUtils", 10, 0); storage_obj = object("IStorage", 20, 0); apps_obj = object("IApps", 7, apps);
  logger_obj = object("ILogger", 7, 0); registrar_obj = object("IListenerRegistrar", 3, registrar);
  user_obj = object("IUser", 38, user);
}

// (const InitOptions &): clientID, clientSecret, configFilePath, ... Nothing of it is used: no client is asked
IMP(galaxy64, Init) {
  last_error = 0;
  pthread_mutex_lock(&lock); objects(); initialised = 1; signing_in = 0; pthread_mutex_unlock(&lock);
  if (rt_trace) rt_log("galaxy64: Init: no GOG Galaxy client here, nobody will be signed in");
}
IMP(galaxy64, Shutdown) {
  last_error = 0;
  pthread_mutex_lock(&lock); initialised = 0; signing_in = 0; sign_in_listener = 0; memset(listeners, 0, sizeof listeners); pthread_mutex_unlock(&lock);
}
// A sign-in under way fails now: OnAuthFailure(FAILURE_REASON_GALAXY_SERVICE_NOT_AVAILABLE) on the listener it was
// given and on every registered AUTH listener, each once
IMP(galaxy64, ProcessData) {
  u64 to[LISTENERS + 1]; unsigned n = 0; last_error = 0;
  pthread_mutex_lock(&lock);
  if (initialised && signing_in) {
    signing_in = 0;
    if (sign_in_listener) to[n++] = sign_in_listener;
    for (unsigned i = 0; i < LISTENERS; i++) if (listeners[i].listener && listeners[i].type == LISTENER_AUTH && listeners[i].listener != sign_in_listener) to[n++] = listeners[i].listener;
    sign_in_listener = 0;
  }
  pthread_mutex_unlock(&lock);
  for (unsigned i = 0; i < n; i++) {
    if (rt_trace) rt_log("galaxy64: OnAuthFailure(GALAXY_SERVICE_NOT_AVAILABLE) to the listener at 0x%llx", (unsigned long long)to[i]);
    rt_guest_call(c, M64(M64(to[i]) + 16), to[i], FAILURE_SERVICE_NOT_AVAILABLE, 0, 0);
  }
}
IMP(galaxy64, GetError) { RET(last_error); }
IMP(galaxy64, User) { last_error = 0; RET(initialised ? user_obj : 0); }
IMP(galaxy64, Friends) { last_error = 0; RET(initialised ? friends_obj : 0); }
IMP(galaxy64, Matchmaking) { last_error = 0; RET(initialised ? matchmaking_obj : 0); }
IMP(galaxy64, Stats) { last_error = 0; RET(initialised ? stats_obj : 0); }
IMP(galaxy64, Utils) { last_error = 0; RET(initialised ? utils_obj : 0); }
IMP(galaxy64, Storage) { last_error = 0; RET(initialised ? storage_obj : 0); }
IMP(galaxy64, Apps) { last_error = 0; RET(initialised ? apps_obj : 0); }
IMP(galaxy64, Logger) { last_error = 0; RET(initialised ? logger_obj : 0); }
IMP(galaxy64, ListenerRegistrar) { last_error = 0; RET(initialised ? registrar_obj : 0); }
ALIAS(galaxy64, "?Init@api@galaxy@@YAXAEBUInitOptions@12@@Z", Init, 0);
ALIAS(galaxy64, "?Shutdown@api@galaxy@@YAXXZ", Shutdown, 0);
ALIAS(galaxy64, "?ProcessData@api@galaxy@@YAXXZ", ProcessData, 0);
ALIAS(galaxy64, "?GetError@api@galaxy@@YAPEBVIError@12@XZ", GetError, 0);
ALIAS(galaxy64, "?User@api@galaxy@@YAPEAVIUser@12@XZ", User, 0);
ALIAS(galaxy64, "?Friends@api@galaxy@@YAPEAVIFriends@12@XZ", Friends, 0);
ALIAS(galaxy64, "?Matchmaking@api@galaxy@@YAPEAVIMatchmaking@12@XZ", Matchmaking, 0);
ALIAS(galaxy64, "?Stats@api@galaxy@@YAPEAVIStats@12@XZ", Stats, 0);
ALIAS(galaxy64, "?Utils@api@galaxy@@YAPEAVIUtils@12@XZ", Utils, 0);
ALIAS(galaxy64, "?Storage@api@galaxy@@YAPEAVIStorage@12@XZ", Storage, 0);
ALIAS(galaxy64, "?Apps@api@galaxy@@YAPEAVIApps@12@XZ", Apps, 0);
ALIAS(galaxy64, "?Logger@api@galaxy@@YAPEAVILogger@12@XZ", Logger, 0);
ALIAS(galaxy64, "?ListenerRegistrar@api@galaxy@@YAPEAVIListenerRegistrar@12@XZ", ListenerRegistrar, 0);

// ---- IListenerRegistrar (this, ListenerType, IGalaxyListener *) ----
IMP(galaxy64, IListenerRegistrar_Register) {
  last_error = 0; u32 type = (u32)ARG(1); u64 l = ARG(2); if (!l) return;
  pthread_mutex_lock(&lock);
  int free_at = -1;
  for (int i = 0; i < LISTENERS; i++) { if (listeners[i].listener == l && listeners[i].type == type) { free_at = -2; break; } if (!listeners[i].listener && free_at < 0) free_at = i; }
  if (free_at >= 0) { listeners[free_at].type = type; listeners[free_at].listener = l; }
  pthread_mutex_unlock(&lock);
  if (free_at == -1) rt_fatal("galaxy64.dll: more than %d listeners", LISTENERS);
}
IMP(galaxy64, IListenerRegistrar_Unregister) {
  last_error = 0; u32 type = (u32)ARG(1); u64 l = ARG(2);
  pthread_mutex_lock(&lock);
  for (int i = 0; i < LISTENERS; i++) if (listeners[i].listener == l && listeners[i].type == type) listeners[i].listener = 0;
  if (sign_in_listener == l) sign_in_listener = 0;
  pthread_mutex_unlock(&lock);
}

// ---- IUser ----
IMP(galaxy64, IUser_SignedIn) { last_error = 0; RET(0); }
IMP(galaxy64, IUser_IsLoggedOn) { last_error = 0; RET(0); }
// (this, GalaxyID *result): the id of nobody, 0 (GalaxyID's IsValid() says false)
IMP(galaxy64, IUser_GetGalaxyID) { last_error = 0; u64 out = ARG(1); M64(out) = 0; RET(out); }
// (this, bool requireOnline, uint32_t timeout, IAuthListener *)
IMP(galaxy64, IUser_SignInGalaxy) {
  last_error = 0;
  pthread_mutex_lock(&lock); signing_in = 1; sign_in_listener = ARG(3); pthread_mutex_unlock(&lock);
}

// ---- IFriends: nobody is signed in, so there is no name to give ----
IMP(galaxy64, IFriends_GetPersonaName) { last_error = unauthorized_obj; RET(empty_name); }
IMP(galaxy64, IFriends_GetFriendPersonaName) { last_error = unauthorized_obj; RET(empty_name); }   // (this, GalaxyID: a pointer to a copy)

// ---- IStats: nobody is signed in, so nobody's statistics are asked for ----
IMP(galaxy64, IStats_RequestUserStatsAndAchievements) { last_error = unauthorized_obj; }

// ---- IError (this) ----
IMP(galaxy64, IError_GetName) { RET(error_name); }
IMP(galaxy64, IError_GetMsg) { RET(error_msg); }
IMP(galaxy64, IError_GetType) { RET(0); }

// ---- IApps (this, ProductID: 64 bits) ----
IMP(galaxy64, IApps_GetCurrentGameLanguage) { last_error = 0; RET(language); }
