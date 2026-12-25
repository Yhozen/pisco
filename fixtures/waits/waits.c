// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/waits/waits.c: what a signal does to the threads that wait, as a 32-bit and a 64-bit Windows program of
// our own (tests/run.sh waits). On Windows the thread that signals satisfies the waits: SetEvent releases a thread
// that waits before it returns, so a ResetEvent right after it takes nothing back, and what one wait was given no
// other gets. BioShock Remastered lives on that: its file reader waits on an auto-reset event that the main thread
// only ever sets and resets in two calls, one right after the other.
// Each line is what Windows' documentation says of SetEvent, ResetEvent, PulseEvent, ReleaseSemaphore, ReleaseMutex,
// the waitable timers and the wait functions, worked out by hand; .github/workflows/waits-windows.yml runs the program on Windows. No line
// depends on what is not documented: which thread of several is released, and whether a wait for all of several objects
// ends when the last is set and reset at once (on Windows Server 2025 it did 1 or 2 times of 10; here it does).
// "waits speed" instead prints how long signals and waits take.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROUNDS 10
static HANDLE never;                       // an event nobody sets
static volatile LONG arrived, released, stop;
// time for a thread that is about to wait to be waiting (on a virtual clock it passes once every thread waits)
static void settle(void) { WaitForSingleObject(never, 25); }
static int until(volatile LONG *v, LONG n, int ms) { for (int i = 0; i < ms && *v < n; i++) WaitForSingleObject(never, 1); return *v >= n; }
static int taken(HANDLE h) { return WaitForSingleObject(h, 0) == WAIT_OBJECT_0; }   // (an auto-reset event, a semaphore: taken with it)

typedef struct { HANDLE h[3]; DWORD n; BOOL all; DWORD ms; volatile LONG times, last; } Job;
static DWORD WINAPI waiter(void *p) {
  Job *j = p; InterlockedIncrement(&arrived);
  j->last = (LONG)(j->n == 1 ? WaitForSingleObject(j->h[0], j->ms) : WaitForMultipleObjects(j->n, j->h, j->all, j->ms));
  InterlockedIncrement(&j->times); InterlockedIncrement(&released);
  return 0;
}
static HANDLE th[8];
static void start(Job *j, int threads) {
  arrived = released = 0;
  for (int i = 0; i < threads; i++) th[i] = CreateThread(0, 0, waiter, j, 0, 0);
  until(&arrived, threads, 5000); settle();
}
static void end(int threads) { for (int i = 0; i < threads; i++) { WaitForSingleObject(th[i], INFINITE); CloseHandle(th[i]); } }
// a busy host may leave a thread on its way to its wait for longer than settle(): one round in ten is let pass
static const char *of(int n) { static char s[4][40]; static int k; char *o = s[k++ & 3]; if (n >= ROUNDS - 1) strcpy(o, "every time"); else snprintf(o, 40, "%d times of %d", n, ROUNDS); return o; }

typedef BOOL (WINAPI *Signal)(HANDLE);
static BOOL WINAPI set_reset(HANDLE h) { BOOL a = SetEvent(h), b = ResetEvent(h); return a && b; }
// `how` on an event that one thread waits for, and on one that four do
static void events(const char *name, Signal how, BOOL manual) {
  int one = 0, first = 0, all = 0, left = 0; HANDLE e = CreateEventA(0, manual, FALSE, 0);
  for (int r = 0; r < ROUNDS; r++) {
    Job j = {{e}, 1, FALSE, INFINITE, 0, 0};
    start(&j, 1); how(e); one += until(&released, 1, 200); left += taken(e);
    SetEvent(e); end(1); ResetEvent(e);
  }
  for (int r = 0; r < ROUNDS; r++) {
    Job j = {{e}, 1, FALSE, INFINITE, 0, 0};
    start(&j, 4); how(e); until(&released, manual ? 4 : 1, 200); settle();
    LONG n = released; first += n == (manual ? 4 : 1);
    if (manual) all += n == 4;
    else { for (LONG k = n + 1; k <= 4; k++) { how(e); until(&released, k, 200); } all += released == 4; }
    while (released < 4) { SetEvent(e); settle(); }
    end(4); ResetEvent(e);
  }
  printf("%s, %s-reset: a thread that waits goes on %s", name, manual ? "manual" : "auto", of(one));
  if (manual) printf("; of four, all four %s", of(all));
  else printf("; of four, exactly one %s, and all four after four of them %s", of(first), of(all));
  printf("; the event is set afterwards %d times\n", left); fflush(stdout);
  CloseHandle(e);
}

