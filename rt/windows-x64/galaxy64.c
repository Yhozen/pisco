// SPDX-License-Identifier: GPL-2.0-or-later
// GOG Galaxy's SDK for 64-bit programs (Galaxy64.dll) on a PC where the GOG Galaxy client is not installed, for apps
// whose recipe names the library (`galaxy`) and says the runtime answers for the DLL ([dll] "galaxy64.dll" = "builtin").
// As the 32-bit one (rt/windows-x86/galaxy.c): it never signs anyone in. There is no client to ask, no account, no
// licence, no achievements, and no answer about ownership. An app built on the SDK is told so the way the SDK tells it,
// and a DRM-free game then runs as it does on such a PC.
// The functions are the thirteen that GOG's 64-bit Steam API wrapper (steam_api64.dll) imports. Of the interfaces
// they return, the methods that wrapper can call are answered (docs/rise-of-the-tomb-raider.md). Every other method is a named slot that stops the run when it is called
// ("galaxy64.dll!IFriends_#6"), since nothing here knows its arguments. fixtures/win64libs/galaxy.c calls them
// (tests/run.sh win64libs).
// From the SDK's headers. Two versions' interfaces are known, and the app's own Galaxy64.dll says which one the app was
// built with (its file version, the only thing read of it: rt_file_version):
// - 1.152.10 (Rise of the Tomb Raider's), and an app with no such file; a later one is taken to be the same, unchecked: the slot counts are those of the interfaces' own
//   vtables in the shipped DLL: IUser 38, IFriends 41, IMatchmaking 34, IStats 38, IUtils 10, IStorage 20, IApps 7,
//   ILogger 7, IListenerRegistrar 3.
// - 1.150: the interfaces of GOG's pages of the API (docs.gog.com/galaxyapi) in 2022. IUser has 31 slots: SignInGalaxy takes no
//   time limit, (bool requireOnline, IAuthListener *), and one sign-in less makes IsLoggedOn slot 24 and the tickets 25
//   and 26. IApps has 4: IsDlcInstalled, GetCurrentGameLanguage, GetCurrentGameLanguageCopy. IStats has 35, without the
//   three methods 1.152.10 put after the sixth. The others are the same. What a wrapper built with it calls agrees.
// - 1.139.2 (Metro Exodus's): the slot counts of its shipped DLL's own vtables are IUser 28, IFriends 39, IStats 35, IApps 4,
//   and the others as above. One sign-in fewer before SignInGalaxy, which is slot 6 with 1.150's arguments, and two fewer after
//   it: IsLoggedOn is slot 21. Read from the game's own calls. IStats and IApps are 1.150's; no method of IFriends is named, since
//   nothing here says which two it lacks.
// The versions between have other interfaces again (GOG's pages of 2023: IUser as now, but no time limit), and which number
// has which is not known here, nor what is older: Init stops the run with the version's number.
// The numbers of slots below are 1.152.10's.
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
//   slot 7 SignInGalaxy(bool requireOnline, uint32_t timeout, IAuthListener *): the wrapper calls it with these three (1.150: without the time).
//   A sign-in answers later, from ProcessData, on the thread that calls it. Slot 25 IsLoggedOn(): "a user that is not
//   signed in is also not logged on".
// - IFriends: ~, ..., slot 5 GetPersonaName(): the user's nickname; slot 8 GetFriendPersonaName(GalaxyID): another
//   user's. There is no user, so both give an empty name and the unauthorized error. The SDK does not document what the
//   call returns beside the error; an empty string is what a caller that does not look at the error can still read.
// - Errors: a call that needs a signed-in user fails with an IUnauthorizedAccessError ("calling Galaxy interfaces while
//   the user is not signed in"), which GetError() then answers on that thread until the next call. IError: ~,
//   GetName(), GetMsg(), GetType() (UNAUTHORIZED_ACCESS 0, INVALID_ARGUMENT 1, INVALID_STATE 2, RUNTIME_ERROR 3).
// - IStorage: ~, FileWrite(const char *name, const void *, uint32_t size), FileRead(name, void *, size), FileDelete(name),
//   FileExists(name), GetFileSize(name), GetFileTimestamp(name), GetFileCount(), GetFileNameByIndex(uint32_t),
//   GetFileNameCopyByIndex(uint32_t, char *, uint32_t), then the shared files' methods, which need GOG's servers and stop
//   the run. The files are on this machine: GOG says its wrapper's storage "will work locally on the file system" with
//   no client and nobody signed in, so none of these is the unauthorized error. They lie where the SDK's documents
//   say, %LocalAppData%\GOG.com\Galaxy\Applications\<client id>\Storage, in Shared\Files. No copy goes to GOG's cloud.
//   The documents name no error for a missing file or a bad name. Here a name FileWrite's rule does not allow is an
//   IInvalidArgumentError, and a file that is not there an IRuntimeError ("can only be detected during runtime").
// - IApps: ~, IsDlcInstalled(ProductID), ..., slot 3 GetCurrentGameLanguage(ProductID): the language of the installed
//   game, "english" when the SDK cannot tell (the wrapper calls it with product 0, the game itself). Not done, as in
//   the 32-bit one: the goggame-<id>.info beside the game is not read.
// - IStats, IFriends, IMatchmaking (lobbies) and IUser's tickets are about a signed-in user: every call is refused with
//   the unauthorized error, changes nothing, and returns what an empty answer is (0, false, "", nobody's id). So an
//   achievement is never unlocked and nothing is stored. A request that is refused is told so by GetError() and by
//   nothing else: its listener is for the answer to a request that was made ("Specific listeners are ... unregistered
//   right after an event occurs"; the reasons it can give are an unspecified error and a failed connection), and the
//   documents promise no call to it for a refused one. A caller that did not see the error would wait for ever.
//   A GalaxyID by value is a pointer to a copy; one returned goes through a pointer after `this`.
// - IUtils: an image's id comes from a friend's avatar, so there is no image (an invalid argument). GetOverlayState() is
//   OVERLAY_STATE_NOT_SUPPORTED (1), and a web page asked for in the overlay is not shown (an IInvalidStateError: "the
//   overlay needs to be initialized first").
// - ILogger: ~, Trace, Debug, Info, Warning, Error, Fatal(const char *format, ...): into the runtime's trace, the format
//   as it is (only "%s" alone is filled in).
#include "../rt.h"
#include "../vfs.h"
#include <ctype.h>
#include <strings.h>

