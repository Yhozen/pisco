// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/regions/regions.c: what VirtualAlloc and VirtualFree refuse, as a 32-bit and a 64-bit Windows program of our
// own (tests/run.sh regions): a place reserved twice, a region released with a size or by an address inside it, pages
// decommitted where none are. What is refused must change nothing: the bytes stay. Each line is what Microsoft's
// documentation says; the error numbers it does not name are those of Wine's source.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

#define M (1u << 20)
#define RW PAGE_READWRITE
static DWORD state(const void *p) { MEMORY_BASIC_INFORMATION m; return VirtualQuery(p, &m, sizeof m) ? m.State : 0; }
static const char *name(DWORD s) { return s == MEM_COMMIT ? "committed" : s == MEM_RESERVE ? "reserved" : s == MEM_FREE ? "free" : "?"; }
static void alloc(const char *what, char *at, SIZE_T n, DWORD type) {
  SetLastError(0); char *p = VirtualAlloc(at, n, type, RW); DWORD e = GetLastError();
  if (p) printf("%s: given %s\n", what, p == at ? "that place" : "another place"); else printf("%s: refused, error %lu\n", what, e);
}
static void release(const char *what, char *at, SIZE_T n, DWORD type) {
  SetLastError(0); BOOL ok = VirtualFree(at, n, type); DWORD e = GetLastError();
  if (ok) printf("%s: done\n", what); else printf("%s: refused, error %lu\n", what, e);
}

int main(void) {
  char *p = VirtualAlloc(0, M, MEM_RESERVE | MEM_COMMIT, RW);
  p[0] = 1; p[65536] = 7; p[M - 1] = 9;
  alloc("reserve and commit inside a region", p + 65536, 65536, MEM_RESERVE | MEM_COMMIT);
  alloc("reserve inside it", p + 4096, 4096, MEM_RESERVE);
  alloc("reserve all of it", p, M, MEM_RESERVE);
  alloc("reserve across its end", p + M - 65536, 131072, MEM_RESERVE);
  alloc("commit inside it", p + 65536, 4096, MEM_COMMIT);
  printf("its bytes: %d %d %d\n", p[0], p[65536], p[M - 1]);

  release("release with its size", p, M, MEM_RELEASE);
  release("release with a smaller size", p, 65536, MEM_RELEASE);
  release("release by an address inside", p + 65536, 0, MEM_RELEASE);
  printf("its bytes: %d %d %d, %s\n", p[0], p[65536], p[M - 1], name(state(p)));

  release("decommit a page", p + 65536, 4096, MEM_DECOMMIT);
  release("decommit it again", p + 65536, 4096, MEM_DECOMMIT);
  release("decommit past the end", p + M - 4096, 8192, MEM_DECOMMIT);
  release("decommit with size 0 from inside", p + 4096, 0, MEM_DECOMMIT);
  printf("the page %s, the one before %s, the last one %s\n", name(state(p + 65536)), name(state(p + 65535)), name(state(p + M - 1)));
  alloc("commit the page again", p + 65536, 4096, MEM_COMMIT);
  printf("its bytes: %d %d %d\n", p[0], p[65536], p[M - 1]);
  release("decommit two bytes across two pages", p + 8191, 2, MEM_DECOMMIT);
  printf("the first page %s, the second %s, the third %s, the fourth %s\n", name(state(p)), name(state(p + 4096)), name(state(p + 8192)), name(state(p + 12288)));
  release("decommit all with size 0", p, 0, MEM_DECOMMIT);
  printf("the first page %s, the last %s\n", name(state(p)), name(state(p + M - 1)));

  release("release by an address in its first page", p + 100, 0, MEM_RELEASE);
  release("release it again", p, 0, MEM_RELEASE);
  release("decommit where no region is", p, 4096, MEM_DECOMMIT);
  char *q = VirtualAlloc(0, M, MEM_RESERVE, RW); printf("another region: %s\n", q ? "given" : "refused");
  release("release it", q, 0, MEM_RELEASE);
  return 0;
}
