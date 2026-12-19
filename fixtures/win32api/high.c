// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit program linked at 0x10900000, as BioShock Remastered's exe is: 257 MiB of addresses between the runtime's
// stack and the image. Windows gives a program blocks and regions there; so must the runtime (rt/process.c, sbrk).
// It takes 48 regions of 8 MiB (more than the memory it starts with and that range hold together), then allocates,
// grows and frees 400,000 heap blocks of 1 byte to 1 MiB in two threads, and checks every block's bytes and that no
// block touches the image. expected-high.txt is what that should print; it was not run under Wine, whose own heap
// chooses other places. No C runtime of its own (build.sh).
typedef unsigned int u32; typedef unsigned char u8;
#define W32(ret) __declspec(dllimport) ret __stdcall
W32(void *) GetStdHandle(u32); W32(int) WriteFile(void *, const void *, u32, u32 *, void *); W32(void) ExitProcess(u32);
W32(void *) VirtualAlloc(void *, u32, u32, u32); W32(int) VirtualFree(void *, u32, u32);
W32(void *) GetProcessHeap(void); W32(void *) HeapAlloc(void *, u32, u32); W32(void *) HeapReAlloc(void *, u32, void *, u32); W32(int) HeapFree(void *, u32, void *); W32(u32) HeapSize(void *, u32, void *);
W32(void *) CreateThread(void *, u32, u32 (__stdcall *)(void *), void *, u32, u32 *); W32(u32) WaitForSingleObject(void *, u32);
__declspec(dllimport) int sprintf(char *, const char *, ...);
extern u8 __ImageBase;
#define P(...) do { char line[300]; u32 done; WriteFile(GetStdHandle((u32)-11), line, (u32)sprintf(line, __VA_ARGS__), &done, 0); } while (0)

enum { REGIONS = 48, REGION = 8u << 20, SLOTS = 4000, TURNS = 200000 };
static u32 image_size(void) { return *(u32 *)(&__ImageBase + *(u32 *)(&__ImageBase + 0x3C) + 0x50); }
static u32 touches(const u8 *p, u32 n) { return p < &__ImageBase + image_size() && p + n > &__ImageBase; }
static void regions(void) {
  static u8 *r[REGIONS]; u32 got = 0, below = 0, above = 0, on = 0, zero = 0, right = 0;
  for (u32 i = 0; i < REGIONS; i++) {
    r[i] = VirtualAlloc(0, REGION, 0x3000, 4); if (!r[i]) continue;
    got++; below += r[i] < &__ImageBase; above += r[i] > &__ImageBase; on += touches(r[i], REGION);
    zero += !r[i][0] && !r[i][REGION / 2] && !r[i][REGION - 1];
    *(u32 *)r[i] = i; *(u32 *)(r[i] + REGION - 4) = ~i;
  }
  for (u32 i = 0; i < REGIONS; i++) right += r[i] && *(u32 *)r[i] == i && *(u32 *)(r[i] + REGION - 4) == ~i;
  P("48 regions of 8 MiB: %u given, %u of zeros, %u right; 24 or more below the image %d, some above it %d, on it %u\n", got, zero, right, below >= 24, above > 0, on);
  for (u32 i = 0; i < REGIONS; i++) if (r[i]) VirtualFree(r[i], 0, 0x8000);
}

typedef struct { u8 *p[SLOTS]; u32 n[SLOTS], seed, bad, on, refused, below; } Work;
static void fill(u8 *p, u32 from, u32 n, u32 k) { for (u32 j = from; j < n; j += j + 61 < n ? 61 : 1) p[j] = (u8)(j * 7 + k); }
// (kept: the first bytes of a block that was grown or cut, where fill wrote for either size)
static u32 kept(const u8 *p, u32 n, u32 k) { for (u32 j = 0; j < n; j += 61) if (p[j] != (u8)(j * 7 + k)) return 0; return 1; }
static u32 wrong(const u8 *p, u32 n, u32 k) { for (u32 j = 0; j < n; j += j + 61 < n ? 61 : 1) if (p[j] != (u8)(j * 7 + k)) return 1; return 0; }
static u32 __stdcall churn(void *arg) {
  Work *w = arg; void *h = GetProcessHeap(); u32 x = w->seed;
  for (u32 t = 0; t < TURNS; t++) {
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    u32 k = x % SLOTS, v = x >> 12, n = 1 + (v % 64 ? v % 4000 : v);
    if (w->p[k]) {
      if (HeapSize(h, 0, w->p[k]) != w->n[k] || wrong(w->p[k], w->n[k], k)) w->bad++;
      if (v % 3) { HeapFree(h, 0, w->p[k]); w->p[k] = 0; continue; }
      u8 *q = HeapReAlloc(h, 0, w->p[k], n); if (!q) { w->refused++; continue; }
      if (!kept(q, n < w->n[k] ? n : w->n[k], k)) w->bad++;
      w->p[k] = q;
    } else if (!(w->p[k] = HeapAlloc(h, 0, n))) { w->refused++; continue; }
    w->n[k] = n; fill(w->p[k], 0, n, k); w->on += touches(w->p[k], n); w->below += w->p[k] < &__ImageBase;
  }
  return 0;
}
static void blocks(void) {
  static Work w[2]; u32 left = 0;
  w[0].seed = 1; w[1].seed = 77;
  void *t = CreateThread(0, 0, churn, &w[1], 0, 0); churn(&w[0]); WaitForSingleObject(t, 0xFFFFFFFF);
  for (u32 i = 0; i < 2; i++) for (u32 k = 0; k < SLOTS; k++) if (w[i].p[k]) { left += wrong(w[i].p[k], w[i].n[k], k); HeapFree(GetProcessHeap(), 0, w[i].p[k]); }
  P("heap blocks in two threads: refused %u, wrong %u, on the image %u, some below it %d\n", w[0].refused + w[1].refused, w[0].bad + w[1].bad + left, w[0].on + w[1].on, w[0].below + w[1].below > 0);
}
void start(void) {
  P("the image at 0x%x\n", (u32)&__ImageBase);
  regions(); blocks(); regions();
  ExitProcess(0);
}
