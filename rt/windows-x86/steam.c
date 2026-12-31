// SPDX-License-Identifier: GPL-2.0-or-later
// Steam's API (steam_api.dll) for a game that will not start without it, for apps whose recipe says the runtime answers
// for it ([dll] "steam_api.dll" = "builtin", libraries = ["steam"]). It does one thing of Steam's, and passes that on:
// - SteamInternal_SteamAPI_Init, or an older game's SteamAPI_Init, asks the host, and the host asks the Steam client
//   running on the same computer, whether it accepts the account signed in to it for this app (host_steam_app:
//   docs/spec/host.md#steam). It is the question Steam's own DLL asks. Only that client's yes is a yes. The app is the
//   one the image's recipe names beside the sha256 of the game's files, not one the game or its folder says (a
//   steam_appid.txt is not read), and nothing here or in an SW_* variable answers in Steam's place. Without a yes the
//   game is told so, as Steam's DLL tells it.
// - Everything else is as offline: ISteamUser::BLoggedOn is false and the user has no id, so a game asks for no
//   Workshop item; achievements and statistics are not kept, and Steam's cloud holds no file: each says it failed.
// The functions are those four games import: Shadow Warrior Classic Redux (SDK 1.62), Duke Nukem 3D: Megaton Edition (an
// SDK of 2014), Super Hexagon (one of 2013) and Volgarr the Viking (one of 2015), and of the interfaces the methods they
// call without a network. An
// older DLL has a function for each interface (SteamUser()), and only that DLL knows of which version: its bytes name
// them, so the game's own steam_api.dll, beside the exe, is read for them. It says nothing else here. Every other method
// is a named slot that stops the run when it is called, since nothing here knows its arguments, and so does an interface
// of a version not listed below.
// From the Steamworks headers (SDK 1.62) and Proton's lsteamclient, which passes a Windows game's calls to a Linux Steam:
// - The functions are cdecl. SteamInternal_SteamAPI_Init(versions, SteamErrMsg *: 1024 bytes) returns 0 for success,
//   1 a failure, 2 no Steam client, 3 the client is too old.
// - SteamInternal_ContextInit(p): p[0] is a function, p[1] a counter, p + 2 an interface's pointer. When the API was
//   started or ended since p[1], the function is called with p + 2 (it asks SteamInternal_FindOrCreateUserInterface).
// - SteamInternal_FindOrCreateUserInterface(HSteamUser, version): the headers give SteamAPI_GetHSteamUser()'s user, and
//   0 for ISteamUtils, which is no user's.
// - The older SDKs: SteamAPI_RestartAppIfNecessary(app) says true when Steam did not start the game, which then ends (Steam
//   starts it again). SteamAPI_Init() returns a bool. SteamUser() and its like return the interface's pointer, of the one
//   version that DLL was built with, NULL before the start. A CCallbackBase is its table, a byte of flags (1: it is
//   registered) and the callback's number; its destructor calls SteamAPI_UnregisterCallback only when the flag is set.
// - An interface's methods are thiscall: `this` in ECX, the arguments on the stack, removed by the method.
#include "../rt.h"
#include "../vfs.h"

HOST("steam_app") u32 host_steam_app(void); // the image's Steam app when the Steam client on this computer accepts the account signed in to it for that app, else 0 (no app named, no Steam, a refusal, an error, no reply); asked at each call, nothing kept

void rt_import_set_pop(u64 addr, int bytes);            // process.c
u64 rt_method_import(const char *dll, const char *name);

typedef struct { const char *name; unsigned slot; int bytes; } Method;
typedef struct { const char *version, *iface; unsigned slots; const Method *m; unsigned count; u32 object; int of_no_user, told; } Interface;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static u32 app, turn;                                    // the app Steam accepted (0: not started), and how often that changed

