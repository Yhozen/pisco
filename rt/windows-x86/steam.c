// SPDX-License-Identifier: GPL-2.0-or-later
// Steam's API (steam_api.dll) for a game that will not start without it, for apps whose recipe says the runtime answers
// for it ([dll] "steam_api.dll" = "builtin", libraries = ["steam"]). It does one thing of Steam's, and passes that on:
// - SteamInternal_SteamAPI_Init asks the host, and the host asks the Steam client running on the same computer, whether
//   it accepts the account signed in to it for this app (host_steam_app: docs/spec/host.md#steam). It is the question
//   Steam's own DLL asks. Only that client's yes is a yes. The app is the one the image's recipe names beside the
//   sha256 of the game's files, not one the game or its folder says (a steam_appid.txt is not read), and nothing here
//   or in an SW_* variable answers in Steam's place. Without a yes the game is told so, as Steam's DLL tells it.
// - Everything else is as offline: ISteamUser::BLoggedOn is false and the user has no id, so a game asks for no
//   Workshop item; achievements and statistics are not kept, and Steam's cloud holds no file: each says it failed.
// The functions are the eight Shadow Warrior Classic Redux imports, and of the interfaces the methods it calls. Every
// other method is a named slot that stops the run when it is called, since nothing here knows its arguments, and so does
// an interface of a version not listed below.
// From the Steamworks headers (SDK 1.62) and Proton's lsteamclient, which passes a Windows game's calls to a Linux Steam:
// - The functions are cdecl. SteamInternal_SteamAPI_Init(versions, SteamErrMsg *: 1024 bytes) returns 0 for success,
//   1 a failure, 2 no Steam client, 3 the client is too old.
// - SteamInternal_ContextInit(p): p[0] is a function, p[1] a counter, p + 2 an interface's pointer. When the API was
//   started or ended since p[1], the function is called with p + 2 (it asks SteamInternal_FindOrCreateUserInterface).
// - SteamInternal_FindOrCreateUserInterface(HSteamUser, version): the headers give SteamAPI_GetHSteamUser()'s user, and
//   0 for ISteamUtils, which is no user's.
// - An interface's methods are thiscall: `this` in ECX, the arguments on the stack, removed by the method.
#include "../rt.h"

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
static Interface interfaces[] = {
  {"SteamUser023", "ISteamUser", 33, user, COUNT(user), 0},
  {"SteamFriends017", "ISteamFriends", 80, friends, COUNT(friends), 0},
  {"STEAMUSERSTATS_INTERFACE_VERSION013", "ISteamUserStats", 44, stats, COUNT(stats), 0},
  {"STEAMREMOTESTORAGE_INTERFACE_VERSION016", "ISteamRemoteStorage", 59, storage, COUNT(storage), 0},
  {"STEAMUGC_INTERFACE_VERSION020", "ISteamUGC", 94, 0, 0, 0},
  {"SteamUtils010", "ISteamUtils", 39, utils, COUNT(utils), 0, 1},
};
// An interface's object: its methods in `m` are the runtime's (IMP(steam_api, <iface>_<name>)), the rest stop the run
static u32 object(const Interface *f) {
  u32 *vt = calloc(f->slots, 4), *o = calloc(2, 4);
  for (unsigned i = 0; i < f->slots; i++) { char full[96]; snprintf(full, sizeof full, "steam_api.dll!%s#%u", f->iface, i); vt[i] = (u32)rt_stub_import(full); }
  for (unsigned i = 0; i < f->count; i++) {
    char name[96]; snprintf(name, sizeof name, "%s_%s", f->iface, f->m[i].name);
    u64 a = rt_method_import("steam_api", name); if (!a) rt_fatal("steam_api.dll: no %s", name);
    rt_import_set_pop(a, f->m[i].bytes); vt[f->m[i].slot] = (u32)a;
  }
  o[0] = (u32)(uptr)vt;
  return (u32)(uptr)o;
}

