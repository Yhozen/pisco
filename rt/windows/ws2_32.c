// SPDX-License-Identifier: GPL-2.0-or-later
// Windows Sockets on a machine with no network: start-up succeeds and the local host has a name and a loopback
// address, sockets can be made, bound and configured, and names resolve to nothing (getaddrinfo fails, as offline).
// Datagrams (UDP) sent to 127.x.x.x reach the app's own socket bound to that port, as on a computer that is offline: a
// game's server and its client in one process (Strife). So does a connection (TCP) to an app's own socket that listens there,
// or on ::1: Boost.Asio, in GOG's Galaxy64.dll, wakes a thread that waits in select over one. What is sent anywhere else goes
// nowhere, nothing arrives from outside (a non-blocking receive says it would block), and no one is ever connected to. Old apps
// import ws2_32 by ordinal (wsock32 forwards to it). Shared by the 32- and 64-bit runtimes: a SOCKET, the pointers of
// WSADATA and HOSTENT and fd_set's entries are pointer-sized.
#include "../rt.h"

#define WSAEWOULDBLOCK 10035
#define WSAENOTSOCK 10038
enum { MAX_SOCKETS = 64 };
// event, wanted: WSAEventSelect's event object and the FD_* it asked for; told: those the event was set for since WSAEnumNetworkEvents
// port, ip: in network order, as an address has them (ip 0: any address); reuse: SO_REUSEADDR; said: the event was set for
// what waits now (tell_read). first, last: the datagrams that
// wait to be read, `waiting` bytes of them, at most `room` (SO_RCVBUF; Windows' own is 64 KiB): what comes beyond is dropped, as
// UDP does. All of it under rt_wait_lock, as the events are
// patience: SO_RCVTIMEO, the milliseconds a receive that blocks waits (0: for ever)
// a stream's: end: its side of its connection; queue: the ones a listener has not accepted, at most `backlog`; failed: the error
// of the last connect (SO_ERROR).
// born: which socket() of the app's this was, for a wait to tell a new socket of an old number
// One side of a connection between two of the app's sockets: what the other side sent and this one has not read (bytes, from
// `at`, `size` of them), its own address and the other's. done: no more comes (the other side closed, or shut down its sending);
// reset: the error a send or a receive has from now on; shut: this side sends no more. In a listener's queue until it is accepted
typedef struct End { struct End *other, *next; u8 *bytes; u32 at, size; u16 port, to_port; u32 ip, to_ip; u32 reset; int done, shut, readers; } End;
typedef struct Datagram { struct Datagram *next; u32 size, ip; u16 from; u8 bytes[]; } Datagram;
static struct { u32 born; int used, nonblocking, listening, reuse, said; u16 port; u32 ip; int af, type, protocol; Object *event; u32 wanted, told; Datagram *first, *last; u32 waiting, room, patience; End *end, *queue; u32 backlog, failed; } sockets[MAX_SOCKETS];
static u32 births;
typedef struct Watch { Object *event; struct Watch *next; } Watch;   // a select or WSAPoll that waits: its event is set as a datagram arrives, and as a socket closes
static Watch *watches;
static void tell_watches(void) { for (Watch *w = watches; w; w = w->next) w->event->signaled = 1; if (watches) rt_signal(); }   // (rt_wait_lock held)
static u32 sock_of(u64 s) { return (u32)s >= 0x100 && (u32)s < 0x100 + MAX_SOCKETS && sockets[(u32)s - 0x100].used ? (u32)s - 0x100 : ~0u; }
static void wsa_error(Cpu *c, u32 e) { SET_LAST_ERROR(e); }
static void drop_datagrams(u32 i) { for (Datagram *d = sockets[i].first, *n; d; d = n) { n = d->next; free(d); } sockets[i].first = sockets[i].last = 0; sockets[i].waiting = 0; }
static int same_kind(u32 k, u32 i) { return sockets[k].used && sockets[k].type == sockets[i].type && sockets[k].af == sockets[i].af; }
static int port_free(u32 i, u16 port) { for (u32 k = 0; k < MAX_SOCKETS; k++) if (same_kind(k, i) && sockets[k].port == port) return 0; return 1; }
// the socket a datagram to 127.x.x.x comes to: the one bound to that very address, else one bound to any
static u32 receiver(u32 ip, u16 port) {
  u32 any = ~0u;
  for (u32 k = 0; k < MAX_SOCKETS; k++) if (sockets[k].used && sockets[k].type == 2 && sockets[k].af == 2 && port && sockets[k].port == port) { if (sockets[k].ip == ip) return k; if (!sockets[k].ip && any == ~0u) any = k; }
  return any;
}
// a port of the system's choice (49152 and up), for a socket bound to port 0 or one that sends without a bind
static void any_port(u32 i) {
  static u16 next = 49152;
  for (int k = 0; k < 16384; k++) { u16 p = next; next = next == 65535 ? 49152 : next + 1; p = (u16)(p << 8 | p >> 8); if (port_free(i, p)) { sockets[i].port = p; return; } }
}
// FD_READ: a datagram waits at a socket that asked to be told: as one arrives, as one is left after a read, and as it asks, if it
// was not told of it before (as Windows does it: fixtures/loopback). rt_wait_lock held
static void tell_read(u32 i) { if (sockets[i].first && sockets[i].event && (sockets[i].wanted & 1)) { sockets[i].told |= 1; sockets[i].said = 1; sockets[i].event->signaled = 1; rt_signal(); } }
// a datagram gathered from `n` WSABUFs (or one buffer), sent from socket i to a sockaddr: 0, or why it was refused
static u32 send_datagram(u32 i, u64 to, const u64 *at, const u32 *len, u32 n) {
  if (sockets[i].type != 2 || !to || M16(to) != 2) return 0;
  u64 size = 0; for (u32 b = 0; b < n; b++) size += len[b];
  if (size > 65507) return 10040;         // WSAEMSGSIZE: no datagram is larger
  pthread_mutex_lock(&rt_wait_lock);
  if (!sockets[i].port) any_port(i);
  u32 k = M8(to + 4) == 127 ? receiver(M32(to + 4), M16(to + 2)) : ~0u;
  Datagram *d = k != ~0u && sockets[k].waiting + size <= sockets[k].room ? malloc(sizeof *d + size) : 0;
  if (d) {
    d->next = 0; d->size = (u32)size; d->from = sockets[i].port; d->ip = sockets[i].ip ? sockets[i].ip : 0x0100007F; u8 *o = d->bytes;
    for (u32 b = 0; b < n; b++) { memcpy(o, (void *)GP(at[b]), len[b]); o += len[b]; }
    if (sockets[k].last) sockets[k].last->next = d; else sockets[k].first = d;
    sockets[k].last = d; sockets[k].waiting += (u32)size; tell_read(k);
    tell_watches();
  }
  pthread_mutex_unlock(&rt_wait_lock);
  return 0;
}
// the next datagram into `n` WSABUFs (or one buffer): its bytes, or -1 with no datagram (none = 1) or with one that is
// larger than the room for it (WSAEMSGSIZE: the rest of it is lost). from, from_len: the sender's sockaddr, if asked for
static s32 take_datagram(Cpu *c, u32 i, const u64 *at, const u32 *len, u32 n, u32 flags, u64 from, u64 from_len, int *none) {
  pthread_mutex_lock(&rt_wait_lock);
  Datagram *d = sockets[i].first; *none = !d;
  if (!d) { pthread_mutex_unlock(&rt_wait_lock); return -1; }
  u32 done = 0;
  for (u32 b = 0; b < n && done < d->size; b++) { u32 m = d->size - done < len[b] ? d->size - done : len[b]; memcpy((void *)GP(at[b]), d->bytes + done, m); done += m; }
  if (from && from_len && M32(from_len) >= 16) { memset((void *)GP(from), 0, 16); M16(from) = 2; M16(from + 2) = d->from; M32(from + 4) = d->ip; M32(from_len) = 16; }
  int cut = done < d->size;
  if (!(flags & 2)) { sockets[i].first = d->next; if (!d->next) sockets[i].last = 0; sockets[i].waiting -= d->size; free(d); sockets[i].said = 0; tell_read(i); }   // (2: MSG_PEEK leaves it)
  pthread_mutex_unlock(&rt_wait_lock);
  if (cut) { wsa_error(c, 10040); return -1; }
  return (s32)done;
}
static u64 net_now_us(void) { return rt_clock_virtual() ? rt_clock_virtual_us() : (u64)host_now_us(); }   // (not a held clock's: rt_wait's time)
static int readable(u32 i); static int writable(u32 i);
// A call on a socket that blocks waits, as on Windows: until ok(i), its time is over (WSAETIMEDOUT; 0 ms: it has none) or
// another thread closes the socket (WSAEINTR)
static u32 wait_until(Cpu *c, u64 s, u32 i, int (*ok)(u32), u32 ms) {
  u32 born = sockets[i].born, e = 0; u64 until = net_now_us() + 1000ull * ms;
  Watch w = {.event = rt_object_new(OBJ_EVENT)}; u64 h = rt_handle_new(w.event);
  pthread_mutex_lock(&rt_wait_lock); w.event->refs++; w.next = watches; watches = &w; pthread_mutex_unlock(&rt_wait_lock);
  for (;;) {   // (the event is set for what comes to any socket: this one is looked at each time)
    if (sock_of(s) != i || sockets[i].born != born) { e = 10004; break; }
    if (ok(i)) break;
    u64 now = net_now_us(); if (ms && now >= until) { e = 10060; break; }
    rt_wait(c, 1, &h, 0, ms ? (u32)((until - now + 999) / 1000) : 0xFFFFFFFFu);
  }
  pthread_mutex_lock(&rt_wait_lock); for (Watch **p = &watches; *p; p = &(*p)->next) if (*p == &w) { *p = w.next; break; } pthread_mutex_unlock(&rt_wait_lock);
  rt_handle_close(h); rt_object_release(w.event);
  return e;
}
// A receive of datagrams: -1 with the error said, else as take_datagram
static s32 receive(Cpu *c, u64 s, u32 i, const u64 *at, const u32 *len, u32 n, u32 flags, u64 from, u64 from_len) {
  int none; s32 r = take_datagram(c, i, at, len, n, flags, from, from_len, &none);
  if (!none) return r;
  while (none) {
    if (sockets[i].nonblocking) { wsa_error(c, WSAEWOULDBLOCK); return -1; }
    u32 e = wait_until(c, s, i, readable, sockets[i].patience); if (e) { wsa_error(c, e); return -1; }
    r = take_datagram(c, i, at, len, n, flags, from, from_len, &none);
  }
  return r;
}
static u32 all_waiting(u32 i) { pthread_mutex_lock(&rt_wait_lock); u32 n = sockets[i].end ? sockets[i].end->size : sockets[i].waiting; pthread_mutex_unlock(&rt_wait_lock); return n; }
// ---- streams (TCP) between the app's own sockets, as Windows 11 does them (measured: fixtures/loopback) ----
enum { END_ROOM = 65536 };   // the bytes that wait at one side at most
static int readable(u32 i) {   // a datagram or bytes, a stream's end, or somebody to accept
  if (i == ~0u) return 0;
  if (sockets[i].type != 1) return __atomic_load_n(&sockets[i].first, __ATOMIC_ACQUIRE) != 0;
  pthread_mutex_lock(&rt_wait_lock); End *e = sockets[i].end; int r = sockets[i].queue || (e && (e->size || e->done || e->reset)); pthread_mutex_unlock(&rt_wait_lock);
  return r;
}
static int writable(u32 i) {   // a socket of datagrams always; a stream that is connected, when there is room at the other side
  if (sockets[i].type != 1) return 1;
  pthread_mutex_lock(&rt_wait_lock); End *e = sockets[i].end; int r = e && (e->reset || !e->other || e->other->size < END_ROOM); pthread_mutex_unlock(&rt_wait_lock);
  return r;
}
// (rt_wait_lock held from here to connect_to) what happened to a socket, for WSAEventSelect: FD_READ 1, FD_WRITE 2, FD_ACCEPT 8,
// FD_CONNECT 0x10, FD_CLOSE 0x20; and whoever waits looks again
static void tell_stream(u32 i, u32 what) {
  if (i != ~0u && sockets[i].event && (what &= sockets[i].wanted)) { sockets[i].told |= what; sockets[i].event->signaled = 1; rt_signal(); }
  tell_watches();
}
static u32 socket_of(const End *e) { for (u32 k = 0; k < MAX_SOCKETS; k++) if (e && sockets[k].used && sockets[k].end == e) return k; return ~0u; }
static void end_close(End *e, u32 reset) {   // reset: what the other side has from now on (WSAECONNRESET when this one left bytes unread)
  End *o = e->other; if (o) { o->other = 0; o->done = 1; if (reset || e->size) o->reset = 10054; tell_stream(socket_of(o), 0x20); }
  free(e->bytes); free(e);
}
static u32 listener(int af, u32 ip, u16 port) {   // as receiver(): the one bound to that very address before one bound to any
  u32 any = ~0u;
  for (u32 k = 0; k < MAX_SOCKETS; k++) if (sockets[k].used && sockets[k].listening && sockets[k].type == 1 && sockets[k].af == af && sockets[k].port == port) { if (sockets[k].ip == ip) return k; if (!sockets[k].ip && any == ~0u) any = k; }
  return any;
}
static u32 connect_to(u32 i, u32 ip, u16 port) {   // both sides are made; the listener's waits in its queue. 0, or WSAECONNREFUSED
  u32 k = listener(sockets[i].af, ip, port), n = 0; if (k == ~0u) return 10061;
  End **q = &sockets[k].queue; while (*q) { q = &(*q)->next; n++; } if (n >= sockets[k].backlog) return 10061;
  if (!sockets[i].port) any_port(i);
  if (!sockets[i].ip) sockets[i].ip = ip;
  End *mine = calloc(1, sizeof *mine), *theirs = calloc(1, sizeof *theirs); mine->other = theirs; theirs->other = mine;
  mine->port = theirs->to_port = sockets[i].port; mine->ip = theirs->to_ip = sockets[i].ip; mine->to_port = theirs->port = port; mine->to_ip = theirs->ip = ip;
  sockets[i].end = mine; *q = theirs; tell_stream(k, 8); tell_stream(i, 0x12);
  return 0;
}
// the bytes of `n` buffers sent (-1 with the error said): all of them on a socket that blocks, which waits for room; else what there is room for
static s32 stream_send(Cpu *c, u64 s, u32 i, const u64 *at, const u32 *len, u32 n) {
  u32 sent = 0, k = 0, from = 0, e = 0;
  while (!e) {
    pthread_mutex_lock(&rt_wait_lock); End *m = sockets[i].end, *o = m ? m->other : 0;
    if (!m) e = 10057; else if (m->shut) e = 10058; else if (m->reset) e = m->reset;
    else if (!o) { m->reset = 10053; for (; k < n; k++, from = 0) sent += len[k] - from; }   // (taken, and lost: the next call hears of it)
    else {
      u32 before = o->size, room = o->size < END_ROOM ? END_ROOM - o->size : 0, want = 0; for (u32 b = k; b < n; b++) want += len[b] - (b == k ? from : 0);
      if (want > room) want = room;
      if (want) { u8 *all = malloc(o->size + want); memcpy(all, o->bytes + o->at, o->size); free(o->bytes); o->bytes = all; o->at = 0; }
      while (k < n && (want || from == len[k])) { u32 m2 = len[k] - from < want ? len[k] - from : want; memcpy(o->bytes + o->size, (void *)GP(at[k] + from), m2); o->size += m2; want -= m2; sent += m2; from += m2; if (from == len[k]) { k++; from = 0; } }
      if (o->size != before) tell_stream(before ? ~0u : socket_of(o), 1);
    }
    pthread_mutex_unlock(&rt_wait_lock);
    if (e || k == n) break;
    if (sockets[i].nonblocking) { if (sent) break; e = WSAEWOULDBLOCK; } else e = wait_until(c, s, i, writable, 0);
  }
  if (e) { wsa_error(c, e); return -1; }
  return (s32)sent;
}
// bytes for `n` buffers (-1 with the error said; 0: the other side sends no more), as they come; MSG_WAITALL (8) waits until they are full
static s32 stream_receive(Cpu *c, u64 s, u32 i, const u64 *at, const u32 *len, u32 n, u32 flags) {
  u32 got = 0, want = 0, e = 0; for (u32 b = 0; b < n; b++) want += len[b];
  for (;;) {
    pthread_mutex_lock(&rt_wait_lock); End *m = sockets[i].end; int over = 0;
    if (!m) e = 10057;
    else if (m->size) {
      u32 k = 0, to = got, take = m->size < want - got ? m->size : want - got, left = take; const u8 *p = m->bytes + m->at; while (k < n && to >= len[k]) to -= len[k++];
      while (left) { u32 m2 = len[k] - to < left ? len[k] - to : left; memcpy((void *)GP(at[k] + to), p, m2); p += m2; left -= m2; k++; to = 0; }
      got += take;
      if (!(flags & 2)) { int full = m->size >= END_ROOM; m->at += take; m->size -= take; if (m->size) tell_stream(i, 1); if (full && m->other) tell_stream(socket_of(m->other), 2); else tell_watches(); }
    } else if (m->reset) e = m->reset; else if (m->done) over = 1;
    int more = !e && !over && (got ? (flags & 10) == 8 && got < want : want != 0);
    if (more && sockets[i].nonblocking) { if (!got) e = WSAEWOULDBLOCK; more = 0; }
    if (more) m->readers++;   // (a close in the meantime breaks the connection off)
    pthread_mutex_unlock(&rt_wait_lock);
    if (!more) break;
    u32 waited = wait_until(c, s, i, readable, sockets[i].patience);
    if (waited == 10004) { if (!got) e = 10053; break; }   // WSAECONNABORTED; its side is gone
    pthread_mutex_lock(&rt_wait_lock); m->readers--; pthread_mutex_unlock(&rt_wait_lock);
    if (waited) { if (!got) e = waited; break; }
  }
  if (e) { wsa_error(c, e); return -1; }
  return (s32)got;
}
// an address of a socket's family: into a sockaddr of 16 or 28 bytes, and its length. ::1 and 127.0.0.1 are kept as their last four bytes
static u32 put_address(int af, u32 ip, u16 port, u64 to, u64 length) {
  u32 size = af == 23 ? 28 : 16; if (!to || !length || M32(length) < size) return 10014;
  memset((void *)GP(to), 0, size); M16(to) = (u16)af; M16(to + 2) = port; M32(to + (af == 23 ? 20 : 4)) = ip; M32(length) = size; return 0;
}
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
IMP(ws2_32, getpeername) {   // (socket, sockaddr *, &length)
  u32 i = sock_of(ARG(0)), e = i == ~0u ? WSAENOTSOCK : 0; End *m = 0;
  pthread_mutex_lock(&rt_wait_lock); if (!e && !(m = sockets[i].end)) e = 10057; if (!e) e = put_address(sockets[i].af, m->to_ip, m->to_port, ARG(1), ARG(2)); pthread_mutex_unlock(&rt_wait_lock);
  if (e) wsa_error(c, e);
  RET(e ? 0xFFFFFFFFu : 0);
}
static void new_socket(Cpu *c, int af, int type, int protocol) {
  u32 i = 0; pthread_mutex_lock(&rt_wait_lock);
  while (i < MAX_SOCKETS && sockets[i].used) i++;
  if (i < MAX_SOCKETS) { memset(&sockets[i], 0, sizeof sockets[i]); sockets[i].born = ++births; sockets[i].room = 65536; sockets[i].af = af; sockets[i].type = type; sockets[i].protocol = protocol; sockets[i].used = 1; }
  pthread_mutex_unlock(&rt_wait_lock);
  if (i == MAX_SOCKETS) { wsa_error(c, 10024); RET(INVALID_SOCKET); return; }   // WSAEMFILE
  RET(0x100 + i);
}
IMP(ws2_32, socket) { new_socket(c, (int)ARG(0), (int)ARG(1), (int)ARG(2)); }   // (af, type, protocol)
// (af, type, protocol, WSAPROTOCOL_INFO *, group, flags)
IMP(ws2_32, WSASocketW) { imp_ws2_32_socket(c); }
IMP(ws2_32, WSASocketA) { imp_ws2_32_socket(c); }
static void select_event(u32 i, Object *event, u32 wanted);
IMP(ws2_32, closesocket) { u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; } select_event(i, 0, 0); pthread_mutex_lock(&rt_wait_lock); drop_datagrams(i);
  if (sockets[i].end) { End *e = sockets[i].end; sockets[i].end = 0; end_close(e, e->readers); } for (End *e = sockets[i].queue, *n; e; e = n) { n = e->next; end_close(e, 1); } sockets[i].queue = 0; sockets[i].used = 0; tell_watches(); pthread_mutex_unlock(&rt_wait_lock); RET(0); }
