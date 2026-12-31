// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/clockreads: a 64-bit Windows program that reads the clock as an engine does, millions of times a second
// (QueryPerformanceCounter, and rdtsc in a wait loop), on one thread and on four (tests/clockreads/run.sh). What it
// prints: how long a read takes, whether the reads only go forward (on one thread, and across threads: a value another
// thread read before is never after this thread's next read), how long a wait of a few cycles lasts (Unreal's: rdtsc
// until 53 cycles have passed, 40 times over, alone and with six threads spinning beside it), and whether the clock
// keeps the time (a sleep of 50 ms, and a second against the date).
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdint.h>

static uint64_t qpc(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (uint64_t)t.QuadPart; }
static uint64_t freq;
static double ms(uint64_t ticks) { return 1000.0 * (double)ticks / (double)freq; }

// one thread's reads: how many went back
static uint64_t run(uint64_t n, uint64_t *last) {
  uint64_t back = 0, prev = qpc();
  for (uint64_t i = 0; i < n; i++) { uint64_t t = qpc(); if (t < prev) back++; prev = t; }
  *last = prev; return back;
}

// four threads: each publishes what it read; a value read from another thread is never after this thread's next read
#define THREADS 4
static volatile uint64_t published[THREADS];
static volatile LONG across_back;
static DWORD WINAPI reader(void *arg) {
  int me = (int)(intptr_t)arg;
  for (int i = 0; i < 1000000; i++) {
    uint64_t seen = 0;
    for (int j = 0; j < THREADS; j++) { uint64_t v = __atomic_load_n(&published[j], __ATOMIC_ACQUIRE); if (v > seen) seen = v; }
    uint64_t t = qpc();
    if (t < seen) InterlockedIncrement(&across_back);
    __atomic_store_n(&published[me], t, __ATOMIC_RELEASE);
  }
  return 0;
}

// a wait of a few cycles, as Unreal Engine makes it before a thread sleeps: rdtsc until 53 cycles have passed
static void short_wait(void) { uint64_t start = __rdtsc(); do _mm_pause(); while (__rdtsc() - start < 53); }
static double short_waits_median(void) {   // the same, the median of the 50
  double v[50];
  for (int r = 0; r < 50; r++) { uint64_t q0 = qpc(); for (int i = 0; i < 40; i++) short_wait(); v[r] = 1000.0 * ms(qpc() - q0) / 40; }
  for (int i = 1; i < 50; i++) for (int j = i; j > 0 && v[j] < v[j - 1]; j--) { double t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
  return v[25];
}
static volatile LONG spin_stop;
static DWORD WINAPI spinner(void *arg) { (void)arg; uint64_t x = 0; while (!spin_stop) x += __rdtsc() & 1; return (DWORD)x; }

// two reads around some 3 ms of work, 100 times, after the bursts above: how many saw no time pass (a clock written by a
// ticker that is woken every 15.6 ms, as Windows wakes one: most of them)
static volatile uint32_t sink;
static void work(int n) { uint32_t x = sink; for (int i = 0; i < n; i++) x = x * 1664525u + 1013904223u; sink = x; }

int main(void) {
  LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = (uint64_t)f.QuadPart;
  uint64_t last;
  // as an engine starts: reads, then a pause
  run(2000000, &last); Sleep(20);

  const uint64_t n = 5000000;
  uint64_t t0 = qpc(), back = run(n, &last), t1 = qpc();
  printf("QueryPerformanceCounter: %llu reads in %.1f ms, %.1f ns a read\n", (unsigned long long)n, ms(t1 - t0), 1e6 * ms(t1 - t0) / (double)n);
  printf("QueryPerformanceCounter: went back %llu times\n", (unsigned long long)back);

  // rdtsc, as a spin wait reads it: until 20 ms of QueryPerformanceCounter have passed
  uint64_t r0 = __rdtsc(), rprev = r0, rback = 0, reads = 0, until = qpc() + freq / 50, q0 = qpc();
  while (qpc() < until) for (int k = 0; k < 64; k++) { uint64_t r = __rdtsc(); if (r < rprev) rback++; rprev = r; reads++; }
  uint64_t q1 = qpc();
  printf("rdtsc: %.1f ns a read, went back %llu times\n", 1e6 * ms(q1 - q0) / (double)(reads + reads / 64), (unsigned long long)rback);

  printf("a wait of 53 cycles: %.1f us (the median of 50 rounds of 40)\n", short_waits_median());
  HANDLE spin[6];
  for (int i = 0; i < 6; i++) spin[i] = CreateThread(0, 0, spinner, 0, 0, 0);
  Sleep(20);
  printf("a wait of 53 cycles, six threads spinning beside it: %.1f us (the median of 50 rounds of 40)\n", short_waits_median());
  spin_stop = 1; WaitForMultipleObjects(6, spin, TRUE, INFINITE);

  HANDLE h[THREADS];
  for (int i = 0; i < THREADS; i++) h[i] = CreateThread(0, 0, reader, (void *)(intptr_t)i, 0, 0);
  WaitForMultipleObjects(THREADS, h, TRUE, INFINITE);
  printf("across %d threads: a read before another thread's next read was after it %ld times\n", THREADS, (long)across_back);

  int n3 = 1000000, none = 0;
  for (int k = 0; k < 8; k++) { uint64_t a = qpc(); work(n3); uint64_t b = qpc(); if (b > a) n3 = (int)(n3 * 3.0 / ms(b - a)); if (n3 < 100000 || n3 > 50000000) n3 = 5000000; }
  Sleep(20);
  for (int k = 0; k < 100; k++) { uint64_t a = qpc(); work(n3); if (qpc() == a) none++; }
  printf("work between two reads: no time passed %d times of 100\n", none);

  uint64_t s0 = qpc(); Sleep(50); uint64_t s1 = qpc();
  printf("Sleep(50): %.1f ms by QueryPerformanceCounter\n", ms(s1 - s0));

  FILETIME a, b; GetSystemTimePreciseAsFileTime(&a); uint64_t d0 = qpc();
  for (int i = 0; i < 100; i++) { run(20000, &last); Sleep(10); }
  GetSystemTimePreciseAsFileTime(&b); uint64_t d1 = qpc();
  double date_ms = (double)(((uint64_t)b.dwHighDateTime << 32 | b.dwLowDateTime) - ((uint64_t)a.dwHighDateTime << 32 | a.dwLowDateTime)) / 1e4;
  printf("against the date: %.1f ms by QueryPerformanceCounter, %.1f ms by the date\n", ms(d1 - d0), date_ms);
  return 0;
}
