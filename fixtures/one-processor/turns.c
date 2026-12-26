// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/one-processor/turns.c: a 32-bit program of our own whose threads are only safe on one processor. Its lock is
// the one in Thief Gold's heap: read who has it, and if nobody does, write oneself in; the count of times it is held is a plain
// one too. On two processors both threads get in now and then. Built with recipe.toml ([quirks] one_processor = true)
// it must print expected.txt every time. tests/one-processor.sh runs it. No C runtime of its own (build.sh).
#include <windows.h>
#include <setjmp.h>
int printf(const char *, ...);
#define THREADS 4
#define ROUNDS 20000
static volatile DWORD owner; static volatile int held, inside, both, counted; static volatile LONG started, done;
static void enter(void) {
  DWORD me = GetCurrentThreadId();
  if (owner != me) { while (owner) Sleep(1); owner = me; }
  held++;
}
static void leave(void) { if (!--held) owner = 0; }
static DWORD WINAPI count(LPVOID p) {
  InterlockedIncrement(&started); while (started < THREADS) Sleep(1);   // (all at once)
  for (int i = 0; i < ROUNDS; i++) {
    enter(); if (inside++) both++;
    int n = counted; if (!(i & 255)) GetTickCount();   // (a call inside the lock: the others run, and wait)
    counted = n + 1; inside--; leave();
  }
  InterlockedIncrement(&done); return (DWORD)(ULONG_PTR)p;
}
// two threads that hand each other a number by events: each waits while the other has its turn
static HANDLE ping, pong; static volatile int ball;
static DWORD WINAPI answer(LPVOID p) { (void)p; for (int i = 0; i < 1000; i++) { WaitForSingleObject(ping, INFINITE); ball++; SetEvent(pong); } return 0; }
// the app's code called by the system, which calls the system: a window's procedure, and a thread that ends in ExitThread
static LRESULT CALLBACK window(HWND w, UINT m, WPARAM a, LPARAM b) { if (m == WM_USER) { Sleep(0); return a + b; } return DefWindowProcA(w, m, a, b); }
static DWORD WINAPI leaves(LPVOID p) { (void)p; ExitThread(7); }
// C's longjmp does not come back to its call: what runs after it has the turn all the same
static DWORD WINAPI jumps(LPVOID p) {
  jmp_buf b; (void)p; InterlockedIncrement(&started); while (started < 2) Sleep(0);   // (both at once)
  for (volatile int i = 0; i < 5000; i++) {
    if (!setjmp(b)) longjmp(b, 1);
    if (inside++) both++;
    int n = counted; for (volatile int k = 0; k < 2000; k++) ;
    counted = n + 1; inside--;
  }
  return 0;
}
// a thread that computes for long with no wait, but with calls: the others get their turn
static volatile int stop; static volatile DWORD sum;
static DWORD WINAPI busy(LPVOID p) { (void)p; while (!stop) { for (int i = 0; i < 1000; i++) sum += i; GetTickCount(); } return 0; }
void start(void) {
  HANDLE t[THREADS]; DWORD id, code;
  for (int i = 0; i < THREADS; i++) t[i] = CreateThread(0, 0, count, (LPVOID)(ULONG_PTR)i, 0, &id);
  WaitForMultipleObjects(THREADS, t, TRUE, INFINITE);
  printf("%d threads counted to %d of %d, two in the lock at once %d times, its owner at the end %lu, held %d times\n", (int)done, counted, THREADS * ROUNDS, both, owner, held);
  ping = CreateEventA(0, 0, 0, 0); pong = CreateEventA(0, 0, 0, 0); t[0] = CreateThread(0, 0, answer, 0, 0, &id);
  int right = 0; for (int i = 0; i < 1000; i++) { SetEvent(ping); WaitForSingleObject(pong, INFINITE); right += ball == i + 1; }
  WaitForSingleObject(t[0], INFINITE); printf("events: %d of 1000 answers in order\n", right);
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "turns"; RegisterClassA(&wc);
  HWND w = CreateWindowExA(0, "turns", "turns", 0, 0, 0, 10, 10, 0, 0, wc.hInstance, 0); printf("a window's procedure that sleeps: %ld\n", (long)SendMessageA(w, WM_USER, 40, 2)); DestroyWindow(w);
  t[0] = CreateThread(0, 0, leaves, 0, 0, &id); WaitForSingleObject(t[0], INFINITE); GetExitCodeThread(t[0], &code); printf("a thread that ends itself: code %lu\n", code);
  counted = both = started = 0; for (int i = 0; i < 2; i++) t[i] = CreateThread(0, 0, jumps, 0, 0, &id);
  WaitForMultipleObjects(2, t, TRUE, INFINITE); printf("after longjmp: counted to %d of 10000, two inside at once %d times\n", counted, both);
  t[0] = CreateThread(0, 0, busy, 0, 0, &id); while (!sum) Sleep(1);
  stop = 1; WaitForSingleObject(t[0], INFINITE); printf("a thread that computes ran, and left this one its turn\n");
  ExitProcess(0);
}