// signals and time limits: a thread waits 1 ms at a time, over and over, while signals come at any moment. A signal
// that comes as a wait gives up is either that wait's or the next one's
static HANDLE limited; static volatile LONG got, gave_up;
static DWORD WINAPI impatient(void *p) {
  (void)p;
  while (!stop) { if (WaitForSingleObject(limited, 1) == WAIT_OBJECT_0) InterlockedIncrement(&got); else InterlockedIncrement(&gave_up); }
  return 0;
}
static void spin(unsigned n) { volatile unsigned x = 0; while (n--) x += n; }

static HANDLE mutex; static volatile LONG inside, together; static int shared;
static DWORD WINAPI locker(void *p) {
  (void)p;
  for (int i = 0; i < 2000; i++) {
    WaitForSingleObject(mutex, INFINITE);
    if (InterlockedIncrement(&inside) != 1) together = 1;
    if (i % 100 == 0) { WaitForSingleObject(mutex, INFINITE); shared++; ReleaseMutex(mutex); } else shared++;   // (twice by its owner)
    InterlockedDecrement(&inside);
    ReleaseMutex(mutex);
  }
  return 0;
}

// "speed": what a signal and a wait cost
static HANDLE ping, pong; static int trips;
static DWORD WINAPI answer(void *p) { (void)p; for (int i = 0; i < trips; i++) { WaitForSingleObject(ping, INFINITE); SetEvent(pong); } return 0; }
static double now(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return (double)t.QuadPart * 1e9 / (double)f.QuadPart; }
// a thread that polls: Rise of the Tomb Raider waits on no handle in a loop. That must not hold up the threads that signal
static volatile LONG polling; static LONG turns[2];
static DWORD WINAPI poll(void *p) { LONG n = 0; while (polling) { WaitForSingleObject(0, INFINITE); n++; } *(LONG *)p = n; return 0; }
static void speed(void) {
  static const struct { int idle, polls; } rows[] = {{0, 0}, {0, 1}, {0, 2}, {40, 0}};
  HANDLE e = CreateEventA(0, FALSE, FALSE, 0); ping = CreateEventA(0, FALSE, FALSE, 0); pong = CreateEventA(0, FALSE, FALSE, 0);
  int n = 1000000; double t = now();
  for (int i = 0; i < n; i++) WaitForSingleObject(0, INFINITE);
  double w = (now() - t) / n; t = now(); for (int i = 0; i < n; i++) WaitForSingleObject(0, 5);
  double l = (now() - t) / n; t = now(); for (int i = 0; i < n; i++) SetEvent(0);
  double s = (now() - t) / n; t = now(); for (int i = 0; i < n; i++) ReleaseSemaphore(0, 1, 0);
  printf("speed, on no handle: a wait %.0f ns, one of 5 ms %.0f ns, SetEvent %.0f ns, ReleaseSemaphore %.0f ns\n", w, l, s, (now() - t) / n); fflush(stdout);
  for (int r = 0; r < 4; r++) {
    Job j = {{never}, 1, FALSE, INFINITE, 0, 0}; int idle = rows[r].idle, polls = rows[r].polls; HANDLE p[2];
    arrived = 0; for (int i = 0; i < idle; i++) CloseHandle(CreateThread(0, 0, waiter, &j, 0, 0));
    until(&arrived, idle, 5000); settle();
    polling = 1; for (int i = 0; i < polls; i++) p[i] = CreateThread(0, 0, poll, &turns[i], 0, 0);
    settle(); double began = t = now();
    for (int i = 0; i < n; i++) { SetEvent(e); WaitForSingleObject(e, INFINITE); }
    double a = (now() - t) / n;
    t = now(); for (int i = 0; i < n; i++) WaitForSingleObject(e, 0);
    double b = (now() - t) / n;
    trips = 20000; HANDLE h = CreateThread(0, 0, answer, 0, 0, 0); settle();
    t = now(); for (int i = 0; i < trips; i++) { SetEvent(ping); WaitForSingleObject(pong, INFINITE); }
    double c = (now() - t) / trips; WaitForSingleObject(h, INFINITE); CloseHandle(h);
    double most = 0, took = now() - began; polling = 0; for (int i = 0; i < polls; i++) { WaitForSingleObject(p[i], INFINITE); CloseHandle(p[i]); if (turns[i] > most) most = turns[i]; }
    printf("speed, %2d threads waiting for something else, %d polling on no handle: SetEvent and a wait on it %.0f ns, a wait of 0 ms %.0f ns, there and back between two threads %.1f us", idle, polls, a, b, c / 1000);
    if (polls) printf("; a poll %.0f ns", took / most);
    printf("\n"); fflush(stdout);
  }
  ExitProcess(0);
}

