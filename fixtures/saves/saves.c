// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/saves: a Windows program that counts its runs in files the host keeps for it (rt/vfs.c's store, kept by
// the host: SW_SAVES, SW_STATE, the page's OPFS): S:\runs.txt (persistent local storage), S:\notes\run-<n>.txt (the
// run before's is deleted), and runs.txt in its own folder, written as it quits with its handle still open (what the
// runtime saves at the process's end, as Narbacular Drop's system.opt).
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned count(const char *path) {
  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
  if (h == INVALID_HANDLE_VALUE) return 0;
  char b[32] = {0}; DWORD got = 0; ReadFile(h, b, sizeof b - 1, &got, 0); CloseHandle(h);
  return (unsigned)strtoul(b, 0, 10);
}
static HANDLE put(const char *path, unsigned n) {
  HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
  if (h == INVALID_HANDLE_VALUE) { printf("saves: cannot write %s (%lu)\n", path, GetLastError()); ExitProcess(1); }
  char b[32]; int len = snprintf(b, sizeof b, "%u\n", n); DWORD put = 0; WriteFile(h, b, (DWORD)len, &put, 0);
  return h;
}

int main(void) {
  unsigned s = count("S:\\runs.txt"), own = count("runs.txt"), n = (s > own ? s : own) + 1;
  char note[64], before[64];
  CreateDirectoryA("S:\\notes", 0);
  snprintf(before, sizeof before, "S:\\notes\\run-%u.txt", n - 1);
  int had = GetFileAttributesA(before) != INVALID_FILE_ATTRIBUTES;
  if (had) DeleteFileA(before);
  snprintf(note, sizeof note, "S:\\notes\\run-%u.txt", n);
  CloseHandle(put(note, n));
  CloseHandle(put("S:\\runs.txt", n));
  printf("saves: run %u (S:\\runs.txt said %u, runs.txt in its folder %u; the run before's note %s)\n", n, s, own, had ? "found and deleted" : "not there");
  fflush(stdout);
  put("runs.txt", n);   // (left open: saved as the process ends)
  ExitProcess(0);
}
