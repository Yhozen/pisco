// SPDX-License-Identifier: GPL-2.0-or-later
// streams.exe: connections (TCP) between a program's own sockets on 127.0.0.1 and ::1, as Boost.Asio makes one to wake a thread
// that waits in select (GOG's Galaxy64.dll): connect, accept, send and recv, whole, in parts and waited for, a side that shuts
// down, closes or breaks off, a connect nobody listens for, select, WSAPoll and WSAEventSelect of each; receives of datagrams that
// wait; and what needs no server: getaddrinfo of addresses and localhost, addresses as text and back. No network and nothing of
// this PC in what it prints. expected.txt is Windows 11's (.github/workflows/answers-windows.yml runs it on Windows again).
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>
static struct sockaddr_in at(const char *ip, int port) { struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((u_short)port); a.sin_addr.s_addr = inet_addr(ip); return a; }
static const char *yes(int v) { return v ? "yes" : "no"; }
static int err(int r) { return r ? WSAGetLastError() : 0; }
static int which(SOCKET s, int ms) { fd_set r, w, x; FD_ZERO(&r); FD_ZERO(&w); FD_ZERO(&x); FD_SET(s, &r); FD_SET(s, &w); FD_SET(s, &x); struct timeval t = {ms / 1000, ms % 1000 * 1000}; select(0, &r, &w, &x, &t); return (FD_ISSET(s, &r) != 0) * 100 + (FD_ISSET(s, &w) != 0) * 10 + (FD_ISSET(s, &x) != 0); }
static int name(SOCKET s, int peer) { struct sockaddr_in a; int n = sizeof a; return (peer ? getpeername : getsockname)(s, (struct sockaddr *)&a, &n) ? -WSAGetLastError() : ntohs(a.sin_port); }
static SOCKET stream(void) { return socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); }
static void quiet(SOCKET s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); }
static SOCKET later_s; static int later_what; static struct sockaddr_in later_to;
static DWORD WINAPI later(void *p) { (void)p; Sleep(100); if (later_what == 1) send(later_s, "late", 4, 0); if (later_what == 2) closesocket(later_s); if (later_what == 3) { SOCKET c = stream(); connect(c, (struct sockaddr *)&later_to, sizeof later_to); Sleep(200); closesocket(c); } if (later_what == 4) { char b[4096]; Sleep(100); while (recv(later_s, b, sizeof b, 0) > 0) {} } return 0; }
static HANDLE start(int what, SOCKET s) { later_what = what; later_s = s; return CreateThread(0, 0, later, 0, 0, 0); }
static void end(HANDLE h) { WaitForSingleObject(h, 10000); CloseHandle(h); }
static char big[1 << 20], back[1 << 20];

