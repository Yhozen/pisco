// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/ioport/ioport.c: I/O completion ports, as a 32-bit and a 64-bit Windows program of our own (tests/run.sh
// ioport): packets an app posts, packets of reads and writes on several files with keys of their own, the calls that
// give none, time-outs, several threads that wait, and a port closed under them. Each line is what Microsoft's
// documentation says of CreateIoCompletionPort, GetQueuedCompletionStatus, GetQueuedCompletionStatusEx,
// PostQueuedCompletionStatus, SetFileCompletionNotificationModes and ReadFile, worked out by hand;
// .github/workflows/ioport-windows.yml runs the program on Windows. Whether a read ends before ReadFile returns is
// Windows' choice, so no line depends on it.
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>
typedef unsigned long long ULL;

enum { LENGTH = 100000, UNTOUCHED = 0x55 };
static const char *yes(int b) { return b ? "yes" : "no"; }
static const char *error(DWORD e) {
  static char s[4][32]; static int k; char *o = s[k++ & 3];
  switch (e) {
  case 0: return "none"; case ERROR_INVALID_HANDLE: return "ERROR_INVALID_HANDLE"; case ERROR_HANDLE_EOF: return "ERROR_HANDLE_EOF";
  case ERROR_INVALID_PARAMETER: return "ERROR_INVALID_PARAMETER"; case WAIT_TIMEOUT: return "WAIT_TIMEOUT"; case ERROR_ABANDONED_WAIT_0: return "ERROR_ABANDONED_WAIT_0";
  }
  snprintf(o, 32, "%lu", e); return o;
}
static HANDLE never;                       // an event nobody sets
static volatile LONG arrived;
// time for a thread that is about to wait to be waiting (on a virtual clock it passes once every thread waits)
static void settle(void) { WaitForSingleObject(never, 50); }

typedef struct { BOOL ok; DWORD bytes, e; ULONG_PTR key; OVERLAPPED *ov; } Got;
static Got next(HANDLE port, DWORD ms) {
  Got g = {0, UNTOUCHED, 0, UNTOUCHED, (OVERLAPPED *)(ULONG_PTR)UNTOUCHED};
  SetLastError(0); g.ok = GetQueuedCompletionStatus(port, &g.bytes, &g.key, &g.ov, ms); g.e = g.ok ? 0 : GetLastError();
  return g;
}
static void show(const char *what, Got g) {
  if (g.ok) printf("%s: a packet, %lu bytes, key %llu, OVERLAPPED %lld\n", what, g.bytes, (ULL)g.key, (long long)(INT_PTR)g.ov);
  else printf("%s: FALSE, %s, OVERLAPPED %lld, the bytes and the key left alone: %s\n", what, error(g.e), (long long)(INT_PTR)g.ov, yes(g.bytes == UNTOUCHED && g.key == UNTOUCHED));
}
static HANDLE new_port(void) { return CreateIoCompletionPort(INVALID_HANDLE_VALUE, 0, 0, 0); }
static void refused(const char *what, HANDLE h) { printf("%s: %s\n", what, h ? "taken" : error(GetLastError())); }

static WCHAR path[3][MAX_PATH]; static BYTE data[LENGTH], back[LENGTH];
static HANDLE open_file(int i, DWORD how, DWORD flags) { return CreateFileW(path[i], GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, how, flags, 0); }
static OVERLAPPED at(DWORD offset, HANDLE event) { OVERLAPPED o; memset(&o, 0, sizeof o); o.Offset = offset; o.hEvent = event; return o; }
// a read or a write that is taken: it has ended, or it is on its way
static int taken(BOOL r) { return r || GetLastError() == ERROR_IO_PENDING; }
static void packet(const char *what, HANDLE port, OVERLAPPED *o, DWORD from) {
  const Got g = next(port, 5000);
  printf("%s: a packet %s, %lu bytes, key %llu, its own OVERLAPPED %s, status %llu, the bytes right %s\n", what, yes(g.ok), g.bytes, (ULL)g.key, yes(g.ov == o), (ULL)o->Internal, yes(!memcmp(back, data + from, g.bytes)));
}

