// SPDX-License-Identifier: GPL-2.0-or-later
// loopback.exe: datagrams between a program's own sockets on 127.0.0.1, as a game's server and client in one process send
// them (Strife), and the program's own arguments, with quotes and backslashes in them. What it prints of the sockets is compared with
// Windows itself (.github/workflows/answers-windows.yml).
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

static struct sockaddr_in at(const char *ip, int port) { struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((u_short)port); a.sin_addr.s_addr = inet_addr(ip); return a; }
static int readable(SOCKET s) { fd_set r; FD_ZERO(&r); FD_SET(s, &r); struct timeval t = {0, 0}; int n = select(0, &r, 0, 0, &t); return n * 10 + (FD_ISSET(s, &r) != 0); }
static int port_of(SOCKET s) { struct sockaddr_in a; int n = sizeof a; return getsockname(s, (struct sockaddr *)&a, &n) ? -1 : ntohs(a.sin_port); }
static struct sockaddr_in later_to; static SOCKET later_from, later_close, later_new;
static DWORD WINAPI later(void *p) { (void)p; Sleep(100); if (later_close) { closesocket(later_close); later_new = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); } else sendto(later_from, "late", 4, 0, (struct sockaddr *)&later_to, sizeof later_to); return 0; }
static const char *yes(int v) { return v ? "yes" : "no"; }

