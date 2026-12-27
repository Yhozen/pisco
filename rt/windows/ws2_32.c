// SPDX-License-Identifier: GPL-2.0-or-later
// Windows Sockets on a machine with no network: start-up succeeds and the local host has a name and a loopback
// address, sockets can be made, bound and configured, what is sent goes nowhere and nothing ever arrives (a
// non-blocking receive says it would block); names resolve to nothing (getaddrinfo fails, as offline). Old apps
// import ws2_32 by ordinal (wsock32 forwards to it). Shared by the 32- and 64-bit runtimes: a SOCKET, the pointers of
// WSADATA and HOSTENT and fd_set's entries are pointer-sized.
#include <time.h>
#include "../rt.h"

#define WSAEWOULDBLOCK 10035
#define WSAENOTSOCK 10038
enum { MAX_SOCKETS = 64 };
// event, wanted: WSAEventSelect's event object and the FD_* it asked for; told: those the event was set for since WSAEnumNetworkEvents
static struct { int used, nonblocking, listening; u16 port; int af, type, protocol; Object *event; u32 wanted, told; } sockets[MAX_SOCKETS];
static u32 sock_of(u64 s) { return (u32)s >= 0x100 && (u32)s < 0x100 + MAX_SOCKETS && sockets[(u32)s - 0x100].used ? (u32)s - 0x100 : ~0u; }
static void wsa_error(Cpu *c, u32 e) { SET_LAST_ERROR(e); }
#define INVALID_SOCKET ((u64)-1 >> (64 - 8 * PTR_SIZE))   // ~0 of a SOCKET's width

