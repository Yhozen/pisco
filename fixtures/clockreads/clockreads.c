// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/clockreads: a 64-bit Windows program that reads the clock as an engine does, millions of times a second
// (QueryPerformanceCounter, and rdtsc in a wait loop), on one thread and on four (tests/clockreads/run.sh). What it
// prints: how long a read takes, whether the reads only go forward (on one thread, and across threads: a value another
// thread read before is never after this thread's next read), and whether the clock keeps the time (a sleep of 50 ms,
// and a second against the date).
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

int main(void) {
  LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = (uint64_t)f.QuadPart;
  uint64_t last;
  // as an engine starts: reads, then a pause
  run(2000000, &last); Sleep(20);

  const uint64_t n = 5000000;
  uint64_t t0 = qpc(), back = run(n, &last), t1 = qpc();
  printf("QueryPerformanceCounter: %llu reads in %.1f ms, %.1f ns a read\n", (unsigned long long)n, ms(t1 - t0), 1e6 * ms(t1 - t0) / (double)n);
  printf("QueryPerformanceCounter: went back %llu times\n", (unsigned long long)back);

  // rdtsc, as a spin wait reads it: until 2 ms of QueryPerformanceCounter have passed
  uint64_t r0 = __rdtsc(), rprev = r0, rback = 0, reads = 0, until = qpc() + freq / 500, q0 = qpc();
  while (qpc() < until) for (int k = 0; k < 64; k++) { uint64_t r = __rdtsc(); if (r < rprev) rback++; rprev = r; reads++; }
  uint64_t q1 = qpc();
  printf("rdtsc: %.1f ns a read, went back %llu times\n", 1e6 * ms(q1 - q0) / (double)(reads + reads / 64), (unsigned long long)rback);

  HANDLE h[THREADS];
  for (int i = 0; i < THREADS; i++) h[i] = CreateThread(0, 0, reader, (void *)(intptr_t)i, 0, 0);
  WaitForMultipleObjects(THREADS, h, TRUE, INFINITE);
  printf("across %d threads: a read before another thread's next read was after it %ld times\n", THREADS, (long)across_back);

  uint64_t s0 = qpc(); Sleep(50); uint64_t s1 = qpc();
  printf("Sleep(50): %.1f ms by QueryPerformanceCounter\n", ms(s1 - s0));

  FILETIME a, b; GetSystemTimePreciseAsFileTime(&a); uint64_t d0 = qpc();
  for (int i = 0; i < 100; i++) { run(20000, &last); Sleep(10); }
  GetSystemTimePreciseAsFileTime(&b); uint64_t d1 = qpc();
  double date_ms = (double)(((uint64_t)b.dwHighDateTime << 32 | b.dwLowDateTime) - ((uint64_t)a.dwHighDateTime << 32 | a.dwLowDateTime)) / 1e4;
  printf("against the date: %.1f ms by QueryPerformanceCounter, %.1f ms by the date\n", ms(d1 - d0), date_ms);
  return 0;
}