enum { LISTENER_AUTH = 7, FAILURE_SERVICE_NOT_AVAILABLE = 1, LISTENERS = 64 };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int initialised, signing_in;
static u64 sign_in_listener;                             // the listener a sign-in was given, besides the registered ones
static struct { u32 type; u64 listener; } listeners[LISTENERS];
static __thread u64 last_error;                         // GetError()'s, for this thread
static u64 unauthorized_obj, invalid_argument_obj, invalid_state_obj, runtime_error_obj, language, language_code, empty_name;
static u64 name_buf;                 // GetFileNameByIndex's result: until the next call, as the SDK's (it "is not thread-safe")
static u64 user_obj, friends_obj, matchmaking_obj, stats_obj, utils_obj, storage_obj, apps_obj, logger_obj, registrar_obj;

// An object of `iface` with `slots` methods: the named ones are the runtime's (IMP(galaxy64, <iface>_<name>)), the
// rest stop ("galaxy64.dll!<iface>_#<slot>")
static u64 object(const char *iface, unsigned slots, const char *const *names) {
  static const char *const none[64];
  char prefix[48]; snprintf(prefix, sizeof prefix, "%s_", iface);
  u64 *o = calloc(2, 8); o[0] = rt_com_vtable("galaxy64", prefix, names ? names : none, slots);
  return (uptr)o;
}
// An IError: after its methods, its type and its two texts
static u64 text(const char *s) { return (uptr)strcpy(malloc(strlen(s) + 1), s); }
static u64 error_object(const char *const *names, u32 type, const char *name, const char *msg) {
  u64 *o = calloc(4, 8), *made = GP(object("IError", 4, names));
  o[0] = made[0]; o[1] = type; o[2] = text(name); o[3] = text(msg); free(made);
  return (uptr)o;
}
// The version of the SDK the app has, from its Galaxy64.dll: where it loaded the DLL from (the first path with such a file,
// read at that call, since a path can be relative to a current folder that changes), else beside the exe, where an import finds it
#define SDK(a, b, c) ((u64)(a) << 48 | (u64)(b) << 32 | (u64)(c) << 16)
#define SDK_1_152_10 SDK(1, 152, 10)
u64 rt_file_version(const char *path);   // rt/windows/version.c
static u64 sdk;
void rt_galaxy64_loaded(const char *path) {
  const char *file = 0; for (const char *s = path; *s; s++) if (*s == '\\' || *s == '/') file = s + 1;
  if (!file) return;
  char p[300]; snprintf(p, sizeof p, "%s%s", path, strchr(file, '.') ? "" : ".dll");   // (the loader adds it to a name with no dot)
  pthread_mutex_lock(&lock); if (!sdk) sdk = rt_file_version(p); pthread_mutex_unlock(&lock);
}
static void sdk_version(void) {
  if (!sdk) sdk = rt_file_version("C:\\title\\Galaxy64.dll");
  unsigned a = (unsigned)(sdk >> 48), b = (unsigned)(sdk >> 32) & 0xFFFF, c = (unsigned)(sdk >> 16) & 0xFFFF;
  if (!sdk) { sdk = SDK_1_152_10; if (rt_trace) rt_log("galaxy64: no version of Galaxy64.dll here: the interfaces are SDK 1.152.10's"); return; }
  if (sdk < SDK_1_152_10 && (a != 1 || (b != 150 && (b != 139 || c != 2)))) rt_fatal("galaxy64.dll: the app has the GOG Galaxy SDK %u.%u.%u, whose interfaces are not known here (1.139.2, 1.150 and 1.152.10 are)", a, b, c);
  if (rt_trace) rt_log("galaxy64: the app has the SDK %u.%u.%u", a, b, c);
}
static void files_at(const char *client_id);
static void objects(void) {
  if (user_obj) return;
  sdk_version(); int old = sdk < SDK_1_152_10, older = sdk < SDK(1, 150, 0);
  static const char *const user[38] = {[1] = "SignedIn", [2] = "GetGalaxyID", [7] = "SignInGalaxy", [25] = "IsLoggedOn", "RequestEncryptedAppTicket",
    "GetEncryptedAppTicket"};
  static const char *const user_150[31] = {[1] = "SignedIn", [2] = "GetGalaxyID", [7] = "SignInGalaxy", [24] = "IsLoggedOn", "RequestEncryptedAppTicket",
    "GetEncryptedAppTicket"};
  static const char *const user_139[28] = {[1] = "SignedIn", [2] = "GetGalaxyID", [6] = "SignInGalaxy", [21] = "IsLoggedOn", "RequestEncryptedAppTicket",
    "GetEncryptedAppTicket"};
  static const char *const friends[41] = {[3] = "RequestUserInformation", "IsUserInformationAvailable", "GetPersonaName", [7] = "GetPersonaState",
    "GetFriendPersonaName", [10] = "GetFriendPersonaState", [13] = "GetFriendAvatarImageID", [16] = "RequestFriendList", "IsFriend", "GetFriendCount", "GetFriendByIndex",
    [27] = "SetRichPresence", [29] = "ClearRichPresence", "RequestRichPresence", "GetRichPresence", [33] = "GetRichPresenceCount",
    "GetRichPresenceByIndex", [37] = "ShowOverlayInviteDialog", "SendInvitation"};
  static const char *const matchmaking[34] = {[1] = "CreateLobby", "RequestLobbyList", [4] = "AddRequestLobbyListStringFilter",
    "AddRequestLobbyListNumericalFilter", "AddRequestLobbyListNearValueFilter", "GetLobbyByIndex", "JoinLobby", "LeaveLobby", "SetMaxNumLobbyMembers",
    "GetMaxNumLobbyMembers", "GetNumLobbyMembers", "GetLobbyMemberByIndex", [16] = "SetLobbyJoinable", [18] = "RequestLobbyData", "GetLobbyData",
    [21] = "SetLobbyData", "GetLobbyDataCount", "GetLobbyDataByIndex", "DeleteLobbyData", "GetLobbyMemberData", [27] = "SetLobbyMemberData",
    [31] = "GetLobbyOwner", "SendLobbyMessage", "GetLobbyMessage"};
  static const char *const utils[10] = {[1] = "GetImageSize", "GetImageRGBA", [5] = "ShowOverlayWithWebPage", [7] = "GetOverlayState"};
  static const char *const logger[7] = {[1] = "Trace", "Debug", "Info", "Warning", "Error", "Fatal"};
  static const char *const registrar[3] = {[1] = "Register", [2] = "Unregister"};
  static const char *const stats[38] = {[1] = "RequestUserStatsAndAchievements", "GetStatInt", "GetStatFloat", "SetStatInt", "SetStatFloat",
    "UpdateAvgRateStat", "GetAchievementsNumber", "GetAchievementName", "GetAchievementNameCopy", "GetAchievement", "SetAchievement",
    "ClearAchievement", "StoreStatsAndAchievements", "ResetStatsAndAchievements", "GetAchievementDisplayName", "GetAchievementDisplayNameCopy",
    "GetAchievementDescription", "GetAchievementDescriptionCopy", "IsAchievementVisible", "IsAchievementVisibleWhileLocked",
    "RequestLeaderboards", "GetLeaderboardDisplayName", "GetLeaderboardDisplayNameCopy", "GetLeaderboardSortMethod", "GetLeaderboardDisplayType",
    "RequestLeaderboardEntriesGlobal", "RequestLeaderboardEntriesAroundUser", "RequestLeaderboardEntriesForUsers",
    "GetRequestedLeaderboardEntry", "GetRequestedLeaderboardEntryWithDetails", "SetLeaderboardScore", "SetLeaderboardScoreWithDetails",
    "GetLeaderboardEntryCount", "FindLeaderboard", "FindOrCreateLeaderboard", "RequestUserTimePlayed", "GetUserTimePlayed"};
  static const char *const error[4] = {[1] = "GetName", [2] = "GetMsg", [3] = "GetType"};
  static const char *const apps[7] = {[3] = "GetCurrentGameLanguage", [5] = "GetCurrentGameLanguageCode"};
  static const char *const apps_150[4] = {[1] = "IsDlcInstalled", "GetCurrentGameLanguage", "GetCurrentGameLanguageCopy"};
  static const char *const storage[20] = {[1] = "FileWrite", "FileRead", "FileDelete", "FileExists", "GetFileSize", "GetFileTimestamp",
    "GetFileCount", "GetFileNameByIndex", "GetFileNameCopyByIndex"};
  unauthorized_obj = error_object(error, 0, "UnauthorizedAccessError", "The user is not signed in");
  invalid_argument_obj = error_object(error, 1, "InvalidArgumentError", "An argument is not valid");
  invalid_state_obj = error_object(error, 2, "InvalidStateError", "The overlay is not initialized");
  runtime_error_obj = error_object(error, 3, "RuntimeError", "The file is not there or cannot be used");
  language = text("english"); language_code = text("en-US"); empty_name = text(""); name_buf = (uptr)calloc(1, 1024);
  friends_obj = older ? object("IFriends", 39, 0) : object("IFriends", 41, friends); matchmaking_obj = object("IMatchmaking", 34, matchmaking);
  const char *stats_150[35]; memcpy(stats_150, stats, 7 * sizeof *stats); memcpy(stats_150 + 7, stats + 10, 28 * sizeof *stats);
  stats_obj = old ? object("IStats", 35, stats_150) : object("IStats", 38, stats);
  utils_obj = object("IUtils", 10, utils); storage_obj = object("IStorage", 20, storage); apps_obj = old ? object("IApps", 4, apps_150) : object("IApps", 7, apps);
  logger_obj = object("ILogger", 7, logger); registrar_obj = object("IListenerRegistrar", 3, registrar);
  user_obj = older ? object("IUser", 28, user_139) : old ? object("IUser", 31, user_150) : object("IUser", 38, user);
}