IMP(ws2_32, WSAStartup) { // (version, WSADATA*): 2.2
  u64 d = ARG(1);
  // 32-bit: description (+4), status (+261), max sockets (+390); 64-bit: max sockets (+4), description (+16), status (+273)
#if GUEST_BITS == 32
  if (d) { memset((void *)GP(d), 0, 400); M16(d) = (u16)ARG(0); M16(d + 2) = 0x0202; strcpy(GSTR(d + 4), "PISCO sockets (no network)"); strcpy(GSTR(d + 261), "Running"); M16(d + 390) = MAX_SOCKETS; }
#else
  if (d) { memset((void *)GP(d), 0, 408); M16(d) = (u16)ARG(0); M16(d + 2) = 0x0202; M16(d + 4) = MAX_SOCKETS; strcpy(GSTR(d + 16), "PISCO sockets (no network)"); strcpy(GSTR(d + 273), "Running"); }
#endif
  RET(0);
}
IMP(ws2_32, WSACleanup) { RET(0); }
// Winsock 1's blocking hook, called while a call waits: none waits here, so it is kept and never called. The one there
// was at first is the DLL's own, which finds no message to give (FALSE)
static __thread u64 blocking_hook;
static u64 default_hook(void) { return rt_dynamic_import("ws2_32", "WSA_DefaultBlockingHook"); }
IMP(ws2_32, WSA_DefaultBlockingHook) { RET(0); }
IMP(ws2_32, WSASetBlockingHook) { u64 old = blocking_hook ? blocking_hook : default_hook(); blocking_hook = ARG(0); RET(old); }   // (hook): the one before
IMP(ws2_32, WSAUnhookBlockingHook) { blocking_hook = 0; RET(0); }
IMP(ws2_32, WSACancelBlockingCall) { wsa_error(c, 10022); RET(0xFFFFFFFFu); }   // WSAEINVAL: no call is waiting
// iphlpapi.dll on that machine: ERROR_NO_DATA (232), as Windows says on one with no network adapter and no route; the
// size pointer is checked first, as documented (ERROR_INVALID_PARAMETER)
IMP(iphlpapi, GetAdaptersInfo) { RET(ARG(1) ? 232 : 87); }     // (list, &size): Prey's start asks for the adapters' addresses
// (family: 0 any, 2 or 23; flags, reserved, list, &size): the newer question, the same answer
IMP(iphlpapi, GetAdaptersAddresses) { u32 f = (u32)ARG(0); RET(!ARG(4) || (f && f != 2 && f != 23) ? 87 : 232); }
// A ping: a handle can be made, and no address is reached (ERROR_NETWORK_UNREACHABLE)
IMP(iphlpapi, IcmpCreateFile) { RET(0x5E900000u); }
IMP(iphlpapi, IcmpCloseHandle) { int ok = ARG(0) == 0x5E900000u; if (!ok) SET_LAST_ERROR(6); RET(ok); }
IMP(iphlpapi, IcmpSendEcho) { SET_LAST_ERROR(ARG(0) == 0x5E900000u ? 1231 : 6); RET(0); }
IMP(iphlpapi, GetIpForwardTable) { RET(ARG(1) ? 232 : 87); }   // (table, &size, sorted)
IMP(ws2_32, WSAGetLastError) { RET(M32(THREAD(c)->teb + TEB_LAST_ERROR)); }
IMP(ws2_32, WSASetLastError) { wsa_error(c, (u32)ARG(0)); }
IMP(ws2_32, getpeername) { wsa_error(c, sock_of(ARG(0)) == ~0u ? WSAENOTSOCK : 10057); RET(0xFFFFFFFFu); }   // WSAENOTCONN: no socket is ever connected
IMP(ws2_32, socket) { // (af, type, protocol)
  for (u32 i = 0; i < MAX_SOCKETS; i++) if (!sockets[i].used) { sockets[i].used = 1; sockets[i].nonblocking = 0; sockets[i].event = 0; sockets[i].wanted = sockets[i].told = 0; sockets[i].port = 0; sockets[i].listening = 0; sockets[i].af = (int)ARG(0); sockets[i].type = (int)ARG(1); sockets[i].protocol = (int)ARG(2); RET(0x100 + i); return; }
  wsa_error(c, 10024); RET(INVALID_SOCKET);   // WSAEMFILE
}
// (af, type, protocol, WSAPROTOCOL_INFO *, group, flags)
IMP(ws2_32, WSASocketW) { imp_ws2_32_socket(c); }
IMP(ws2_32, WSASocketA) { imp_ws2_32_socket(c); }
static void select_event(u32 i, Object *event, u32 wanted);
IMP(ws2_32, closesocket) { u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; } select_event(i, 0, 0); sockets[i].used = 0; RET(0); }
IMP(ws2_32, bind) { u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; } if (ARG(1)) sockets[i].port = M16(ARG(1) + 2); RET(0); }
IMP(ws2_32, setsockopt) { RET(sock_of(ARG(0)) == ~0u ? (wsa_error(c, WSAENOTSOCK), 0xFFFFFFFFu) : 0); }
IMP(ws2_32, ioctlsocket) { // (socket, command, &argument): FIONBIO turns blocking off or on
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if ((u32)ARG(1) == 0x8004667Eu && ARG(2)) sockets[i].nonblocking = M32(ARG(2)) != 0;
  else if ((u32)ARG(1) == 0x4004667Fu && ARG(2)) M32(ARG(2)) = 0;   // FIONREAD: nothing waiting
  RET(0);
}
// (socket, code, in, in size, out, out size, &bytes returned, overlapped, completion): FIONBIO and FIONREAD as
// ioctlsocket answers them. Every other code (the interfaces' addresses, the extension functions' pointers) is
// WSAEOPNOTSUPP: there is no network to describe, and the caller's fallback runs
IMP(ws2_32, WSAIoctl) {
  u32 i = sock_of(ARG(0)), code = (u32)ARG(1); u64 done = ARG(6);
  if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if (code == 0x8004667Eu && ARG(2) && (u32)ARG(3) >= 4) { sockets[i].nonblocking = M32(ARG(2)) != 0; if (done) M32(done) = 0; RET(0); return; }
  if (code == 0x4004667Fu && ARG(4) && (u32)ARG(5) >= 4) { M32(ARG(4)) = 0; if (done) M32(done) = 4; RET(0); return; }
  if (done) M32(done) = 0;
  wsa_error(c, 10045); RET(0xFFFFFFFFu);   // WSAEOPNOTSUPP
}
IMP(ws2_32, sendto) { u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; } RET((u32)ARG(2)); } // sent, to nowhere
IMP(ws2_32, recvfrom) { // nothing arrives: a non-blocking socket says so; a blocking one would wait for ever
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if (!sockets[i].nonblocking) rt_fatal("ws2_32: recvfrom on a blocking socket would wait for ever: there is no network");
  wsa_error(c, WSAEWOULDBLOCK); RET(0xFFFFFFFFu);
}
IMP(ws2_32, gethostname) { const char *n = "pisco"; if ((u32)ARG(1) < strlen(n) + 1) { wsa_error(c, 10014); RET(0xFFFFFFFFu); return; } strcpy(GSTR(ARG(0)), n); RET(0); }
// (name): every name is this machine, 127.0.0.1. HOSTENT: name, aliases, address type (2), length (4), addresses
// (32-bit: at 0, 4, 8, 10, 12; 64-bit: at 0, 8, 16, 18, 24)
IMP(ws2_32, gethostbyname) {
  static u64 he; if (!he) {
    he = (uptr)calloc(1, 96); u64 addr = he + 40, list = he + 48, aliases = he + 64, name = he + 72;
    M8(addr) = 127; M8(addr + 3) = 1; MP(list) = addr; MP(list + PTR_SIZE) = 0; MP(aliases) = 0; strcpy(GSTR(name), "pisco");
    MP(he) = name; MP(he + PTR_SIZE) = aliases; M16(he + 2 * PTR_SIZE) = 2; M16(he + 2 * PTR_SIZE + 2) = 4; MP(he + (PTR_SIZE == 8 ? 24 : 12)) = list;
  }
  RET(he);
}
// (name, protocol) and (port, protocol): no services database, so no entry (WSANO_DATA). Prey's network start-up asks
// for one and uses its own default port without it
IMP(ws2_32, getservbyname) { wsa_error(c, 11004); RET(0); }
IMP(ws2_32, getservbyport) { wsa_error(c, 11004); RET(0); }
IMP(ws2_32, htons) { u16 v = (u16)ARG(0); RET((u16)(v << 8 | v >> 8)); }
IMP(ws2_32, ntohs) { u16 v = (u16)ARG(0); RET((u16)(v << 8 | v >> 8)); }
IMP(ws2_32, htonl) { RET(__builtin_bswap32((u32)ARG(0))); }
IMP(ws2_32, ntohl) { RET(__builtin_bswap32((u32)ARG(0))); }
IMP(ws2_32, inet_ntoa) { // (in_addr by value): a buffer of the thread's, as Windows has
  static __thread char buf[16]; u32 a = (u32)ARG(0);
  snprintf(buf, sizeof buf, "%u.%u.%u.%u", a & 255, (a >> 8) & 255, (a >> 16) & 255, a >> 24);
  static __thread u64 g; if (!g) g = (uptr)calloc(1, 16);
  strcpy(GSTR(g), buf); RET(g);
}
IMP(ws2_32, connect) { u32 i = sock_of(ARG(0)); wsa_error(c, i == ~0u ? WSAENOTSOCK : 10061); RET(0xFFFFFFFFu); }   // WSAECONNREFUSED: no one is there
IMP(ws2_32, getsockname) { // (socket, sockaddr *, &length): 127.0.0.1 and the port it was bound to
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 a = ARG(1); if (!a || !ARG(2) || M32(ARG(2)) < 16) { wsa_error(c, 10014); RET(0xFFFFFFFFu); return; }
  memset((void *)GP(a), 0, 16); M16(a) = 2; M16(a + 2) = sockets[i].port; M8(a + 4) = 127; M8(a + 7) = 1; M32(ARG(2)) = 16; RET(0);
}
IMP(ws2_32, inet_addr) { // "a.b.c.d" -> the address in network order; INADDR_NONE for anything else
  unsigned a, b, d, e; char x;
  if (sscanf(GSTR(ARG(0)), "%u.%u.%u.%u%c", &a, &b, &d, &e, &x) != 4 || a > 255 || b > 255 || d > 255 || e > 255) { RET(0xFFFFFFFFu); return; }
  RET(a | b << 8 | d << 16 | e << 24);
}
IMP(ws2_32, send) { u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; } RET((u32)ARG(2)); }
IMP(ws2_32, recv) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if (!sockets[i].nonblocking) rt_fatal("ws2_32: recv on a blocking socket would wait for ever: there is no network");
  wsa_error(c, WSAEWOULDBLOCK); RET(0xFFFFFFFFu);
}
// select(n, read fd_set *, write, except, timeval *): nothing is ever readable; every socket can be written to. With
// nothing to report, it waits for its time-out (on a virtual clock, as a Sleep). fd_set: count, then the sockets.
IMP(ws2_32, select) {
  u64 rd = ARG(1), wr = ARG(2), ex = ARG(3), tv = ARG(4); u32 ready = 0;
  if (rd) M32(rd) = 0;
  if (ex) M32(ex) = 0;
  if (wr) ready += M32(wr);
  if (!ready && tv) { u64 us = (u64)M32(tv) * 1000000 + M32(tv + 4); if (rt_clock_virtual()) rt_clock_sleep(us); }
  RET(ready);
}
// fd_set: a count, then the sockets (pointer-sized, from +PTR_SIZE)
IMP(ws2_32, __WSAFDIsSet) { u64 set = ARG(1); u32 n = M32(set); for (u32 k = 0; k < n && k < 64; k++) if (MP(set + PTR_SIZE + PTR_SIZE * k) == ARG(0)) { RET(1); return; } RET(0); }
// (socket, level, name, value *, &length): every option is 0. SO_PROTOCOL_INFOA and W (0x2004, 0x2005): a WSAPROTOCOL_INFO that
// says what the socket was made with, and no more. Its service flags are 0: a socket is no file handle here (XP1_IFS_HANDLES)
IMP(ws2_32, getsockopt) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if ((u32)ARG(1) == 0xFFFF && ((u32)ARG(2) | 1) == 0x2005) {
    u64 p = ARG(3); u32 size = (u32)ARG(2) == 0x2005 ? 628 : 372;
    if (!p || !ARG(4) || M32(ARG(4)) < size) { wsa_error(c, 10014); RET(0xFFFFFFFFu); return; }   // WSAEFAULT
    memset((void *)GP(p), 0, size); M32(p + 76) = sockets[i].af; M32(p + 88) = sockets[i].type; M32(p + 92) = sockets[i].protocol; M32(ARG(4)) = size;
  } else if (ARG(3) && ARG(4) && M32(ARG(4)) >= 4) { M32(ARG(3)) = 0; M32(ARG(4)) = 4; }
  RET(0);
}
// A listening socket: no one ever connects (accept on a blocking one would wait for ever)
IMP(ws2_32, listen) { u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; } sockets[i].listening = 1; RET(0); }
IMP(ws2_32, accept) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(INVALID_SOCKET); return; }
  if (!sockets[i].nonblocking) rt_fatal("ws2_32: accept on a blocking socket would wait for ever: there is no network");
  wsa_error(c, WSAEWOULDBLOCK); RET(INVALID_SOCKET);
}
IMP(ws2_32, shutdown) { RET(sock_of(ARG(0)) == ~0u ? (wsa_error(c, WSAENOTSOCK), 0xFFFFFFFFu) : 0); }
// (address, length, type): no name for any address
IMP(ws2_32, gethostbyaddr) { wsa_error(c, 11001); RET(0); }   // WSAHOST_NOT_FOUND
// (node, service, hints, &result): no names resolve, not even the local ones; callers fall back or go without
IMP(ws2_32, getaddrinfo) { if (ARG(3)) MP(ARG(3)) = 0; wsa_error(c, 11001); RET(11001); }   // WSAHOST_NOT_FOUND
IMP(ws2_32, freeaddrinfo) {}
// (family, address, buffer, size): AF_INET only
IMP(ws2_32, inet_ntop) {
  if ((u32)ARG(0) != 2) { wsa_error(c, 10047); RET(0); return; }   // WSAEAFNOSUPPORT
  u64 a = ARG(1); char b[16]; snprintf(b, sizeof b, "%u.%u.%u.%u", M8(a), M8(a + 1), M8(a + 2), M8(a + 3));
  if (ARG(3) < strlen(b) + 1) { wsa_error(c, 10014); RET(0); return; }
  strcpy(GSTR(ARG(2)), b); RET(ARG(2));
}
// (family, text, address): 1 if it is a dotted IPv4 address, 0 if not, -1 for another family
IMP(ws2_32, inet_pton) {
  if ((u32)ARG(0) != 2) { wsa_error(c, 10047); RET(0xFFFFFFFFu); return; }
  unsigned a, b, d, e; char x;
  if (sscanf(GSTR(ARG(1)), "%u.%u.%u.%u%c", &a, &b, &d, &e, &x) != 4 || a > 255 || b > 255 || d > 255 || e > 255) { RET(0); return; }
  M8(ARG(2)) = (u8)a; M8(ARG(2) + 1) = (u8)b; M8(ARG(2) + 2) = (u8)d; M8(ARG(2) + 3) = (u8)e; RET(1);
}
// (WSAPOLLFD array, count, time-out in ms): nothing is ever readable; every socket can be written to (POLLWRNORM 0x10)
// unless it listens. WSAPOLLFD: SOCKET, events (s16), revents (s16).
IMP(ws2_32, WSAPoll) {
  u64 fds = ARG(0); u32 n = (u32)ARG(1), ready = 0, size = PTR_SIZE + 4 + (PTR_SIZE == 8 ? 4 : 0);
  for (u32 k = 0; k < n; k++) {
    u64 f = fds + (u64)size * k; u32 i = sock_of(MP(f)); u16 ev = M16(f + PTR_SIZE), rev = 0;
    if (i == ~0u) rev = 0x4;                                     // POLLNVAL
    else if (!sockets[i].listening && (ev & 0x10)) rev = 0x10;
    M16(f + PTR_SIZE + 2) = rev; ready += rev != 0;
  }
  s32 ms = (s32)ARG(2);
  if (!ready && ms > 0) { if (rt_clock_virtual()) rt_clock_sleep(1000ull * ms); else { struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000}; nanosleep(&ts, 0); } }
  RET(ready);
}
// (socket, WSABUF array, count, &sent, flags, address, length, overlapped, routine): sent, to nowhere
IMP(ws2_32, WSASendTo) {
  if (sock_of(ARG(0)) == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 b = ARG(1); u32 total = 0; for (u32 k = 0; k < (u32)ARG(2); k++) total += M32(b + 2ull * PTR_SIZE * k);   // WSABUF: length, then the pointer
  if (ARG(3)) M32(ARG(3)) = total;
  RET(0);
}
// (socket, WSABUF array, count, &sent, flags, overlapped, routine) and (socket, WSABUF array, count, &read, &flags, overlapped,
// routine): no socket is ever connected (connect is always refused); one of datagrams may receive without, and nothing arrives
IMP(ws2_32, WSASend) { wsa_error(c, sock_of(ARG(0)) == ~0u ? WSAENOTSOCK : 10057); RET(0xFFFFFFFFu); }   // WSAENOTCONN
IMP(ws2_32, WSARecv) {
  u32 i = sock_of(ARG(0)); if (i == ~0u || sockets[i].type != 2) { wsa_error(c, i == ~0u ? WSAENOTSOCK : 10057); RET(0xFFFFFFFFu); return; }   // (2: SOCK_DGRAM)
  if (!sockets[i].nonblocking) rt_fatal("ws2_32: WSARecv on a blocking socket would wait for ever: there is no network");
  wsa_error(c, WSAEWOULDBLOCK); RET(0xFFFFFFFFu);
}
IMP(ws2_32, WSARecvFrom) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if (!sockets[i].nonblocking) rt_fatal("ws2_32: WSARecvFrom on a blocking socket would wait for ever: there is no network");
  wsa_error(c, WSAEWOULDBLOCK); RET(0xFFFFFFFFu);
}
// ---- events: a WSAEVENT is an event object of the system's, reset by hand, so WaitForMultipleObjects takes it too ----
IMP(ws2_32, WSACreateEvent) { Object *o = rt_object_new(OBJ_EVENT); o->manual = 1; RET(rt_handle_new(o)); }
static Object *event_of(Cpu *c, u64 h) { Object *o = rt_handle_get(h); if (o && o->type == OBJ_EVENT) return o; wsa_error(c, 6); return 0; }   // WSA_INVALID_HANDLE
static void event_state(Object *o, int on) { pthread_mutex_lock(&rt_wait_lock); o->signaled = on; if (on) rt_signal(); pthread_mutex_unlock(&rt_wait_lock); }
IMP(ws2_32, WSACloseEvent) { if (!event_of(c, ARG(0))) { RET(0); return; } rt_handle_close(ARG(0)); RET(1); }
IMP(ws2_32, WSASetEvent) { Object *o = event_of(c, ARG(0)); if (o) event_state(o, 1); RET(o != 0); }
IMP(ws2_32, WSAResetEvent) { Object *o = event_of(c, ARG(0)); if (o) event_state(o, 0); RET(o != 0); }
// (count, events, all, ms, alertable): as WaitForMultipleObjects: the first one set (0..), WSA_WAIT_TIMEOUT (258), or WSA_WAIT_FAILED
IMP(ws2_32, WSAWaitForMultipleEvents) {
  u32 n = (u32)ARG(0); u64 hs[64];
  if (!n || n > 64 || !ARG(1)) { wsa_error(c, 87); RET(0xFFFFFFFFu); return; }   // WSA_INVALID_PARAMETER
  for (u32 i = 0; i < n; i++) { hs[i] = MP(ARG(1) + PTR_SIZE * i); if (!event_of(c, hs[i])) { RET(0xFFFFFFFFu); return; } }
  RET(rt_wait(c, n, hs, ARG(2) != 0, (u32)ARG(3)));
}
// (socket, event or 0, FD_*): the socket does not block from now on, as documented. Of what an event tells of, only
// FD_WRITE (2) ever happens, at once, for a socket of datagrams: what is sent goes nowhere. Nothing arrives, nobody connects, and
// a connect is refused as it is asked for. The socket holds the event: one closed before it stays an object
static void select_event(u32 i, Object *event, u32 wanted) {
  pthread_mutex_lock(&rt_wait_lock);
  Object *old = sockets[i].event; if (event) event->refs++;
  sockets[i].event = event; sockets[i].wanted = wanted; sockets[i].told = 0;
  if (old && --old->refs == 0) free(old);
  if (event && (wanted & 2) && sockets[i].type == 2) { sockets[i].told = 2; event->signaled = 1; rt_signal(); }
  pthread_mutex_unlock(&rt_wait_lock);
}
IMP(ws2_32, WSAEventSelect) {
  u32 i = sock_of(ARG(0)), want = (u32)ARG(2); Object *o = 0;
  if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if (ARG(1) && !(o = event_of(c, ARG(1)))) { RET(0xFFFFFFFFu); return; }
  if (!o && want) { wsa_error(c, 10022); RET(0xFFFFFFFFu); return; }   // WSAEINVAL
  select_event(i, want ? o : 0, want); sockets[i].nonblocking = 1; RET(0);
}
// (socket, event to reset or 0, WSANETWORKEVENTS *: what happened since the last call, then an error for each kind (ten))
IMP(ws2_32, WSAEnumNetworkEvents) {
  u32 i = sock_of(ARG(0)); Object *o = 0;
  if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if (!ARG(2)) { wsa_error(c, 10014); RET(0xFFFFFFFFu); return; }
  if (ARG(1) && !(o = event_of(c, ARG(1)))) { RET(0xFFFFFFFFu); return; }
  memset((void *)GP(ARG(2)), 0, 44); if (o) event_state(o, 0);
  M32(ARG(2)) = sockets[i].told; sockets[i].told = 0; RET(0);
}
// (family, address, text in UTF-16, characters): AF_INET, as inet_ntop
IMP(ws2_32, InetNtopW) {
  if ((u32)ARG(0) != 2) { wsa_error(c, 10047); RET(0); return; }
  u64 a = ARG(1); char b[16]; int n = snprintf(b, sizeof b, "%u.%u.%u.%u", M8(a), M8(a + 1), M8(a + 2), M8(a + 3));
  if (ARG(3) < (u64)n + 1) { wsa_error(c, 87); RET(0); return; }
  for (int i = 0; i <= n; i++) M16(ARG(2) + 2 * i) = (u8)b[i];
  RET(ARG(2));
}
// (sockaddr *, length, name, bytes, service, bytes, flags): the address and the port as numbers. A name was asked for
// (NI_NAMEREQD 4): there is none, WSAHOST_NOT_FOUND
IMP(ws2_32, getnameinfo) {
  u64 a = ARG(0); u32 e = !a || (s32)ARG(1) < 16 ? 10014 : M16(a) != 2 ? 10047 : (u32)ARG(6) & 4 ? 11001 : 0;
  char h[16], p[8];
  if (!e) {
    snprintf(h, sizeof h, "%u.%u.%u.%u", M8(a + 4), M8(a + 5), M8(a + 6), M8(a + 7)); snprintf(p, sizeof p, "%u", M8(a + 2) << 8 | M8(a + 3));
    if ((ARG(2) && (u32)ARG(3) && (u32)ARG(3) <= strlen(h)) || (ARG(4) && (u32)ARG(5) && (u32)ARG(5) <= strlen(p))) e = 122;
    else { if (ARG(2) && (u32)ARG(3)) strcpy(GSTR(ARG(2)), h); if (ARG(4) && (u32)ARG(5)) strcpy(GSTR(ARG(4)), p); }
  }
  if (e) wsa_error(c, e);
  RET(e);
}
// ws2_32's ordinals (as its import library numbers them); wsock32's are the same functions but for three (rt/process.c)
ALIAS(ws2_32, "#1", accept, 12);
ALIAS(ws2_32, "#2", bind, 12);
ALIAS(ws2_32, "#13", listen, 8);
ALIAS(ws2_32, "#22", shutdown, 8);
ALIAS(ws2_32, "#51", gethostbyaddr, 12);
ALIAS(ws2_32, "#3", closesocket, 4);
ALIAS(ws2_32, "#8", htonl, 4);
ALIAS(ws2_32, "#9", htons, 4);
ALIAS(ws2_32, "#10", ioctlsocket, 12);
ALIAS(ws2_32, "#12", inet_ntoa, 4);
ALIAS(ws2_32, "#14", ntohl, 4);
ALIAS(ws2_32, "#15", ntohs, 4);
ALIAS(ws2_32, "#17", recvfrom, 24);
ALIAS(ws2_32, "#20", sendto, 24);
ALIAS(ws2_32, "#21", setsockopt, 20);
ALIAS(ws2_32, "#23", socket, 12);
ALIAS(ws2_32, "#4", connect, 12);
ALIAS(ws2_32, "#6", getsockname, 12);
ALIAS(ws2_32, "#7", getsockopt, 20);
ALIAS(ws2_32, "#11", inet_addr, 4);
ALIAS(ws2_32, "#16", recv, 16);
ALIAS(ws2_32, "#18", select, 20);
ALIAS(ws2_32, "#19", send, 16);
ALIAS(ws2_32, "#151", __WSAFDIsSet, 8);
ALIAS(ws2_32, "#52", gethostbyname, 4);
ALIAS(ws2_32, "#57", gethostname, 8);
ALIAS(ws2_32, "#111", WSAGetLastError, 0);
ALIAS(ws2_32, "#112", WSASetLastError, 4);
ALIAS(ws2_32, "#5", getpeername, 12);
ALIAS(ws2_32, "#55", getservbyname, 8);
ALIAS(ws2_32, "#56", getservbyport, 8);
ALIAS(ws2_32, "#115", WSAStartup, 8);
ALIAS(ws2_32, "#116", WSACleanup, 0);
ALIAS(ws2_32, "#109", WSASetBlockingHook, 4);
ALIAS(ws2_32, "#110", WSAUnhookBlockingHook, 0);
ALIAS(ws2_32, "#113", WSACancelBlockingCall, 0);
