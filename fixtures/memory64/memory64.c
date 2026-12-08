// SPDX-License-Identifier: GPL-2.0-or-later
// memory64.exe [--stride=<bytes>|--dense] [--reserve=<GiB>] [--where] [--lowmem] [<GiB>...]: guest memory past 4 GiB, checked
// (docs/memory.md). --reserve: a reservation committed in pieces (reserve() below). --where: where the heap, malloc,
// VirtualAlloc and the stacks put things (where() below). For each size (default 3.9 4 4.1 5 8 unless --reserve or
// --where is given; tenths of a GiB), one VirtualAlloc'd region:
//   pattern  a word every <stride> bytes (default 1 MiB; --dense: every 8), each a function of its offset, read back
//   lines    around every 4 GiB offset in the region: bytes, unaligned 8-byte and 16-byte (SSE) stores across it
//   sse      aligned and unaligned SSE loads and stores, arithmetic and shuffles at the region's top
//   atomics  4 threads at the top: lock xadd, lock cmpxchg, lock or, xchg and cmpxchg16b, 100000 times each
//   threads  4 threads, each writing and checking its own quarter
//   chase    a linked list of nodes spread over the region in a random order, followed
// Every line but the one starting "addr:" is the same wherever Windows put the region, so it can be compared with
// Wine's (tools/oracle-wine). "addr:" says where it was, the highest address touched, and the absolute 4 GiB lines
// inside the region (each checked as the offset ones are). Exit code: the number of checks that failed.
#include <windows.h>
#include <emmintrin.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long u64;
typedef unsigned char u8;

static u64 stride = 1 << 20;
static int failures;
static u8 *base;
static u64 size;

static u64 fnv(u64 h, u64 v) { for (int i = 0; i < 8; i++) { h ^= (v >> (8 * i)) & 0xff; h *= 0x100000001b3ull; } return h; }
static const u64 FNV0 = 0xcbf29ce484222325ull;
static u64 word(u64 off, u64 seed) { return (off * 0x9E3779B97F4A7C15ull) ^ (off >> 29) ^ seed; }
static void fail(const char *what, u64 off) { printf("  FAIL %s at offset 0x%llx\n", what, off); failures++; }

// ---- pattern ----
static void pattern(void) {
  u64 h = FNV0, n = 0;
  for (u64 off = 0; off + 8 <= size; off += stride) *(volatile u64 *)(base + off) = word(off, 1);
  *(volatile u64 *)(base + size - 8) = word(size - 8, 1);
  for (u64 off = 0; off + 8 <= size; off += stride, n++) {
    u64 v = *(volatile u64 *)(base + off);
    if (v != word(off, 1)) { fail("pattern", off); break; }
    h = fnv(h, v);
  }
  u64 last = *(volatile u64 *)(base + size - 8);
  if (last != word(size - 8, 1)) fail("pattern's last word", size - 8);
  h = fnv(h, last); n++;
  printf("  pattern: %llu words, checksum %016llx\n", n, h);
}