static void files(void) {
  WCHAR dir[MAX_PATH]; GetTempPathW(MAX_PATH, dir);
  for (int i = 0; i < 3; i++) { wcscpy(path[i], dir); wcscat(path[i], L"ioport-0.dat"); path[i][wcslen(path[i]) - 5] = (WCHAR)(L'0' + i); }
  for (int i = 0; i < LENGTH; i++) data[i] = (BYTE)(i * 7 + (i >> 8));
  const HANDLE port = new_port(); HANDLE f[2];
  for (int i = 0; i < 2; i++) { f[i] = open_file(i, CREATE_ALWAYS, FILE_FLAG_OVERLAPPED); printf("file %d given to the port: its handle back %s\n", i, yes(CreateIoCompletionPort(f[i], port, 100 + (ULONG_PTR)i, 0) == port)); }
  OVERLAPPED o = at(0, 0), p;
  for (int i = 0; i < 2; i++) { o = at(0, 0); int t = taken(WriteFile(f[i], data, LENGTH, 0, &o)); memcpy(back, data, LENGTH); printf("write to file %d, taken %s\n", i, yes(t)); packet("  written", port, &o, 0); }
  // two reads before the first packet is taken, on two files
  static BYTE other[1000]; memset(back, 0, LENGTH); o = at(5000, 0); p = at(70000, 0);
  int t = taken(ReadFile(f[0], back, 1000, 0, &o)) && taken(ReadFile(f[1], other, 1000, 0, &p));
  Got a = next(port, 5000), b = next(port, 5000); if (a.ov == &p) { const Got s = a; a = b; b = s; }
  printf("a read of each file, taken %s: keys %llu and %llu, each its OVERLAPPED %s, bytes %lu and %lu, right %s\n", yes(t), (ULL)a.key, (ULL)b.key, yes(a.ov == &o && b.ov == &p), a.bytes, b.bytes, yes(!memcmp(back, data + 5000, 1000) && !memcmp(other, data + 70000, 1000)));
  o = at(LENGTH - 100, 0); t = taken(ReadFile(f[0], back, 1000, 0, &o)); printf("a read past the end, taken %s\n", yes(t)); packet("  the 100 bytes there are", port, &o, LENGTH - 100);
  o = at(0, 0); t = taken(ReadFile(f[0], back, 0, 0, &o)); printf("a read of no bytes, taken %s\n", yes(t)); packet("  read", port, &o, 0);
  // one that fails: at once and no packet, or later and a packet that says so
  o = at(LENGTH, 0); SetLastError(0); BOOL r = ReadFile(f[0], back, 10, 0, &o); DWORD e = r ? 0 : GetLastError(), n = 9;
  if (e == ERROR_IO_PENDING) { const Got g = next(port, 5000); e = g.ov == &o && !g.ok ? g.e : 1; }
  printf("a read at the end of the file: %s, and no packet of a success: %s\n", error(e), yes(next(port, 0).e == WAIT_TIMEOUT));
  r = GetOverlappedResult(f[0], &o, &n, FALSE); printf("  GetOverlappedResult: %s, %lu bytes\n", r ? "TRUE" : error(GetLastError()), n);
  // the event in the OVERLAPPED: set either way; its handle's low bit asks for no packet
  const HANDLE ev = CreateEventA(0, TRUE, FALSE, 0);
  o = at(300, ev); t = taken(ReadFile(f[0], back, 50, 0, &o)); printf("with an event, taken %s, set %s\n", yes(t), yes(WaitForSingleObject(ev, 5000) == WAIT_OBJECT_0)); packet("  read", port, &o, 300);
  ResetEvent(ev); o = at(600, (HANDLE)((ULONG_PTR)ev | 1)); t = taken(ReadFile(f[0], back, 60, 0, &o)); printf("with the event's low bit set, taken %s, set %s\n", yes(t), yes(WaitForSingleObject(ev, 5000) == WAIT_OBJECT_0));
  r = GetOverlappedResult(f[0], &o, &n, FALSE); printf("  GetOverlappedResult: %s, %lu bytes, right %s\n", r ? "TRUE" : error(GetLastError()), n, yes(!memcmp(back, data + 600, 60)));
  show("  then the port", next(port, 100));
  // what cannot be given to a port
  const HANDLE port2 = new_port(), plain = open_file(2, CREATE_ALWAYS, 0);
  refused("a file that has a port, to another", CreateIoCompletionPort(f[0], port2, 1, 0));
  refused("a file that has a port, to the same", CreateIoCompletionPort(f[0], port, 1, 0));
  refused("a file opened without FILE_FLAG_OVERLAPPED", CreateIoCompletionPort(plain, port, 1, 0));
  refused("an event", CreateIoCompletionPort(ev, port, 1, 0));
  refused("no file, and a port", CreateIoCompletionPort(INVALID_HANDLE_VALUE, port, 1, 0));
  // which of the two is looked at first: the file's flag, whether it has a port, then the port
  const HANDLE nothing = (HANDLE)(ULONG_PTR)0x123454, fresh = open_file(2, OPEN_EXISTING, FILE_FLAG_OVERLAPPED);
  refused("a file, and an event for a port", CreateIoCompletionPort(fresh, ev, 1, 0));
  refused("a file, and no handle at all for a port", CreateIoCompletionPort(fresh, nothing, 1, 0));
  refused("a file without the flag, and an event for a port", CreateIoCompletionPort(plain, ev, 1, 0));
  refused("a file without the flag, and no handle at all for a port", CreateIoCompletionPort(plain, nothing, 1, 0));
  refused("a file that has a port, and an event for a port", CreateIoCompletionPort(f[0], ev, 1, 0));
  refused("no handle at all, and the port", CreateIoCompletionPort(nothing, port, 1, 0));
  refused("no file, and an event for a port", CreateIoCompletionPort(INVALID_HANDLE_VALUE, ev, 1, 0));
  CloseHandle(fresh); CloseHandle(plain); CloseHandle(port2);
  // a packet outlives its file
  o = at(900, 0); taken(ReadFile(f[1], back, 90, 0, &o)); WaitForSingleObject(never, 100); CloseHandle(f[1]); packet("a file closed before its packet is taken", port, &o, 900);
  // no packet for what ended before the call returned
  printf("SetFileCompletionNotificationModes: skip on success %s", yes(SetFileCompletionNotificationModes(f[0], FILE_SKIP_COMPLETION_PORT_ON_SUCCESS)));
  o = at(1200, 0); r = ReadFile(f[0], back, 120, 0, &o); t = taken(r); { const Got g = next(port, r ? 100 : 5000); printf(", then a read, taken %s: a packet if and only if it was pending %s, the bytes right %s\n", yes(t), yes(g.ok == !r), yes(!memcmp(back, data + 1200, 120))); }
  // a file given to a port that is made for it
  const HANDLE g = open_file(1, OPEN_EXISTING, FILE_FLAG_OVERLAPPED), port3 = CreateIoCompletionPort(g, 0, 7, 0);
  o = at(40, 0); t = taken(ReadFile(g, back, 4, 0, &o)); printf("a port made with its file %s, a read taken %s\n", yes(port3 != 0), yes(t)); packet("  read", port3, &o, 40);
  CloseHandle(g); CloseHandle(port3); CloseHandle(f[0]); CloseHandle(port); CloseHandle(ev);
  for (int i = 0; i < 3; i++) DeleteFileW(path[i]);
}

