// SPDX-License-Identifier: GPL-2.0-or-later
// A stand-in for the few functions of Steam's client library that pisco-steam calls, for its unit test only
// (crates/pisco/src/bin/pisco-steam.rs). It accepts app 1, which is no game, and refuses every other. FIXTURE_STEAM
// says what the client is like. It is never installed, and pisco-steam cannot be told to load it.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32   // (the same slots in 64-bit Windows' C++ ABI)
#include <windows.h>
#define pause() Sleep(1000)
// (the C library's own copy is of the process's start)
static const char *env(const char *name) { static char b[4][64]; static int n; char *s = b[n++ % 4]; return GetEnvironmentVariableA(name, s, 64) ? s : 0; }
#define getenv env
#define EXPORT __declspec(dllexport)
#else
#include <unistd.h>
#define EXPORT
#endif
typedef struct { void **vt; } Obj;
static int is(const char *m) { const char *s = getenv("FIXTURE_STEAM"); return s && !strcmp(s, m); }
static uint32_t app(void) { const char *s = getenv("SteamAppId"); return s ? (uint32_t)strtoul(s, 0, 10) : 0; }
static int32_t create_pipe(Obj *o) { (void)o; return !is("not-running"); }
static char release_pipe(Obj *o, int32_t pipe) { (void)o; (void)pipe; return 1; }
static int32_t connect_user(Obj *o, int32_t pipe) {
  (void)o; (void)pipe;
  if (is("crash")) abort();
  if (is("hang")) for (;;) pause();
  return !is("signed-out") && app() == 1;
}
static void release_user(Obj *o, int32_t pipe, int32_t user) { (void)o; (void)pipe; (void)user; }
static uint32_t app_id(Obj *o) { (void)o; return is("other-app") ? 2 : app(); }
static void *utils_vt[16] = {[9] = (void *)app_id};
static Obj utils = {utils_vt};
static void *utils_of(Obj *o, int32_t pipe, const char *version) { (void)o; (void)pipe; return is("no-utils") || strcmp(version, "SteamUtils010") ? 0 : &utils; }
static void *client_vt[16] = {[0] = (void *)create_pipe, [1] = (void *)release_pipe, [2] = (void *)connect_user, [4] = (void *)release_user, [9] = (void *)utils_of};
static Obj client = {client_vt};
EXPORT void *CreateInterface(const char *version, int *result) { if (result) *result = 0; return is("old") || strcmp(version, "SteamClient021") ? 0 : &client; }