// ---- around a 4 GiB line: the same stores into the region and into a copy here, then compared ----
static void line_stores(u8 *at, u64 k) {   // at: the line; 64 bytes either side
  for (int i = -64; i < 64; i++) at[i] = (u8)(i * 31 + k);
  u64 a = 0x0123456789abcdefull ^ k, b = 0xfedcba9876543210ull + k;
  memcpy(at - 4, &a, 8);   // an 8-byte store across the line
  memcpy(at - 1, &b, 8);
  _mm_storeu_si128((__m128i *)(at - 8), _mm_set_epi64x((long long)b, (long long)a));   // 16 bytes across it
  _mm_storeu_si128((__m128i *)(at - 13), _mm_add_epi32(_mm_loadu_si128((__m128i *)(at - 3)), _mm_set1_epi32(7)));
  u64 c; memcpy(&c, at - 6, 8); c = c * 3 + 1; memcpy(at - 2, &c, 8);
}
static int line_check(u8 *at, u64 k, u64 *h) {
  u8 ref[256]; memset(ref, 0, sizeof ref);
  line_stores(ref + 128, k);
  for (int i = -64; i < 64; i++) {
    if (at[i] != ref[128 + i]) return 0;
    *h = fnv(*h, at[i]);
  }
  // read back across the line with wide loads too
  u64 x, y; memcpy(&x, at - 4, 8); memcpy(&y, ref + 124, 8); if (x != y) return 0;
  __m128i v = _mm_loadu_si128((__m128i *)(at - 9)), w = _mm_loadu_si128((__m128i *)(ref + 119));
  if (_mm_movemask_epi8(_mm_cmpeq_epi8(v, w)) != 0xffff) return 0;
  return 1;
}
static void lines(void) {
  u64 h = FNV0, n = 0;
  for (u64 k = 1; (k << 32) + 64 <= size; k++) {
    u8 *at = base + (k << 32);
    line_stores(at, k);
    if (!line_check(at, k, &h)) fail("the stores around a 4 GiB offset", k << 32);
    n++;
  }
  printf("  lines: %llu 4 GiB offsets inside, checksum %016llx\n", n, h);
}
static u64 absolute_lines(u64 *count) {   // the same around each absolute multiple of 4 GiB inside the region
  u64 lo = (u64)base, hi = lo + size, ok = 1;
  *count = 0;
  for (u64 a = (lo + 64 + 0xffffffffull) & ~0xffffffffull; a + 64 <= hi; a += 1ull << 32) {
    u64 h = 0;
    line_stores((u8 *)a, a >> 32);
    if (!line_check((u8 *)a, a >> 32, &h)) { fail("the stores around a 4 GiB address", a - lo); ok = 0; }
    (*count)++;
  }
  return ok;
}

// ---- SSE at the top ----
static void sse(void) {
  u8 *t = base + size - 4096;
  __m128i a = _mm_set_epi32(0x11111111, 0x22222222, 0x33333333, 0x44444444);
  _mm_store_si128((__m128i *)t, a);                              // movdqa
  _mm_storeu_si128((__m128i *)(t + 17), _mm_shuffle_epi32(a, 0x1b));   // movdqu
  __m128 f = _mm_set_ps(1.5f, -2.25f, 1e10f, 3.0f);
  _mm_storeu_ps((float *)(t + 37), _mm_mul_ps(f, f));                // movups
  _mm_store_pd((double *)(t + 64), _mm_set_pd(3.141592653589793, -0.5)); // movapd
  _mm_storel_epi64((__m128i *)(t + 83), _mm_set1_epi64x(0x0102030405060708ll));   // movq
  __m128i b = _mm_load_si128((__m128i *)t), c = _mm_loadu_si128((__m128i *)(t + 17));
  __m128 g = _mm_loadu_ps((float *)(t + 37));
  __m128d d = _mm_load_pd((double *)(t + 64));
  __m128i e = _mm_loadl_epi64((__m128i *)(t + 83));
  __m128i s = _mm_add_epi64(_mm_xor_si128(b, c), _mm_unpacklo_epi8(e, b));
  s = _mm_add_epi32(s, _mm_castps_si128(g));
  s = _mm_xor_si128(s, _mm_castpd_si128(_mm_mul_pd(d, d)));
  _mm_storeu_si128((__m128i *)(t + 100), s);
  u64 h = FNV0;
  for (int i = 0; i < 128; i++) h = fnv(h, t[i]);
  printf("  sse: checksum %016llx\n", h);
}