// waitable timers: signalled by their time, not by a thread. Times are said as "not before", the least Windows
// promises (a timer fires at a tick of its clock, 15.6 ms apart by default, never early)
static void timers(void) {
  HANDLE m = CreateWaitableTimerA(0, TRUE, 0), a = CreateWaitableTimerA(0, FALSE, 0);
  LARGE_INTEGER in20 = {.QuadPart = -20 * 10000LL}, in10 = {.QuadPart = -10 * 10000LL}, in50 = {.QuadPart = -50 * 10000LL};
  DWORD unset = WaitForSingleObject(m, 0);
  double t = now(); SetWaitableTimer(m, &in20, 0, 0, 0, FALSE);
  DWORD w = WaitForSingleObject(m, 5000); double ms = (now() - t) / 1e6;
  printf("a waitable timer, manual reset, 20 ms from now: not signalled before it is set, %lu; a wait ends at its time, %lu, not before 15 ms %s; still signalled after, %lu\n",
    unset, w, ms >= 15 ? "yes" : "no", WaitForSingleObject(m, 0));
  SetWaitableTimer(a, &in20, 0, 0, 0, FALSE); w = WaitForSingleObject(a, 5000);
  printf("a waitable timer, auto reset, 20 ms from now: a wait ends at its time, %lu; the wait took the signal, %lu\n", w, WaitForSingleObject(a, 0));
  int ends = 0; t = now(); SetWaitableTimer(a, &in10, 10, 0, 0, FALSE);
  for (int i = 0; i < 5; i++) ends += WaitForSingleObject(a, 5000) == WAIT_OBJECT_0;
  ms = (now() - t) / 1e6; CancelWaitableTimer(a); WaitForSingleObject(a, 0);   // (a signal left from before the cancel, if one came)
  printf("a periodic timer, every 10 ms: 5 waits end, %d, not before 40 ms %s; cancelled, no signal in 100 ms, %lu\n", ends, ms >= 40 ? "yes" : "no", WaitForSingleObject(a, 100));
  LARGE_INTEGER in500 = {.QuadPart = -500 * 10000LL}; SetWaitableTimer(m, &in500, 0, 0, 0, FALSE);
  DWORD gave_up = WaitForSingleObject(m, 10);
  printf("half a second from now: a wait of 10 ms gives up, %lu; the next one ends at the timer's time, %lu\n", gave_up, WaitForSingleObject(m, 5000));
  SetWaitableTimer(m, &in50, 0, 0, 0, FALSE); DWORD reset = WaitForSingleObject(m, 0); CancelWaitableTimer(m);
  printf("set again, a timer is no longer signalled, %lu; cancelled before its time, no signal in 100 ms, %lu\n", reset, WaitForSingleObject(m, 100));
  FILETIME ft; GetSystemTimeAsFileTime(&ft); LARGE_INTEGER past = {.QuadPart = (LONGLONG)(((ULONGLONG)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - 10000000ull)};
  SetWaitableTimer(m, &past, 0, 0, 0, FALSE);
  printf("a date a second ago: signalled at once, %lu\n", WaitForSingleObject(m, 0));
  HANDLE e = CreateEventA(0, TRUE, TRUE, 0), hs[2] = {never, a}, both[2] = {e, m};
  SetWaitableTimer(a, &in20, 0, 0, 0, FALSE); DWORD any = WaitForMultipleObjects(2, hs, FALSE, 5000);
  SetWaitableTimer(m, &in20, 0, 0, 0, FALSE); DWORD early = WaitForMultipleObjects(2, both, TRUE, 0), all = WaitForMultipleObjects(2, both, TRUE, 5000);
  printf("among other handles: any of an event nobody sets and a timer ends as the timer, %lu; all of a set event and a timer not before the timer, %lu, then with it, %lu\n", any, early, all);
  LARGE_INTEGER in1 = {.QuadPart = -10000LL}; BOOL ok = SetWaitableTimer(a, &in1, -1, 0, 0, FALSE);
  printf("a period below zero: fails, %d, error %lu\n", ok, GetLastError()); fflush(stdout);
  CloseHandle(m); CloseHandle(a); CloseHandle(e);
}

int main(int argc, char **argv) {
  never = CreateEventA(0, TRUE, FALSE, 0);
  if (argc > 1 && !strcmp(argv[1], "speed")) speed();
  events("SetEvent then ResetEvent", set_reset, FALSE);
  events("SetEvent then ResetEvent", set_reset, TRUE);
  events("PulseEvent", PulseEvent, FALSE);
  events("PulseEvent", PulseEvent, TRUE);

  // nobody waits: the event keeps the signal
  HANDLE a = CreateEventA(0, FALSE, FALSE, 0), m = CreateEventA(0, TRUE, FALSE, 0);
  SetEvent(a); SetEvent(m); int a1 = taken(a), a2 = taken(a), m1 = taken(m), m2 = taken(m);
  printf("nobody waits: an auto-reset event that is set gives one wait, %d then %d; a manual-reset one every wait, %d and %d\n", a1, a2, m1, m2);
  SetEvent(a); ResetEvent(a); ResetEvent(m); a1 = taken(a); m1 = taken(m); PulseEvent(a); PulseEvent(m);
  printf("nobody waits: set and reset, they give none, %d and %d; nor after PulseEvent, %d and %d\n", a1, m1, taken(a), taken(m)); fflush(stdout);

  // several objects
  HANDLE b = CreateEventA(0, FALSE, FALSE, 0); int any = 0, apart = 0, kept = 0, both = 0, none = 0;
  for (int r = 0; r < ROUNDS; r++) {
    Job j = {{a, b}, 2, FALSE, INFINITE, 0, -1};
    start(&j, 1); set_reset(b); any += until(&released, 1, 200) && j.last == WAIT_OBJECT_0 + 1;
    SetEvent(b); end(1); ResetEvent(b);
  }
  for (int r = 0; r < ROUNDS; r++) {
    Job j = {{a, b}, 2, TRUE, INFINITE, 0, -1};
    start(&j, 1); SetEvent(a); settle(); apart += !released; kept += taken(a);   // it waits for both, and has not taken the one
    SetEvent(b); settle(); apart += !released;
    SetEvent(a); both += until(&released, 1, 200); none += !taken(a) && !taken(b);
    SetEvent(a); SetEvent(b); end(1); ResetEvent(a); ResetEvent(b);
  }
  printf("any of two events: the second set and reset ends the wait as the second %s\n", of(any));
  printf("all of two events: one alone does not end the wait %s, and is still there for another thread %s; the other set too ends it %s, both taken %s\n", of(apart / 2), of(kept), of(both), of(none)); fflush(stdout);

  // a semaphore: as many go on as it is released by, and nothing is left over
  HANDLE s = CreateSemaphoreA(0, 0, 100, 0); int two = 0, over = 0, rest = 0;
  for (int r = 0; r < ROUNDS; r++) {
    Job j = {{s}, 1, FALSE, INFINITE, 0, 0}; LONG was = -1;
    start(&j, 4); ReleaseSemaphore(s, 2, &was); over += taken(s); until(&released, 2, 200); settle(); two += released == 2 && was == 0;
    ReleaseSemaphore(s, 2, 0); rest += until(&released, 4, 200);
    while (released < 4) { ReleaseSemaphore(s, 1, 0); settle(); }
    end(4); while (taken(s)) {}
  }
  printf("a semaphore released by two while four threads wait: two go on %s, the other two at the next %s; left for the thread that released it %s\n", of(two), of(rest), over <= 1 ? "nothing" : "something"); fflush(stdout);

  // counts Windows refuses, and a wait on the handle that is not there: it fails at once, whatever its time limit
  static const LONG counts[][2] = {{0, -1}, {0, 0}, {1, 0}, {-1, 1}, {2, 1}, {0x7FFFFFFF, 0x7FFFFFFF}, {1, 1}, {0, 1}};
  printf("CreateSemaphore(first count, maximum), of the forms A, W, ExA and ExW:");
  for (int i = 0; i < 8; i++) {
    LONG n = counts[i][0], max = counts[i][1]; int made = 0, refused = 0;
    for (int k = 0; k < 4; k++) {
      SetLastError(0);
      HANDLE h = k == 0 ? CreateSemaphoreA(0, n, max, 0) : k == 1 ? CreateSemaphoreW(0, n, max, 0) : k == 2 ? CreateSemaphoreExA(0, n, max, 0, 0, SEMAPHORE_ALL_ACCESS) : CreateSemaphoreExW(0, n, max, 0, 0, SEMAPHORE_ALL_ACCESS);
      if (h) { made++; CloseHandle(h); } else refused += GetLastError() == ERROR_INVALID_PARAMETER;
    }
    printf("%s (%ld, %ld) %s", i ? "," : "", n, max, made == 4 ? "made" : refused == 4 ? "error 87" : "not the same");
  }
  HANDLE one = CreateSemaphoreA(0, 0, 1, 0); LONG was = -1; BOOL r1 = ReleaseSemaphore(one, 2, &was); DWORD e1 = GetLastError(); int t1 = taken(one); BOOL r2 = ReleaseSemaphore(one, 1, 0), r3 = ReleaseSemaphore(one, 1, 0); DWORD e3 = GetLastError();
  int t2 = taken(one), t3 = taken(one);
  printf("\nreleased by more than its maximum: %d, error %lu, nothing to take, %d; by one: %d; by one more: %d, error %lu, one to take, %d then %d\n", r1, e1, t1, r2, r3, e3, t2, t3);
  SetLastError(0); DWORD w0 = WaitForSingleObject(0, INFINITE), e0 = GetLastError(); SetLastError(0); BOOL r0 = ReleaseSemaphore(0, 1, 0); DWORD e4 = GetLastError();
  printf("on no handle: a wait without a time limit fails at once, %#lx, error %lu; ReleaseSemaphore: %d, error %lu\n", w0, e0, r0, e4); fflush(stdout);
  HANDLE some[2] = {never, 0}; SetLastError(0); DWORD w1 = WaitForMultipleObjects(2, some, FALSE, 5000), e5 = GetLastError(); SetLastError(0); DWORD w2 = WaitForMultipleObjects(2, some, TRUE, 0), e6 = GetLastError();
  printf("on no handle beside one that is there: a wait of 5 s fails, %#lx, error %lu; one of 0 ms for all, %#lx, error %lu; SetEvent, ResetEvent, PulseEvent and ReleaseMutex on no handle: %d %d %d %d\n", w1, e5, w2, e6, SetEvent(0), ResetEvent(0), PulseEvent(0), ReleaseMutex(0)); fflush(stdout);

  // time limits
  for (int k = 0; k < 2; k++) {
    limited = k ? CreateSemaphoreA(0, 0, 1500, 0) : a; stop = got = gave_up = 0; int threads = k ? 3 : 1, lost = 0; LONG sent = 0;
    for (int i = 0; i < threads; i++) th[i] = CreateThread(0, 0, impatient, 0, 0, 0);
    until(&gave_up, 10, 5000);   // they run
    for (int i = 0; i < 1500 && !lost; i++) {
      spin(20000u + (unsigned)(i * 7919 % 40000));
      if (k) sent += ReleaseSemaphore(limited, 1, 0) != 0; else { SetEvent(a); sent++; lost = !until(&got, sent, 2000); }
    }
    until(&got, sent, 2000); stop = 1; end(threads);
    if (got == sent) printf("%s, waited for 1 ms at a time by %d: of 1500 signals none is lost to a wait that gave up (%s)\n", k ? "a semaphore" : "an auto-reset event", threads, gave_up ? "some did" : "none did");
    else printf("%s: %ld signals, %ld waits that had one\n", k ? "a semaphore" : "an auto-reset event", sent, got);
    fflush(stdout);
  }

  timers();

  // a mutex and threads' ends
  mutex = CreateMutexA(0, TRUE, 0);
  for (int i = 0; i < 4; i++) th[i] = CreateThread(0, 0, locker, 0, 0, 0);
  settle(); int held = shared; ReleaseMutex(mutex);
  DWORD w = WaitForMultipleObjects(4, th, TRUE, 60000); end(4);
  printf("a mutex: nobody passes while it is held, %d; four threads 2000 times each, %d, two at once %s; their ends end a wait for all four, %lu\n", held, shared, (LONG)together ? "yes" : "never", w);
  printf("done\n"); fflush(stdout);
  return 0;
}
