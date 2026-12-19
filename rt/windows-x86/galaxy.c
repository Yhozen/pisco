// SPDX-License-Identifier: GPL-2.0-or-later
// GOG Galaxy's SDK (Galaxy.dll) on a PC where the GOG Galaxy client is not installed, for apps whose recipe says the
// runtime answers for it ([dll] "galaxy.dll" = "builtin"). It never signs anyone in: there is no client to ask, no
// account, no licence, no achievements. An app built on the SDK is told so the way the SDK tells it, and a
// DRM-free game then runs as it does on such a PC.
// The functions are the eight BioShock Remastered's wrapper (common.dll) imports, and of the interfaces they return
// only the methods that wrapper calls before a sign-in succeeds (docs/bioshock.md#galaxy). Every other method is a
// named slot that stops the run when it is called, since nothing here knows its arguments.
// From the SDK's headers (1.131; the layouts below were checked against the shipped DLL's vtables):
// - galaxy::api::Init(const InitOptions&), ProcessData(), Shutdown(), and User(), Friends(), Stats(), Apps(),
//   ListenerRegistrar() are cdecl; the accessors answer NULL until Init and after Shutdown.
// - An interface's methods are thiscall: `this` in ECX, the arguments on the stack, removed by the method.
// - IListenerRegistrar: ~, Register(ListenerType, IGalaxyListener *), Unregister(the same). AUTH is type 7.
// - IAuthListener: ~, OnAuthSuccess(), OnAuthFailure(FailureReason), OnAuthLost().
//   FAILURE_REASON_GALAXY_SERVICE_NOT_AVAILABLE is 1: "Galaxy Service is not installed properly or fails to start".
// - IUser: ~, SignedIn(), GetGalaxyID(), six sign-ins of which slot 6 is the one through the client
//   (bool requireOnline, IAuthListener *). A sign-in answers later, from ProcessData, on the thread that calls it.
// - IApps: ~, IsDlcInstalled(ProductID), GetCurrentGameLanguage(ProductID): the language of the installed game,
//   "english" when the SDK cannot tell.
// Not done: GetCurrentGameLanguage reads no goggame-<id>.info (the SDK takes the language from that file when the
// installer left one beside the game); the 64-bit convention.
#include "../rt.h"

void rt_import_set_pop(u64 addr, int bytes);            // process.c
u64 rt_method_import(const char *dll, const char *name);

enum { LISTENER_AUTH = 7, FAILURE_SERVICE_NOT_AVAILABLE = 1, LISTENERS = 64 };
typedef struct { const char *name; unsigned slot; int bytes; } Method;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int initialised, signing_in;
static u32 sign_in_listener;                             // the listener a sign-in was given, besides the registered ones
static struct { u32 type, listener; } listeners[LISTENERS];
static u32 user_obj, friends_obj, stats_obj, apps_obj, registrar_obj, language;

// An object of `iface` with `slots` methods: those of `m` are the runtime's (IMP(galaxy, <iface>_<name>)), the rest stop
static u32 object(const char *iface, unsigned slots, const Method *m, unsigned count) {
  u32 *vt = calloc(slots, 4), *o = calloc(2, 4);
  for (unsigned i = 0; i < slots; i++) { char full[96]; snprintf(full, sizeof full, "galaxy.dll!%s#%u", iface, i); vt[i] = (u32)rt_stub_import(full); }
  for (unsigned i = 0; i < count; i++) {
    char name[96]; snprintf(name, sizeof name, "%s_%s", iface, m[i].name);
    u64 a = rt_method_import("galaxy", name); if (!a) rt_fatal("galaxy.dll: no %s", name);
    rt_import_set_pop(a, m[i].bytes); vt[m[i].slot] = (u32)a;
  }
  o[0] = (u32)(uptr)vt;
  return (u32)(uptr)o;
}
static void objects(void) {
  if (user_obj) return;
  static const Method user[] = {{"SignedIn", 1, 0}, {"GetGalaxyID", 2, 4}, {"SignInGalaxy", 6, 8}};
  static const Method apps[] = {{"GetCurrentGameLanguage", 2, 8}};
  static const Method registrar[] = {{"Register", 1, 8}, {"Unregister", 2, 8}};
  // (the slot counts are the shipped DLL's: IUser 25, IFriends 39, IStats 35, IApps 4, IListenerRegistrar 3)
  friends_obj = object("IFriends", 39, 0, 0); stats_obj = object("IStats", 35, 0, 0);
  apps_obj = object("IApps", 4, apps, 1); registrar_obj = object("IListenerRegistrar", 3, registrar, 2);
  char *s = malloc(8); memcpy(s, "english", 8); language = (u32)(uptr)s;
  user_obj = object("IUser", 25, user, 3);
}

