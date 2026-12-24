// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/threads-end/threads-end.c: 160 threads one after the other, then 160 more of which up to 8 are alive at once
// and end in another order than they started, a program of our own. A game may start a thread every few seconds for as
// long as it runs: what a thread held must go with it, and what it did last must not be lost. Each thread returns a
// number (every other one through ExitThread) and adds to a sum; every eighth writes a line and then a file as its
// last acts. The program checks all of it; what its host kept is counted from outside (tests/threads-end.sh).
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static volatile LONG left;
static HANDLE gate[8];   // (the second part: the thread of place k ends when gate k opens)
static char folder[MAX_PATH];
static void path_of(char *p, int n) { snprintf(p, MAX_PATH, "%s\\%d.txt", folder, n); }

static DWORD WINAPI work(LPVOID p) {
  int n = (int)(INT_PTR)p;
  if (n >= 160) WaitForSingleObject(gate[n & 7], INFINITE);
  InterlockedExchangeAdd(&left, n);
  if (n % 8 == 5) {
    printf("thread %d\n", n); fflush(stdout);
    char name[MAX_PATH], text[64]; DWORD wrote; int len = snprintf(text, sizeof text, "the last act of thread %d", n);
    path_of(name, n);
    HANDLE f = CreateFileA(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    WriteFile(f, text, (DWORD)len, &wrote, 0); CloseHandle(f);
  }
  if (n & 1) ExitThread((DWORD)n * 3 + 1);
  return (DWORD)n * 3 + 1;
}
// (no worker is ready for a moment when many threads start at once: asked again)
static HANDLE start(int n) {
  for (int i = 0; i < 2000; i++) { HANDLE t = CreateThread(0, 0, work, (LPVOID)(INT_PTR)n, 0, 0); if (t) return t; Sleep(10); }
  printf("thread %d was not made\n", n); exit(1);
}
static int ended(HANDLE t, int n) { DWORD code = 0; WaitForSingleObject(t, INFINITE); GetExitCodeThread(t, &code); CloseHandle(t); return code == (DWORD)n * 3 + 1; }

// 64 threads at once, more than the page keeps workers ready for: the page refuses some for a moment, and they are asked for
// again at once. What a refused thread had taken (its stack, 1 MiB) must go back: the memory between a region before and one
// after says so. (64: in Node on Linux a run that starts more than some 430 threads stalls, docs/memory.md)
static DWORD WINAPI brief(LPVOID p) { return (DWORD)(INT_PTR)p + 7; }
static void burst(void) {
  char *before = VirtualAlloc(0, 1 << 20, MEM_RESERVE, PAGE_NOACCESS), *after; HANDLE t[64]; int right = 0;
  for (int n = 0; n < 64; n++) { DWORD since = GetTickCount(); while (!(t[n] = CreateThread(0, 0, brief, (LPVOID)(INT_PTR)n, 0, 0))) { if (GetTickCount() - since > 20000) { printf("thread %d was not made\n", n); exit(1); } SwitchToThread(); } }
  for (int n = 0; n < 64; n++) { DWORD code = 0; WaitForSingleObject(t[n], INFINITE); GetExitCodeThread(t[n], &code); CloseHandle(t[n]); right += code == (DWORD)n + 7; }
  after = VirtualAlloc(0, 1 << 20, MEM_RESERVE, PAGE_NOACCESS); long long apart = (after > before ? after - before : before - after) >> 20;
  printf("64 at once: %d of 64; the memory they left behind: %s (%lld MiB too much)\n", right, apart <= 80 ? "no more than their stacks" : "more than their stacks", apart <= 80 ? 0 : apart - 80);
}

int main(void) {
  int right = 0, sum = 0, files = 0;
  setvbuf(stdout, 0, _IOFBF, 4096);   // (a line in one piece: a thread's may come between)
  GetEnvironmentVariableA("APPDATA", folder, sizeof folder); strcat(folder, "\\threads-end"); CreateDirectoryA(folder, 0);
  for (int k = 0; k < 8; k++) gate[k] = CreateEventA(0, 0, 0, 0);
  for (int n = 0; n < 160; n++) { right += ended(start(n), n); sum += n; }
  printf("one after the other: %d of 160 returned what they should\n", right); right = 0;
  HANDLE t[8]; int who[8];
  for (int k = 0; k < 8; k++) { who[k] = 160 + k; t[k] = start(who[k]); sum += who[k]; }
  for (int r = 0; r < 160; r++) {   // place 0, 3, 6, 1, 4, 7, 2, 5 ... : its thread ends, and the next one takes it
    int k = r * 3 & 7; SetEvent(gate[k]); right += ended(t[k], who[k]);
    who[k] += 8; if (who[k] < 320) { t[k] = start(who[k]); sum += who[k]; }
  }
  printf("up to eight at once: %d of 160\n", right);
  for (int n = 5; n < 320; n += 8) {
    char name[MAX_PATH], text[64] = "", want[64]; DWORD got = 0; path_of(name, n); snprintf(want, sizeof want, "the last act of thread %d", n);
    HANDLE f = CreateFileA(name, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0); if (f != INVALID_HANDLE_VALUE) { ReadFile(f, text, sizeof text - 1, &got, 0); CloseHandle(f); }
    files += !strcmp(text, want);
  }
  printf("their files: %d of 40; %s\n", files, left == sum ? "the right sum" : "a wrong sum");
  burst();
  fflush(stdout); Sleep(1500);   // (time for the host to let go of the last ones)
  return 0;
}
