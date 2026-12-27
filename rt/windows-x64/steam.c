// SPDX-License-Identifier: GPL-2.0-or-later
// Steam's API for 64-bit programs (steam_api64.dll), for apps whose recipe says the runtime answers for it
// ([dll] "steam_api64.dll" = "builtin", libraries = ["steam"]). It is the 32-bit one (rt/windows-x86/steam.c) for x64, by the same rule:
// - SteamInternal_SteamAPI_Init asks the host, and the host asks the Steam client running on the same computer, whether
//   it accepts the account signed in to it for this app (host_steam_app: docs/spec/host.md#steam). Only that client's yes
//   is a yes. The app is the one the image's recipe names, not one the game says, and nothing here or in an SW_*
//   variable answers in Steam's place. Without a yes the game is told so, as Steam's DLL tells it.
// - Everything else is as offline: ISteamUser::BLoggedOn is false and the user has no id; achievements and statistics are
//   not kept, and each call says it failed.
// The functions are the nine World of Goo imports, and of the interfaces the methods it calls. Every other method is a
// named slot that stops the run when it is called, and so does every other function (rt/process.c: of Steam's a 0 can be a
// yes) and an interface of a version not listed below.
// From the Steamworks headers (SDK 1.62) and Proton's lsteamclient:
// - SteamInternal_SteamAPI_Init(versions, SteamErrMsg *: 1024 bytes) returns 0 for success, 1 a failure, 2 no Steam
//   client, 3 the client is too old.
// - SteamAPI_RestartAppIfNecessary(app): true when the game is to end, since Steam starts it again; false when it may go on. It
//   may be a game's only check, so it asks the host too, and is false only with a yes. Nothing starts the game again here.
//   Its answer is not kept: SteamInternal_SteamAPI_Init asks again.
// - SteamInternal_ContextInit(p): p[0] is a function, p[1] a counter, p + 2 an interface's pointer. When the API was
//   started or ended since p[1], the function is called with p + 2 (it asks SteamInternal_FindOrCreateUserInterface).
// - SteamInternal_FindOrCreateUserInterface(user, version): the headers ask for ISteamUtils, which is no user's, with user 0.
// - CCallbackBase: its methods, then a byte of flags (1: registered) and the callback's number, an int at 12. A callback's
//   destructor unregisters it when the flag is set.
// - An interface's methods take `this` in RCX and the arguments after it. GetSteamID's result goes through a pointer after
//   `this`. Overloaded methods stand in the table in the reverse of the headers' order (Microsoft's compiler): the float
//   ones of GetStat and SetStat first.
#include "../rt.h"

HOST("steam_app") u32 host_steam_app(void); // the image's Steam app when the Steam client on this computer accepts the account signed in to it for that app, else 0 (no app named, no Steam, a refusal, an error, no reply); asked at each call, nothing kept

typedef struct { const char *version, *iface; unsigned slots; int of_no_user; const char *names[48]; u64 object; int told; } Interface;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static u32 app, turn;                                    // the app Steam accepted (0: not started), and how often that changed

static Interface interfaces[] = {
  {"SteamUser023", "ISteamUser", 33, 0, {[1] = "BLoggedOn", [2] = "GetSteamID"}, 0},
  {"SteamUtils010", "ISteamUtils", 39, 1, {[9] = "GetAppID", [10] = "SetOverlayNotificationPosition", [34] = "IsSteamRunningOnSteamDeck",
    [35] = "ShowFloatingGamepadTextInput", [37] = "DismissFloatingGamepadTextInput"}, 0},
  {"STEAMUSERSTATS_INTERFACE_VERSION013", "ISteamUserStats", 44, 0, {[0] = "GetStatFloat", [1] = "GetStatInt", [2] = "SetStatFloat", [3] = "SetStatInt", [5] = "GetAchievement",
    [6] = "SetAchievement", [9] = "StoreStats", [11] = "GetAchievementDisplayAttribute", [15] = "RequestUserStats"}, 0},
  {"STEAMAPPS_INTERFACE_VERSION008", "ISteamApps", 33, 0, {[4] = "GetCurrentGameLanguage"}, 0},
};
// An interface's object: the named methods are the runtime's (IMP(steam_api64, <iface>_<name>)), the rest stop the run
// ("steam_api64.dll!<iface>_#<slot>")
static u64 object(const Interface *f) {
  char prefix[48]; snprintf(prefix, sizeof prefix, "%s_", f->iface);
  u64 *o = calloc(2, 8); o[0] = rt_com_vtable("steam_api64", prefix, f->names, f->slots); return (uptr)o;
}
static u64 text(const char *s) { return (uptr)strcpy(malloc(strlen(s) + 1), s); }

