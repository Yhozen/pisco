// A thread whose note of the memory's size is old (docs/memory.md, "Why ahead"): V8 traps its atomics, fills and copies
// in memory that others have added since its last look, and only the reserve of 32 MiB hides that. Here the others take
// more than the reserve while a thread is held where it does not look. One way a run, by name:
//   blocks  sixteen threads take blocks of 256 bytes from calloc, more threads than the machine has cores, while the main
//           thread takes 48 MiB of regions at a time. A thread that the system holds between malloc's start and its lock
//           comes back to a block in new memory, and calloc fills it. (Waiting for the lock looks at every turn.)
//   stos    one thread fills 256 MiB with `rep stosb`, one instruction in the wasm too, and meanwhile the main thread takes
//           160 MiB and hands it a pointer to the end: `rep stosb` there, with nothing between that would look
//   full    regions of 1 MiB until none is left, then blocks: the app must get the memory's last pages, although the
//           runtime wants to grow it further ahead than there is room
//   add     the same with `lock xadd`;  store: with a plain store;  memset: with the C library's memset, which is a call
// Exits 0 when the way works. With the trap the host ends the app.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { FILLERS = 16, BLOCK = 256, MOST = 3000000 / FILLERS, BURSTS = 46, OLD = 256 << 20 };
static volatile LONG stop, wrong, taken, filling;
static unsigned char *volatile handed;
static const char *way;
static void *region(void) { return VirtualAlloc(0, 1 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }

static DWORD WINAPI filler(void *n) {
  int i = 0;
  for (; i < MOST && !stop; i++) {
    unsigned *p = calloc(1, BLOCK); if (!p) { InterlockedIncrement(&wrong); break; }
    if (p[0] | p[BLOCK / 4 - 1]) InterlockedIncrement(&wrong);
    p[0] = p[BLOCK / 4 - 1] = (unsigned)(size_t)n;   // (kept: the next one is always new memory)
  }
  InterlockedExchangeAdd(&taken, i); return 0;
}
static int blocks(void) {
  HANDLE h[FILLERS]; int regions = 0;
  for (size_t i = 0; i < FILLERS; i++) h[i] = CreateThread(0, 0, filler, (void *)(i + 1), 0, 0);
  for (int b = 0; b < BURSTS; b++) { for (int i = 0; i < 48; i++) regions += region() != 0; Sleep(4); }
  stop = 1; WaitForMultipleObjects(FILLERS, h, TRUE, INFINITE);
  printf("blocks: %ld blocks, %d regions, %ld wrong\n", taken, regions, wrong); return wrong || regions != 48 * BURSTS;
}
static int full(void) {
  size_t top = 0; int regions = 0, n = 0; static void *block[4096]; unsigned char *p;
  while ((p = region())) { p[0] = p[(1 << 20) - 1] = 1; regions++; if ((size_t)p + (1 << 20) > top) top = (size_t)p + (1 << 20); }
  while (n < 4096 && (block[n] = malloc(40000))) { memset(block[n], 1, 40000); if ((size_t)block[n] + 40000 > top) top = (size_t)block[n] + 40000; n++; }
  for (int i = 0; i < 8 && i < n; i++) free(block[i]);   // (room to print in)
  size_t left = (0 - top) & 0xFFFFFFFF;   // (the most is a multiple of 4 GiB)
  printf("full: %s: %d regions, %d blocks after them, %d KiB left at the end\n", left <= 192 << 10 && regions > 3000 ? "works" : "stops early", regions, n, (int)(left >> 10));
  return !(left <= 192 << 10 && regions > 3000);
}
static DWORD WINAPI held(void *old) {
  void *to = old; size_t n = OLD; unsigned char *p = 0; int one = 1;
  filling = 1;
  if (!strcmp(way, "stos")) __asm__ volatile("rep stosb\n mov %3, %2\n mov %2, %0\n mov $4096, %1\n rep stosb" : "+D"(to), "+c"(n), "=&r"(p) : "m"(handed), "a"(1) : "memory");
  else if (!strcmp(way, "add")) __asm__ volatile("rep stosb\n mov %4, %2\n lock xaddl %3, (%2)" : "+D"(to), "+c"(n), "=&r"(p), "+r"(one) : "m"(handed), "a"(1) : "memory", "cc");
  else if (!strcmp(way, "store")) __asm__ volatile("rep stosb\n mov %3, %2\n movl $1, (%2)" : "+D"(to), "+c"(n), "=&r"(p) : "m"(handed), "a"(1) : "memory");
  else { __asm__ volatile("rep stosb\n mov %3, %2" : "+D"(to), "+c"(n), "=&r"(p) : "m"(handed), "a"(1) : "memory"); memset(p, 1, 4096); }
  return p ? p[0] : 99;   // (99: the pointer came too late, nothing was tried)
}
int main(int argc, char **argv) {
  way = argc > 1 ? argv[1] : "blocks"; setvbuf(stdout, 0, _IONBF, 0);
  if (!strcmp(way, "blocks")) return blocks();
  if (!strcmp(way, "full")) return full();
  unsigned char *last = 0; DWORD code = 0; void *old = VirtualAlloc(0, OLD, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  HANDLE h = CreateThread(0, 0, held, old, 0, 0); while (!filling) {}
  for (int i = 0; i < 160; i++) last = region();
  handed = last + (1 << 20) - 4096;
  WaitForSingleObject(h, INFINITE); GetExitCodeThread(h, &code);
  printf("%s: %s\n", way, code == 1 ? "works" : code == 99 ? "the pointer came too late" : "a wrong byte"); return code != 1;
}