// (const InitOptions &): clientID, clientSecret, configFilePath, ... Only the first is read, for the storage's folder:
// no client is asked, and the secret is not looked at
IMP(galaxy64, Init) {
  last_error = 0;
  pthread_mutex_lock(&lock); objects(); initialised = 1; signing_in = 0; files_at(ARG(0) && M64(ARG(0)) ? GSTR(M64(ARG(0))) : 0); pthread_mutex_unlock(&lock);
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
// (this, bool requireOnline, uint32_t timeout, IAuthListener *); in 1.150 (this, bool requireOnline, IAuthListener *)
IMP(galaxy64, IUser_SignInGalaxy) {
  last_error = 0;
  pthread_mutex_lock(&lock); signing_in = 1; sign_in_listener = sdk < SDK_1_152_10 ? ARG(2) : ARG(3); pthread_mutex_unlock(&lock);
}

// ---- what only a signed-in user has: refused ----
// What a trace says was asked, and the answer: a number, false or nothing; a text; an id (its place is ARG(1)); a text
// copied (..., char *buffer, uint32_t length, ...), the buffer the nth argument
static void refused(const char *what) { last_error = unauthorized_obj; if (rt_trace) rt_log("galaxy64: %s: nobody is signed in", what); }
#define NOTHING() do { refused(__func__ + 13); RET(0); } while (0)   // (imp_galaxy64_...)
#define NO_TEXT() do { refused(__func__ + 13); RET(empty_name); } while (0)
#define NOBODY() do { u64 out = ARG(1); refused(__func__ + 13); M64(out) = 0; RET(out); } while (0)
#define NO_COPY(n) do { refused(__func__ + 13); if (ARG(n) && (u32)ARG((n) + 1)) M8(ARG(n)) = 0; } while (0)
static void zero32(u64 p) { if (p) M32(p) = 0; }

IMP(galaxy64, IUser_RequestEncryptedAppTicket) { NOTHING(); }
IMP(galaxy64, IUser_GetEncryptedAppTicket) { refused(__func__ + 13); zero32(ARG(3)); }   // (this, void *ticket, uint32_t max, uint32_t &size)

IMP(galaxy64, IFriends_RequestUserInformation) { NOTHING(); }
IMP(galaxy64, IFriends_IsUserInformationAvailable) { NOTHING(); }
IMP(galaxy64, IFriends_GetPersonaName) { NO_TEXT(); }
IMP(galaxy64, IFriends_GetPersonaState) { NOTHING(); }         // PERSONA_STATE_OFFLINE
IMP(galaxy64, IFriends_GetFriendPersonaName) { NO_TEXT(); }
IMP(galaxy64, IFriends_GetFriendPersonaState) { NOTHING(); }
IMP(galaxy64, IFriends_GetFriendAvatarImageID) { NOTHING(); }
IMP(galaxy64, IFriends_RequestFriendList) { NOTHING(); }
IMP(galaxy64, IFriends_IsFriend) { NOTHING(); }
IMP(galaxy64, IFriends_GetFriendCount) { NOTHING(); }
IMP(galaxy64, IFriends_GetFriendByIndex) { NOBODY(); }
IMP(galaxy64, IFriends_SetRichPresence) { NOTHING(); }
IMP(galaxy64, IFriends_ClearRichPresence) { NOTHING(); }
IMP(galaxy64, IFriends_RequestRichPresence) { NOTHING(); }
IMP(galaxy64, IFriends_GetRichPresence) { NO_TEXT(); }
IMP(galaxy64, IFriends_GetRichPresenceCount) { NOTHING(); }
IMP(galaxy64, IFriends_GetRichPresenceByIndex) {   // (this, uint32_t index, char *key, uint32_t, char *value, uint32_t, GalaxyID)
  refused(__func__ + 13);
  if (ARG(2) && (u32)ARG(3)) M8(ARG(2)) = 0;
  if (ARG(4) && (u32)ARG(5)) M8(ARG(4)) = 0;
}
IMP(galaxy64, IFriends_ShowOverlayInviteDialog) { NOTHING(); }
IMP(galaxy64, IFriends_SendInvitation) { NOTHING(); }

IMP(galaxy64, IMatchmaking_CreateLobby) { NOTHING(); }
IMP(galaxy64, IMatchmaking_RequestLobbyList) { NOTHING(); }
IMP(galaxy64, IMatchmaking_AddRequestLobbyListStringFilter) { NOTHING(); }
IMP(galaxy64, IMatchmaking_AddRequestLobbyListNumericalFilter) { NOTHING(); }
IMP(galaxy64, IMatchmaking_AddRequestLobbyListNearValueFilter) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyByIndex) { NOBODY(); }
IMP(galaxy64, IMatchmaking_JoinLobby) { NOTHING(); }
IMP(galaxy64, IMatchmaking_LeaveLobby) { NOTHING(); }
IMP(galaxy64, IMatchmaking_SetMaxNumLobbyMembers) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetMaxNumLobbyMembers) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetNumLobbyMembers) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyMemberByIndex) { NOBODY(); }
IMP(galaxy64, IMatchmaking_SetLobbyJoinable) { NOTHING(); }
IMP(galaxy64, IMatchmaking_RequestLobbyData) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyData) { NO_TEXT(); }
IMP(galaxy64, IMatchmaking_SetLobbyData) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyDataCount) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyDataByIndex) {   // (this, GalaxyID, uint32_t index, char *key, uint32_t, char *value, uint32_t)
  refused(__func__ + 13);
  if (ARG(3) && (u32)ARG(4)) M8(ARG(3)) = 0;
  if (ARG(5) && (u32)ARG(6)) M8(ARG(5)) = 0;
  RET(0);
}
IMP(galaxy64, IMatchmaking_DeleteLobbyData) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyMemberData) { NO_TEXT(); }
IMP(galaxy64, IMatchmaking_SetLobbyMemberData) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyOwner) { NOBODY(); }
IMP(galaxy64, IMatchmaking_SendLobbyMessage) { NOTHING(); }
IMP(galaxy64, IMatchmaking_GetLobbyMessage) {   // (this, GalaxyID, uint32_t message, GalaxyID &sender, char *text, uint32_t)
  refused(__func__ + 13); if (ARG(3)) M64(ARG(3)) = 0; if (ARG(4) && (u32)ARG(5)) M8(ARG(4)) = 0; RET(0);
}