// ---- WSAPoll, a backlog, IPv6 ----
static int port(SOCKET s) { struct sockaddr_in a; int n = sizeof a; getsockname(s, (void *)&a, &n); return a.sin_port; }
static void poll1(const char *w, SOCKET s) { WSAPOLLFD p = {s, POLLRDNORM | POLLWRNORM, 0}, q = {s, POLLRDNORM, 0}; int r = WSAPoll(&p, 1, 0), r2 = WSAPoll(&q, 1, 0); printf("%s: both %d 0x%x, read %d 0x%x\n", w, r, p.revents, r2, q.revents); }
static SOCKET g; static DWORD WINAPI closer(void *p) { (void)p; Sleep(100); closesocket(g); return 0; }
static void polls(void) {
  struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(0x7F000001); char b[8]; int r;
  SOCKET l = stream(), c; poll1("a new stream", l); bind(l, (void *)&a, sizeof a); listen(l, 5); poll1("a listener", l); a.sin_port = port(l); c = stream(); connect(c, (void *)&a, sizeof a); Sleep(20); poll1("a listener with one", l); poll1("connected", c); SOCKET s = accept(l, 0, 0); send(s, "x", 1, 0); Sleep(20); poll1("with a byte", c); recv(c, b, 8, 0); shutdown(s, SD_SEND); Sleep(20); poll1("the other shut down", c); poll1("the one that did", s); closesocket(s); Sleep(20); poll1("the other closed", c); closesocket(c);
  c = stream(); connect(c, (void *)&a, sizeof a); s = accept(l, 0, 0); send(c, "unread", 6, 0); Sleep(20); closesocket(s); Sleep(20); poll1("closed with bytes unread", c); r = recv(c, b, 8, 0); printf("recv %d error %d\n", r, WSAGetLastError()); closesocket(c);
  c = stream(); connect(c, (void *)&a, sizeof a); s = accept(l, 0, 0); closesocket(s); Sleep(20); r = send(c, "x", 1, 0); printf("send to a closed one: %d", r); Sleep(20); r = send(c, "x", 1, 0); printf(", again %d error %d", r, WSAGetLastError()); r = recv(c, b, 8, 0); printf(", recv %d error %d\n", r, WSAGetLastError()); closesocket(c);
  c = stream(); connect(c, (void *)&a, sizeof a); closesocket(c); Sleep(20); s = accept(l, 0, 0); printf("one that left before the accept: %d", s != INVALID_SOCKET); r = recv(s, b, 8, 0); printf(" recv %d\n", r); closesocket(s);
  l = stream(); struct sockaddr_in z = a; z.sin_port = 0; bind(l, (void *)&z, sizeof z); listen(l, 2); z.sin_port = port(l); int n = 0, e = 0; for (int i = 0; i < 6; i++) { c = stream(); if (!connect(c, (void *)&z, sizeof z)) n++; else e = WSAGetLastError(); } printf("a backlog of 2: %d connected, then error %d\n", n, e);
  SOCKET u = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); z.sin_port = 0; bind(u, (void *)&z, sizeof z); poll1("a datagram socket", u); int ms = 50; setsockopt(u, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, 4); DWORD t = GetTickCount(); r = recvfrom(u, b, 8, 0, 0, 0); printf("recvfrom at most 50 ms: %d error %d, waited: %d\n", r, WSAGetLastError(), GetTickCount() - t >= 40); ms = 0; setsockopt(u, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, 4);
  g = u; HANDLE h = CreateThread(0, 0, closer, 0, 0, 0); r = recvfrom(u, b, 8, 0, 0, 0); printf("recvfrom, closed as it waits: %d error %d\n", r, WSAGetLastError()); WaitForSingleObject(h, 1000);
  struct sockaddr_in6 six = {0}; six.sin6_family = AF_INET6; six.sin6_addr.s6_addr[15] = 1; l = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP); r = bind(l, (void *)&six, sizeof six); listen(l, 5); int k = sizeof six; getsockname(l, (void *)&six, &k); printf("IPv6: bind %d, name of %d bytes, family %d", r, k, six.sin6_family); k = 16; r = getsockname(l, (void *)&six, &k); printf(", room for 16: %d error %d", r, WSAGetLastError()); c = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP); r = connect(c, (void *)&six, sizeof six); printf(", connect %d", r); a.sin_port = six.sin6_port; SOCKET c4 = stream(); r = connect(c4, (void *)&a, sizeof a); printf(", over IPv4 %d error %d\n", r, WSAGetLastError());
  c = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP); r = connect(c, (void *)&a, sizeof a); printf("an IPv4 address on an IPv6 socket: %d error %d\n", r, WSAGetLastError());
  }

// ---- names and addresses that need no server ----
static void ask(const char *what, const char *node, const char *service, int flags, int family, int type, int hints) {
  struct addrinfo h = {0}, *r = (void *)1; h.ai_flags = flags; h.ai_family = family; h.ai_socktype = type; if (type == SOCK_STREAM) h.ai_protocol = IPPROTO_TCP;
  WSASetLastError(0); int e = getaddrinfo(node, service, hints ? &h : 0, &r); printf("%s: %d (last %d)", what, e, WSAGetLastError()); if (e) { printf(" result %s\n", r ? "kept" : "NULL"); return; }
  for (struct addrinfo *a = r; a; a = a->ai_next) { char b[64] = "?"; int port = 0; if (a->ai_family == AF_INET) { struct sockaddr_in *s = (void *)a->ai_addr; inet_ntop(AF_INET, &s->sin_addr, b, 64); port = ntohs(s->sin_port); } else if (a->ai_family == AF_INET6) { struct sockaddr_in6 *s = (void *)a->ai_addr; inet_ntop(AF_INET6, &s->sin6_addr, b, 64); port = ntohs(s->sin6_port); }
    printf(" {flags %d family %d type %d protocol %d length %d %s:%d name %s}", a->ai_flags, a->ai_family, a->ai_socktype, a->ai_protocol, (int)a->ai_addrlen, b, port, a->ai_canonname ? "given" : "NULL"); } printf("\n"); freeaddrinfo(r); }
