// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/user-folders: a Windows program that keeps files under the folders the shell names for its user, as a
// game keeps its saves and settings (rt/vfs.c: what the host keeps between runs). Each run it
//   - counts its runs in "<folder>\PISCO Test\runs.txt" of every such folder: application data (roaming, local,
//     common) and documents by SHGetFolderPathW; a 64-bit build its saved games by SHGetKnownFolderPath, a 32-bit
//     build the profile the environment names (USERPROFILE);
//   - writes a save of 300,000 bytes the way games do, as slot.tmp renamed over Saves\slot.sav, after checking
//     every byte of the one the run before left;
//   - deletes the run before's note and writes its own; leaves open.txt open as it quits;
//   - writes a file in the folder for temporary files (GetTempPathW) and in the profile's own Temp folder, which the
//     run after must not find.
// What it prints says what it found, so two runs in a row print fixtures/user-folders/expected/<bits>.<run>.txt.
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define SAVE_BYTES 300000u
static void say_path(const char *what, const wchar_t *p) { printf("folders: %s is ", what); for (; *p; p++) putchar(*p < 128 ? (char)*p : '?'); }
static unsigned count(const wchar_t *path) {
  HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
  if (h == INVALID_HANDLE_VALUE) return 0;
  char b[32] = {0}; DWORD got = 0; ReadFile(h, b, sizeof b - 1, &got, 0); CloseHandle(h);
  return (unsigned)strtoul(b, 0, 10);
}
static HANDLE put(const wchar_t *path, unsigned n) {
  HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
  if (h == INVALID_HANDLE_VALUE) { printf("folders: cannot write a file (error %lu)\n", GetLastError()); fflush(stdout); ExitProcess(1); }
  char b[32]; int len = snprintf(b, sizeof b, "%u\n", n); DWORD wrote = 0; WriteFile(h, b, (DWORD)len, &wrote, 0);
  return h;
}
static int there(const wchar_t *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }
// <folder>\PISCO Test, made; the path in `out`
static void ours(const wchar_t *folder, wchar_t *out) { swprintf(out, 400, L"%ls\\PISCO Test", folder); CreateDirectoryW(out, 0); }
// a folder's count of runs: read, said, written
static unsigned folder_runs(const char *what, const wchar_t *folder, unsigned n) {
  wchar_t dir[400], f[440]; ours(folder, dir); swprintf(f, 440, L"%ls\\runs.txt", dir);
  unsigned before = count(f); CloseHandle(put(f, n));
  say_path(what, folder); printf(": its runs.txt said %u\n", before);
  return before;
}
static unsigned char save_byte(unsigned run, unsigned i) { return (unsigned char)(i * 2654435761u >> 13 ^ run * 97u); }