// (const InitOptions &): clientID, clientSecret, configFilePath, ... Nothing of it is used: no client is asked
IMP(galaxy, Init) {
  pthread_mutex_lock(&lock); objects(); initialised = 1; signing_in = 0; pthread_mutex_unlock(&lock);
  if (rt_trace) rt_log("galaxy: Init (client %s): no GOG Galaxy client here, nobody will be signed in", ARG(0) && M32(ARG(0)) ? GSTR(M32(ARG(0))) : "?");
}
IMP(galaxy, Shutdown) {
  pthread_mutex_lock(&lock); initialised = 0; signing_in = 0; memset(listeners, 0, sizeof listeners); pthread_mutex_unlock(&lock);
}
// A sign-in under way fails now: OnAuthFailure(FAILURE_REASON_GALAXY_SERVICE_NOT_AVAILABLE) on the listener it was
// given and on every registered AUTH listener, each once
IMP(galaxy, ProcessData) {
  u32 to[LISTENERS + 1]; unsigned n = 0;
  pthread_mutex_lock(&lock);
  if (initialised && signing_in) {
    signing_in = 0;
    if (sign_in_listener) to[n++] = sign_in_listener;
    for (unsigned i = 0; i < LISTENERS; i++) if (listeners[i].listener && listeners[i].type == LISTENER_AUTH && listeners[i].listener != sign_in_listener) to[n++] = listeners[i].listener;
    sign_in_listener = 0;
  }
  pthread_mutex_unlock(&lock);
  for (unsigned i = 0; i < n; i++) {
    if (rt_trace) rt_log("galaxy: OnAuthFailure(GALAXY_SERVICE_NOT_AVAILABLE) to the listener at 0x%x", to[i]);
    R[RCX] = to[i];
    rt_guest_call(c, M32(M32(to[i]) + 8), FAILURE_SERVICE_NOT_AVAILABLE, 0, 0, 0);
  }
}
IMP(galaxy, User) { RET(initialised ? user_obj : 0); }
IMP(galaxy, Friends) { RET(initialised ? friends_obj : 0); }
IMP(galaxy, Stats) { RET(initialised ? stats_obj : 0); }
IMP(galaxy, Apps) { RET(initialised ? apps_obj : 0); }
IMP(galaxy, ListenerRegistrar) { RET(initialised ? registrar_obj : 0); }
ALIAS(galaxy, "?Init@api@galaxy@@YAXABUInitOptions@12@@Z", Init, 0);
ALIAS(galaxy, "?Shutdown@api@galaxy@@YAXXZ", Shutdown, 0);
ALIAS(galaxy, "?ProcessData@api@galaxy@@YAXXZ", ProcessData, 0);
ALIAS(galaxy, "?User@api@galaxy@@YAPAVIUser@12@XZ", User, 0);
ALIAS(galaxy, "?Friends@api@galaxy@@YAPAVIFriends@12@XZ", Friends, 0);
ALIAS(galaxy, "?Stats@api@galaxy@@YAPAVIStats@12@XZ", Stats, 0);
ALIAS(galaxy, "?Apps@api@galaxy@@YAPAVIApps@12@XZ", Apps, 0);
ALIAS(galaxy, "?ListenerRegistrar@api@galaxy@@YAPAVIListenerRegistrar@12@XZ", ListenerRegistrar, 0);

// ---- IListenerRegistrar (this, ListenerType, IGalaxyListener *) ----
IMP(galaxy, IListenerRegistrar_Register) {
  u32 type = (u32)ARG(0), l = (u32)ARG(1); if (!l) return;
  pthread_mutex_lock(&lock);
  int free_at = -1;
  for (int i = 0; i < LISTENERS; i++) { if (listeners[i].listener == l && listeners[i].type == type) { free_at = -2; break; } if (!listeners[i].listener && free_at < 0) free_at = i; }
  if (free_at >= 0) { listeners[free_at].type = type; listeners[free_at].listener = l; }
  pthread_mutex_unlock(&lock);
  if (free_at == -1) rt_fatal("galaxy.dll: more than %d listeners", LISTENERS);
}
IMP(galaxy, IListenerRegistrar_Unregister) {
  u32 type = (u32)ARG(0), l = (u32)ARG(1);
  pthread_mutex_lock(&lock);
  for (int i = 0; i < LISTENERS; i++) if (listeners[i].listener == l && listeners[i].type == type) listeners[i].listener = 0;
  if (sign_in_listener == l) sign_in_listener = 0;
  pthread_mutex_unlock(&lock);
}

// ---- IUser ----
IMP(galaxy, IUser_SignedIn) { RET(0); }
// (this, GalaxyID *result): the id of nobody, 0 (GalaxyID's IsValid() says false)
IMP(galaxy, IUser_GetGalaxyID) { u32 out = (u32)ARG(0); M64(out) = 0; RET(out); }
// (this, bool requireOnline, IAuthListener *)
IMP(galaxy, IUser_SignInGalaxy) {
  pthread_mutex_lock(&lock); signing_in = 1; sign_in_listener = (u32)ARG(1); pthread_mutex_unlock(&lock);
}

// ---- IApps ----
// (this, ProductID: 64 bits)
IMP(galaxy, IApps_GetCurrentGameLanguage) { RET(language); }