static u32 now(const u32 *v) { u32 x; pthread_mutex_lock(&lock); x = *v; pthread_mutex_unlock(&lock); return x; }
// (versions, SteamErrMsg *)
IMP(steam_api, SteamInternal_SteamAPI_Init) {
  u32 err = (u32)ARG(1);
  u32 on = now(&app);
  if (!on) {
    on = host_steam_app();
    pthread_mutex_lock(&lock); if (on && !app) { app = on; turn++; } pthread_mutex_unlock(&lock);
  }
  if (err) snprintf(GSTR(err), 1024, "%s", on ? "" : "The Steam client on this computer did not accept this app");
  if (!on) rt_log("steam_api: the game was told that Steam did not start: only a yes of the Steam client on this computer starts it");
  RET(on ? 0 : 1);
}
IMP(steam_api, SteamAPI_Shutdown) { pthread_mutex_lock(&lock); if (app) { app = 0; turn++; } pthread_mutex_unlock(&lock); }
IMP(steam_api, SteamAPI_GetHSteamUser) { RET(now(&app) ? 1 : 0); }
IMP(steam_api, SteamInternal_ContextInit) {
  u32 p = (u32)ARG(0), t = now(&turn);
  if (M32(p + 4) != t) { rt_guest_call(c, M32(p), p + 8, 0, 0, 0); M32(p + 4) = t; }
  RET(p + 8);
}
// (HSteamUser, version)
IMP(steam_api, SteamInternal_FindOrCreateUserInterface) {
  const char *v = ARG(1) ? GSTR(ARG(1)) : ""; u32 o = 0;
  if (!now(&app)) { RET(0); return; }
  Interface *f = 0; for (unsigned i = 0; i < COUNT(interfaces); i++) if (!strcmp(interfaces[i].version, v)) f = &interfaces[i];
  if (!f) rt_fatal("steam_api.dll: the interface %s is not known here (rt/windows-x86/steam.c)", v);
  int there = ARG(0) == 1 || (f->of_no_user && !ARG(0)), say = 0;
  pthread_mutex_lock(&lock);
  if (!there) { say = !f->told; f->told = 1; } else { if (!f->object) f->object = object(f); o = f->object; }
  pthread_mutex_unlock(&lock);
  if (say) rt_log("steam_api: %s asked for the user %u, who is not there", v, (u32)ARG(0));   // (once for each interface)
  RET(o);
}
// (CCallbackBase *, SteamAPICall_t: 64 bits). No call is ever made to Steam, so no result comes
IMP(steam_api, SteamAPI_RegisterCallResult) {}
IMP(steam_api, SteamAPI_UnregisterCallResult) {}
IMP(steam_api, SteamAPI_RunCallbacks) {}
// (their own names again: this says they are cdecl, 0 bytes removed, which no import library here does)
ALIAS(steam_api, "SteamInternal_SteamAPI_Init", SteamInternal_SteamAPI_Init, 0);
ALIAS(steam_api, "SteamAPI_Shutdown", SteamAPI_Shutdown, 0);
ALIAS(steam_api, "SteamAPI_GetHSteamUser", SteamAPI_GetHSteamUser, 0);
ALIAS(steam_api, "SteamInternal_ContextInit", SteamInternal_ContextInit, 0);
ALIAS(steam_api, "SteamInternal_FindOrCreateUserInterface", SteamInternal_FindOrCreateUserInterface, 0);
ALIAS(steam_api, "SteamAPI_RegisterCallResult", SteamAPI_RegisterCallResult, 0);
ALIAS(steam_api, "SteamAPI_UnregisterCallResult", SteamAPI_UnregisterCallResult, 0);
ALIAS(steam_api, "SteamAPI_RunCallbacks", SteamAPI_RunCallbacks, 0);

// ---- ISteamUser: offline, and of no name ----
IMP(steam_api, ISteamUser_BLoggedOn) { RET(0); }
// (this, CSteamID *result): the id of nobody, 0 (CSteamID::IsValid says false)
IMP(steam_api, ISteamUser_GetSteamID) { u32 out = (u32)ARG(0); M64(out) = 0; RET(out); }

// ---- ISteamFriends, ISteamUtils: Steam's overlay is not there ----
IMP(steam_api, ISteamFriends_ActivateGameOverlayToWebPage) {}
IMP(steam_api, ISteamUtils_SetOverlayNotificationPosition) {}

// ---- ISteamUserStats: false, the call failed ----
IMP(steam_api, ISteamUserStats_GetStat) { RET(0); }
IMP(steam_api, ISteamUserStats_SetStat) { RET(0); }
IMP(steam_api, ISteamUserStats_SetAchievement) { RET(0); }
IMP(steam_api, ISteamUserStats_StoreStats) { RET(0); }
IMP(steam_api, ISteamUserStats_IndicateAchievementProgress) { RET(0); }

// ---- ISteamRemoteStorage: off, and empty ----
IMP(steam_api, ISteamRemoteStorage_FileWrite) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_FileRead) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_FileDelete) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_FileExists) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_GetFileSize) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_IsCloudEnabledForAccount) { RET(0); }
IMP(steam_api, ISteamRemoteStorage_IsCloudEnabledForApp) { RET(0); }