static void many(HANDLE port) {
  OVERLAPPED_ENTRY e[4]; ULONG n = 77;
  for (int i = 1; i <= 5; i++) PostQueuedCompletionStatus(port, (DWORD)i * 10, (ULONG_PTR)i, i == 2 ? 0 : (OVERLAPPED *)(INT_PTR)-i);
  for (int round = 0; round < 2; round++) {
    memset(e, UNTOUCHED, sizeof e); const BOOL r = GetQueuedCompletionStatusEx(port, e, 3, &n, 1000, FALSE);
    printf("GetQueuedCompletionStatusEx, 3 at most: %s, %lu:", r ? "TRUE" : error(GetLastError()), n);
    for (ULONG i = 0; i < n && i < 3; i++) printf(" {key %llu, OVERLAPPED %lld, %lu bytes}", (ULL)e[i].lpCompletionKey, (long long)(INT_PTR)e[i].lpOverlapped, e[i].dwNumberOfBytesTransferred);
    BYTE *rest = (BYTE *)(e + n), left = 1; while (rest < (BYTE *)(e + 4)) left &= *rest++ == UNTOUCHED;
    printf("; the entries after them left alone %s\n", yes(left));
  }
  BOOL r = GetQueuedCompletionStatusEx(port, e, 3, &n, 0, FALSE); printf("  with nothing there, no wait: %s\n", r ? "TRUE" : error(GetLastError()));
  r = GetQueuedCompletionStatusEx(port, e, 3, &n, 60, TRUE); printf("  a wait of 60 ms: %s\n", r ? "TRUE" : error(GetLastError()));
  r = GetQueuedCompletionStatusEx(port, e, 0, &n, 0, FALSE); printf("  room for none: %s\n", r ? "TRUE" : error(GetLastError()));
}