// port 0: one of the system's choice. The same address and port as another socket of the kind: WSAEADDRINUSE, or WSAEACCES when
// only this one has SO_REUSEADDR; both may share it. An address of its own beside a socket bound to any is allowed, as on Windows. A second bind: WSAEINVAL
IMP(ws2_32, bind) {
  u32 i = sock_of(ARG(0)), e = 0; if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 a = ARG(1); if (!a) { RET(0); return; }
  u16 port = M16(a + 2); u32 ip = M16(a) == 2 ? M32(a + 4) : M16(a) == 23 && (u32)ARG(2) >= 28 ? M32(a + 20) : 0;   // (AF_INET6: its last four bytes tell :: from ::1)
  pthread_mutex_lock(&rt_wait_lock);
  if (sockets[i].port) e = 10022;
  for (u32 k = 0; k < MAX_SOCKETS && port && !e; k++) if (same_kind(k, i) && sockets[k].port == port && sockets[k].ip == ip && !(sockets[k].reuse && sockets[i].reuse)) e = sockets[i].reuse ? 10013 : 10048;
  if (!e) { if (port) sockets[i].port = port; else any_port(i); sockets[i].ip = ip; }
  pthread_mutex_unlock(&rt_wait_lock);
  if (e) wsa_error(c, e);
  RET(e ? 0xFFFFFFFFu : 0);
}
IMP(ws2_32, setsockopt) { // (socket, level, name, value *, length): of SOL_SOCKET's, SO_RCVBUF, SO_REUSEADDR and SO_RCVTIMEO are kept; the others change nothing
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if ((u32)ARG(1) == 0xFFFF && ARG(3) && (u32)ARG(4) >= 4) { if ((u32)ARG(2) == 0x1002) sockets[i].room = M32(ARG(3)); else if ((u32)ARG(2) == 4) sockets[i].reuse = M32(ARG(3)) != 0; else if ((u32)ARG(2) == 0x1006) sockets[i].patience = M32(ARG(3)); }
  RET(0);
}
IMP(ws2_32, ioctlsocket) { // (socket, command, &argument): FIONBIO turns blocking off or on
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if ((u32)ARG(1) == 0x8004667Eu && ARG(2)) sockets[i].nonblocking = M32(ARG(2)) != 0;
  else if ((u32)ARG(1) == 0x4004667Fu && ARG(2)) M32(ARG(2)) = all_waiting(i);   // FIONREAD: of every datagram there, as on Windows
  RET(0);
}
// (socket, code, in, in size, out, out size, &bytes returned, overlapped, completion): FIONBIO and FIONREAD as
// ioctlsocket answers them. Every other code (the interfaces' addresses, the extension functions' pointers) is
// WSAEOPNOTSUPP: there is no network to describe, and the caller's fallback runs
IMP(ws2_32, WSAIoctl) {
  u32 i = sock_of(ARG(0)), code = (u32)ARG(1); u64 done = ARG(6);
  if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if (code == 0x8004667Eu && ARG(2) && (u32)ARG(3) >= 4) { sockets[i].nonblocking = M32(ARG(2)) != 0; if (done) M32(done) = 0; RET(0); return; }
  if (code == 0x4004667Fu && ARG(4) && (u32)ARG(5) >= 4) { M32(ARG(4)) = all_waiting(i); if (done) M32(done) = 4; RET(0); return; }
  if (done) M32(done) = 0;
  wsa_error(c, 10045); RET(0xFFFFFFFFu);   // WSAEOPNOTSUPP
}
IMP(ws2_32, sendto) { // (socket, bytes, length, flags, address, length)
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 at = ARG(1); u32 n = (u32)ARG(2); if (sockets[i].type == 1) { RET((u32)stream_send(c, ARG(0), i, &at, &n, 1)); return; }
  u32 e = send_datagram(i, ARG(4), &at, &n, 1); if (e) wsa_error(c, e); RET(e ? 0xFFFFFFFFu : n);
}
IMP(ws2_32, recvfrom) { // (socket, buffer, length, flags, address, &length)
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 at = ARG(1); u32 n = (u32)ARG(2); RET((u32)(sockets[i].type == 1 ? stream_receive(c, ARG(0), i, &at, &n, 1, (u32)ARG(3)) : receive(c, ARG(0), i, &at, &n, 1, (u32)ARG(3), ARG(4), ARG(5))));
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
// (socket, sockaddr *, length): a stream to an app's own socket that listens on 127.x.x.x or ::1 is connected at once. Nobody
// else is there: WSAECONNREFUSED, also at once (Windows tries for two seconds). A socket that does not block says WSAEWOULDBLOCK
// to a loopback address, and select tells how it went
IMP(ws2_32, connect) {
  u32 i = sock_of(ARG(0)), e; u64 a = ARG(1); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  int six = a && (s32)ARG(2) >= 28 && M16(a) == 23, own = 0; u32 ip = 0;
  if (a && (s32)ARG(2) >= 16 && M16(a) == 2) { ip = M32(a + 4); own = M8(a + 4) == 127; }
  else if (six) { ip = M32(a + 20); own = !M64(a + 8) && !M32(a + 16) && ip == 0x01000000u; }
  if (sockets[i].type != 1) e = 10061;
  else if (!a || (u32)ARG(2) < (sockets[i].af == 23 ? 28 : 16) || M16(a) != sockets[i].af) e = 10014;
  else {
    pthread_mutex_lock(&rt_wait_lock);
    if (sockets[i].end) e = 10056; else if (sockets[i].listening) e = 10022; else if (!M16(a + 2)) e = 10049;   // WSAEISCONN, WSAEINVAL, WSAEADDRNOTAVAIL
    else {
      e = sockets[i].failed = own ? connect_to(i, ip, M16(a + 2)) : 10061;
      if (e) tell_stream(i, 0x10);
      if (own && sockets[i].nonblocking) e = WSAEWOULDBLOCK;
    }
    pthread_mutex_unlock(&rt_wait_lock);
  }
  if (e) wsa_error(c, e);
  RET(e ? 0xFFFFFFFFu : 0);
}
IMP(ws2_32, getsockname) { // (socket, sockaddr *, &length): the address (0.0.0.0: any) and the port it was bound to; not bound yet: WSAEINVAL
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u32 e = !ARG(1) || !ARG(2) ? 10014 : !sockets[i].port ? 10022 : put_address(sockets[i].af, sockets[i].ip, sockets[i].port, ARG(1), ARG(2));
  if (e) wsa_error(c, e);
  RET(e ? 0xFFFFFFFFu : 0);
}
IMP(ws2_32, inet_addr) { // "a.b.c.d" -> the address in network order; INADDR_NONE for anything else
  unsigned a, b, d, e; char x;
  if (sscanf(GSTR(ARG(0)), "%u.%u.%u.%u%c", &a, &b, &d, &e, &x) != 4 || a > 255 || b > 255 || d > 255 || e > 255) { RET(0xFFFFFFFFu); return; }
  RET(a | b << 8 | d << 16 | e << 24);
}
IMP(ws2_32, send) {   // (socket, bytes, length, flags): a stream's; a socket of datagrams is never connected, and what it sends is lost
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 at = ARG(1); u32 n = (u32)ARG(2); RET(sockets[i].type == 1 ? (u32)stream_send(c, ARG(0), i, &at, &n, 1) : n);
}
IMP(ws2_32, recv) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 at = ARG(1); u32 n = (u32)ARG(2); RET((u32)(sockets[i].type == 1 ? stream_receive(c, ARG(0), i, &at, &n, 1, (u32)ARG(3)) : receive(c, ARG(0), i, &at, &n, 1, (u32)ARG(3), 0, 0)));
}
// A select or WSAPoll that found nothing waits: at most until `until` on the host's clock (its own, which a recipe's longest_frame
// does not hold), where a datagram that arrives ends it; on a virtual clock the time passes as a Sleep's, and what came meanwhile is found after it. Whether to look again
typedef struct { Watch w; u64 handle, begin, until, told; int slept; u32 born; } NetWait;   // born: the last socket there was as it began; told: what rt_wait told the held clock of
static int net_wait(Cpu *c, NetWait *n, u64 us) {
  if (rt_clock_virtual()) { if (n->slept) return 0; n->slept = 1; rt_clock_sleep(us); return 1; }
  if (!n->handle) {   // (watched from here on: the caller looks once more before it waits)
    n->begin = (u64)host_now_us(); n->until = n->begin + us; n->w.event = rt_object_new(OBJ_EVENT); n->handle = rt_handle_new(n->w.event);
    pthread_mutex_lock(&rt_wait_lock); n->w.event->refs++; n->w.next = watches; watches = &n->w; pthread_mutex_unlock(&rt_wait_lock); return 1;
  }
  u64 now = (u64)host_now_us(), all = n->until - n->begin;
  if (now >= n->until) { if (all > n->told) rt_clock_slept(all - n->told); return 0; }   // (a time-out in pieces was all of the app's own asking; how late the host was is not)
  u64 ms = (n->until - now + 999) / 1000; if (ms > 0xFFFFFFFEu) ms = 0xFFFFFFFEu;   // (all ones is for ever)
  u32 r = rt_wait(c, 1, &n->handle, 0, (u32)ms);   // (the event resets itself)
  if (r == 258) n->told += 1000 * ms;
  return r != 0xFFFFFFFFu;
}
static void net_wait_end(NetWait *n) {
  if (!n->handle) return;
  pthread_mutex_lock(&rt_wait_lock); for (Watch **w = &watches; *w; w = &(*w)->next) if (*w == &n->w) { *w = n->w.next; break; } pthread_mutex_unlock(&rt_wait_lock);
  rt_handle_close(n->handle); rt_object_release(n->w.event);
}
// select(n, read fd_set *, write, except, timeval *): a socket is readable when a datagram, bytes, a stream's end or somebody to
// accept waits; one of datagrams can always be written to, a stream when it is connected and there is room; in the except
// set is a stream whose connect was refused. With nothing to report, it waits for its time-out; with none given (for ever, on Windows) it answers at once. No socket
// in any set: WSAEINVAL; one that is none: WSAENOTSOCK; one closed as the call waits is readable, and WSAENOTSOCK
// in the except set, as on Windows; so is a negative time-out none. fd_set: count, then the sockets.
static u32 set_count(u64 set) { u32 n = set ? M32(set) : 0; return n > 64 ? 64 : n; }
static u32 sock_since(u64 s, const NetWait *w) { u32 i = sock_of(s); return i != ~0u && (s32)(sockets[i].born - w->born) > 0 ? ~0u : i; }   // (a new one of the number is not it)
static int set_gone(u64 set, const NetWait *w) { for (u32 k = 0, n = set_count(set); k < n; k++) if (sock_since(MP(set + PTR_SIZE + PTR_SIZE * k), w) == ~0u) return 1; return 0; }
static int to_read(u64 s, const NetWait *w) { u32 i = sock_since(s, w); return i == ~0u || readable(i); }
static int to_write(u64 s, const NetWait *w) { u32 i = sock_since(s, w); return i == ~0u || writable(i); }
static int to_except(u64 s, const NetWait *w) { u32 i = sock_since(s, w); return i != ~0u && sockets[i].failed; }
static u32 set_ready(u64 set, const NetWait *w, int (*is)(u64, const NetWait *), int keep) {   // how many are; keep: the set has only those then
  u32 in = 0; for (u32 k = 0, n = set_count(set); k < n; k++) { u64 h = MP(set + PTR_SIZE + PTR_SIZE * k); if (is(h, w)) { if (keep) MP(set + PTR_SIZE + PTR_SIZE * in) = h; in++; } }
  if (keep && set) M32(set) = in;
  return in;
}
IMP(ws2_32, select) {
  u64 rd = ARG(1), wr = ARG(2), ex = ARG(3), tv = ARG(4), us; u32 ready; NetWait w = {.born = births}; s64 asks = tv ? (s64)(s32)M32(tv) * 1000000 + (s32)M32(tv + 4) : 0; us = asks > 0 ? (u64)asks : 0;
  if (!set_count(rd) && !set_count(wr) && !set_count(ex)) { wsa_error(c, 10022); RET(0xFFFFFFFFu); return; }
  if (set_gone(rd, &w) || set_gone(wr, &w) || set_gone(ex, &w)) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  do {
    ready = set_ready(rd, &w, to_read, 0) + set_ready(wr, &w, to_write, 0) + set_ready(ex, &w, to_except, 0);
    if (!ready && set_gone(ex, &w)) { net_wait_end(&w); if (rd) M32(rd) = 0; if (wr) M32(wr) = 0; M32(ex) = 0; wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  } while (!ready && us && net_wait(c, &w, us));
  net_wait_end(&w);
  RET(set_ready(rd, &w, to_read, 1) + set_ready(wr, &w, to_write, 1) + set_ready(ex, &w, to_except, 1));
}
// fd_set: a count, then the sockets (pointer-sized, from +PTR_SIZE)
IMP(ws2_32, __WSAFDIsSet) { u64 set = ARG(1); u32 n = M32(set); for (u32 k = 0; k < n && k < 64; k++) if (MP(set + PTR_SIZE + PTR_SIZE * k) == ARG(0)) { RET(1); return; } RET(0); }
// (socket, level, name, value *, &length): every option is 0 but SO_RCVBUF and SO_ERROR, the last connect's. SO_PROTOCOL_INFOA and W (0x2004, 0x2005): a WSAPROTOCOL_INFO that
// says what the socket was made with, and no more. Its service flags are 0: a socket is no file handle here (XP1_IFS_HANDLES)
IMP(ws2_32, getsockopt) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if ((u32)ARG(1) == 0xFFFF && ((u32)ARG(2) | 1) == 0x2005) {
    u64 p = ARG(3); u32 size = (u32)ARG(2) == 0x2005 ? 628 : 372;
    if (!p || !ARG(4) || M32(ARG(4)) < size) { wsa_error(c, 10014); RET(0xFFFFFFFFu); return; }   // WSAEFAULT
    memset((void *)GP(p), 0, size); M32(p + 76) = sockets[i].af; M32(p + 88) = sockets[i].type; M32(p + 92) = sockets[i].protocol; M32(ARG(4)) = size;
  } else if (ARG(3) && ARG(4) && M32(ARG(4)) >= 4) { M32(ARG(3)) = (u32)ARG(1) != 0xFFFF ? 0 : (u32)ARG(2) == 0x1002 ? sockets[i].room : (u32)ARG(2) == 0x1007 ? sockets[i].failed : 0; M32(ARG(4)) = 4; }
  RET(0);
}
// (socket, how many may wait): bound first (WSAEINVAL)
IMP(ws2_32, listen) {
  u32 i = sock_of(ARG(0)), e = i == ~0u ? WSAENOTSOCK : sockets[i].type != 1 ? 10045 : sockets[i].end ? 10056 : !sockets[i].port ? 10022 : 0; if (e) { wsa_error(c, e); RET(0xFFFFFFFFu); return; }
  s32 n = (s32)ARG(1); sockets[i].backlog = n < 1 ? 1 : n > 200 ? 200 : (u32)n; sockets[i].listening = 1; RET(0);
}
IMP(ws2_32, accept) {   // (socket, sockaddr * or 0, &length): the first who waits, on a new socket that blocks or not as the listener does; else it waits for one
  u32 i = sock_of(ARG(0)), e = i == ~0u ? WSAENOTSOCK : !sockets[i].listening ? 10022 : 0; End *m = 0;
  while (!e && !m) {
    pthread_mutex_lock(&rt_wait_lock); if ((m = sockets[i].queue)) sockets[i].queue = m->next; pthread_mutex_unlock(&rt_wait_lock);
    if (!m) e = sockets[i].nonblocking ? WSAEWOULDBLOCK : wait_until(c, ARG(0), i, readable, 0);
  }
  if (e) { wsa_error(c, e); RET(INVALID_SOCKET); return; }
  int af = sockets[i].af, quiet = sockets[i].nonblocking; if (ARG(1)) put_address(af, m->to_ip, m->to_port, ARG(1), ARG(2));
  new_socket(c, af, 1, sockets[i].protocol); u32 k = sock_of(R[RAX]);
  pthread_mutex_lock(&rt_wait_lock); m->next = 0; if (k == ~0u) end_close(m, 1); else { sockets[k].nonblocking = quiet; sockets[k].port = m->port; sockets[k].ip = m->ip; sockets[k].end = m; } pthread_mutex_unlock(&rt_wait_lock);
}
IMP(ws2_32, shutdown) {   // (socket, SD_RECEIVE 0, SD_SEND 1, SD_BOTH 2): the other side reads what was sent, and then its end
  u32 i = sock_of(ARG(0)), e = i == ~0u ? WSAENOTSOCK : 0;
  pthread_mutex_lock(&rt_wait_lock); End *m = e ? 0 : sockets[i].end; if (!e && !m && sockets[i].type == 1) e = 10057;
  if (m && (u32)ARG(1)) { m->shut = 1; if (m->other && !m->other->done) { m->other->done = 1; tell_stream(socket_of(m->other), 0x20); } }
  pthread_mutex_unlock(&rt_wait_lock);
  if (e) wsa_error(c, e);
  RET(e ? 0xFFFFFFFFu : 0);
}
// (address, length, type): no name for any address
IMP(ws2_32, gethostbyaddr) { wsa_error(c, 11001); RET(0); }   // WSAHOST_NOT_FOUND
// "a:b::c.d.e.f" -> 16 bytes; 0 if it is no IPv6 address. (No zone, %1)
static int ip6_of(const char *s, u8 *out) {
  u16 v[8]; int n = 0, gap = -1;
  if (*s == ':') { if (s[1] != ':') return 0; s++; }
  while (*s) {
    if (*s == ':') { if (gap >= 0) return 0; gap = n; s++; if (!*s) break; }
    char *e; unsigned long x = strtoul(s, &e, 16);
    if (e == s || e - s > 4 || n == 8 || *s == '-' || *s == '+' || *s == ' ') return 0;
    if (*e == '.') {
      unsigned a, b, d, f; char more; if (n > 6 || sscanf(s, "%3u.%3u.%3u.%3u%c", &a, &b, &d, &f, &more) != 4 || a > 255 || b > 255 || d > 255 || f > 255) return 0;
      v[n++] = (u16)(a << 8 | b); v[n++] = (u16)(d << 8 | f); break;
    }
    v[n++] = (u16)x; s = e;
    if (*s == ':') { s++; if (!*s) return 0; } else if (*s) return 0;
  }
  if (gap < 0 ? n != 8 : n == 8) return 0;
  memset(out, 0, 16); for (int k = 0; k < n; k++) { int at = gap >= 0 && k >= gap ? 8 - n + k : k; out[2 * at] = (u8)(v[k] >> 8); out[2 * at + 1] = (u8)v[k]; }
  return 1;
}
static int ip4_of(const char *s, u8 *out) {
  unsigned a, b, d, e; char x; if (sscanf(s, "%3u.%3u.%3u.%3u%c", &a, &b, &d, &e, &x) != 4 || a > 255 || b > 255 || d > 255 || e > 255) return 0;
  out[0] = (u8)a; out[1] = (u8)b; out[2] = (u8)d; out[3] = (u8)e; return 1;
}
// (node, service, hints, &result): what needs no server is answered as Windows 11 does (measured: fixtures/loopback): an address
// written as one, "localhost" (::1, then 127.0.0.1), and no node (this computer, or with AI_PASSIVE any address of it). Any
// other name is not found, WSAHOST_NOT_FOUND. A service is a number, or http or https: there is no list of services here
// (WSATYPE_NOT_FOUND). ADDRINFO: flags, family, type, protocol, length, name, address, next; each with its sockaddr in one block
enum { AI_LENGTH = 16, AI_NAME = 16 + PTR_SIZE, AI_ADDRESS = 16 + 2 * PTR_SIZE, AI_NEXT = 16 + 3 * PTR_SIZE, AI_BYTES = 16 + 4 * PTR_SIZE };
static u64 address_info(u32 flags, u32 family, u32 type, u32 protocol, u16 port, const u8 *ip, const char *name) {
  u32 size = family == 2 ? 16 : 28; u64 a = (uptr)calloc(1, AI_BYTES + 28), to = a + AI_BYTES;
  M32(a) = flags; M32(a + 4) = family; M32(a + 8) = type; M32(a + 12) = protocol; MP(a + AI_LENGTH) = size; MP(a + AI_ADDRESS) = to;
  if (name) MP(a + AI_NAME) = (uptr)strdup(name);
  M16(to) = (u16)family; M16(to + 2) = (u16)(port << 8 | port >> 8); memcpy((void *)GP(to + (family == 2 ? 4 : 8)), ip, family == 2 ? 4 : 16);
  return a;
}
IMP(ws2_32, getaddrinfo) {
  const char *node = ARG(0) ? GSTR(ARG(0)) : 0, *service = ARG(1) ? GSTR(ARG(1)) : 0; u64 h = ARG(2), list = 0;
  u32 flags = h ? M32(h) : 0, family = h ? M32(h + 4) : 0, type = h ? M32(h + 8) : 0, protocol = h ? M32(h + 12) : 0, e = 0; u16 port = 0;
  static const u8 any[16], one[16] = {[15] = 1}, home[4] = {127, 0, 0, 1}; u8 ip[16];
  if (!ARG(3)) { wsa_error(c, 10022); RET(10022); return; }
  MP(ARG(3)) = 0;
  if (family && family != 2 && family != 23) e = 10047;                  // WSAEAFNOSUPPORT
  else if (type > 5) e = 10044;                                          // WSAESOCKTNOSUPPORT
  else if (!node && !service) e = 11001;
  if (!e && service && *service) {
    char *end; unsigned long n = strtoul(service, &end, 10);
    if (!*end) port = (u16)n; else if (!(flags & 8) && !strcasecmp(service, "http")) port = 80; else if (!(flags & 8) && !strcasecmp(service, "https")) port = 443; else e = 10109;
  }
  if (!e && node && ip4_of(node, ip)) { if (family == 23) e = 11001; else list = address_info(4, 2, type, protocol, port, ip, flags & 2 ? node : 0); }
  else if (!e && node && ip6_of(node, ip)) { if (family == 2) e = 11001; else list = address_info(4, 23, type, protocol, port, ip, flags & 2 ? node : 0); }
  else if (!e && (!node || (!strcasecmp(node, "localhost") && !(flags & 4)))) {   // (4: AI_NUMERICHOST)
    int passive = !node && (flags & 1);
    if (family != 23) list = address_info(0, 2, type, protocol, port, passive ? any : home, 0);
    if (family != 2) { u64 six = address_info(0, 23, type, protocol, port, passive ? any : one, 0); MP(six + AI_NEXT) = list; list = six; }
    if (node && (flags & 2)) MP(list + AI_NAME) = (uptr)strdup(node);
  } else if (!e) e = 11001;
  if (rt_trace) rt_log("getaddrinfo %s, %s, flags 0x%x, family %u: %u", node ? node : "(none)", service ? service : "(none)", flags, family, e);
  wsa_error(c, e); MP(ARG(3)) = list; RET(e);
}
IMP(ws2_32, freeaddrinfo) { for (u64 a = ARG(0), n; a; a = n) { n = MP(a + AI_NEXT); free((void *)GP(MP(a + AI_NAME))); free((void *)GP(a)); } }
// An IPv6 address as text: the longest run of zeros left out, an IPv4 one inside it in its own form (measured on Windows 11)
static int ip6_text(const u8 *a, char *out) {
  u16 v[8]; int n = 0; for (int k = 0; k < 8; k++) v[k] = (u16)(a[2 * k] << 8 | a[2 * k + 1]);
  int four = !v[0] && !v[1] && !v[2] && !v[3] && !v[4] && (v[5] == 0xFFFF || (!v[5] && v[6])), all = four ? 6 : 8, at = -1, len = 1;
  for (int k = 0, e; k < all; k = e + 1) { for (e = k; e < all && !v[e]; e++) {} if (e - k > len) { at = k; len = e - k; } }
  for (int k = 0; k < all; k++) { if (k == at) { n += sprintf(out + n, "::"); k += len - 1; } else n += sprintf(out + n, k && k != at + len ? ":%x" : "%x", v[k]); }
  if (four) n += sprintf(out + n, "%s%u.%u.%u.%u", at >= 0 && at + len == all ? "" : ":", v[6] >> 8, v[6] & 255, v[7] >> 8, v[7] & 255);
  return n;
}
// (family, address, buffer, size)
IMP(ws2_32, inet_ntop) {
  if ((u32)ARG(0) != 2 && (u32)ARG(0) != 23) { wsa_error(c, 10047); RET(0); return; }   // WSAEAFNOSUPPORT
  u64 a = ARG(1); char b[64]; if ((u32)ARG(0) == 2) snprintf(b, sizeof b, "%u.%u.%u.%u", M8(a), M8(a + 1), M8(a + 2), M8(a + 3)); else ip6_text((const u8 *)GP(a), b);
  if (ARG(3) < strlen(b) + 1) { wsa_error(c, 10014); RET(0); return; }
  strcpy(GSTR(ARG(2)), b); RET(ARG(2));
}
// (family, text, address): 1 if it is an address of the family, 0 if not, -1 for another family
IMP(ws2_32, inet_pton) {
  u32 f = (u32)ARG(0); u8 ip[16]; if (f != 2 && f != 23) { wsa_error(c, 10047); RET(0xFFFFFFFFu); return; }
  int ok = f == 2 ? ip4_of(GSTR(ARG(1)), ip) : ip6_of(GSTR(ARG(1)), ip); if (ok) memcpy((void *)GP(ARG(2)), ip, f == 2 ? 4 : 16);
  RET(ok);
}
// (WSAPOLLFD array, count, time-out in ms): POLLRDNORM (0x100) and POLLWRNORM (0x10) as select has them, when they are asked for. Of a
// stream also, asked for or not: POLLHUP (2) when the other side sends no more and all is read, POLLERR (1) with it when it broke off or the connect was refused. WSAPOLLFD: SOCKET, events (s16), revents (s16).
static u16 poll_of(u32 i, u16 ev) {
  int stream = sockets[i].type == 1; u16 rev = (ev & 0x10) && (writable(i) || (stream && sockets[i].failed)) ? 0x10 : 0;
  pthread_mutex_lock(&rt_wait_lock); End *m = sockets[i].end; int bytes = stream ? sockets[i].queue || (m && m->size) : sockets[i].first != 0, over = stream && ((m && !m->size && m->done) || sockets[i].failed), broken = stream && ((m && m->reset) || sockets[i].failed); pthread_mutex_unlock(&rt_wait_lock);
  return rev | ((ev & 0x100) && bytes ? 0x100 : 0) | (over ? 2 : 0) | (broken ? 1 : 0);
}
IMP(ws2_32, WSAPoll) {
  u64 fds = ARG(0); u32 n = (u32)ARG(1), ready, size = PTR_SIZE + 4 + (PTR_SIZE == 8 ? 4 : 0); s32 ms = (s32)ARG(2); NetWait w = {.born = births};
  do {
    ready = 0;
    for (u32 k = 0; k < n; k++) {
      u64 f = fds + (u64)size * k; u32 i = sock_since(MP(f), &w); u16 ev = M16(f + PTR_SIZE), rev = 0;
      if (i == ~0u) rev = 0x4;                                     // POLLNVAL (closed as the call waits, too)
      else rev = poll_of(i, ev);
      M16(f + PTR_SIZE + 2) = rev; ready += rev != 0;
    }
  } while (!ready && ms > 0 && net_wait(c, &w, 1000ull * (u32)ms));
  net_wait_end(&w);
  RET(ready);
}
// a WSABUF array's first 64 buffers (length, then the pointer): how many
static u32 wsabufs(u64 b, u32 n, u64 *at, u32 *len) { if (n > 64) n = 64; for (u32 k = 0; k < n; k++) { len[k] = M32(b + 2ull * PTR_SIZE * k); at[k] = MP(b + 2ull * PTR_SIZE * k + PTR_SIZE); } return n; }
// a send or a receive that ended at once, given an OVERLAPPED: its status and bytes, and its event is set
// (bit 0 of the handle says a completion port is not to be told; none is)
static void event_state(Object *o, int on);
static void net_done(u64 o, u32 bytes) {
  if (!o) return;
  MP(o) = 0; MP(o + PTR_SIZE) = bytes; u64 h = MP(o + 2 * PTR_SIZE + 8) & ~1ull; Object *e = h ? rt_handle_get(h) : 0; if (e && e->type == OBJ_EVENT) event_state(e, 1);
}
// (socket, WSABUF array, count, &sent, flags, address, length, overlapped, routine)
IMP(ws2_32, WSASendTo) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  if ((u32)ARG(2) > 64) { wsa_error(c, 10055); RET(0xFFFFFFFFu); return; }   // WSAENOBUFS: more pieces than are kept here
  u64 at[64]; u32 len[64], n = wsabufs(ARG(1), (u32)ARG(2), at, len), total = 0; for (u32 k = 0; k < n; k++) total += len[k];
  u32 e = send_datagram(i, ARG(5), at, len, n); if (e) { wsa_error(c, e); RET(0xFFFFFFFFu); return; }
  if (ARG(3)) M32(ARG(3)) = total;
  net_done(ARG(7), total); RET(0);
}
// (socket, WSABUF array, count, &sent, flags, overlapped, routine) and (socket, WSABUF array, count, &read, &flags, overlapped,
// routine): of a stream, and a receive of a socket of datagrams. A connected stream's do not end later: with an OVERLAPPED they stop the app
static int no_later(u32 i, u64 ov, const char *what) { if (ov && sockets[i].end) rt_fatal("ws2_32: %s with an OVERLAPPED on a connected stream: not implemented", what); return 1; }
IMP(ws2_32, WSASend) {
  u32 i = sock_of(ARG(0)); if (i == ~0u || sockets[i].type != 1) { wsa_error(c, i == ~0u ? WSAENOTSOCK : 10057); RET(0xFFFFFFFFu); return; }
  if ((u32)ARG(2) > 64) { wsa_error(c, 10055); RET(0xFFFFFFFFu); return; }   // WSAENOBUFS, as WSASendTo
  no_later(i, ARG(5), "WSASend"); u64 at[64]; u32 len[64], n = wsabufs(ARG(1), (u32)ARG(2), at, len); s32 r = stream_send(c, ARG(0), i, at, len, n);
  if (r >= 0 && ARG(3)) M32(ARG(3)) = (u32)r;
  RET(r < 0 ? 0xFFFFFFFFu : 0);
}
IMP(ws2_32, WSARecv) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  u64 at[64]; u32 len[64], n = wsabufs(ARG(1), (u32)ARG(2), at, len), flags = ARG(4) ? M32(ARG(4)) : 0; int stream = sockets[i].type == 1 && no_later(i, ARG(5), "WSARecv");
  s32 r = stream ? stream_receive(c, ARG(0), i, at, len, n, flags) : receive(c, ARG(0), i, at, len, n, flags, 0, 0);
  if (r >= 0 && ARG(3)) M32(ARG(3)) = (u32)r;
  if (r >= 0) net_done(ARG(5), (u32)r);
  RET(r < 0 ? 0xFFFFFFFFu : 0);
}
IMP(ws2_32, WSARecvFrom) {
  u32 i = sock_of(ARG(0)); if (i == ~0u) { wsa_error(c, WSAENOTSOCK); RET(0xFFFFFFFFu); return; }
  // (socket, WSABUF array, count, &read, &flags, address, &length, overlapped, routine)
  u64 at[64]; u32 len[64], n = wsabufs(ARG(1), (u32)ARG(2), at, len); s32 r = receive(c, ARG(0), i, at, len, n, ARG(4) ? M32(ARG(4)) : 0, ARG(5), ARG(6));
  if (r >= 0 && ARG(3)) M32(ARG(3)) = (u32)r;
  if (r >= 0) net_done(ARG(7), (u32)r);
  RET(r < 0 ? 0xFFFFFFFFu : 0);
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
  RET(((u32)ARG(4) ? rt_wait_alertable : rt_wait)(c, n, hs, ARG(2) != 0, (u32)ARG(3)));
}
// (socket, event or 0, FD_*): the socket does not block from now on, as documented. Of what an event tells of,
// FD_WRITE (2) happens at once for a socket of datagrams, and FD_READ (1) when one waits (tell_read); a stream's as they come (tell_stream). The socket holds the event: one closed before it stays an object
static void select_event(u32 i, Object *event, u32 wanted) {
  pthread_mutex_lock(&rt_wait_lock);
  Object *old = sockets[i].event; if (event) event->refs++;
  if (sockets[i].told & 1) sockets[i].said = 0;   // (told, and nobody asked what of: another event is told again)
  sockets[i].event = event; sockets[i].wanted = wanted; sockets[i].told = 0;
  if (old && --old->refs == 0) free(old);
  if (event && (wanted & 2) && sockets[i].type == 2) { sockets[i].told = 2; event->signaled = 1; rt_signal(); }
  if (!sockets[i].said) tell_read(i);
  if (event && sockets[i].type == 1) { End *m = sockets[i].end; tell_stream(i, (sockets[i].queue ? 8 : 0) | (m && m->size ? 1 : 0) | (m && !m->shut && !m->reset ? 2 : 0) | (m && m->done ? 0x20 : 0)); }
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
  memset((void *)GP(ARG(2)), 0, 44); pthread_mutex_lock(&rt_wait_lock);
  if (o) o->signaled = 0;
  M32(ARG(2)) = sockets[i].told; if (sockets[i].told & 0x10) M32(ARG(2) + 4 + 4 * 4) = sockets[i].failed; sockets[i].told = 0; pthread_mutex_unlock(&rt_wait_lock); RET(0);
}
// A sockaddr as text, "127.0.0.1:80" or "[::1]:80", without the port when it is 0. The length with its zero; 0: another family
static int address_text(u64 a, char *out) {
  int port = M8(a + 2) << 8 | M8(a + 3), n = 0;
  if (M16(a) == 2) { n = sprintf(out, "%u.%u.%u.%u", M8(a + 4), M8(a + 5), M8(a + 6), M8(a + 7)); return 1 + n + (port ? sprintf(out + n, ":%d", port) : 0); }
  if (M16(a) != 23) return 0;
  if (port) out[n++] = '[';
  n += ip6_text((const u8 *)GP(a + 8), out + n);
  if (M32(a + 24)) n += sprintf(out + n, "%%%u", M32(a + 24));
  return 1 + n + (port ? sprintf(out + n, "]:%d", port) : 0);
}
IMP(ws2_32, WSAAddressToStringW) {   // (sockaddr *, bytes, protocol, text, &characters)
  u64 a = ARG(0); char b[80]; int n = 0; u32 e = !a || !ARG(3) || !ARG(4) || (u32)ARG(1) < 16 || (M16(a) == 23 && (u32)ARG(1) < 28) ? 10014 : !(n = address_text(a, b)) ? 10022 : 0;
  if (!e) { u32 room = M32(ARG(4)); M32(ARG(4)) = (u32)n; if (room < (u32)n) e = 10014; }
  if (e) { wsa_error(c, e); RET(0xFFFFFFFFu); return; }
  for (int i = 0; i < n; i++) M16(ARG(3) + 2 * i) = (u8)b[i];
  RET(0);
}
IMP(ws2_32, WSAStringToAddressW) {   // (text, family, protocol, sockaddr *, &bytes): "1.2.3.4", "1.2.3.4:80", "::1", "[::1]:80"
  u32 f = (u32)ARG(1), size = f == 2 ? 16 : 28, e = 0; if (!ARG(0) || !ARG(3) || !ARG(4)) { wsa_error(c, 10014); RET(0xFFFFFFFFu); return; }
  char *t = rt_narrow(GWSTR(ARG(0))), *host = t, *port = 0; u8 ip[16]; unsigned long n = 0;
  if (f == 2) port = strchr(t, ':'); else if (*t == '[') { host++; port = strchr(t, ']'); if (port) { *port++ = 0; if (!*port) port = 0; else if (*port != ':') e = 10022; } else e = 10022; }
  if (port && !e) { char *end; *port++ = 0; n = strtoul(port, &end, 10); if (*end || end == port || n > 65535) e = 10022; }
  if (!e && !(f == 2 ? ip4_of(host, ip) : f == 23 && ip6_of(host, ip))) e = 10022;
  if (!e) { u32 room = M32(ARG(4)); M32(ARG(4)) = size; if (room < size) e = 10014; }
  if (!e) { u64 a = ARG(3); memset((void *)GP(a), 0, size); M16(a) = (u16)f; M8(a + 2) = (u8)(n >> 8); M8(a + 3) = (u8)n; memcpy((void *)GP(a + (f == 2 ? 4 : 8)), ip, f == 2 ? 4 : 16); }
  free(t); if (e) wsa_error(c, e);
  RET(e ? 0xFFFFFFFFu : 0);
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
