// Who owns new memory (docs/memory.md, "Who may grow the memory"). First eight threads take blocks of the C heap; then
// four take blocks while four take regions of 1 MiB with VirtualAlloc. So several threads add memory at the same time,
// thousands of times. No piece may lie on another, and every byte written must still be there.
// Last, one thread takes thousands of small regions, as an allocator that takes its memory in blocks of 64 KiB does,
// lets every second one go and takes others: each must be zero, and a 64-bit app's must lie side by side and in the
// places let go (docs/memory.md). Exits 1 if not.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
enum { THREADS = 8, FIRST = 500, BLOCKS = 1200, REGIONS = 400, MOST = FIRST + BLOCKS };
typedef struct { unsigned char *p; unsigned n; unsigned char tag, region; } Piece;
static Piece piece[THREADS][MOST];
static volatile LONG ready, refused;
// a byte every 1 KiB of a piece's first and last 64 KiB, and its last (a region's other pages stay untouched)
static int each(Piece *x, int write) {
  int wrong = 0;
  for (unsigned i = 0; i < x->n; i += i == 64512 && x->n > 131072 ? x->n - 131072 + 1024 : 1024) if (write) x->p[i] = x->tag; else wrong += x->p[i] != x->tag;
  if (write) x->p[x->n - 1] = x->tag; else wrong += x->p[x->n - 1] != x->tag;
  return wrong;
}
static DWORD WINAPI take(void *arg) {   // arg: the thread's number, and 8 for the second round
  unsigned id = (unsigned)(size_t)arg % THREADS, second = (size_t)arg >= THREADS, region = second && id % 2, seed = id * 7919 + second + 1;
  InterlockedIncrement(&ready); while (ready % THREADS) {}   // (all at once)
  for (int i = 0; i < (region ? REGIONS : second ? BLOCKS : FIRST); i++) {
    Piece *x = &piece[id][second ? FIRST + i : i]; seed = seed * 1103515245 + 12345;
    x->region = (unsigned char)region; x->tag = (unsigned char)(1 + (seed >> 16) % 255);
    x->n = region ? 1u << 20 : 66000 + (seed >> 8) % 30000;
    x->p = region ? VirtualAlloc(0, x->n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) : malloc(x->n);
    if (!x->p) { InterlockedIncrement(&refused); x->n = 0; return 0; }
    each(x, 1);
  }
  return 0;
}
static int by_address(const void *a, const void *b) { const Piece *x = *(Piece *const *)a, *y = *(Piece *const *)b; return x->p < y->p ? -1 : x->p > y->p; }
enum { SMALL = 3000 };
static int small_regions(void) {
  static unsigned char *p[SMALL], *q[SMALL]; static unsigned n[SMALL], m[SMALL]; int not_zero = 0, reused = 0, k = 0, beside = 0;
  for (int i = 0; i < SMALL; i++) {
    n[i] = i % 5 == 4 ? 36864 : i % 50 == 7 ? 770048 : 65536; p[i] = VirtualAlloc(0, n[i], MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p[i]) { refused++; return 1; }
    for (unsigned j = 0; j < n[i]; j += 512) not_zero += p[i][j] != 0;
    memset(p[i], 0xA5, n[i]);
  }
  for (int i = 0; i < SMALL; i++) for (int j = i + 1; j < SMALL && j <= i + 8; j++) if (p[j] == p[i] + ((n[i] + 65535) & ~65535u)) { beside++; break; }
  for (int i = 0; i < SMALL; i += 2) VirtualFree(p[i], 0, MEM_RELEASE);
  for (int i = 0; i < SMALL; i += 2, k++) {   // (some larger than any place let go)
    m[k] = i % 200 == 0 ? 3u << 20 : 65536; q[k] = VirtualAlloc(0, m[k], MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!q[k]) { refused++; return 1; }
    for (unsigned j = 0; j < m[k]; j += 512) not_zero += q[k][j] != 0;
    memset(q[k], 0x5A, m[k]); if (m[k] == 65536) for (int j = 0; j < SMALL; j += 2) if (q[k] >= p[j] && q[k] < p[j] + n[j]) { reused++; break; }
  }
  int wrong = 0;
  for (int i = 1; i < SMALL; i += 2) for (unsigned j = 0; j < n[i]; j += 512) wrong += p[i][j] != 0xA5;
  for (int i = 0; i < k; i++) for (unsigned j = 0; j < m[i]; j += 512) wrong += q[i][j] != 0x5A;
  int dense = sizeof(void *) == 4 || (beside >= SMALL * 9 / 10 && reused >= k * 9 / 10);
  printf("small regions: %d and %d again: %d places not zero, %d bytes that are not theirs%s\n", SMALL, k, not_zero, wrong, dense ? "" : "; not side by side, or not in the places let go");
  if (!dense) printf("(%d of %d have the next one beside them; %d of %d are in the places let go)\n", beside, SMALL, reused, k);
  return not_zero || wrong || !dense;
}
int main(void) {
  static Piece *all[THREADS * MOST]; HANDLE h[THREADS]; int n = 0, on = 0, wrong = 0, turns = 0;
  for (size_t round = 0; round < 2; round++) {
    for (size_t i = 0; i < THREADS; i++) h[i] = CreateThread(0, 0, take, (void *)(round * THREADS + i), 0, 0);
    WaitForMultipleObjects(THREADS, h, TRUE, INFINITE);
  }
  for (int t = 0; t < THREADS; t++) for (int i = 0; i < MOST; i++) if (piece[t][i].n) all[n++] = &piece[t][i];
  for (int i = 0; i < n; i++) wrong += each(all[i], 0) != 0;
  qsort(all, n, sizeof *all, by_address);
  for (int i = 1; i < n; i++) { on += all[i - 1]->p + all[i - 1]->n > all[i]->p; turns += all[i - 1]->region != all[i]->region; }
  printf("%d pieces, %ld refused; %d lie on another, %d with bytes that are not theirs; by address they change %d times between blocks and regions\n", n, refused, on, wrong, turns);
  int small = small_regions();
  return small || on || wrong || refused || n != THREADS * FIRST + THREADS / 2 * (BLOCKS + REGIONS);
}