// ---- IStorage: the files of the app's storage, on this machine ----
// They are ordinary files under FILES below the client id Init was given, kept between runs like all of C:\Users
// (docs/spec/platforms/windows.md#what-is-kept). A file is written whole under a name in the profile's Temp, which is not
// kept, and then renamed: a run that is cut off leaves the save it had, and no half of one.
static pthread_mutex_t files_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCAL "C:\\Users\\player\\AppData\\Local\\"
#define PART LOCAL "Temp\\galaxy64-storage.tmp"
enum { NAME_MAX_BYTES = 640, PART_MAX_BYTES = 255 };
static char files_dir[256];          // "" until Init gives a client id
static char **names; static u32 n_names; static int listed;   // what GetFileCount counted last, for the index methods

// The client id becomes a folder's name, so it must be able to be one
static void files_at(const char *client_id) {
  size_t n = client_id ? strlen(client_id) : 0;
  files_dir[0] = 0; listed = 0;
  for (size_t i = 0; i < n; i++) if (!isalnum((u8)client_id[i]) && client_id[i] != '-' && client_id[i] != '_') n = 0;
  if (n && n <= 64) snprintf(files_dir, sizeof files_dir, LOCAL "GOG.com\\Galaxy\\Applications\\%s\\Storage\\Shared\\Files", client_id);
}
static int utf8(const u8 *s) {
  while (*s) {
    int n = *s < 0x80 ? 0 : *s >= 0xC2 && *s < 0xE0 ? 1 : (*s & 0xF0) == 0xE0 ? 2 : *s >= 0xF0 && *s < 0xF5 ? 3 : -1;
    if (n < 0 || (*s == 0xE0 && s[1] < 0xA0) || (*s == 0xED && s[1] > 0x9F) || (*s == 0xF0 && s[1] < 0x90) || (*s == 0xF4 && s[1] > 0x8F)) return 0;
    for (s++; n; n--, s++) if ((*s & 0xC0) != 0x80) return 0;
  }
  return 1;
}
// A part of a name that Windows gives to a device, with or without an extension
static int device_name(const char *p, size_t n) {
  static const char *const dev[] = {"con", "prn", "aux", "nul"};
  const char *dot = memchr(p, '.', n); if (dot) n = (size_t)(dot - p);
  while (n && p[n - 1] == ' ') n--;
  if (n == 3) for (int i = 0; i < 4; i++) if (!strncasecmp(p, dev[i], 3)) return 1;
  return n == 4 && (!strncasecmp(p, "com", 3) || !strncasecmp(p, "lpt", 3)) && p[3] >= '1' && p[3] <= '9';
}
// FileWrite's rule for a name: a relative path, slashes between its parts, valid UTF-8, every part portable
static int name_ok(const char *name) {
  size_t all = name ? strlen(name) : 0;
  if (!all || all > NAME_MAX_BYTES || !utf8((const u8 *)name)) return 0;
  for (const char *p = name;; p++) {
    size_t n = strcspn(p, "/");
    if (!n || n > PART_MAX_BYTES || p[n - 1] == '.' || p[n - 1] == ' ' || device_name(p, n)) return 0;   // (".", ".." and an absolute path's empty first part too)
    for (size_t i = 0; i < n; i++) if ((u8)p[i] < 32 || p[i] == 127 || strchr("<>:\"\\|?*", p[i])) return 0;
    p += n; if (!*p) return 1;
  }
}
// The file `arg` names, in full; 0 with the error set when it names none
static int file_path(u64 arg, char *full, size_t cap) {
  const char *name = arg ? GSTR(arg) : 0;
  last_error = 0;
  if (!name_ok(name)) { last_error = invalid_argument_obj; if (rt_trace) rt_log("galaxy64: IStorage: not a file's name: %s", name ? name : "NULL"); return 0; }
  if (!files_dir[0]) { last_error = runtime_error_obj; return 0; }
  snprintf(full, cap, "%s\\%s", files_dir, name);
  return 1;
}
static void folders_of(const char *full) {
  char d[1024]; snprintf(d, sizeof d, "%s", full);
  for (char *p = d + 3; *p; p++) if (*p == '\\' || *p == '/') { char was = *p; *p = 0; vfs_mkdir(d); *p = was; }
}
// (this, const char *name, const void *data, uint32_t size)
IMP(galaxy64, IStorage_FileWrite) {
  char full[1024]; u32 size = (u32)ARG(3), e = 0; if (!file_path(ARG(1), full, sizeof full)) return;
  if (size && !ARG(2)) { last_error = invalid_argument_obj; return; }
  pthread_mutex_lock(&files_lock);
  folders_of(full); folders_of(PART);
  VFile *f = vfs_open(PART, 0x40000000u, 2, &e);
  if (f) {
    s64 wrote = size ? vfs_write(f, GP(ARG(2)), size) : 0; vfs_close(f);
    e = wrote == (s64)size ? vfs_rename(PART, full, 1) : 112;   // (ERROR_DISK_FULL: the file there was stays)
    if (e) vfs_remove(PART, 0);
  }
  pthread_mutex_unlock(&files_lock);
  if (!f || e) last_error = runtime_error_obj;
  if (rt_trace) rt_log("galaxy64: IStorage::FileWrite %s, %u bytes: %s", GSTR(ARG(1)), size, last_error ? "not written" : "written");
}
// (this, const char *name, void *data, uint32_t size): as many bytes as there are and fit
IMP(galaxy64, IStorage_FileRead) {
  char full[1024]; u32 e = 0; s64 got = 0; if (!file_path(ARG(1), full, sizeof full)) { RET(0); return; }
  if (ARG(3) && !ARG(2)) { last_error = invalid_argument_obj; RET(0); return; }
  pthread_mutex_lock(&files_lock);
  VFile *f = vfs_stat(full, 0) == 1 ? vfs_open(full, 0x80000000u, 3, &e) : 0;
  if (f) { got = (u32)ARG(3) ? vfs_read(f, GP(ARG(2)), (u32)ARG(3)) : 0; vfs_close(f); }
  pthread_mutex_unlock(&files_lock);
  if (!f) last_error = runtime_error_obj;
  if (rt_trace) rt_log("galaxy64: IStorage::FileRead %s: %lld bytes%s", GSTR(ARG(1)), (long long)got, f ? "" : ", no such file");
  RET(got > 0 ? (u32)got : 0);
}
IMP(galaxy64, IStorage_FileDelete) {   // (this, const char *name)
  char full[1024]; if (!file_path(ARG(1), full, sizeof full)) return;
  pthread_mutex_lock(&files_lock); if (vfs_remove(full, 0)) last_error = runtime_error_obj; pthread_mutex_unlock(&files_lock);
}
IMP(galaxy64, IStorage_FileExists) {   // (this, const char *name): a missing file is an answer, no error
  char full[1024]; RET(file_path(ARG(1), full, sizeof full) && vfs_stat(full, 0) == 1);
}
IMP(galaxy64, IStorage_GetFileSize) {   // (this, const char *name)
  char full[1024]; u64 size = 0; if (!file_path(ARG(1), full, sizeof full)) { RET(0); return; }
  if (vfs_stat(full, &size) != 1) { last_error = runtime_error_obj; size = 0; }
  RET((u32)size);
}
IMP(galaxy64, IStorage_GetFileTimestamp) {   // (this, const char *name): seconds since 1970
  char full[1024]; u64 t = 0; if (!file_path(ARG(1), full, sizeof full)) { RET(0); return; }
  if (vfs_stat(full, 0) == 1) t = vfs_time(full); else last_error = runtime_error_obj;
  RET(t > 116444736000000000ull ? (u32)((t - 116444736000000000ull) / 10000000) : 0);
}
// The files below the storage's folder, by name: a file in a folder there is "folder/file"
typedef struct { const char *below; char **sub; u32 n_sub; } Listing;
static void listed_one(void *ctx, const char *name, int dir, u64 size) {
  (void)size; Listing *l = ctx; size_t n = strlen(l->below) + strlen(name) + 2;
  char *s = malloc(n); snprintf(s, n, "%s%s%s", l->below, l->below[0] ? "/" : "", name);
  char ***to = dir ? &l->sub : &names; u32 *count = dir ? &l->n_sub : &n_names;
  *to = realloc(*to, sizeof(char *) * (*count + 1)); (*to)[(*count)++] = s;
}
static void list_below(const char *below) {
  char full[1024]; if ((size_t)snprintf(full, sizeof full, "%s%s%s", files_dir, below[0] ? "\\" : "", below) >= sizeof full) return;
  Listing l = {below, 0, 0}; vfs_list(full, listed_one, &l);
  for (u32 i = 0; i < l.n_sub; i++) { list_below(l.sub[i]); free(l.sub[i]); }
  free(l.sub);
}
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void list_files(void) {
  for (u32 i = 0; i < n_names; i++) free(names[i]);
  n_names = 0; listed = 1;
  if (files_dir[0]) list_below("");
  if (n_names) qsort(names, n_names, sizeof *names, by_name);
}
IMP(galaxy64, IStorage_GetFileCount) {
  last_error = 0;
  pthread_mutex_lock(&files_lock); list_files(); u32 n = n_names; pthread_mutex_unlock(&files_lock);
  if (rt_trace) rt_log("galaxy64: IStorage::GetFileCount: %u", n);
  RET(n);
}
// The name at `index` of the files GetFileCount counted last (so a loop over them may delete them), into to[cap]: 1
static int name_at(u32 index, char *to, size_t cap) {
  int ok = 0; last_error = 0;
  pthread_mutex_lock(&files_lock);
  if (!listed) list_files();
  if (index < n_names && strlen(names[index]) < cap) { strcpy(to, names[index]); ok = 1; }
  pthread_mutex_unlock(&files_lock);
  if (!ok) { last_error = invalid_argument_obj; if (cap) to[0] = 0; }
  return ok;
}
IMP(galaxy64, IStorage_GetFileNameByIndex) { name_at((u32)ARG(1), GSTR(name_buf), 1024); RET(name_buf); }   // (this, uint32_t index)
IMP(galaxy64, IStorage_GetFileNameCopyByIndex) {   // (this, uint32_t index, char *buffer, uint32_t length): a buffer too short gets ""
  if (!ARG(2) || !(u32)ARG(3)) { last_error = invalid_argument_obj; return; }
  name_at((u32)ARG(1), GSTR(ARG(2)), (u32)ARG(3));
}