typedef struct { HANDLE port; Got g; volatile LONG done; } Wait;
static DWORD WINAPI wait_one(void *p) { Wait *w = p; InterlockedIncrement(&arrived); w->g = next(w->port, INFINITE); InterlockedIncrement(&w->done); return 0; }
static DWORD WINAPI wait_many(void *p) {
  Wait *w = p; OVERLAPPED_ENTRY e[2]; ULONG n = 0; InterlockedIncrement(&arrived);
  w->g.ok = GetQueuedCompletionStatusEx(w->port, e, 2, &n, INFINITE, FALSE); w->g.e = GetLastError(); return 0;
}
static HANDLE start(DWORD (WINAPI *f)(void *), Wait *w, HANDLE port) {
  memset(w, 0, sizeof *w); w->port = port; const LONG n = arrived; const HANDLE t = CreateThread(0, 0, f, w, 0, 0);
  while (arrived == n) WaitForSingleObject(never, 1);
  settle(); return t;
}
static void join(HANDLE *t, int n) { for (int i = 0; i < n; i++) { WaitForSingleObject(t[i], INFINITE); CloseHandle(t[i]); } }

enum { PACKETS = 2000, WORKERS = 4 };
static volatile LONG seen[PACKETS], total;
static DWORD WINAPI worker(void *port) { for (;;) { const Got g = next(port, INFINITE); if (!g.ok || g.key == 9) return 0; if (g.bytes < PACKETS) InterlockedIncrement(&seen[g.bytes]); InterlockedIncrement(&total); } }
static DWORD WINAPI item(void *port) { PostQueuedCompletionStatus(port, 1, 5, 0); return 0; }

static void threads(void) {
  HANDLE port = new_port(), t[WORKERS]; Wait w[3];
  for (int i = 0; i < 3; i++) t[i] = start(wait_one, &w[i], port);
  // one packet at a time: the thread that began to wait last is released first
  printf("three threads wait; the packets go to");
  for (int k = 0; k < 3; k++) { PostQueuedCompletionStatus(port, (DWORD)k + 1, 0, 0); settle(); for (int i = 0; i < 3; i++) if (w[i].done && w[i].g.ok && w[i].g.bytes == (DWORD)k + 1) printf(" %d", i + 1); }
  printf("\n"); join(t, 3);
  for (int i = 0; i < WORKERS; i++) t[i] = CreateThread(0, 0, worker, port, 0, 0);
  for (int i = 0; i < PACKETS; i++) PostQueuedCompletionStatus(port, (DWORD)i, 0, 0);
  for (int i = 0; i < WORKERS; i++) PostQueuedCompletionStatus(port, 0, 9, 0);
  join(t, WORKERS); int once = 1; for (int i = 0; i < PACKETS; i++) once &= seen[i] == 1;
  printf("%d packets for %d threads: %ld taken, each once %s\n", PACKETS, WORKERS, total, yes(once));
  int queued = 1, ran = 0; for (int i = 0; i < 8; i++) queued &= QueueUserWorkItem(item, port, WT_EXECUTEDEFAULT) != 0;
  for (int i = 0; i < 8; i++) { const Got g = next(port, 5000); ran += g.ok && g.key == 5; }
  printf("QueueUserWorkItem, 8 of them: taken %s, %d ran\n", yes(queued), ran);
  // the port closed under two threads that wait, while a file given to it is open
  const HANDLE f = open_file(0, CREATE_ALWAYS, FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE); HANDLE twice;
  CreateIoCompletionPort(f, port, 1, 0);
  t[0] = start(wait_one, &w[0], port); t[1] = start(wait_many, &w[1], port);
  DuplicateHandle(GetCurrentProcess(), port, GetCurrentProcess(), &twice, 0, FALSE, DUPLICATE_SAME_ACCESS); CloseHandle(port); settle();
  printf("one of the port's two handles closed: a thread still waits %s\n", yes(WaitForSingleObject(t[0], 0) == WAIT_TIMEOUT));
  CloseHandle(twice); const DWORD ended = WaitForMultipleObjects(2, t, TRUE, 5000);
  printf("the other closed: the waits end %s\n", yes(ended == WAIT_OBJECT_0));
  if (ended != WAIT_OBJECT_0) { fflush(stdout); ExitProcess(1); }
  printf("  %s, OVERLAPPED %lld; %s\n", error(w[0].g.e), (long long)(INT_PTR)w[0].g.ov, w[1].g.ok ? "TRUE" : error(w[1].g.e)); join(t, 2);
  OVERLAPPED o = at(0, 0); printf("a write to the file afterwards, taken %s\n", yes(taken(WriteFile(f, data, 10, 0, &o))));
  WaitForSingleObject(never, 100); CloseHandle(f);
  SetLastError(0); printf("a post to the closed port: %s\n", PostQueuedCompletionStatus(twice, 0, 0, 0) ? "TRUE" : error(GetLastError()));
  show("a wait on it", next(twice, 0));
}

