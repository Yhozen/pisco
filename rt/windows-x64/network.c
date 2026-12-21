// SPDX-License-Identifier: GPL-2.0-or-later
// The network of a machine with no connection and no network adapter (first for Rise of the Tomb Raider, which asks
// at its start and goes on without).
// - wininet.dll: a session can be opened, as on Windows without a network, but no address is reached; the
//   connection's state says there is none.
// - iphlpapi.dll: no routes.
#include "../rt.h"

#define ERROR_INVALID_HANDLE 6
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_PARAMETER 87
#define ERROR_NO_DATA 232
#define ERROR_INTERNET_NAME_NOT_RESOLVED 12007
// a session's handles, counted, never used again
enum { H_FIRST = 0x00CC0004 };
static u32 next_handle = H_FIRST, live[64]; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static u64 handle_new(void) {
  pthread_mutex_lock(&lock);
  u32 h = 0;
  for (int i = 0; i < 64 && !h; i++) if (!live[i]) { h = live[i] = next_handle; next_handle += 4; }
  pthread_mutex_unlock(&lock);
  if (!h) rt_log("wininet: more than 64 handles open");
  return h;
}
static int handle_close(u64 h) {
  int found = 0;
  pthread_mutex_lock(&lock);
  for (int i = 0; i < 64 && !found; i++) if (h && live[i] == h) { live[i] = 0; found = 1; }
  pthread_mutex_unlock(&lock);
  return found;
}
static int handle_live(u64 h) { int found = 0; pthread_mutex_lock(&lock); for (int i = 0; i < 64; i++) if (h && live[i] == h) found = 1; pthread_mutex_unlock(&lock); return found; }

// (agent, access type, proxy, proxy bypass, flags): a session, which needs no network to be made
static void session(Cpu *c) { u64 h = handle_new(); if (!h) SET_LAST_ERROR(ERROR_NOT_ENOUGH_MEMORY); RET(h); }
IMP(wininet, InternetOpenA) { session(c); }
IMP(wininet, InternetOpenW) { session(c); }
// (session, URL, headers, their length, flags, context): the server's name is not resolved
static void open_url(Cpu *c, const char *url) {
  if (!handle_live(ARG(0))) { SET_LAST_ERROR(ERROR_INVALID_HANDLE); RET(0); return; }
  if (rt_trace) rt_log("wininet: %s: no connection", url);
  SET_LAST_ERROR(ERROR_INTERNET_NAME_NOT_RESOLVED); RET(0);
}
IMP(wininet, InternetOpenUrlA) { open_url(c, ARG(1) ? GSTR(ARG(1)) : ""); }
IMP(wininet, InternetOpenUrlW) { char *u = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0; open_url(c, u ? u : ""); free(u); }
// (handle)
IMP(wininet, InternetCloseHandle) { if (handle_close(ARG(0))) { RET(1); return; } SET_LAST_ERROR(ERROR_INVALID_HANDLE); RET(0); }
// (flags *, reserved): no connection, so FALSE, and no flag
IMP(wininet, InternetGetConnectedState) { if (ARG(0)) M32(ARG(0)) = 0; RET(0); }

// ---- IP Helper ----
// GetIpForwardTable(table, &size, sorted): ERROR_NO_DATA, "returned if there are no routes present on the local
// computer"; the size pointer is checked first, as documented
IMP(iphlpapi, GetIpForwardTable) { RET(ARG(1) ? ERROR_NO_DATA : ERROR_INVALID_PARAMETER); }
