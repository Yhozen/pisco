// SPDX-License-Identifier: GPL-2.0-or-later
// The process heap from many threads at once (docs/memory.md#small-blocks-of-a-64-bit-app). Eight threads make, grow, shrink
// and free blocks of 0 to 3,000 bytes, half of them handed over so that another thread frees them. Each block holds its own
// bytes and its size, and both are looked at each time: a block given to two threads, a byte lost in a move, a size
// that is another block's, or one asked for zeroed that is not, is counted. Then 200 threads that end with blocks
// kept, and with `time` as an argument how long the eight take (not part of what is compared).
#include <stdio.h>
#include <string.h>
#include <windows.h>

enum { THREADS = 8, HELD = 200, SHARED = 512, ROUNDS = 60000 };
typedef struct { DWORD size, seed; } Head;   // at the start of each block of 8 bytes and more
static void *volatile shared[SHARED];
static volatile LONG bytes_wrong, sizes_wrong, zero_wrong, refused, made, freed;
static HANDLE heap;

static DWORD next(DWORD *s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }
static DWORD some_size(DWORD *s) { DWORD r = next(s); return r % 10 < 7 ? r / 10 % 200 : r / 10 % 3000; }
static void fill(BYTE *p, DWORD n, DWORD seed) {
  for (DWORD i = sizeof(Head); i < n; i++) p[i] = (BYTE)(seed + i * 7);
  if (n >= sizeof(Head)) { ((Head *)p)->size = n; ((Head *)p)->seed = seed; }
}
static void look(const BYTE *p, DWORD upto) {   // the block's first `upto` bytes are its own
  const Head *h = (const Head *)p;
  for (DWORD i = sizeof(Head); i < h->size && i < upto; i++) if (p[i] != (BYTE)(h->seed + i * 7)) { InterlockedIncrement(&bytes_wrong); return; }
}
static BYTE *make(DWORD *s) {
  DWORD n = some_size(s); int zero = next(s) & 1;
  BYTE *p = HeapAlloc(heap, zero ? HEAP_ZERO_MEMORY : 0, n);
  if (!p) { InterlockedIncrement(&refused); return 0; }
  InterlockedIncrement(&made);
  if (zero) for (DWORD i = 0; i < n; i++) if (p[i]) { InterlockedIncrement(&zero_wrong); break; }
  if (HeapSize(heap, 0, p) != n) InterlockedIncrement(&sizes_wrong);
  fill(p, n, next(s));
  return p;
}
static void drop(BYTE *p) {
  SIZE_T n = HeapSize(heap, 0, p);
  if (n >= sizeof(Head)) { if (((Head *)p)->size != n) InterlockedIncrement(&sizes_wrong); else look(p, (DWORD)n); }
  HeapFree(heap, 0, p); InterlockedIncrement(&freed);
}
static BYTE *resize(BYTE *p, DWORD *s) {
  DWORD had = (DWORD)HeapSize(heap, 0, p), n = some_size(s); int zero = next(s) & 1;
  BYTE *q = HeapReAlloc(heap, zero ? HEAP_ZERO_MEMORY : 0, p, n);
  if (!q) { InterlockedIncrement(&refused); return p; }
  if (HeapSize(heap, 0, q) != n) InterlockedIncrement(&sizes_wrong);
  if (had >= sizeof(Head) && n >= sizeof(Head)) look(q, had < n ? had : n);
  if (zero) for (DWORD i = had; i < n; i++) if (q[i]) { InterlockedIncrement(&zero_wrong); break; }
  fill(q, n, next(s));
  return q;
}
static DWORD WINAPI work(void *arg) {
  DWORD s = (DWORD)(ULONG_PTR)arg * 7919 + 1; static __thread BYTE *held[HELD];
  for (int i = 0; i < ROUNDS; i++) {
    DWORD k = next(&s) % HELD, what = next(&s) % 8;
    if (!held[k]) held[k] = make(&s);
    else if (what < 2) held[k] = resize(held[k], &s);
    else if (what < 5) { BYTE *other = InterlockedExchangePointer((void *volatile *)&shared[next(&s) % SHARED], held[k]); held[k] = 0; if (other) drop(other); }
    else { drop(held[k]); held[k] = 0; }
  }
  for (int k = 0; k < HELD; k++) if (held[k]) drop(held[k]);
  return 0;
}
static DWORD WINAPI brief(void *arg) {
  DWORD s = (DWORD)(ULONG_PTR)arg + 99; BYTE *p[40];
  for (int i = 0; i < 40; i++) p[i] = make(&s);
  for (int i = 0; i < 40; i++) if (p[i]) drop(p[i]);
  return 0;
}
int main(int argc, char **argv) {
  heap = GetProcessHeap(); HANDLE t[THREADS]; DWORD from = GetTickCount();
  for (ULONG_PTR i = 0; i < THREADS; i++) t[i] = CreateThread(0, 0, work, (void *)i, 0, 0);
  WaitForMultipleObjects(THREADS, t, TRUE, INFINITE);
  for (int i = 0; i < THREADS; i++) CloseHandle(t[i]);
  if (argc > 1 && !strcmp(argv[1], "time")) printf("%lu ms\n", GetTickCount() - from);
  for (int i = 0; i < SHARED; i++) if (shared[i]) drop(shared[i]);
  printf("eight threads: bytes wrong %ld, sizes wrong %ld, not zero %ld, refused %ld, not freed %ld\n", bytes_wrong, sizes_wrong, zero_wrong, refused, made - freed);
  for (ULONG_PTR i = 0; i < 200; i += THREADS) {
    for (ULONG_PTR k = 0; k < THREADS; k++) t[k] = CreateThread(0, 0, brief, (void *)(i + k), 0, 0);
    WaitForMultipleObjects(THREADS, t, TRUE, INFINITE);
    for (int k = 0; k < THREADS; k++) CloseHandle(t[k]);
  }
  printf("200 threads that end: bytes wrong %ld, sizes wrong %ld, not zero %ld, refused %ld, not freed %ld\n", bytes_wrong, sizes_wrong, zero_wrong, refused, made - freed);
  // what is said of one block
  BYTE *p = HeapAlloc(heap, 0, 0); printf("a block of 0 bytes: %s, its size %lu\n", p ? "there" : "none", (DWORD)HeapSize(heap, 0, p)); HeapFree(heap, 0, p);
  p = HeapAlloc(heap, 0, 100); memset(p, 5, 100);
  BYTE *q = HeapReAlloc(heap, HEAP_ZERO_MEMORY, p, 5000); int kept = 1, zero = 1;
  for (int i = 0; i < 5000; i++) if (i < 100) kept &= q[i] == 5; else zero &= q[i] == 0;
  printf("100 bytes grown to 5000: kept %d, the rest zero %d, size %lu\n", kept, zero, (DWORD)HeapSize(heap, 0, q));
  q = HeapReAlloc(heap, HEAP_REALLOC_IN_PLACE_ONLY, q, 50);
  printf("shrunk in its place: %s, size %lu\n", q ? "yes" : "no", q ? (DWORD)HeapSize(heap, 0, q) : 0);
  printf("grown in its place to 1 MiB: %s\n", HeapReAlloc(heap, HEAP_REALLOC_IN_PLACE_ONLY, q, 1 << 20) ? "yes" : "no");
  HeapFree(heap, 0, q);
  return 0;
}