static void lookups(void) {
  ask("127.0.0.1", "127.0.0.1", "80", 0, 0, 0, 0); ask("127.0.0.1 stream", "127.0.0.1", "9977", 0, 0, SOCK_STREAM, 1); ask("127.0.0.1 ADDRCONFIG", "127.0.0.1", "9977", AI_ADDRCONFIG, 0, SOCK_STREAM, 1); ask("127.0.0.1 NUMERICHOST CANON", "127.0.0.1", 0, AI_NUMERICHOST | AI_CANONNAME, 0, SOCK_STREAM, 1);
  ask("127.0.0.1 as IPv6", "127.0.0.1", 0, 0, AF_INET6, SOCK_STREAM, 1); ask("::1", "::1", "5", 0, 0, SOCK_STREAM, 1); ask("::1 as IPv4", "::1", "5", 0, AF_INET, SOCK_STREAM, 1);
  ask("localhost", "localhost", "80", 0, 0, SOCK_STREAM, 1); ask("localhost 4", "localhost", "80", 0, AF_INET, SOCK_STREAM, 1); ask("localhost ADDRCONFIG", "localhost", "80", AI_ADDRCONFIG, 0, SOCK_STREAM, 1); ask("LOCALHOST no hints", "LOCALHOST", 0, 0, 0, 0, 0); ask("localhost NUMERICHOST", "localhost", "80", AI_NUMERICHOST, 0, SOCK_STREAM, 1);
  ask("NULL 80", 0, "80", 0, 0, SOCK_STREAM, 1); ask("NULL 80 PASSIVE", 0, "80", AI_PASSIVE, 0, SOCK_STREAM, 1); ask("NULL 80 PASSIVE 4", 0, "80", AI_PASSIVE, AF_INET, SOCK_DGRAM, 1); ask("NULL NULL", 0, 0, 0, 0, SOCK_STREAM, 1);
  ask("no such", "no-such-name.invalid", "80", 0, 0, SOCK_STREAM, 1); ask("http", "127.0.0.1", "http", 0, 0, SOCK_STREAM, 1); ask("a service of none", "127.0.0.1", "no-such-service", 0, 0, SOCK_STREAM, 1); ask("1.2.3", "1.2.3", 0, 0, 0, SOCK_STREAM, 1); ask("bad family", "127.0.0.1", 0, 0, 77, 0, 1); ask("bad type", "127.0.0.1", 0, 0, 0, 77, 1); ask("port 70000", "127.0.0.1", "70000", 0, 0, SOCK_STREAM, 1);
  }
