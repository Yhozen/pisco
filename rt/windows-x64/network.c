// SPDX-License-Identifier: GPL-2.0-or-later
// The network of a machine with no connection and no network adapter (first for Rise of the Tomb Raider, which asks
// at its start and goes on without).
// - wininet.dll: a session can be opened, as on Windows without a network, but no address is reached; the
//   connection's state says there is none.
// - the Network List Manager (netlistmgr.h), which ole32's CoCreateInstance gives: connected to no network.
// - netapi32.dll's Netbios: no adapter speaks it.
// (iphlpapi.dll, with no adapters and no routes, is in rt/windows/ws2_32.c.)
#include "../rt.h"

#define ERROR_INVALID_HANDLE 6
#define ERROR_NOT_ENOUGH_MEMORY 8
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

// ---- INetworkListManager: one object for the whole run. Its answers are successes that say "not connected", as those of
// a computer without a network are: a program may take a method that fails for "connected". The networks and the
// connections are not answered (below); IDispatch's four methods and the simulated profile's two are named stubs
// (rt/process.c gives E_NOTIMPL) ----
#define E_NOINTERFACE 0x80004002u
#define E_POINTER 0x80004003u
#define E_NOTIMPL 0x80004001u
void rt_guid_text(u64 g, char *out);   // gdk_pc.c
static struct { u64 vtbl; u32 refs; } list_manager;
static u32 list_manager_query(u64 iid, u64 out) {
  static const u8 known[3][16] = {{0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46},                 // IUnknown
                                  {0, 4, 2, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46},                 // IDispatch
                                  {0, 0, 0xB0, 0xDC, 0x0F, 0x57, 0x9B, 0x4A, 0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};   // dcb00000-570f-4a9b-8d69-199fdba5723b
  if (!out) return E_POINTER;
  M64(out) = 0; if (!iid) return E_POINTER;
  for (int i = 0; i < 3; i++) if (!memcmp((void *)GP(iid), known[i], 16)) { __atomic_add_fetch(&list_manager.refs, 1, __ATOMIC_RELAXED); M64(out) = (uptr)&list_manager; return 0; }
  if (rt_trace) { char id[40]; rt_guid_text(iid, id); rt_log("ole32: the Network List Manager has no interface {%s} here", id); }
  return E_NOINTERFACE;
}
u32 rt_network_list_manager(u64 iid, u64 out) {   // for CoCreateInstance (wic.c)
  static const char *const names[] = {"QueryInterface", "AddRef", "Release", "GetTypeInfoCount", "GetTypeInfo", "GetIDsOfNames", "Invoke", "GetNetworks", "GetNetwork",
                                      "GetNetworkConnections", "GetNetworkConnection", "get_IsConnectedToInternet", "get_IsConnected", "GetConnectivity", "SetSimulatedProfileInfo", "ClearSimulatedProfileInfo"};
  pthread_mutex_lock(&lock);
  if (!list_manager.vtbl) list_manager.vtbl = rt_com_vtable("ole32", "INetworkListManager_", names, sizeof names / sizeof *names);
  pthread_mutex_unlock(&lock);
  return list_manager_query(iid, out);
}
IMP(ole32, INetworkListManager_QueryInterface) { RET(list_manager_query(ARG(1), ARG(2))); }
IMP(ole32, INetworkListManager_AddRef) { RET(__atomic_add_fetch(&list_manager.refs, 1, __ATOMIC_RELAXED)); }
IMP(ole32, INetworkListManager_Release) { RET(__atomic_sub_fetch(&list_manager.refs, 1, __ATOMIC_RELAXED)); }
static void not_connected(Cpu *c) { if (!ARG(1)) { RET(E_POINTER); return; } M16(ARG(1)) = 0; RET(0); }   // (VARIANT_BOOL *): VARIANT_FALSE
IMP(ole32, INetworkListManager_get_IsConnectedToInternet) { not_connected(c); }
IMP(ole32, INetworkListManager_get_IsConnected) { not_connected(c); }
IMP(ole32, INetworkListManager_GetConnectivity) { if (!ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = 0; RET(0); }   // NLM_CONNECTIVITY_DISCONNECTED
// a method that would give an object: SW_STRICT=1 stops at it by its name, as at a stub (rt/process.c). Else it fails as
// COM asks, with a null pointer, and is said once
static void not_answered(Cpu *c, const char *name, u64 out, int *told) {
  const char *e = getenv("SW_STRICT"); u64 from = MP(R[RSP]);
  if (e && *e == '1') rt_fatal("import not implemented: ole32.dll!INetworkListManager_%s (called from 0x%llx)", name, from);
  if (!*told) { *told = 1; rt_log("stub: ole32.dll!INetworkListManager_%s (called from 0x%llx) returns 0x%x", name, from, E_NOTIMPL); }
  if (out) M64(out) = 0;
  RET(E_NOTIMPL);
}
IMP(ole32, INetworkListManager_GetNetworks) { static int told; not_answered(c, "GetNetworks", ARG(2), &told); }                       // (flags, &list)
IMP(ole32, INetworkListManager_GetNetwork) { static int told; not_answered(c, "GetNetwork", ARG(2), &told); }                         // (id, by its address, &network)
IMP(ole32, INetworkListManager_GetNetworkConnections) { static int told; not_answered(c, "GetNetworkConnections", ARG(1), &told); }   // (&list)
IMP(ole32, INetworkListManager_GetNetworkConnection) { static int told; not_answered(c, "GetNetworkConnection", ARG(2), &told); }     // (id, by its address, &connection)

// ---- NetBIOS: (NCB *: the command, its answer (+1), the buffer (+8)). NCBENUM (0x37) lists the adapters: none; NCBRESET (0x32),
// NCBASTAT (0x33) and the rest on one: NRC_BRIDGE (0x23), there is no such adapter ----
IMP(netapi32, Netbios) {
  u64 n = ARG(0); if (!n) { RET(0x15); return; }   // NRC_INVADDRESS
  u32 r = (M8(n) & 0x7F) == 0x37 ? 0 : 0x23; if (!r && M64(n + 8)) M8(M64(n + 8)) = 0;
  M8(n + 1) = (u8)r; RET(r);
}