// ---- IStats: a user's statistics and achievements, the leaderboards ----
IMP(galaxy64, IStats_RequestUserStatsAndAchievements) { NOTHING(); }
IMP(galaxy64, IStats_GetStatInt) { NOTHING(); }
IMP(galaxy64, IStats_GetStatFloat) { refused(__func__ + 13); FRET(0); }
IMP(galaxy64, IStats_SetStatInt) { NOTHING(); }
IMP(galaxy64, IStats_SetStatFloat) { NOTHING(); }
IMP(galaxy64, IStats_UpdateAvgRateStat) { NOTHING(); }
IMP(galaxy64, IStats_GetAchievementsNumber) { NOTHING(); }
IMP(galaxy64, IStats_GetAchievementName) { NO_TEXT(); }
IMP(galaxy64, IStats_GetAchievementNameCopy) { NO_COPY(2); }
IMP(galaxy64, IStats_GetAchievement) { refused(__func__ + 13); if (ARG(2)) M8(ARG(2)) = 0; zero32(ARG(3)); }   // (this, name, bool &unlocked, uint32_t &time, GalaxyID)
IMP(galaxy64, IStats_SetAchievement) { NOTHING(); }
IMP(galaxy64, IStats_ClearAchievement) { NOTHING(); }
IMP(galaxy64, IStats_StoreStatsAndAchievements) { NOTHING(); }
IMP(galaxy64, IStats_ResetStatsAndAchievements) { NOTHING(); }
IMP(galaxy64, IStats_GetAchievementDisplayName) { NO_TEXT(); }
IMP(galaxy64, IStats_GetAchievementDisplayNameCopy) { NO_COPY(2); }
IMP(galaxy64, IStats_GetAchievementDescription) { NO_TEXT(); }
IMP(galaxy64, IStats_GetAchievementDescriptionCopy) { NO_COPY(2); }
IMP(galaxy64, IStats_IsAchievementVisible) { NOTHING(); }
IMP(galaxy64, IStats_IsAchievementVisibleWhileLocked) { NOTHING(); }
IMP(galaxy64, IStats_RequestLeaderboards) { NOTHING(); }
IMP(galaxy64, IStats_GetLeaderboardDisplayName) { NO_TEXT(); }
IMP(galaxy64, IStats_GetLeaderboardDisplayNameCopy) { NO_COPY(2); }
IMP(galaxy64, IStats_GetLeaderboardSortMethod) { NOTHING(); }
IMP(galaxy64, IStats_GetLeaderboardDisplayType) { NOTHING(); }
IMP(galaxy64, IStats_RequestLeaderboardEntriesGlobal) { NOTHING(); }
IMP(galaxy64, IStats_RequestLeaderboardEntriesAroundUser) { NOTHING(); }
IMP(galaxy64, IStats_RequestLeaderboardEntriesForUsers) { NOTHING(); }
IMP(galaxy64, IStats_GetRequestedLeaderboardEntry) {   // (this, uint32_t index, uint32_t &rank, int32_t &score, GalaxyID &user)
  refused(__func__ + 13); zero32(ARG(2)); zero32(ARG(3)); if (ARG(4)) M64(ARG(4)) = 0;
}
IMP(galaxy64, IStats_GetRequestedLeaderboardEntryWithDetails) {   // (this, index, &rank, &score, void *details, uint32_t, uint32_t &size, GalaxyID &user)
  refused(__func__ + 13); zero32(ARG(2)); zero32(ARG(3)); zero32(ARG(6)); if (ARG(7)) M64(ARG(7)) = 0;
}
IMP(galaxy64, IStats_SetLeaderboardScore) { NOTHING(); }
IMP(galaxy64, IStats_SetLeaderboardScoreWithDetails) { NOTHING(); }
IMP(galaxy64, IStats_GetLeaderboardEntryCount) { NOTHING(); }
IMP(galaxy64, IStats_FindLeaderboard) { NOTHING(); }
IMP(galaxy64, IStats_FindOrCreateLeaderboard) { NOTHING(); }
IMP(galaxy64, IStats_RequestUserTimePlayed) { NOTHING(); }
IMP(galaxy64, IStats_GetUserTimePlayed) { NOTHING(); }