static void texts(void) {
  struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_port = htons(9977); a.sin_addr.s_addr = htonl(0x7F000001); WCHAR w[80]; DWORD n = 80; int r = WSAAddressToStringW((void *)&a, sizeof a, 0, w, &n); printf("%d %ls %lu\n", r, w, n);
  a.sin_port = 0; n = 80; r = WSAAddressToStringW((void *)&a, sizeof a, 0, w, &n); printf("%d %ls %lu\n", r, w, n); n = 5; WSASetLastError(0); r = WSAAddressToStringW((void *)&a, sizeof a, 0, w, &n); printf("small: %d error %d %lu\n", r, WSAGetLastError(), n);
  struct sockaddr_in6 s = {0}; s.sin6_family = AF_INET6; s.sin6_addr.s6_addr[15] = 1; n = 80; r = WSAAddressToStringW((void *)&s, sizeof s, 0, w, &n); printf("%d %ls %lu\n", r, w, n); s.sin6_port = htons(80); n = 80; r = WSAAddressToStringW((void *)&s, sizeof s, 0, w, &n); printf("%d %ls %lu\n", r, w, n); s.sin6_scope_id = 3; s.sin6_addr.s6_addr[0] = 0xfe; s.sin6_addr.s6_addr[1] = 0x80; n = 80; r = WSAAddressToStringW((void *)&s, sizeof s, 0, w, &n); printf("%d %ls %lu\n", r, w, n);
  memset(&s.sin6_addr, 0, 16); s.sin6_addr.s6_addr[1] = 1; s.sin6_addr.s6_addr[9] = 2; s.sin6_scope_id = 0; s.sin6_port = 0; n = 80; r = WSAAddressToStringW((void *)&s, sizeof s, 0, w, &n); printf("%d %ls %lu\n", r, w, n); s.sin6_addr.s6_addr[5] = 5; s.sin6_addr.s6_addr[13] = 7; n = 80; r = WSAAddressToStringW((void *)&s, sizeof s, 0, w, &n); printf("%d %ls %lu\n", r, w, n);
  memset(&s.sin6_addr, 0, 16); s.sin6_addr.s6_addr[10] = s.sin6_addr.s6_addr[11] = 255; s.sin6_addr.s6_addr[12] = 1; s.sin6_addr.s6_addr[15] = 9; n = 80; r = WSAAddressToStringW((void *)&s, sizeof s, 0, w, &n); printf("%d %ls %lu\n", r, w, n);
  WSASetLastError(0); a.sin_family = 77; n = 80; r = WSAAddressToStringW((void *)&a, sizeof a, 0, w, &n); printf("bad family: %d error %d\n", r, WSAGetLastError()); WSASetLastError(0); a.sin_family = 2; n = 80; r = WSAAddressToStringW((void *)&a, 8, 0, w, &n); printf("short: %d error %d\n", r, WSAGetLastError());
  const WCHAR *t[] = {L"127.0.0.1", L"127.0.0.1:9977", L"x", L"", L"127.0.0.1:99999"}; for (int i = 0; i < 5; i++) { int z = sizeof a; memset(&a, 0xcc, sizeof a); WSASetLastError(0); r = WSAStringToAddressW((WCHAR *)t[i], AF_INET, 0, (void *)&a, &z); printf("[%ls] %d error %d size %d", t[i], r, r ? WSAGetLastError() : 0, z); if (!r) printf(" %d %d.%d.%d.%d:%d zero %d", a.sin_family, ((BYTE *)&a.sin_addr)[0], ((BYTE *)&a.sin_addr)[1], ((BYTE *)&a.sin_addr)[2], ((BYTE *)&a.sin_addr)[3], ntohs(a.sin_port), a.sin_zero[0]); printf("\n"); }
  const WCHAR *u[] = {L"::1", L"[::1]:80", L"127.0.0.1"}; for (int i = 0; i < 3; i++) { int z = sizeof s; memset(&s, 0xcc, sizeof s); WSASetLastError(0); r = WSAStringToAddressW((WCHAR *)u[i], AF_INET6, 0, (void *)&s, &z); printf("[%ls] %d error %d size %d", u[i], r, r ? WSAGetLastError() : 0, z); if (!r) printf(" %d last %d port %d scope %lu flow %lu", s.sin6_family, s.sin6_addr.s6_addr[15], ntohs(s.sin6_port), s.sin6_scope_id, s.sin6_flowinfo); printf("\n"); }
  int z = 4; WSASetLastError(0); r = WSAStringToAddressW((WCHAR *)L"127.0.0.1", AF_INET, 0, (void *)&a, &z); printf("no room: %d error %d size %d\n", r, WSAGetLastError(), z); z = sizeof a; WSASetLastError(0); r = WSAStringToAddressW((WCHAR *)L"127.0.0.1", 77, 0, (void *)&a, &z); printf("family 77: %d error %d\n", r, WSAGetLastError());
}

