// SPDX-License-Identifier: GPL-2.0-or-later
// Two threads and the order of plain loads and stores. One writes data, then a flag; the other reads the flag, then the
// data: on an x86 CPU the data is never older than the flag. The program says by its volatile metadata (listed.s) which
// of its instructions rely on that, as Visual C++'s programs do, and the lifter keeps those in order.
//   order            the listed pair: "0 of ... too old"; then the forms such an instruction can have (odd)
//   order plain      the same pair without a word about it: how often this computer shows the data too old
#include <stdio.h>
#include <string.h>
#include <windows.h>
typedef unsigned long long u64;
void put_listed(u64 *lines, unsigned n); unsigned get_listed(u64 *lines, unsigned n);
void put_plain(u64 *lines, unsigned n); unsigned get_plain(u64 *lines, unsigned n);
u64 odd(void *p, void *q);
#define PLACES 4096
#define ROUNDS 2000
static __attribute__((aligned(256))) u64 lines[(PLACES + 9) * 32]; static int plain; static volatile LONG at[2];
// both threads are here, in this round
static void meet(int me, LONG round) { InterlockedExchange(&at[me], round); while (InterlockedCompareExchange(&at[!me], 0, 0) < round) {} }
static DWORD WINAPI writer(void *a) {
  (void)a;
  for (LONG i = 1; i <= ROUNDS; i++) { meet(1, 2 * i); (plain ? put_plain : put_listed)(lines, PLACES); meet(1, 2 * i + 1); }
  return 0;
}
int main(int argc, char **argv) {
  plain = argc > 1 && !strcmp(argv[1], "plain");
  u64 old = 0;
  HANDLE t = CreateThread(0, 0, writer, 0, 0, 0);
  for (LONG i = 1; i <= ROUNDS; i++) {
    memset(lines, 0, sizeof lines);
    meet(0, 2 * i); old += (plain ? get_plain : get_listed)(lines, PLACES); meet(0, 2 * i + 1);
  }
  WaitForSingleObject(t, INFINITE); CloseHandle(t);
  if (plain) { printf("order: plain: the data was older than the flag %llu times\n", old); return 0; }
  printf("order: %llu times the data was older than the flag\n", old);
  static __attribute__((aligned(16))) unsigned char p[64], q[32]; for (int i = 0; i < 64; i++) p[i] = (unsigned char)(i * 7 + 1);
  u64 sum = odd(p, q); unsigned h = 2166136261u; for (int i = 0; i < 64; i++) h = (h ^ p[i]) * 16777619u; for (int i = 0; i < 32; i++) h = (h ^ q[i]) * 16777619u;
  printf("order: odd: %016llx %08x\n", sum, h);
  return old != 0;
}