// ---- atomics at the top, from 4 threads ----
#define ROUNDS 100000
typedef struct { volatile LONG64 add, cas, bits, swap; volatile LONG64 wide[2] __attribute__((aligned(16))); } Shared;
static Shared *shared;
static DWORD WINAPI atomics_thread(LPVOID p) {
  int me = (int)(INT_PTR)p;
  for (int i = 0; i < ROUNDS; i++) {
    InterlockedExchangeAdd64(&shared->add, 1);   // lock xadd
    LONG64 o; do o = shared->cas; while (InterlockedCompareExchange64(&shared->cas, o + 2, o) != o);   // lock cmpxchg
    InterlockedOr64(&shared->bits, 1ll << (me * 8 + (i & 7)));   // lock or
    InterlockedExchange64(&shared->swap, me);   // xchg
    volatile unsigned __int128 *w = (volatile unsigned __int128 *)shared->wide; unsigned __int128 o16, n16;
    do { o16 = ((unsigned __int128)(u64)shared->wide[1] << 64) | (u64)shared->wide[0]; n16 = ((unsigned __int128)((u64)(o16 >> 64) + 3) << 64) | (u64)((u64)o16 + 1); }
    while (!__sync_bool_compare_and_swap(w, o16, n16));   // lock cmpxchg16b
  }
  return 0;
}
static void atomics(void) {
  shared = (Shared *)(base + size - 8192);
  HANDLE t[4];
  for (int i = 0; i < 4; i++) t[i] = CreateThread(0, 0, atomics_thread, (LPVOID)(INT_PTR)i, 0, 0);
  WaitForMultipleObjects(4, t, TRUE, INFINITE);
  for (int i = 0; i < 4; i++) CloseHandle(t[i]);
  printf("  atomics: add %lld cas %lld bits %016llx swap %s cmpxchg16b %lld:%lld\n", shared->add, shared->cas,
         (u64)shared->bits, shared->swap >= 0 && shared->swap < 4 ? "ok" : "bad", shared->wide[0], shared->wide[1]);
  if (shared->add != 4 * ROUNDS || shared->cas != 8 * ROUNDS || shared->wide[0] != 4 * ROUNDS || shared->wide[1] != 12 * ROUNDS)
    fail("the atomics' counts", size - 8192);
}

// ---- 4 threads, a quarter each ----
static u64 slice_sum[4];
static DWORD WINAPI slice_thread(LPVOID p) {
  int me = (int)(INT_PTR)p;
  u64 lo = (size / 4 * me) & ~0xffffull, hi = me == 3 ? size : (size / 4 * (me + 1)) & ~0xffffull, h = FNV0;
  for (u64 off = lo; off + 264 <= hi; off += stride) *(volatile u64 *)(base + off + 256) = word(off, 2 + me);
  for (u64 off = lo; off + 264 <= hi; off += stride) {
    u64 v = *(volatile u64 *)(base + off + 256);
    if (v != word(off, 2 + me)) { slice_sum[me] = 0; return 1; }
    h = fnv(h, v);
  }
  slice_sum[me] = h;
  return 0;
}
static void threads(void) {
  HANDLE t[4]; u64 h = FNV0;
  for (int i = 0; i < 4; i++) t[i] = CreateThread(0, 0, slice_thread, (LPVOID)(INT_PTR)i, 0, 0);
  WaitForMultipleObjects(4, t, TRUE, INFINITE);
  for (int i = 0; i < 4; i++) {
    DWORD code = 1; GetExitCodeThread(t[i], &code); CloseHandle(t[i]);
    if (code) fail("a thread's quarter", size / 4 * i);
    h = fnv(h, slice_sum[i]);
  }
  printf("  threads: 4 quarters, checksum %016llx\n", h);
}

// ---- a linked list over the whole region, in a random order ----
typedef struct Node { struct Node *next; u64 index; } Node;
static void chase(void) {
  const u64 n = 16384, gap = (size / n) & ~63ull;
  u64 *perm = malloc(n * sizeof *perm), x = 42;
  for (u64 i = 0; i < n; i++) perm[i] = i;
  for (u64 i = n - 1; i > 0; i--) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; u64 j = x % (i + 1), t = perm[i]; perm[i] = perm[j]; perm[j] = t; }
  Node *head = 0;
  for (u64 i = n; i-- > 0;) { Node *node = (Node *)(base + perm[i] * gap + 1024); node->next = head; node->index = perm[i]; head = node; }
  u64 h = FNV0, hops = 0;
  for (Node *p = head; p; p = p->next) { h = fnv(h, p->index); if (++hops > n) break; }
  if (hops != n) fail("the list's length", 0);
  printf("  chase: %llu nodes, checksum %016llx\n", hops, h);
  free(perm);
}