int main(void) {
  WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); char b[64]; int r, n; struct sockaddr_in a = at("127.0.0.1", 0), who;
  SOCKET l = stream(); printf("not connected: %d", which(l, 0)); r = recv(l, b, 4, 0); printf(", recv %d error %d", r, err(r)); r = send(l, "x", 1, 0); printf(", send %d error %d, its peer %d", r, err(r), name(l, 1)); r = listen(l, 5); printf(", listen before a bind %d error %d\n", r, err(r));
  bind(l, (struct sockaddr *)&a, sizeof a); r = listen(l, 5); int port = name(l, 0); printf("listen: %d, a port: %s, %d", r, yes(port > 1023), which(l, 0)); quiet(l); SOCKET s = accept(l, 0, 0); printf(", accept with nobody there: %s error %d\n", s == INVALID_SOCKET ? "none" : "one", WSAGetLastError());
  a.sin_port = htons((u_short)port); SOCKET c = stream(); r = connect(c, (struct sockaddr *)&a, sizeof a); printf("connect: %d, before an accept %d, the listener %d, the client's port: %s, its peer's: %s", r, which(c, 0), which(l, 0), yes(name(c, 0) > 1023), yes(name(c, 1) == port));
  n = sizeof who; s = accept(l, (struct sockaddr *)&who, &n); printf("; accepted: %s, from %s, its port: %s, %d bytes, its own port: %s, its peer: %s, the listener %d\n", yes(s != INVALID_SOCKET), inet_ntoa(who.sin_addr), yes(ntohs(who.sin_port) == name(c, 0)), n, yes(name(s, 0) == port), yes(name(s, 1) == name(c, 0)), which(l, 0));
  r = connect(c, (struct sockaddr *)&a, sizeof a); printf("again: %d error %d", r, err(r)); r = connect(l, (struct sockaddr *)&a, sizeof a); printf(", a listener: %d error %d\n", r, err(r));
  quiet(s); r = recv(s, b, 4, 0); printf("nothing sent: %d error %d", r, err(r)); printf(", sent %d and %d", send(c, "hello", 5, 0), send(c, " there", 6, 0)); u_long k = 0; Sleep(20); ioctlsocket(s, FIONREAD, &k); printf(", %lu there, %d", k, which(s, 0)); memset(b, 0, 64); r = recv(s, b, 7, MSG_PEEK); printf(", looked at %d [%s]", r, b); memset(b, 0, 64); r = recv(s, b, 7, 0); printf(", read %d [%s]", r, b); memset(b, 0, 64); r = recv(s, b, 60, 0); printf(" and %d [%s], %d\n", r, b, which(s, 0));
  WSABUF v[2] = {{3, "two"}, {6, " parts"}}, w[2] = {{4, b}, {40, b + 8}}; DWORD put = 0, got = 0, fl = 0; r = WSASend(s, v, 2, &put, 0, 0, 0); memset(b, 0, 64); Sleep(20); int r2 = WSARecv(c, w, 2, &got, &fl, 0, 0); printf("in parts: %d %lu, %d %lu [%s] [%s]\n", r, put, r2, got, b, b + 8);
  HANDLE h = start(1, s); memset(b, 0, 64); r = recv(c, b, 60, 0); printf("a receive that waits: %d [%s]", r, b); end(h); int ms = 50; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, 4); r = recv(c, b, 60, 0); printf(", at most 50 ms: %d error %d", r, err(r)); ms = 0; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, 4); h = start(2, c); r = recv(c, b, 60, 0); printf(", closed meanwhile: %d error %d", r, err(r)); end(h);
  Sleep(20); r = recv(s, b, 60, 0); printf(", the other side: %d, %d", r, which(s, 0)); r = send(s, "x", 1, 0); printf(", sends %d", r); Sleep(50); r = send(s, "x", 1, 0); printf(", again %d error %d\n", r, err(r)); closesocket(s);
  // half closed
  c = stream(); connect(c, (struct sockaddr *)&a, sizeof a); s = accept(l, 0, 0); send(c, "last", 4, 0); shutdown(c, SD_SEND); Sleep(20); memset(b, 0, 64); u_long off = 0; ioctlsocket(s, FIONBIO, &off); r = recv(s, b, 60, 0); printf("shut down: %d [%s]", r, b); r = recv(s, b, 60, 0); printf(", then %d", r); printf(", back %d", send(s, "yes", 3, 0)); memset(b, 0, 64); r = recv(c, b, 60, 0); printf(" %d [%s]", r, b); r = send(c, "x", 1, 0); printf(", a send after it: %d error %d\n", r, err(r));
  closesocket(s); r = recv(c, b, 60, 0); printf("closed: %d\n", r); closesocket(c);
  // a megabyte, the reader later than the writer
  c = stream(); connect(c, (struct sockaddr *)&a, sizeof a); s = accept(l, 0, 0); for (int i = 0; i < 1 << 20; i++) big[i] = (char)(i * 7 + (i >> 9)); ioctlsocket(s, FIONBIO, &off);
  { later_s = c; quiet(c); int sent = 0, full = 0, read = 0; while (sent < 1 << 20 || read < 1 << 20) { if (sent < 1 << 20) { r = send(c, big + sent, (1 << 20) - sent, 0); if (r > 0) sent += r; else full = 1; } if (read < 1 << 20 && which(s, 0) / 100) { r = recv(s, back + read, 70000, 0); if (r <= 0) break; read += r; } } printf("a megabyte: %d sent, %d read, equal: %s, one side full in between: %s\n", sent, read, yes(!memcmp(big, back, 1 << 20)), full ? "yes or no" : "yes or no"); }
  closesocket(s); closesocket(c);
  // refused: nobody listens
  SOCKET u = stream(); struct sockaddr_in g = at("127.0.0.1", 0); bind(u, (struct sockaddr *)&g, sizeof g); g.sin_port = htons((u_short)name(u, 0)); c = stream(); r = connect(c, (struct sockaddr *)&g, sizeof g); printf("nobody listens: %d error %d", r, err(r)); closesocket(c);
  c = stream(); quiet(c); r = connect(c, (struct sockaddr *)&g, sizeof g); printf("; one that does not block: %d error %d", r, err(r)); { fd_set w3, x; FD_ZERO(&w3); FD_ZERO(&x); FD_SET(c, &w3); FD_SET(c, &x); struct timeval t = {10, 0}; r = select(0, 0, &w3, &x, &t); printf(", select %d: %d%d", r, FD_ISSET(c, &w3) != 0, FD_ISSET(c, &x) != 0); } int so = 0, sl = 4; getsockopt(c, SOL_SOCKET, SO_ERROR, (char *)&so, &sl); printf(", its error %d", so); so = 0; getsockopt(c, SOL_SOCKET, SO_ERROR, (char *)&so, &sl); printf(" and %d\n", so); 
  WSAPOLLFD pf = {c, POLLWRNORM, 0}; r = WSAPoll(&pf, 1, 100); printf("WSAPoll of it: %d 0x%x\n", r, pf.revents); closesocket(c); closesocket(u);
  // one that does not block, to one who listens
  c = stream(); quiet(c); r = connect(c, (struct sockaddr *)&a, sizeof a); printf("one that does not block: %d error %d", r, err(r)); { fd_set w3; FD_ZERO(&w3); FD_SET(c, &w3); struct timeval t = {10, 0}; r = select(0, 0, &w3, 0, &t); printf(", select %d", r); } so = 9; getsockopt(c, SOL_SOCKET, SO_ERROR, (char *)&so, &sl); printf(", its error %d", so); s = accept(l, 0, 0); printf(", accepted: %s", yes(s != INVALID_SOCKET)); u_long bl = 1; send(c, "a", 1, 0); Sleep(20); r = recv(s, b, 4, 0); printf(", an accepted socket does not block either: %d", r); r = recv(s, b, 4, 0); printf(" %d error %d\n", r, err(r)); (void)bl; closesocket(s); closesocket(c);
  // events
  WSAEVENT e = WSACreateEvent(); WSANETWORKEVENTS ne; WSAEventSelect(l, e, FD_ACCEPT); c = stream(); WSAEVENT e2 = WSACreateEvent(); WSAEventSelect(c, e2, FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE); r = connect(c, (struct sockaddr *)&a, sizeof a); printf("events: connect %d error %d", r, err(r)); printf(", the listener's: %s", yes(!WaitForSingleObject(e, 1000))); WSAEnumNetworkEvents(l, e, &ne); printf(" 0x%lx", ne.lNetworkEvents); Sleep(20); printf(", the client's: %s", yes(!WaitForSingleObject(e2, 1000))); WSAEnumNetworkEvents(c, e2, &ne); printf(" 0x%lx %d", ne.lNetworkEvents, ne.iErrorCode[FD_CONNECT_BIT]);
  s = accept(l, 0, 0); send(s, "z", 1, 0); printf(", a byte: %s", yes(!WaitForSingleObject(e2, 1000))); WSAEnumNetworkEvents(c, e2, &ne); printf(" 0x%lx", ne.lNetworkEvents); recv(c, b, 4, 0); closesocket(s); printf(", closed: %s", yes(!WaitForSingleObject(e2, 1000))); WSAEnumNetworkEvents(c, e2, &ne); printf(" 0x%lx\n", ne.lNetworkEvents); closesocket(c); WSAEventSelect(l, 0, 0);
  // an accept that waits
  ioctlsocket(l, FIONBIO, &off); later_to = a; h = start(3, 0); s = accept(l, 0, 0); printf("an accept that waits: %s", yes(s != INVALID_SOCKET)); r = recv(s, b, 4, 0); printf(", its client goes: %d\n", r); end(h); closesocket(s);
  h = start(2, l); s = accept(l, 0, 0); printf("the listener closed as it waits: %s error %d", s == INVALID_SOCKET ? "none" : "one", WSAGetLastError()); end(h); c = stream(); r = connect(c, (struct sockaddr *)&a, sizeof a); printf(", nobody listens then: %d error %d\n", r, err(r)); closesocket(c);
  a.sin_port = 0; c = stream(); r = connect(c, (struct sockaddr *)&a, sizeof a); printf("to port 0: %d error %d\n", r, err(r));
  polls(); lookups(); texts(); fflush(stdout); return 0;
}