int main(void) {
  wchar_t roaming[MAX_PATH], local[MAX_PATH], documents[MAX_PATH], common[MAX_PATH], dir[400], f[480], g[480];
  if (SHGetFolderPathW(0, CSIDL_APPDATA | CSIDL_FLAG_CREATE, 0, 0, roaming) || SHGetFolderPathW(0, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, 0, 0, local)
      || SHGetFolderPathW(0, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, 0, 0, documents) || SHGetFolderPathW(0, CSIDL_COMMON_APPDATA | CSIDL_FLAG_CREATE, 0, 0, common)) {
    printf("folders: the shell does not name a folder\n"); return 1;
  }
  ours(roaming, dir); swprintf(f, 480, L"%ls\\runs.txt", dir);
  unsigned n = count(f) + 1;
  printf("folders: run %u\n", n);
  folder_runs("application data", roaming, n);
  folder_runs("local application data", local, n);
  folder_runs("documents", documents, n);
  folder_runs("common application data", common, n);
#ifdef _WIN64
  PWSTR saved = 0;
  if (SHGetKnownFolderPath(&FOLDERID_SavedGames, KF_FLAG_CREATE, 0, &saved) || !saved) { printf("folders: the shell does not name the saved games\n"); return 1; }
  CreateDirectoryW(saved, 0);
  folder_runs("saved games", saved, n); CoTaskMemFree(saved);
#else
  char narrow[MAX_PATH]; wchar_t profile[MAX_PATH];
  if (!GetEnvironmentVariableA("USERPROFILE", narrow, MAX_PATH)) { printf("folders: the environment has no USERPROFILE\n"); return 1; }
  for (unsigned i = 0; i == 0 || narrow[i - 1]; i++) profile[i] = (unsigned char)narrow[i];
  swprintf(f, 480, L"%ls\\Settings Test", profile); CreateDirectoryW(f, 0);
  folder_runs("the profile's own folder", f, n);
#endif

  // the save: the run before's checked byte by byte, then this run's written beside it and renamed over it
  swprintf(f, 480, L"%ls\\Saves", dir); CreateDirectoryW(f, 0);
  swprintf(f, 480, L"%ls\\Saves\\slot.sav", dir); swprintf(g, 480, L"%ls\\Saves\\slot.tmp", dir);
  unsigned char *b = malloc(SAVE_BYTES);
  HANDLE h = CreateFileW(f, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
  if (h == INVALID_HANDLE_VALUE) printf("folders: slot.sav: not there\n");
  else {
    DWORD got = 0, size = GetFileSize(h, 0); ReadFile(h, b, SAVE_BYTES, &got, 0); CloseHandle(h);
    unsigned bad = 0; for (unsigned i = 0; i < got; i++) bad += b[i] != save_byte(n - 1, i);
    printf("folders: slot.sav: %lu bytes, %lu read, %u of them not run %u's\n", size, got, bad, n - 1);
  }
  printf("folders: slot.tmp: %s\n", there(g) ? "there" : "not there");
  for (unsigned i = 0; i < SAVE_BYTES; i++) b[i] = save_byte(n, i);
  h = CreateFileW(g, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
  DWORD wrote = 0; for (unsigned at = 0; at < SAVE_BYTES; at += wrote) WriteFile(h, b + at, SAVE_BYTES - at < 65536 ? SAVE_BYTES - at : 65536, &wrote, 0);
  CloseHandle(h);
  if (!MoveFileExW(g, f, MOVEFILE_REPLACE_EXISTING)) printf("folders: slot.tmp was not renamed (error %lu)\n", GetLastError());

  // notes: the run before's deleted, this run's written
  swprintf(f, 480, L"%ls\\note-%u.txt", dir, n - 1);
  int had = there(f); if (had) DeleteFileW(f);
  swprintf(g, 480, L"%ls\\note-%u.txt", dir, n > 1 ? n - 2 : 0);
  printf("folders: the run before's note: %s; the one before that: %s\n", had ? "found and deleted" : "not there", n > 2 && there(g) ? "there" : "not there");
  swprintf(f, 480, L"%ls\\note-%u.txt", dir, n); CloseHandle(put(f, n));

  // temporary files: not kept
  wchar_t temp[MAX_PATH]; GetTempPathW(MAX_PATH, temp);
  swprintf(f, 480, L"%lspisco-test.tmp", temp);
  printf("folders: the file in the folder for temporary files: %s\n", there(f) ? "there" : "not there"); CloseHandle(put(f, n));
#ifdef _WIN64
  swprintf(f, 480, L"%ls\\Temp", local); CreateDirectoryW(f, 0); swprintf(f, 480, L"%ls\\Temp\\pisco-test.tmp", local);
#else
  swprintf(f, 480, L"%ls\\Local Settings\\Temp", profile); CreateDirectoryW(f, 0); swprintf(f, 480, L"%ls\\Local Settings\\Temp\\pisco-test.tmp", profile);
#endif
  printf("folders: the file in the profile's Temp: %s\n", there(f) ? "there" : "not there"); CloseHandle(put(f, n));

  swprintf(f, 480, L"%ls\\open.txt", dir);
  printf("folders: open.txt, left open by the run before: %u\n", count(f));
  fflush(stdout);
  put(f, n);   // (left open: kept as the process ends)
  ExitProcess(0);
}