#define COUNT(a) (sizeof(a) / sizeof *(a))
static const Method user[] = {{"BLoggedOn", 1, 0}, {"GetSteamID", 2, 4}};
static const Method friends[] = {{"ActivateGameOverlayToWebPage", 30, 8}};
static const Method stats[] = {{"GetStat", 1, 8}, {"SetStat", 3, 8}, {"SetAchievement", 6, 4}, {"StoreStats", 9, 0}, {"IndicateAchievementProgress", 12, 12}};
static const Method storage[] = {{"FileWrite", 0, 12}, {"FileRead", 1, 12}, {"FileDelete", 6, 4}, {"FileExists", 13, 4}, {"GetFileSize", 15, 4}, {"IsCloudEnabledForAccount", 21, 0}, {"IsCloudEnabledForApp", 22, 0}};
static const Method utils[] = {{"SetOverlayNotificationPosition", 10, 4}};
// the SDKs of 2014 and 2015: the same methods at other places, and a web page of the overlay without its mode
static const Method friends014[] = {{"GetPersonaName", 0, 0}, {"GetFriendPersonaName", 7, 8}, {"ActivateGameOverlay", 22, 4}, {"ActivateGameOverlayToWebPage014", 24, 4}};
static const Method friends015[] = {{"GetFriendPersonaName", 7, 8}, {"ActivateGameOverlayToUser", 29, 12}};
static const Method stats011[] = {{"GetStat", 2, 8}, {"SetStat", 4, 8}, {"GetAchievement", 6, 8}, {"SetAchievement", 7, 4}, {"StoreStats", 10, 0}, {"IndicateAchievementProgress", 13, 12}, {"RequestUserStats", 16, 8},
  {"FindOrCreateLeaderboard", 22, 12}, {"FindLeaderboard", 23, 4}, {"GetLeaderboardEntryCount", 25, 8}, {"DownloadLeaderboardEntries", 28, 20},
  {"DownloadLeaderboardEntriesForUsers", 29, 16}, {"GetDownloadedLeaderboardEntry", 30, 24}, {"UploadLeaderboardScore", 31, 24}};
static const Method shots002[] = {{"WriteScreenshot", 0, 16}, {"HookScreenshots", 3, 4}};
static const Method storage012[] = {{"FileWrite", 0, 12}, {"FileRead", 1, 12}, {"FileDelete", 3, 4}, {"FileExists", 10, 4}, {"GetFileSize", 12, 4}, {"IsCloudEnabledForAccount", 18, 0}, {"IsCloudEnabledForApp", 19, 0}};
static const Method net[] = {{"SendP2PPacket", 0, 24}, {"IsP2PPacketAvailable", 1, 8}, {"ReadP2PPacket", 2, 20}, {"CloseP2PSessionWithUser", 4, 8}};
static const Method lobbies[] = {{"RequestLobbyList", 4, 0}, {"CreateLobby", 13, 8}};
static Interface interfaces[] = {
  {"SteamUser023", "ISteamUser", 33, user, COUNT(user), 0},
  {"SteamFriends017", "ISteamFriends", 80, friends, COUNT(friends), 0},
  {"STEAMUSERSTATS_INTERFACE_VERSION013", "ISteamUserStats", 44, stats, COUNT(stats), 0},
  {"STEAMREMOTESTORAGE_INTERFACE_VERSION016", "ISteamRemoteStorage", 59, storage, COUNT(storage), 0},
  {"STEAMUGC_INTERFACE_VERSION020", "ISteamUGC", 94, 0, 0, 0},
  {"SteamUtils010", "ISteamUtils", 39, utils, COUNT(utils), 0, 1},
  {"SteamUser017", "ISteamUser", 24, user, COUNT(user), 0},
  {"SteamFriends014", "ISteamFriends", 64, friends014, COUNT(friends014), 0},
  {"SteamUser018", "ISteamUser", 25, user, COUNT(user), 0},
  {"SteamFriends015", "ISteamFriends", 72, friends015, COUNT(friends015), 0},
  {"STEAMSCREENSHOTS_INTERFACE_VERSION002", "ISteamScreenshots", 7, shots002, COUNT(shots002), 0},
  {"STEAMUSERSTATS_INTERFACE_VERSION011", "ISteamUserStats", 43, stats011, COUNT(stats011), 0},
  {"STEAMREMOTESTORAGE_INTERFACE_VERSION012", "ISteamRemoteStorage", 52, storage012, COUNT(storage012), 0},
  {"STEAMUGC_INTERFACE_VERSION002", "ISteamUGC", 31, 0, 0, 0},
  {"SteamUtils007", "ISteamUtils", 26, utils, COUNT(utils), 0, 1},
  {"SteamNetworking005", "ISteamNetworking", 22, net, COUNT(net), 0},
  {"SteamMatchMaking009", "ISteamMatchmaking", 38, lobbies, COUNT(lobbies), 0},
};
// An interface's object: its methods in `m` are the runtime's (IMP(steam_api, <iface>_<name>)), the rest stop the run
static u32 object(const Interface *f) {
  u32 *vt = calloc(f->slots, 4), *o = calloc(2, 4);
  for (unsigned i = 0; i < f->slots; i++) { char full[96]; snprintf(full, sizeof full, "steam_api.dll!%s#%u", f->version, i); vt[i] = (u32)rt_stub_import(full); }
  for (unsigned i = 0; i < f->count; i++) {
    char name[96]; snprintf(name, sizeof name, "%s_%s", f->iface, f->m[i].name);
    u64 a = rt_method_import("steam_api", name); if (!a) rt_fatal("steam_api.dll: no %s", name);
    rt_import_set_pop(a, f->m[i].bytes); vt[f->m[i].slot] = (u32)a;
  }
  o[0] = (u32)(uptr)vt;
  return (u32)(uptr)o;
}