// ---- IUtils ----
IMP(galaxy64, IUtils_GetImageSize) { last_error = invalid_argument_obj; zero32(ARG(2)); zero32(ARG(3)); }   // (this, uint32_t image, int32_t &width, int32_t &height)
IMP(galaxy64, IUtils_GetImageRGBA) { last_error = invalid_argument_obj; }
IMP(galaxy64, IUtils_ShowOverlayWithWebPage) { last_error = invalid_state_obj; }
IMP(galaxy64, IUtils_GetOverlayState) { last_error = 0; RET(1); }

// ---- ILogger (this, const char *format, ...) ----
static void logged(Cpu *c, const char *level) {
  last_error = 0; const char *f = ARG(1) ? GSTR(ARG(1)) : "";
  if (rt_trace) rt_log("galaxy64: the app's log, %s: %s", level, !strcmp(f, "%s") && ARG(2) ? GSTR(ARG(2)) : f);
}
IMP(galaxy64, ILogger_Trace) { logged(c, "trace"); }
IMP(galaxy64, ILogger_Debug) { logged(c, "debug"); }
IMP(galaxy64, ILogger_Info) { logged(c, "info"); }
IMP(galaxy64, ILogger_Warning) { logged(c, "warning"); }
IMP(galaxy64, ILogger_Error) { logged(c, "error"); }
IMP(galaxy64, ILogger_Fatal) { logged(c, "fatal"); }