int main(int argc, char **argv) {
  for (int i = 1; i < argc; i++) printf("argument %d: [%s]\n", i, argv[i]);
  int wn; LPWSTR *w = CommandLineToArgvW(GetCommandLineW(), &wn); int same = wn == argc;
  for (int i = 1; same && i < argc; i++) { char b[256]; WideCharToMultiByte(CP_ACP, 0, w[i], -1, b, sizeof b, 0, 0); same = !strcmp(b, argv[i]); }
  printf("CommandLineToArgvW: the same %d: %s\n", argc - 1, yes(same));

  WSADATA d; printf("WSAStartup %d\n", WSAStartup(MAKEWORD(2, 2), &d));
  SOCKET server = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), client = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), third = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  u_long on = 1; ioctlsocket(server, FIONBIO, &on); ioctlsocket(client, FIONBIO, &on);
  struct sockaddr_in a = at("0.0.0.0", 0), from; a.sin_addr.s_addr = INADDR_ANY; int n = sizeof from; char b[64];
  printf("bind to port 0: %d", bind(server, (struct sockaddr *)&a, sizeof a)); int port = port_of(server); printf(", a port of its own: %s\n", yes(port > 1023));
  a.sin_port = htons((u_short)port); int r = bind(third, (struct sockaddr *)&a, sizeof a); printf("the same port again: %d error %d\n", r, WSAGetLastError());
  printf("nothing there yet: select %d, recvfrom", readable(server)); r = recvfrom(server, b, sizeof b, 0, 0, 0); printf(" %d error %d\n", r, WSAGetLastError());

  struct sockaddr_in to = at("127.0.0.1", port);
  printf("sent: %d", sendto(client, "hello", 5, 0, (struct sockaddr *)&to, sizeof to)); printf(" %d", sendto(client, "", 0, 0, (struct sockaddr *)&to, sizeof to)); printf(" %d\n", sendto(client, "a longer one", 12, 0, (struct sockaddr *)&to, sizeof to));
  printf("readable: %d, the sender's not: %d\n", readable(server), readable(client));
  memset(b, 0, sizeof b); r = recvfrom(server, b, sizeof b, MSG_PEEK, (struct sockaddr *)&from, &n); printf("looked at: %d [%s]\n", r, b);
  memset(b, 0, sizeof b); n = sizeof from; r = recvfrom(server, b, sizeof b, 0, (struct sockaddr *)&from, &n);
  printf("first: %d [%s] from %s, the client's port: %s, an address of %d\n", r, b, inet_ntoa(from.sin_addr), yes(ntohs(from.sin_port) == port_of(client)), n);
  r = recvfrom(server, b, sizeof b, 0, 0, 0); printf("an empty one: %d\n", r);
  memset(b, 0, sizeof b); r = recvfrom(server, b, 8, 0, 0, 0); printf("one too large for its buffer: %d error %d [%.8s]\n", r, WSAGetLastError(), b);
  printf("and its rest is gone: %d\n", readable(server));

  printf("an answer: %d", sendto(server, "back", 4, 0, (struct sockaddr *)&from, sizeof from)); memset(b, 0, sizeof b);
  WSABUF v[2] = {{2, b}, {20, b + 8}}; DWORD got = 0, flags = 0; n = sizeof from; r = WSARecvFrom(client, v, 2, &got, &flags, (struct sockaddr *)&from, &n, 0, 0);
  printf(", in two buffers: %d %lu [%s] [%s] from the server: %s\n", r, got, b, b + 8, yes(ntohs(from.sin_port) == port));
  WSABUF o[2] = {{3, "two"}, {5, " bufs"}}; DWORD put = 0; r = WSASendTo(client, o, 2, &put, 0, (struct sockaddr *)&to, sizeof to, 0, 0); memset(b, 0, sizeof b);
  printf("sent from two: %d %lu", r, put); r = recv(server, b, sizeof b, 0); printf(", received %d [%s]\n", r, b);

  WSAEVENT e = WSACreateEvent(); WSANETWORKEVENTS ne; WSAEventSelect(server, e, FD_READ); printf("the event before: %s", yes(WaitForSingleObject(e, 0) == 0));
  sendto(client, "!", 1, 0, (struct sockaddr *)&to, sizeof to); printf(", and after: %s", yes(WaitForSingleObject(e, 1000) == 0));
  WSAEnumNetworkEvents(server, e, &ne); printf(", FD_READ: %s\n", yes(ne.lNetworkEvents == FD_READ));
  // two that wait, one read at a time: Windows tells of the second too, and of what waits when it is asked to tell
  memset(b, 0, sizeof b); recv(server, b, sizeof b, 0); sendto(client, "1", 1, 0, (struct sockaddr *)&to, sizeof to); sendto(client, "2", 1, 0, (struct sockaddr *)&to, sizeof to);
  WSAEnumNetworkEvents(server, e, &ne); recv(server, b, sizeof b, 0); printf("one of two read: told of the other: %s", yes(WaitForSingleObject(e, 0) == 0));
  WSAEnumNetworkEvents(server, e, &ne); printf(", FD_READ: %s", yes(ne.lNetworkEvents == FD_READ)); printf(", once: %s", yes(WaitForSingleObject(e, 0) != 0));
  WSAEventSelect(server, e, FD_READ); printf(", asked anew with it still there: %s\n", yes(WaitForSingleObject(e, 0) == 0)); recv(server, b, sizeof b, 0); WSAEventSelect(server, 0, 0);
  // a wait ends as a datagram arrives from another thread
  later_from = client; later_to = to; fd_set rs; FD_ZERO(&rs); FD_SET(server, &rs); struct timeval ten = {10, 0};
  HANDLE h = CreateThread(0, 0, later, 0, 0, 0); ULONGLONG t = GetTickCount64(); r = select(0, &rs, 0, 0, &ten); printf("select, a datagram in the meantime: %d, before the time-out: %s", r, yes(GetTickCount64() - t < 5000)); WaitForSingleObject(h, INFINITE); CloseHandle(h); recv(server, b, sizeof b, 0);
  WSAPOLLFD pf = {server, POLLRDNORM, 0}; h = CreateThread(0, 0, later, 0, 0, 0); t = GetTickCount64(); r = WSAPoll(&pf, 1, 10000); printf("; WSAPoll: %d %s, %s", r, yes(pf.revents == POLLRDNORM), yes(GetTickCount64() - t < 5000)); WaitForSingleObject(h, INFINITE); CloseHandle(h); recv(server, b, sizeof b, 0);
  ten.tv_sec = 0; ten.tv_usec = 20000; FD_ZERO(&rs); FD_SET(server, &rs); r = select(0, &rs, 0, 0, &ten); printf("; none: %d", r); printf(" %d\n", WSAPoll(&pf, 1, 20));
  // sets with nothing in them, a socket that is closed, and one closed while a select waits for it
  FD_ZERO(&rs); r = select(0, &rs, 0, 0, &ten); printf("select with no socket: %d error %d", r, WSAGetLastError()); r = select(0, 0, 0, 0, &ten); printf(", with no set: %d error %d", r, WSAGetLastError());
  SOCKET gone = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); struct sockaddr_in g = at("127.0.0.1", 0); bind(gone, (struct sockaddr *)&g, sizeof g); FD_SET(gone, &rs); ten.tv_sec = 10; later_close = gone; h = CreateThread(0, 0, later, 0, 0, 0);
  t = GetTickCount64(); r = select(0, &rs, 0, 0, &ten); printf("; closed as it waits: %d, before the time-out: %s", r, yes(GetTickCount64() - t < 5000)); WaitForSingleObject(h, INFINITE); CloseHandle(h);
  closesocket(later_new); FD_ZERO(&rs); FD_SET(gone, &rs); r = select(0, &rs, 0, 0, &ten); printf("; closed before: %d error %d\n", r, WSAGetLastError());
  // the same in the except set and in WSAPoll (a new socket may take the number at once); and time-outs below 0
  later_close = gone = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); bind(gone, (struct sockaddr *)&g, sizeof g); FD_ZERO(&rs); FD_SET(gone, &rs); h = CreateThread(0, 0, later, 0, 0, 0);
  t = GetTickCount64(); r = select(0, 0, 0, &rs, &ten); printf("closed as it waits, in the except set: %d error %d, %s", r, WSAGetLastError(), yes(GetTickCount64() - t < 5000)); WaitForSingleObject(h, INFINITE); CloseHandle(h); closesocket(later_new);
  later_close = gone = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); bind(gone, (struct sockaddr *)&g, sizeof g); pf.fd = gone; h = CreateThread(0, 0, later, 0, 0, 0);
  t = GetTickCount64(); r = WSAPoll(&pf, 1, 10000); printf("; WSAPoll: %d %s, %s", r, yes(pf.revents == POLLNVAL), yes(GetTickCount64() - t < 5000)); WaitForSingleObject(h, INFINITE); CloseHandle(h); closesocket(later_new);
  struct timeval below = {-1, 500000}; FD_ZERO(&rs); FD_SET(server, &rs); t = GetTickCount64(); r = select(0, &rs, 0, 0, &below); printf("; a time-out below 0: %d at once: %s\n", r, yes(GetTickCount64() - t < 5000));
  // an OVERLAPPED's event
  WSAOVERLAPPED ov; memset(&ov, 0, sizeof ov); ov.hEvent = WSACreateEvent(); sendto(client, "over", 4, 0, (struct sockaddr *)&to, sizeof to); WSABUF one = {sizeof b, b}; flags = 0; got = 0;
  r = WSARecvFrom(server, &one, 1, &got, &flags, 0, 0, &ov, 0); printf("overlapped, with one there: %d %lu, its event: %s, its bytes: %d\n", r, got, yes(WaitForSingleObject(ov.hEvent, 1000) == 0), (int)ov.InternalHigh);
  // asked for the first time when one waits already
  SOCKET fresh = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); struct sockaddr_in f = at("127.0.0.1", 0); bind(fresh, (struct sockaddr *)&f, sizeof f); f = at("127.0.0.1", port_of(fresh));
  sendto(client, "first", 5, 0, (struct sockaddr *)&f, sizeof f); Sleep(20); WSAResetEvent(e); WSAEventSelect(fresh, e, FD_READ); printf("asked first with one there: %s", yes(WaitForSingleObject(e, 0) == 0));
  WSAEnumNetworkEvents(fresh, e, &ne); printf(", FD_READ: %s", yes(ne.lNetworkEvents == FD_READ)); recv(fresh, b, sizeof b, MSG_PEEK); printf(", looked at: %s", yes(WaitForSingleObject(e, 0) == 0));
  sendto(client, "next", 4, 0, (struct sockaddr *)&f, sizeof f); Sleep(20); printf(", another comes, none read: %s\n", yes(WaitForSingleObject(e, 0) == 0)); closesocket(fresh);
  // all that waits, whose address a datagram has, and what a socket is called; a second event for one the first was told of
  struct sockaddr_in home = at("127.0.0.2", 0), who; SOCKET two = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); int len = sizeof who; r = getsockname(two, (struct sockaddr *)&who, &len); printf("the name of one not bound: %d error %d", r, WSAGetLastError());
  bind(two, (struct sockaddr *)&home, sizeof home); len = sizeof who; getsockname(two, (struct sockaddr *)&who, &len); printf("; bound to 127.0.0.2: %s", inet_ntoa(who.sin_addr)); len = sizeof who; getsockname(server, (struct sockaddr *)&who, &len); printf(", to any: %s\n", inet_ntoa(who.sin_addr));
  u_long all = 0; sendto(two, "", 0, 0, (struct sockaddr *)&to, sizeof to); sendto(two, "twelve bytes", 12, 0, (struct sockaddr *)&to, sizeof to); sendto(client, "abc", 3, 0, (struct sockaddr *)&to, sizeof to); Sleep(20); ioctlsocket(server, FIONREAD, &all); printf("FIONREAD of 0, 12 and 3 bytes: %lu", all);
  len = sizeof who; recvfrom(server, b, sizeof b, 0, (struct sockaddr *)&who, &len); printf("; the first is from %s", inet_ntoa(who.sin_addr)); recv(server, b, sizeof b, 0); recv(server, b, sizeof b, 0); r = sendto(server, "back", 4, 0, (struct sockaddr *)&who, sizeof who); Sleep(20); printf(", and an answer there: %d\n", recv(two, b, sizeof b, 0)); closesocket(two);
  WSAEVENT e2 = WSACreateEvent(); WSAResetEvent(e); WSAEventSelect(server, e, FD_READ); sendto(client, "e", 1, 0, (struct sockaddr *)&to, sizeof to); printf("one event told: %s", yes(WaitForSingleObject(e, 1000) == 0)); WSAEventSelect(server, e2, FD_READ); printf(", and another in its place: %s\n", yes(WaitForSingleObject(e2, 20) == 0)); recv(server, b, sizeof b, 0); WSAEventSelect(server, 0, 0);
  // what is refused
  static char big[65508]; r = sendto(client, big, sizeof big, 0, (struct sockaddr *)&to, sizeof to); printf("one of 65508 bytes: %d error %d", r, WSAGetLastError());
  struct sockaddr_in zero = at("127.0.0.1", 0); r = sendto(client, "x", 1, 0, (struct sockaddr *)&zero, sizeof zero); printf("; to port 0: %d error %d", r, r < 0 ? WSAGetLastError() : 0);
  r = bind(server, (struct sockaddr *)&a, sizeof a); printf("; a second bind: %d error %d\n", r, WSAGetLastError());
  // the same port with an address of its own, which then gets what is sent there; and with SO_REUSEADDR
  SOCKET own = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), shared = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), six = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP); r = bind(own, (struct sockaddr *)&to, sizeof to);
  sendto(client, "?", 1, 0, (struct sockaddr *)&to, sizeof to); printf("127.0.0.1 beside any address: %d, and it receives: %d, the other: %d", r, readable(own), readable(server));
  BOOL reuse = TRUE; setsockopt(shared, SOL_SOCKET, SO_REUSEADDR, (char *)&reuse, sizeof reuse); r = bind(shared, (struct sockaddr *)&a, sizeof a); printf("; with SO_REUSEADDR beside one without: %d error %d", r, r ? WSAGetLastError() : 0);
  struct sockaddr_in6 a6; memset(&a6, 0, sizeof a6); a6.sin6_family = AF_INET6; a6.sin6_port = a.sin_port; printf("; IPv6: %d\n", bind(six, (struct sockaddr *)&a6, sizeof a6));
  SOCKET s1 = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), s2 = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP), s3 = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); setsockopt(s1, SOL_SOCKET, SO_REUSEADDR, (char *)&reuse, sizeof reuse); setsockopt(s2, SOL_SOCKET, SO_REUSEADDR, (char *)&reuse, sizeof reuse);
  struct sockaddr_in q = at("0.0.0.0", 0); q.sin_addr.s_addr = INADDR_ANY; bind(s1, (struct sockaddr *)&q, sizeof q); q.sin_port = htons((u_short)port_of(s1)); r = bind(s2, (struct sockaddr *)&q, sizeof q); printf("both with SO_REUSEADDR: %d", r);
  r = bind(s3, (struct sockaddr *)&q, sizeof q); printf("; a third without: %d error %d\n", r, r ? WSAGetLastError() : 0); closesocket(s1); closesocket(s2); closesocket(s3);
  int room = 1000, size = sizeof room; setsockopt(client, SOL_SOCKET, SO_RCVBUF, (char *)&room, sizeof room); room = 0; getsockopt(client, SOL_SOCKET, SO_RCVBUF, (char *)&room, &size); printf("SO_RCVBUF: %d\n", room);
  closesocket(own); closesocket(shared); closesocket(six);
  closesocket(server); r = bind(third, (struct sockaddr *)&a, sizeof a); printf("the port of a closed socket: %d, with nothing in it: %d\n", r, readable(third));
  fflush(stdout); return 0;
}