static u32 now(const u32 *v) { u32 x; pthread_mutex_lock(&lock); x = *v; pthread_mutex_unlock(&lock); return x; }
// Whether the API is started, asking the host when it is not: the one place that starts it
static int start(void) {
  u32 on = now(&app);
  if (!on) {
    on = host_steam_app();
    pthread_mutex_lock(&lock); if (on && !app) { app = on; turn++; } pthread_mutex_unlock(&lock);
  }
  if (!on) rt_log("steam_api: the game was told that Steam did not start: only a yes of the Steam client on this computer starts it");
  return on != 0;
}
// (versions, SteamErrMsg *)
IMP(steam_api, SteamInternal_SteamAPI_Init) {
  u32 err = (u32)ARG(1); int on = start();
  if (err) snprintf(GSTR(err), 1024, "%s", on ? "" : "The Steam client on this computer did not accept this app");
  RET(on ? 0 : 1);
}
IMP(steam_api, SteamAPI_Init) { RET(start()); }
// (the app the game says it is, which is not what is asked about): false only with Steam's yes, so that a game which asks
// no more than this has it too. It starts nothing: SteamAPI_Init asks again
IMP(steam_api, SteamAPI_RestartAppIfNecessary) {
  u32 yes = host_steam_app();
  if (!yes) rt_log("steam_api: the game was told to end and let Steam start it: the Steam client on this computer did not accept it");
  RET(!yes);
}
IMP(steam_api, SteamAPI_Shutdown) { pthread_mutex_lock(&lock); if (app) { app = 0; turn++; } pthread_mutex_unlock(&lock); }
IMP(steam_api, SteamAPI_GetHSteamUser) { RET(now(&app) ? 1 : 0); }
IMP(steam_api, SteamInternal_ContextInit) {
  u32 p = (u32)ARG(0), t = now(&turn);
  if (M32(p + 4) != t) { rt_guest_call(c, M32(p), p + 8, 0, 0, 0); M32(p + 4) = t; }
  RET(p + 8);
}
static Interface *known(const char *v) {
  for (unsigned i = 0; i < COUNT(interfaces); i++) if (!strcmp(interfaces[i].version, v)) return &interfaces[i];
  rt_fatal("steam_api.dll: the interface %s is not known here (rt/windows-x86/steam.c)", v);
}
static u32 given(Interface *f) { pthread_mutex_lock(&lock); if (!f->object) f->object = object(f); u32 o = f->object; pthread_mutex_unlock(&lock); return o; }
// (HSteamUser, version)
IMP(steam_api, SteamInternal_FindOrCreateUserInterface) {
  if (!now(&app)) { RET(0); return; }
  const char *v = ARG(1) ? GSTR(ARG(1)) : ""; Interface *f = known(v);
  if (ARG(0) == 1 || (f->of_no_user && !ARG(0))) { RET(given(f)); return; }
  pthread_mutex_lock(&lock); int say = !f->told; f->told = 1; pthread_mutex_unlock(&lock);
  if (say) rt_log("steam_api: %s asked for the user %u, who is not there", v, (u32)ARG(0));   // (once for each interface)
  RET(0);
}
// An older DLL's functions, one for each interface, and how the names of the interface's versions begin (three digits follow)
enum { USER, FRIENDS, STATS, STORAGE, UGC, UTILS, NETWORKING, MATCHMAKING, SCREENSHOTS, FACES };
static const char *const face_name[FACES] = {"SteamUser", "SteamFriends", "STEAMUSERSTATS_INTERFACE_VERSION", "STEAMREMOTESTORAGE_INTERFACE_VERSION", "STEAMUGC_INTERFACE_VERSION",
  "SteamUtils", "SteamNetworking", "SteamMatchMaking", "STEAMSCREENSHOTS_INTERFACE_VERSION"};
