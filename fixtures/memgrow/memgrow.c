// Who owns new memory: four threads take blocks of the C heap while four take regions of 1 MiB with VirtualAlloc, so
// that both grow the memory at the same time, thousands of times (docs/memory.md, "Who may grow the memory"). Then no
// piece may lie on another, and every byte written must still be there. Exits 1 if not. Before that, one thread hands
// each block it takes to another, which adds to it with a locked instruction at once: V8 stopped a thread that did so
// on pages another had just added.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
enum { THREADS = 8, BLOCKS = 1500, REGIONS = 400, MOST = BLOCKS };
typedef struct { unsigned char *p; unsigned n; unsigned char tag, region; } Piece;
static Piece piece[THREADS][MOST];
static volatile LONG ready, refused;
// a byte every 1 KiB of a piece's first and last 64 KiB, and its last (its other pages stay untouched)
static int each(Piece *x, int write) {
  int wrong = 0;
  for (unsigned i = 0; i < x->n; i += i == 64512 && x->n > 131072 ? x->n - 131072 + 1024 : 1024) if (write) x->p[i] = x->tag; else wrong += x->p[i] != x->tag;
  if (write) x->p[x->n - 1] = x->tag; else wrong += x->p[x->n - 1] != x->tag;
  return wrong;
}
static DWORD WINAPI take(void *arg) {
  unsigned id = (unsigned)(size_t)arg, seed = id * 7919 + 1;
  InterlockedIncrement(&ready); while (ready < THREADS) {}   // (all at once)
  for (int i = 0; i < (id % 2 ? REGIONS : BLOCKS); i++) {
    Piece *x = &piece[id][i]; seed = seed * 1103515245 + 12345;
    x->region = id % 2; x->tag = (unsigned char)(1 + (seed >> 16) % 255);
    x->n = x->region ? 1u << 20 : 66000 + (seed >> 8) % 60000;
    x->p = x->region ? VirtualAlloc(0, x->n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) : malloc(x->n);
    if (!x->p) { InterlockedIncrement(&refused); x->n = 0; return 0; }
    each(x, 1);
  }
  return 0;
}
static unsigned char *volatile handed; static volatile LONG added;
static DWORD WINAPI add(void *arg) {
  unsigned char *last = 0, *p;
  for (int i = 0; i < 2000; i++) { while ((p = handed) == last) {} last = p; InterlockedIncrement((LONG *)(p + 65000)); added = i + 1; }
  return 0;
}
static int by_address(const void *a, const void *b) { const Piece *x = *(Piece *const *)a, *y = *(Piece *const *)b; return x->p < y->p ? -1 : x->p > y->p; }
int main(void) {
  static Piece *all[THREADS * MOST]; HANDLE h[THREADS]; int n = 0, on = 0, wrong = 0, turns = 0;
  h[0] = CreateThread(0, 0, add, 0, 0, 0);
  for (int i = 0; i < 2000; i++) { unsigned char *p = malloc(66000); if (!p) return 2; *(LONG *)(p + 65000) = i; handed = p; while (added != i + 1) {} wrong += *(LONG *)(p + 65000) != i + 1; }
  WaitForSingleObject(h[0], INFINITE); printf("2000 blocks handed from thread to thread, %d wrong\n", wrong);
  for (size_t i = 0; i < THREADS; i++) h[i] = CreateThread(0, 0, take, (void *)i, 0, 0);
  WaitForMultipleObjects(THREADS, h, TRUE, INFINITE);
  for (int t = 0; t < THREADS; t++) for (int i = 0; i < MOST; i++) if (piece[t][i].n) all[n++] = &piece[t][i];
  for (int i = 0; i < n; i++) wrong += each(all[i], 0) != 0;
  qsort(all, n, sizeof *all, by_address);
  for (int i = 1; i < n; i++) { on += all[i - 1]->p + all[i - 1]->n > all[i]->p; turns += all[i - 1]->region != all[i]->region; }
  printf("%d pieces, %ld refused; %d lie on another, %d with bytes that are not theirs; by address they change %d times between blocks and regions\n", n, refused, on, wrong, turns);
  return on || wrong || refused || n != THREADS / 2 * (BLOCKS + REGIONS);
}