static int one(int tenths) {
  size = ((u64)tenths << 30) / 10 & ~0xffffull;
  printf("memory64: %d.%d GiB (%llu bytes)\n", tenths / 10, tenths % 10, size);
  LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
  base = VirtualAlloc(0, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (!base) { printf("  VirtualAlloc failed: %lu\n", GetLastError()); failures++; return 0; }
  MEMORY_BASIC_INFORMATION mbi;
  if (!VirtualQuery(base + size - 1, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || mbi.AllocationBase != base)
    fail("VirtualQuery of the region's last byte", size - 1);
  int before = failures;
  pattern(); lines(); sse(); atomics(); threads(); chase();
  u64 count, ok = absolute_lines(&count);
  QueryPerformanceCounter(&t1);
  printf("  %s\n", failures == before ? "ok" : "FAILED");
  printf("addr: base 0x%llx, highest 0x%llx, %llu absolute 4 GiB lines inside%s, %.0f ms\n", (u64)base, (u64)base + size - 1,
         count, ok ? " (checked)" : " (FAILED)", (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart);
  fflush(stdout);
  if (!VirtualFree(base, 0, MEM_RELEASE)) fail("VirtualFree", 0);
  return 1;
}

// ---- --reserve=<GiB>: a reservation, committed in pieces (sparse), as an engine's own allocator does ----
// Reserved with MEM_RESERVE alone; 1 MiB committed at every GiB, 128 KiB across every 4 GiB offset and the last 64 KiB,
// each written and read back; VirtualQuery's state and region size at and between them; a piece decommitted (it is
// reserved again) and committed again (it is zero); the whole region decommitted (size 0), then released.
static const char *state_name(DWORD s) { return s == MEM_COMMIT ? "commit" : s == MEM_RESERVE ? "reserve" : s == MEM_FREE ? "free" : "?"; }
static u64 query(u64 off, u64 *h, const char *what) {   // the state and size from the offset, in the checksum; prints it
  MEMORY_BASIC_INFORMATION m;
  if (VirtualQuery(base + off, &m, sizeof m) != sizeof m) { fail("VirtualQuery", off); return 0; }
  u64 rel = (u64)((u8 *)m.BaseAddress - base);
  if ((u8 *)m.AllocationBase != base) fail("VirtualQuery's allocation base", off);
  *h = fnv(fnv(fnv(*h, m.State), m.RegionSize), m.Protect ^ ((u64)m.AllocationProtect << 32) ^ ((u64)rel << 8));
  printf("  query %s: +0x%llx %s 0x%llx bytes, protect 0x%lx\n", what, rel, state_name(m.State), (u64)m.RegionSize, m.Protect);
  return m.State;
}
static int reserve(int tenths) {
  size = ((u64)tenths << 30) / 10 & ~0xffffull;
  printf("memory64: reserve %d.%d GiB (%llu bytes)\n", tenths / 10, tenths % 10, size);
  base = VirtualAlloc(0, size, MEM_RESERVE, PAGE_READWRITE);
  if (!base) { printf("  VirtualAlloc(MEM_RESERVE) failed: %lu\n", GetLastError()); failures++; return 0; }
  int before = failures; u64 h = FNV0, pieces = 0, sum = FNV0;
  if (query(0, &h, "reserved") != MEM_RESERVE) fail("a reservation's state", 0);
  u64 offs[64]; u64 lens[64]; int n = 0;
  for (u64 g = 0; (g << 30) + (1 << 20) <= size && n < 40; g++) { offs[n] = g << 30; lens[n++] = 1 << 20; }
  for (u64 k = 1; (k << 32) + 65536 <= size && n < 60; k++) { offs[n] = (k << 32) - 65536; lens[n++] = 131072; }
  offs[n] = size - 65536; lens[n++] = 65536;
  for (int i = 0; i < n; i++) {
    u8 *p = VirtualAlloc(base + offs[i], lens[i], MEM_COMMIT, PAGE_READWRITE);
    if (p != base + offs[i]) { fail("a commit inside the reservation", offs[i]); continue; }
    for (u64 o = 0; o < lens[i]; o += 4096) *(volatile u64 *)(p + o + 8) = word(offs[i] + o, 7);
    pieces++;
  }
  for (int i = 0; i < n; i++) for (u64 o = 0; o < lens[i]; o += 4096) {
    u64 v = *(volatile u64 *)(base + offs[i] + o + 8), z = *(volatile u64 *)(base + offs[i] + o);
    if (v != word(offs[i] + o, 7) || z) { fail("a committed piece", offs[i] + o); break; }
    sum = fnv(sum, v);
  }
  printf("  committed %llu pieces, checksum %016llx\n", pieces, sum);
  query(0, &h, "first piece");
  query((1 << 20) + 4096, &h, "after it");
  if (size > (5ull << 30)) query((4ull << 30) - 4096, &h, "across 4 GiB");
  query(size - 1, &h, "last byte");
  u64 at = size > (1ull << 30) + (1 << 20) ? 1ull << 30 : 0;   // the piece at 1 GiB
  if (!VirtualFree(base + at, 1 << 20, MEM_DECOMMIT)) fail("VirtualFree(MEM_DECOMMIT)", at);
  if (query(at, &h, "decommitted") != MEM_RESERVE) fail("a decommitted piece's state", at);
  u8 *p = VirtualAlloc(base + at, 1 << 20, MEM_COMMIT, PAGE_READWRITE);
  if (p != base + at) fail("a commit again", at);
  else { u64 any = 0; for (u64 o = 0; o < (1 << 20); o += 8) any |= *(volatile u64 *)(p + o); if (any) fail("a piece committed again is zero", at); }
  query(at, &h, "committed again");
  if (!VirtualFree(base, 0, MEM_DECOMMIT)) fail("VirtualFree(MEM_DECOMMIT) of the whole region", 0);
  if (query(0, &h, "all decommitted") != MEM_RESERVE) fail("the whole region's state after decommit", 0);
  printf("  queries: checksum %016llx\n", h);
  printf("  %s\n", failures == before ? "ok" : "FAILED");
  printf("addr: base 0x%llx, highest 0x%llx\n", (u64)base, (u64)base + size - 1);
  fflush(stdout);
  if (!VirtualFree(base, 0, MEM_RELEASE)) fail("VirtualFree(MEM_RELEASE)", 0);
  return 1;
}

// ---- --where: the addresses the system gives, each written and read back. A high-heap build (docs/memory.md) puts
// the heap's, malloc's and VirtualAlloc's above 4 GiB; Windows (and Wine) mostly below ----
// The thread also sleeps: five times 20 ms must take 80 ms or more by the tick count (16 ms steps on Windows). With
// the high heap its stack is above 4 GiB, and a C library that cut the sleep's pointers to 32 bits read a time of 0
// from below (tools/wasm64/port-wasi-libc.py, poll_oneoff): the thread span, and the host wrote its answer there.
static DWORD WINAPI where_thread(void *p) {
  volatile u64 local = 0x5157; *(u64 *)p = (u64)&local;
  ULONGLONG t0 = GetTickCount64(); for (int i = 0; i < 5; i++) Sleep(20);
  return (DWORD)(local == 0x5157) | (GetTickCount64() - t0 >= 80 ? 2 : 0);
}
static void where(void) {
  u64 *h = HeapAlloc(GetProcessHeap(), 0, 4096), *m = malloc(100), *c = calloc(1, 3 << 20), *v = VirtualAlloc(0, 65536, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  u64 *big = VirtualAlloc(0, 64 << 20, MEM_RESERVE, PAGE_NOACCESS), *got = big ? VirtualAlloc(big, 65536, MEM_COMMIT, PAGE_READWRITE) : 0;
  volatile u64 local = 0; u64 tstack = 0;
  if (!h || !m || !c || !v || !got) fail("an allocation", 0);
  else {
    u64 *all[] = {h, m, c, v, got};
    for (int i = 0; i < 5; i++) { all[i][0] = 0x1234567890abcdefull ^ i; all[i][1] = (u64)all[i]; }
    for (int i = 0; i < 5; i++) if (all[i][0] != (0x1234567890abcdefull ^ i) || all[i][1] != (u64)all[i]) fail("an allocation read back", i);
  }
  HANDLE t = CreateThread(0, 0, where_thread, &tstack, 0, 0); DWORD code = 0;
  if (!t || WaitForSingleObject(t, INFINITE) || !GetExitCodeThread(t, &code) || !(code & 1)) fail("a thread's stack", 0);
  else if (!(code & 2)) fail("a thread's sleeps: five of 20 ms took less than 80 ms", 0);
  printf("memory64: where: heap, malloc, calloc, VirtualAlloc and a thread's stack written and read\n");
  printf("addr: HeapAlloc 0x%llx, malloc 0x%llx, calloc 0x%llx, VirtualAlloc 0x%llx, reserved 0x%llx, stack 0x%llx, thread stack 0x%llx\n",
         (u64)h, (u64)m, (u64)c, (u64)v, (u64)big, (u64)&local, tstack);
  HeapFree(GetProcessHeap(), 0, h); free(m); free(c); VirtualFree(v, 0, MEM_RELEASE); if (big) VirtualFree(big, 0, MEM_RELEASE);
}

// ---- --lowmem: what ezFoundation's Dev build does at start (Bruce Dawson's "reserve low memory"): every address
// below 4 GiB reserved, so that a pointer cut to 32 bits faults. VirtualAlloc(MEM_RESERVE) from 256 MiB down to 1 MiB,
// then HeapAlloc from 64 KiB down to 16 bytes, each size until a block at or above 4 GiB comes back (given back) ----
static void lowmem(void) {
  u64 total = 0, first_high_v = 0, first_high_h = 0; int vallocs = 0, heaps = 0;
  for (u64 size = 256 << 20; size >= 1 << 20; size /= 2)
    for (;;) {
      void *p = VirtualAlloc(0, size, MEM_RESERVE, PAGE_NOACCESS);
      if (!p) break;
      if ((u64)p >= 1ull << 32) { if (!first_high_v) first_high_v = (u64)p; VirtualFree(p, 0, MEM_RELEASE); break; }
      total += size; vallocs++;
    }
  for (u64 size = 65536; size >= 16; size /= 2)
    for (;;) {
      void *p = HeapAlloc(GetProcessHeap(), 0, size);
      if (!p) break;
      if ((u64)p >= 1ull << 32) { if (!first_high_h) first_high_h = (u64)p; HeapFree(GetProcessHeap(), 0, p); break; }
      total += size; heaps++;
    }
  if (!first_high_v) fail("no reservation at or above 4 GiB", 0);
  if (!first_high_h) fail("no heap block at or above 4 GiB", 0);
  u64 *v = VirtualAlloc(0, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE), *h = HeapAlloc(GetProcessHeap(), 0, 4096);
  if (!v || !h || (u64)v < 1ull << 32 || (u64)h < 1ull << 32) fail("an allocation after the low memory was taken is not past 4 GiB", (u64)v);
  else { v[0] = 1; h[0] = 2; if (v[0] + h[0] != 3) fail("read back", 0); }
  printf("memory64: lowmem: the low 4 GiB reserved, then VirtualAlloc and HeapAlloc past 4 GiB\n");
  printf("addr: lowmem: reserved %llu MB (%d vallocs, %d heap allocs), first above: VirtualAlloc 0x%llx, HeapAlloc 0x%llx; then 0x%llx, 0x%llx\n",
         total >> 20, vallocs, heaps, first_high_v, first_high_h, (u64)v, (u64)h);
}

int main(int argc, char **argv) {
  int sizes[32], n = 0, reserved = 0;
  for (int i = 1; i < argc; i++) {
    if (!strncmp(argv[i], "--stride=", 9)) stride = strtoull(argv[i] + 9, 0, 0) & ~7ull;
    else if (!strcmp(argv[i], "--dense")) stride = 8;
    else if (!strncmp(argv[i], "--reserve=", 10)) { reserve((int)(atof(argv[i] + 10) * 10 + 0.5)); reserved = 1; }
    else if (!strcmp(argv[i], "--where")) { where(); reserved = 1; }
    else if (!strcmp(argv[i], "--lowmem")) { lowmem(); reserved = 1; }
    else if (n < 32) { double g = atof(argv[i]); sizes[n++] = (int)(g * 10 + 0.5); }
  }
  if (!stride) stride = 8;
  if (!n && !reserved) { int d[] = {39, 40, 41, 50, 80}; for (int i = 0; i < 5; i++) sizes[n++] = d[i]; }
  printf("memory64: stride %llu bytes\n", stride);
  for (int i = 0; i < n; i++) one(sizes[i]);
  printf("memory64: %d failed\n", failures);
  return failures;
}
