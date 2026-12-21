// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/polls/polls.c: loops that wait for another thread by reading memory and nothing else, as a 32-bit and a
// 64-bit Windows program of our own (tests/run.sh polls). Two threads hand a number back and forth 2000 times, each
// waiting for the other's in a loop of its own: `L: mov eax,[ecx]; cmp eax,edx; je L` (with `pause` in the second
// pair). The lifter's C of such a loop reads memory that nothing in the loop writes; without rt/cpu.h's REREAD the
// compiler reads it once, before the loop, and the loop waits for ever (Rise of the Tomb Raider's
// `L: mov rax,[rcx]; cmp rax,rsi; je L`, docs/how-it-works.md). The third pair waits on a 64-bit value.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

#define ROUNDS 2000
static volatile LONG ping, pong;
static volatile LONG64 ping64, pong64;

// wait while *p is v (noinline: each is a function of its own, its loop the whole of it)
static __attribute__((noinline)) void wait_while(volatile LONG *p, LONG v) { while (*p == v) {} }
static __attribute__((noinline)) void wait_while_pause(volatile LONG *p, LONG v) { while (*p == v) YieldProcessor(); }
static __attribute__((noinline)) void wait_while64(volatile LONG64 *p, LONG64 v) { while (*p == v) {} }

static int shape;
static DWORD WINAPI other(void *arg) {
  (void)arg;
  for (LONG i = 1; i <= ROUNDS; i++) {
    if (shape == 2) { wait_while64(&ping64, i - 1); pong64 = i; }
    else { if (shape) wait_while_pause(&ping, i - 1); else wait_while(&ping, i - 1); pong = i; }
  }
  return 0;
}

int main(void) {
  static const char *name[] = {"a loop that only reads", "a loop that reads and pauses", "a loop that reads 64 bits"};
  for (shape = 0; shape < 3; shape++) {
    ping = pong = 0; ping64 = pong64 = 0;
    HANDLE t = CreateThread(0, 0, other, 0, 0, 0);
    LONG i = 1;
    for (; i <= ROUNDS; i++) {
      if (shape == 2) { ping64 = i; wait_while64(&pong64, i - 1); }
      else { ping = i; if (shape) wait_while_pause(&pong, i - 1); else wait_while(&pong, i - 1); }
    }
    WaitForSingleObject(t, INFINITE); CloseHandle(t);
    printf("%s: %ld rounds handed back and forth\n", name[shape], i - 1); fflush(stdout);
  }
  printf("done\n"); fflush(stdout);
  return 0;
}