static u32 now(const u32 *v) { u32 x; pthread_mutex_lock(&lock); x = *v; pthread_mutex_unlock(&lock); return x; }
// (versions, SteamErrMsg *)
IMP(steam_api64, SteamInternal_SteamAPI_Init) {
  u64 err = ARG(1);
  u32 on = now(&app);
  if (!on) {
    on = host_steam_app();
    pthread_mutex_lock(&lock); if (on && !app) { app = on; turn++; } pthread_mutex_unlock(&lock);
  }
  if (err) snprintf(GSTR(err), 1024, "%s", on ? "" : "The Steam client on this computer did not accept this app");
  if (!on) rt_log("steam_api64: the game was told that Steam did not start: only a yes of the Steam client on this computer starts it");
  RET(on ? 0 : 1);
}
// (the app the game says it is, which is not what is asked about): false only with Steam's yes. It starts nothing: Init asks again
IMP(steam_api64, SteamAPI_RestartAppIfNecessary) {
  u32 yes = host_steam_app();
  if (!yes) rt_log("steam_api64: the game was told to end and let Steam start it: the Steam client on this computer did not accept it");
  RET(!yes);
}
IMP(steam_api64, SteamAPI_Shutdown) { pthread_mutex_lock(&lock); if (app) { app = 0; turn++; } pthread_mutex_unlock(&lock); }
IMP(steam_api64, SteamAPI_GetHSteamUser) { RET(now(&app) ? 1 : 0); }
IMP(steam_api64, SteamInternal_ContextInit) {
  u64 p = ARG(0); u32 t = now(&turn);
  if (M64(p + 8) != t) { rt_guest_call(c, M64(p), p + 16, 0, 0, 0); M64(p + 8) = t; }
  RET(p + 16);
}
// (HSteamUser, version)
IMP(steam_api64, SteamInternal_FindOrCreateUserInterface) {
  const char *v = ARG(1) ? GSTR(ARG(1)) : ""; u32 user = (u32)ARG(0); u64 o = 0;
  if (!now(&app)) { RET(0); return; }
  Interface *f = 0; for (unsigned i = 0; i < sizeof interfaces / sizeof *interfaces; i++) if (!strcmp(interfaces[i].version, v)) f = &interfaces[i];
  if (!f) rt_fatal("steam_api64.dll: the interface %s is not known here (rt/windows-x64/steam.c)", v);
  int there = user == 1 || (f->of_no_user && !user), say = 0;
  pthread_mutex_lock(&lock);
  if (!there) { say = !f->told; f->told = 1; } else { if (!f->object) f->object = object(f); o = f->object; }
  pthread_mutex_unlock(&lock);
  if (say) rt_log("steam_api64: %s asked for the user %u, who is not there", v, user);   // (once for each interface)
  RET(o);
}
// (CCallbackBase *, int callback). No call is ever made to Steam, so no callback comes
IMP(steam_api64, SteamAPI_RegisterCallback) { u64 p = ARG(0); M8(p + 8) |= 1; M32(p + 12) = (u32)ARG(1); }
IMP(steam_api64, SteamAPI_UnregisterCallback) { M8(ARG(0) + 8) &= (u8)~1; }
IMP(steam_api64, SteamAPI_RunCallbacks) {}

// ---- ISteamUser: offline, and of no name ----
IMP(steam_api64, ISteamUser_BLoggedOn) { RET(0); }
// (this, CSteamID *result): the id of nobody, 0 (CSteamID::IsValid says false)
IMP(steam_api64, ISteamUser_GetSteamID) { u64 out = ARG(1); M64(out) = 0; RET(out); }

// ---- ISteamUtils: the app Steam accepted; no overlay, no Steam Deck and no keyboard of Steam's ----
IMP(steam_api64, ISteamUtils_GetAppID) { RET(now(&app)); }
IMP(steam_api64, ISteamUtils_SetOverlayNotificationPosition) {}
IMP(steam_api64, ISteamUtils_IsSteamRunningOnSteamDeck) { RET(0); }
IMP(steam_api64, ISteamUtils_ShowFloatingGamepadTextInput) { RET(0); }
IMP(steam_api64, ISteamUtils_DismissFloatingGamepadTextInput) { RET(0); }

// ---- ISteamApps ----
// the language Steam has for the game: Steam is asked one question only and this is not it, so the default, as Galaxy's (galaxy64.c)
IMP(steam_api64, ISteamApps_GetCurrentGameLanguage) {
  static u64 english;
  pthread_mutex_lock(&lock); if (!english) english = text("english"); pthread_mutex_unlock(&lock);
  RET(english);
}

// ---- ISteamUserStats: false, the call failed; a request gives no call to wait for (k_uAPICallInvalid, 0) ----
IMP(steam_api64, ISteamUserStats_GetStatFloat) { RET(0); }
IMP(steam_api64, ISteamUserStats_GetStatInt) { RET(0); }
IMP(steam_api64, ISteamUserStats_SetStatFloat) { RET(0); }
IMP(steam_api64, ISteamUserStats_SetStatInt) { RET(0); }
IMP(steam_api64, ISteamUserStats_GetAchievement) { RET(0); }
IMP(steam_api64, ISteamUserStats_SetAchievement) { RET(0); }
IMP(steam_api64, ISteamUserStats_StoreStats) { RET(0); }
IMP(steam_api64, ISteamUserStats_GetAchievementDisplayAttribute) {   // (this, name, key): "" when there is none
  static u64 empty;
  pthread_mutex_lock(&lock); if (!empty) empty = text(""); pthread_mutex_unlock(&lock);
  RET(empty);
}
IMP(steam_api64, ISteamUserStats_RequestUserStats) { RET(0); }
