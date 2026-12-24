// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/pool-first/pool.c: is work given to the thread pool done when the call that gave it returns? A program of
// our own, built for 32 and for 64 bits. It gives work by each of the three calls (SubmitThreadpoolWork,
// TrySubmitThreadpoolCallback, QueueUserWorkItem) and looks right after the call:
//   - a callback that sleeps 100 ms: on Windows, and without the quirk here, it is not done yet
//   - a callback that waits for an event which is set only after the look: it cannot be done, whatever the call waits
//   - a callback that needs a lock its submitter holds: likewise
//   - a callback that closes its own work object
//   - a callback that gives work itself, and looks too
// Built with first/recipe.toml ([quirks] pool_work_first = 1000) the first, the fourth and the fifth are done at the
// look, and the second and third take the call its 1000 ms and no longer. After each case the work is waited for, so
// every callback has run once, whatever the look said.
// Arguments: `times`: the milliseconds each call took too (for a virtual clock, where they are the same each time);
// `many`: also 4 threads that give 25 pieces of work each and count those not done at the look (with the quirk: 0).
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0600
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define LIMIT 1000   // first/recipe.toml's
static int times;
typedef struct { volatile LONG done, runs; int sleep; HANDLE go, over; CRITICAL_SECTION *lock; int closes, inner; const char *name; } Job;
static double now_ms(void) { LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f); return (double)q.QuadPart * 1000.0 / (double)f.QuadPart; }
static int inner_done;

static void look(const char *call, const char *what, const Job *j, double t0) {
  LONG done = j->done; double ms = now_ms() - t0; char took[60] = "";
  if (times) snprintf(took, sizeof took, ", the call took %.0f ms", ms);
  else if (!done && ms >= LIMIT - 1) snprintf(took, sizeof took, ", the call took its limit");   // (a millisecond less: the two clocks' rounding)
  printf("%s, %s: %s%s\n", call, what, done ? "done" : "not done", took); fflush(stdout);
}
VOID CALLBACK on_work(PTP_CALLBACK_INSTANCE, PVOID, PTP_WORK);

static void work(Job *j, PTP_WORK w) {
  if (j->sleep) Sleep((DWORD)j->sleep);
  if (j->go) WaitForSingleObject(j->go, INFINITE);
  if (j->lock) { EnterCriticalSection(j->lock); LeaveCriticalSection(j->lock); }
  if (j->inner) {
    Job in; memset(&in, 0, sizeof in); in.sleep = 100; in.over = CreateEventA(0, FALSE, FALSE, 0);
    PTP_WORK iw = CreateThreadpoolWork(on_work, &in, 0); SubmitThreadpoolWork(iw); inner_done = in.done;
    WaitForSingleObject(in.over, INFINITE); WaitForThreadpoolWorkCallbacks(iw, FALSE); CloseThreadpoolWork(iw); CloseHandle(in.over);
  }
  if (j->closes && w) CloseThreadpoolWork(w);
  InterlockedIncrement(&j->runs); HANDLE over = j->over; InterlockedExchange(&j->done, 1);
  if (over) SetEvent(over);
}
VOID CALLBACK on_work(PTP_CALLBACK_INSTANCE i, PVOID ctx, PTP_WORK w) { (void)i; work(ctx, w); }
static VOID CALLBACK on_simple(PTP_CALLBACK_INSTANCE i, PVOID ctx) { (void)i; work(ctx, 0); }
static DWORD WINAPI on_item(LPVOID ctx) { work(ctx, 0); return 0; }

static const char *const names[3] = {"SubmitThreadpoolWork", "TrySubmitThreadpoolCallback", "QueueUserWorkItem"};
static void submit(int call, Job *j) {
  if (call == 0) { PTP_WORK w = CreateThreadpoolWork(on_work, j, 0); if (!w) { puts("CreateThreadpoolWork failed"); ExitProcess(1); } SubmitThreadpoolWork(w); }
  else if (call == 1) { if (!TrySubmitThreadpoolCallback(on_simple, j, 0)) { puts("TrySubmitThreadpoolCallback failed"); ExitProcess(1); } }
  else if (!QueueUserWorkItem(on_item, j, WT_EXECUTEDEFAULT)) { puts("QueueUserWorkItem failed"); ExitProcess(1); }
}
static void give(int call, Job *j, const char *what) {
  j->over = CreateEventA(0, FALSE, FALSE, 0);
  if (j->lock) EnterCriticalSection(j->lock);
  double t0 = now_ms(); submit(call, j); look(names[call], what, j, t0);
  if (j->lock) LeaveCriticalSection(j->lock);
  if (j->go) SetEvent(j->go);
  WaitForSingleObject(j->over, INFINITE);
  if (j->inner) printf("  the work it gave: %s when its call returned\n", inner_done ? "done" : "not done");
  if (j->runs != 1) printf("  its callback ran %ld times, not once\n", (long)j->runs);
}

enum { THREADS = 4, EACH = 25 };
static volatile LONG not_done, ran;
static VOID CALLBACK on_count(PTP_CALLBACK_INSTANCE i, PVOID ctx, PTP_WORK w) { (void)i; (void)w; InterlockedIncrement(&ran); InterlockedExchange((volatile LONG *)ctx, 1); }
static DWORD WINAPI giver(LPVOID arg) {
  (void)arg;
  for (int i = 0; i < EACH; i++) {
    volatile LONG done = 0; PTP_WORK w = CreateThreadpoolWork(on_count, (PVOID)&done, 0);
    SubmitThreadpoolWork(w); if (!done) InterlockedIncrement(&not_done);
    WaitForThreadpoolWorkCallbacks(w, FALSE); CloseThreadpoolWork(w);
  }
  return 0;
}

int main(int argc, char **argv) {
  int many = 0;
  for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "times")) times = 1; if (!strcmp(argv[i], "many")) many = 1; }
  static CRITICAL_SECTION lock; InitializeCriticalSection(&lock);
  static Job jobs[16]; int n = 0;   // (static: a callback may still be on its way out when its case is over)
  // a first thread, not looked at: a busy host may take long to start it
  { HANDLE over = CreateEventA(0, FALSE, FALSE, 0); jobs[n].over = over; submit(2, &jobs[n++]); WaitForSingleObject(over, INFINITE); }
  for (int call = 0; call < 3; call++) {
    Job *j = &jobs[n++]; j->sleep = 100; give(call, j, "a callback of 100 ms");
    j = &jobs[n++]; j->go = CreateEventA(0, TRUE, FALSE, 0); give(call, j, "a callback that waits for what comes after");
  }
  Job *j = &jobs[n++]; j->lock = &lock; give(0, j, "a callback that needs its submitter's lock");
  j = &jobs[n++]; j->sleep = 100; j->closes = 1; give(0, j, "a callback that closes its work");
  j = &jobs[n++]; j->sleep = 100; j->inner = 1; give(0, j, "a callback that gives work");
  if (many) {
    HANDLE t[THREADS];
    for (int i = 0; i < THREADS; i++) t[i] = CreateThread(0, 0, giver, 0, 0, 0);
    WaitForMultipleObjects(THREADS, t, TRUE, INFINITE);
    printf("%d threads that give %d pieces of work each: %ld ran, %ld not done when their call returned\n", THREADS, EACH, (long)ran, (long)not_done);
  }
  return 0;
}
