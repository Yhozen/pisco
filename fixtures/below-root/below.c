// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/below-root: a Windows program that lies three folders below its game's root, as Unreal Engine's do
// (<root>\Below\Binaries\Win64\below.exe), and reads the folders beside it by names that climb there (tests/below-root.sh:
// SW_ROOT in Node and tools/run-chrome.mjs). What it prints is the same in both, and wherever on the drive the root is:
// the root's own name is left out, but for the first line.
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static char root[MAX_PATH];   // C:\Game: the exe's path without its last four parts
// a path with the root's own name taken out: <root>\...
static const char *shown(const char *p) {
  static char b[4][600]; static int k; char *o = b[k++ & 3]; size_t n = strlen(root);
  if (n && !_strnicmp(p, root, n) && (!p[n] || p[n] == '\\' || p[n] == '/')) snprintf(o, 600, "<root>%s", p + n); else snprintf(o, 600, "%s", p);
  return o;
}
static void show(const char *name) {
  char full[MAX_PATH] = "", text[64] = ""; DWORD n = 0; GetFullPathNameA(name, sizeof full, full, 0);
  HANDLE h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
  if (h == INVALID_HANDLE_VALUE) { DWORD e = GetLastError(); printf("%s (%s): error %lu\n", shown(name), shown(full), e); return; }
  ReadFile(h, text, sizeof text - 1, &n, 0); CloseHandle(h); text[n] = 0; text[strcspn(text, "\r\n")] = 0;
  printf("%s (%s): %s\n", shown(name), shown(full), text);
}
static int put(const char *name, const char *text) {
  HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); DWORD n = 0;
  if (h == INVALID_HANDLE_VALUE) { printf("%s: not written, error %lu\n", shown(name), GetLastError()); return 0; }
  WriteFile(h, text, (DWORD)strlen(text), &n, 0); CloseHandle(h); return 1;
}
static int byname(const void *a, const void *b) { return strcmp(a, b); }
static void list(const char *pattern) {
  static char names[64][64]; int n = 0; WIN32_FIND_DATAA f; HANDLE h = FindFirstFileA(pattern, &f);
  printf("%s:", shown(pattern));
  if (h == INVALID_HANDLE_VALUE) { printf(" error %lu\n", GetLastError()); return; }
  do if (f.cFileName[0] != '.' && n < 64) snprintf(names[n++], 64, "%s%s", f.cFileName, f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? "\\" : ""); while (FindNextFileA(h, &f));
  FindClose(h); qsort(names, n, 64, byname);
  for (int i = 0; i < n; i++) printf(" %s", names[i]);
  printf("\n");
}
// a counter in a file: what is kept is found again by the next run
static void count(const char *what, const char *name) {
  char b[16] = ""; DWORD n = 0; HANDLE h = CreateFileA(name, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
  if (h != INVALID_HANDLE_VALUE) { ReadFile(h, b, sizeof b - 1, &n, 0); CloseHandle(h); }
  int runs = atoi(b) + 1; snprintf(b, sizeof b, "%d", runs); if (put(name, b)) printf("%s: run %d\n", what, runs);
}

int main(void) {
  char exe[MAX_PATH], cwd[MAX_PATH], b[MAX_PATH], user[MAX_PATH];
  GetModuleFileNameA(0, exe, sizeof exe); snprintf(root, sizeof root, "%s", exe);
  for (int i = 0; i < 4; i++) { char *s = strrchr(root, '\\'); if (s) *s = 0; }
  printf("root %s\n", root);
  GetCurrentDirectoryA(sizeof cwd, cwd);
  const char *line = GetCommandLineA();
  printf("module %s\ncurrent folder %s\nthe command line %s with the module's path\n", shown(exe), shown(cwd), *line == '"' && !_strnicmp(line + 1, exe, strlen(exe)) ? "starts" : "DOES NOT START");
  // names that climb from the exe's folder, with either separator, and the same in full
  show("beside.txt"); show("../../../Below/Content/a.txt"); show("..\\..\\..\\Engine\\Config\\base.ini"); show("..\\..\\Content\\Deep\\..\\a.txt");
  snprintf(b, sizeof b, "%s\\Engine\\Config\\base.ini", root); show(b); snprintf(b, sizeof b, "%s\\BELOW\\binaries\\WIN64\\Beside.TXT", root); show(b);
  show("../../../Engine/nothing.txt"); show("../../../../../../../../Below/Content/a.txt");
  // (a file of more than 1 MiB: the page reads it by ranges)
  { HANDLE h = CreateFileA("../../../Below/Content/big.bin", GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); static unsigned char d[65536]; DWORD n; unsigned long long all = 0, sum = 0;
    if (h != INVALID_HANDLE_VALUE) { while (ReadFile(h, d, sizeof d, &n, 0) && n) { all += n; for (DWORD i = 0; i < n; i++) sum = sum * 31 + d[i]; } CloseHandle(h); }
    printf("big.bin: %llu bytes, sum %016llx\n", all, sum); }
  // what the folders hold, from the exe's up to the drive
  list("be*"); list("..\\*"); list("../../*"); list("../../../*"); 
  { char up[MAX_PATH]; snprintf(up, sizeof up, "%s", root); char *s = strrchr(up, '\\'); if (s) *s = 0; strcat(up, "\\*"); WIN32_FIND_DATAA f; HANDLE h = FindFirstFileA(up, &f); int there = 0; if (h != INVALID_HANDLE_VALUE) { do there |= !_stricmp(f.cFileName, strrchr(root, '\\') + 1) && (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY); while (FindNextFileA(h, &f)); FindClose(h); } printf("the folder above the root %s the root\n", there ? "holds" : "DOES NOT HOLD"); }
  // Unreal Engine moves to its exe's folder by its module's path
  snprintf(b, sizeof b, "%s", exe); *strrchr(b, '\\') = 0; printf("SetCurrentDirectory: %d\n", SetCurrentDirectoryA(b)); show("../../../Below/Content/a.txt");
  // written files: beside the exe and in the user's folders they are kept, elsewhere below the root they are for this run
  if (put("../../Saved.log", "written below the root")) show("..\\..\\Saved.log");
  count("beside the exe", "kept.ini");
  // (and where it was started, which a recipe's run.cwd may say is another folder than the exe's)
  snprintf(b, sizeof b, "%s\\start.ini", cwd); count("the folder it started in", b);
  wchar_t w[MAX_PATH];
  if (SHGetFolderPathW(0, CSIDL_LOCAL_APPDATA, 0, 0, w) == S_OK) { WideCharToMultiByte(CP_ACP, 0, w, -1, user, sizeof user, 0, 0); strcat(user, "\\Below"); CreateDirectoryA(user, 0); strcat(user, "\\user.ini"); count("the user's folder", user); }
  fflush(stdout); return 0;
}