static Interface *faces[FACES];
static int word(u8 b) { return isalnum(b) || b == '_'; }
// The version the game's own steam_api.dll gives: the one such name in its bytes. None, or two, stops the run: a table of
// another version has other methods in the same places
static Interface *of_dll(int i) {
  char path[600], v[64] = ""; const char *d = vfs_title_dir(); u32 err = 0;
  snprintf(path, sizeof path, "%s%s\\steam_api.dll", d ? "C:\\" : "C:\\title", d ? d : "");
  for (char *q = path; *q; q++) if (*q == '/') *q = '\\';
  VFile *f = vfs_open(path, 0x80000000u, 3, &err);   // GENERIC_READ, OPEN_EXISTING
  if (!f) rt_fatal("steam_api.dll: the game's own file says which %s it gives, and %s cannot be read (error %u)", face_name[i], path, err);
  size_t size = (size_t)vfs_size(f), n = strlen(face_name[i]), k = n + 3; u8 *b = malloc(size + 1);
  if (!b || vfs_read_at(f, 0, b, size) != (s64)size) rt_fatal("steam_api.dll: %s cannot be read whole", path);
  vfs_close(f);
  for (size_t a = 0; a + k <= size; a++) {
    if (memcmp(b + a, face_name[i], n) || !isdigit(b[a + n]) || !isdigit(b[a + n + 1]) || !isdigit(b[a + n + 2]) || (a && word(b[a - 1])) || (a + k < size && word(b[a + k]))) continue;
    if (v[0] && memcmp(v, b + a, k)) rt_fatal("steam_api.dll: %s names two versions, %s and %.*s", path, v, (int)k, (const char *)b + a);
    memcpy(v, b + a, k); v[k] = 0;
  }
  free(b);
  if (!v[0]) rt_fatal("steam_api.dll: %s names no version of %s", path, face_name[i]);
  return known(v);
}
static u32 face(int i) {   // NULL before a yes
  if (!now(&app)) return 0;
  pthread_mutex_lock(&lock); Interface *f = faces[i]; pthread_mutex_unlock(&lock);
  if (!f) { f = of_dll(i); pthread_mutex_lock(&lock); faces[i] = f; pthread_mutex_unlock(&lock); }
  return given(f);
}
IMP(steam_api, SteamUser) { RET(face(USER)); }
IMP(steam_api, SteamFriends) { RET(face(FRIENDS)); }
IMP(steam_api, SteamUserStats) { RET(face(STATS)); }
IMP(steam_api, SteamRemoteStorage) { RET(face(STORAGE)); }
IMP(steam_api, SteamUGC) { RET(face(UGC)); }
IMP(steam_api, SteamUtils) { RET(face(UTILS)); }
IMP(steam_api, SteamNetworking) { RET(face(NETWORKING)); }
IMP(steam_api, SteamMatchmaking) { RET(face(MATCHMAKING)); }
IMP(steam_api, SteamScreenshots) { RET(face(SCREENSHOTS)); }
// (CCallbackBase *, number), (CCallbackBase *): kept in the object, as Steam's DLL does. Nothing ever happens to tell
IMP(steam_api, SteamAPI_RegisterCallback) { u32 p = (u32)ARG(0); M8(p + 4) |= 1; M32(p + 8) = (u32)ARG(1); }
IMP(steam_api, SteamAPI_UnregisterCallback) { M8((u32)ARG(0) + 4) &= (u8)~1; }
// (CCallbackBase *, SteamAPICall_t: 64 bits). No call is ever made to Steam, so no result comes
IMP(steam_api, SteamAPI_RegisterCallResult) {}
IMP(steam_api, SteamAPI_UnregisterCallResult) {}
IMP(steam_api, SteamAPI_RunCallbacks) {}
// (text), (code, EXCEPTION_POINTERS *, build): a crash's report, which Steam's DLL sends to Valve. Nothing is written or sent
IMP(steam_api, SteamAPI_SetMiniDumpComment) {}
IMP(steam_api, SteamAPI_WriteMiniDump) {}
// (their own names again: this says they are cdecl, 0 bytes removed, which no import library here does)
ALIAS(steam_api, "SteamInternal_SteamAPI_Init", SteamInternal_SteamAPI_Init, 0);
ALIAS(steam_api, "SteamAPI_Shutdown", SteamAPI_Shutdown, 0);
ALIAS(steam_api, "SteamAPI_GetHSteamUser", SteamAPI_GetHSteamUser, 0);
ALIAS(steam_api, "SteamInternal_ContextInit", SteamInternal_ContextInit, 0);
ALIAS(steam_api, "SteamInternal_FindOrCreateUserInterface", SteamInternal_FindOrCreateUserInterface, 0);
ALIAS(steam_api, "SteamAPI_RegisterCallResult", SteamAPI_RegisterCallResult, 0);
ALIAS(steam_api, "SteamAPI_UnregisterCallResult", SteamAPI_UnregisterCallResult, 0);
ALIAS(steam_api, "SteamAPI_RunCallbacks", SteamAPI_RunCallbacks, 0);
ALIAS(steam_api, "SteamAPI_Init", SteamAPI_Init, 0);
ALIAS(steam_api, "SteamAPI_RegisterCallback", SteamAPI_RegisterCallback, 0);
ALIAS(steam_api, "SteamAPI_UnregisterCallback", SteamAPI_UnregisterCallback, 0);
ALIAS(steam_api, "SteamUser", SteamUser, 0);
ALIAS(steam_api, "SteamFriends", SteamFriends, 0);
ALIAS(steam_api, "SteamUserStats", SteamUserStats, 0);
ALIAS(steam_api, "SteamRemoteStorage", SteamRemoteStorage, 0);
ALIAS(steam_api, "SteamUGC", SteamUGC, 0);
ALIAS(steam_api, "SteamUtils", SteamUtils, 0);
ALIAS(steam_api, "SteamNetworking", SteamNetworking, 0);
ALIAS(steam_api, "SteamMatchmaking", SteamMatchmaking, 0);
ALIAS(steam_api, "SteamScreenshots", SteamScreenshots, 0);
ALIAS(steam_api, "SteamAPI_RestartAppIfNecessary", SteamAPI_RestartAppIfNecessary, 0);
ALIAS(steam_api, "SteamAPI_SetMiniDumpComment", SteamAPI_SetMiniDumpComment, 0);
ALIAS(steam_api, "SteamAPI_WriteMiniDump", SteamAPI_WriteMiniDump, 0);