// ---- IError (this) ----
IMP(galaxy64, IError_GetName) { RET(M64(ARG(0) + 16)); }
IMP(galaxy64, IError_GetMsg) { RET(M64(ARG(0) + 24)); }
IMP(galaxy64, IError_GetType) { RET(M64(ARG(0) + 8)); }

// ---- IApps (this, ProductID: 64 bits) ----
IMP(galaxy64, IApps_GetCurrentGameLanguage) { last_error = 0; RET(language); }
// (char *buffer, uint32_t length, ProductID)
IMP(galaxy64, IApps_GetCurrentGameLanguageCopy) {
  const char *s = GSTR(language); u32 n = (u32)strlen(s) + 1; last_error = 0;
  if (!ARG(1) || (u32)ARG(2) < n) { last_error = invalid_argument_obj; return; }
  memcpy(GSTR(ARG(1)), s, n);
}
// (ProductID): what is installed and owned is the client's to say, and there is none: no
IMP(galaxy64, IApps_IsDlcInstalled) { last_error = 0; if (rt_trace) rt_log("galaxy64: IsDlcInstalled(%llu): no client here to say so", (unsigned long long)ARG(1)); RET(0); }
IMP(galaxy64, IApps_GetCurrentGameLanguageCode) { last_error = 0; RET(language_code); }