// a port waited for as an event is, alone and with an event, and closed meanwhile. Whether that ends the wait or its time
// limit does is not said: the handle is gone, and what is made afterwards is whole
typedef struct { HANDLE port, event; int all; } Plain;
static DWORD WINAPI wait_plain(void *p) {
  Plain *w = p; const HANDLE h[2] = {w->event, w->port}; InterlockedIncrement(&arrived);
  if (w->event) WaitForMultipleObjects(2, h, w->all, 300); else WaitForSingleObject(w->port, 300);
  return 0;
}
static void plain(void) {
  int whole = 1; static HANDLE made[9][8];
  for (int round = 0; round < 9; round++) {
    Plain w = {new_port(), round % 3 ? CreateEventA(0, TRUE, FALSE, 0) : 0, round % 3 == 2}; const LONG n = arrived;
    const HANDLE t = CreateThread(0, 0, wait_plain, &w, 0, 0); while (arrived == n) WaitForSingleObject(never, 1);
    settle(); CloseHandle(w.port); settle();
    for (int i = 0; i < 8; i++) made[round][i] = CreateEventA(0, TRUE, i & 1, 0);
    if (w.event) SetEvent(w.event);
    whole &= WaitForSingleObject(t, 5000) == WAIT_OBJECT_0; CloseHandle(t); if (w.event) CloseHandle(w.event);
  }
  for (int round = 0; round < 9; round++) for (int i = 0; i < 8; i++) { whole &= WaitForSingleObject(made[round][i], 0) == (i & 1 ? WAIT_OBJECT_0 : WAIT_TIMEOUT); CloseHandle(made[round][i]); }
  printf("a port waited for as an event is, and closed meanwhile, 9 times: the waits end, and events made then are whole %s\n", yes(whole));
}

int main(void) {
  never = CreateEventA(0, TRUE, FALSE, 0);
  const HANDLE port = new_port(); printf("a port: %s\n", yes(port != 0));
  show("with nothing there, no wait", next(port, 0));
  DWORD t0 = GetTickCount(); show("a wait of 100 ms", next(port, 100)); DWORD ms = GetTickCount() - t0; printf("  it took them: %s\n", yes(ms >= 80 && ms < 5000));
  // an app's own three values come back as they are, whatever they are, in the order they were posted
  PostQueuedCompletionStatus(port, 0xFFFFFFFF, ~(ULONG_PTR)0 >> 1, (OVERLAPPED *)(INT_PTR)-1); PostQueuedCompletionStatus(port, 2, 0, 0); PostQueuedCompletionStatus(port, 3, 33, (OVERLAPPED *)(INT_PTR)64);
  { const Got g = next(port, 0); printf("posted: a packet %s, as it was posted %s\n", yes(g.ok), yes(g.bytes == 0xFFFFFFFF && g.key == ~(ULONG_PTR)0 >> 1 && g.ov == (OVERLAPPED *)(INT_PTR)-1)); }
  show("posted", next(port, 0)); show("posted", next(port, INFINITE));
  many(port); fflush(stdout);
  files(); fflush(stdout);
  // a socket
  WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa); const SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
  printf("a socket given to the port: %s; skip on success: %s\n", yes(CreateIoCompletionPort((HANDLE)s, port, 3, 0) == port), yes(SetFileCompletionNotificationModes((HANDLE)s, FILE_SKIP_COMPLETION_PORT_ON_SUCCESS | FILE_SKIP_SET_EVENT_ON_HANDLE)));
  closesocket(s); CloseHandle(port); threads(); fflush(stdout); plain();
  printf("done\n"); fflush(stdout);
  return 0;
}