// ---- ISteamUser: offline, and of no name ----
IMP(steam_api, ISteamUser_BLoggedOn) { RET(0); }
// (this, CSteamID *result): the id of nobody, 0 (CSteamID::IsValid says false)
IMP(steam_api, ISteamUser_GetSteamID) { u32 out = (u32)ARG(0); M64(out) = 0; RET(out); }

// ---- ISteamFriends, ISteamUtils: Steam's overlay is not there ----
IMP(steam_api, ISteamFriends_ActivateGameOverlay) {}
IMP(steam_api, ISteamFriends_ActivateGameOverlayToWebPage) {}
IMP(steam_api, ISteamFriends_ActivateGameOverlayToWebPage014) {}
IMP(steam_api, ISteamFriends_ActivateGameOverlayToUser) {}
// The player's name, and a friend's (CSteamID): never NULL; the empty name of somebody not known
static char no_name[1];
IMP(steam_api, ISteamFriends_GetPersonaName) { RET((u32)(uptr)no_name); }
IMP(steam_api, ISteamFriends_GetFriendPersonaName) { RET((u32)(uptr)no_name); }
IMP(steam_api, ISteamUtils_SetOverlayNotificationPosition) {}

// ---- ISteamUserStats: false, the call failed ----
IMP(steam_api, ISteamUserStats_GetStat) { RET(0); }
IMP(steam_api, ISteamUserStats_SetStat) { RET(0); }
IMP(steam_api, ISteamUserStats_SetAchievement) { RET(0); }
IMP(steam_api, ISteamUserStats_StoreStats) { RET(0); }
IMP(steam_api, ISteamUserStats_IndicateAchievementProgress) { RET(0); }
IMP(steam_api, ISteamUserStats_GetAchievement) { RET(0); }
// (a player's statistics and the leaderboards: a call Steam answers later is 0, the number of a call that failed, k_uAPICallInvalid; no entries)
IMP(steam_api, ISteamUserStats_RequestUserStats) { RET64(0); }
IMP(steam_api, ISteamUserStats_FindOrCreateLeaderboard) { RET64(0); }
IMP(steam_api, ISteamUserStats_FindLeaderboard) { RET64(0); }
IMP(steam_api, ISteamUserStats_GetLeaderboardEntryCount) { RET(0); }
IMP(steam_api, ISteamUserStats_DownloadLeaderboardEntries) { RET64(0); }
IMP(steam_api, ISteamUserStats_DownloadLeaderboardEntriesForUsers) { RET64(0); }
IMP(steam_api, ISteamUserStats_GetDownloadedLeaderboardEntry) { RET(0); }
IMP(steam_api, ISteamUserStats_UploadLeaderboardScore) { RET64(0); }

// ---- ISteamScreenshots: none is kept (0, INVALID_SCREENSHOT_HANDLE), and no key of Steam's asks for one ----
IMP(steam_api, ISteamScreenshots_WriteScreenshot) { RET(0); }
IMP(steam_api, ISteamScreenshots_HookScreenshots) {}

// ---- ISteamRemoteStorage: off, and empty ----
IMP(steam_api, ISteamRemoteStorage_FileWrite) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_FileRead) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_FileDelete) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_FileExists) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_GetFileSize) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_IsCloudEnabledForAccount) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_IsCloudEnabledForApp) { RET(0); }

// ---- ISteamNetworking, ISteamMatchmaking: no other player, and no lobby. A call Steam answers later is 0
// (as above) ----
IMP(steam_api, ISteamNetworking_SendP2PPacket) { RET(0); }
IMP(steam_api, ISteamNetworking_IsP2PPacketAvailable) { if (ARG(0)) M32((u32)ARG(0)) = 0; RET(0); }
IMP(steam_api, ISteamNetworking_ReadP2PPacket) { if (ARG(2)) M32((u32)ARG(2)) = 0; RET(0); }
IMP(steam_api, ISteamNetworking_CloseP2PSessionWithUser) { RET(0); }
IMP(steam_api, ISteamMatchmaking_RequestLobbyList) { RET64(0); }
IMP(steam_api, ISteamMatchmaking_CreateLobby) { RET64(0); }
