// SPDX-License-Identifier: GPL-2.0-or-later
// our own program: calls kernel32 with no imports but ExitProcess, by walking PEB->Ldr and reading export tables
#include <windows.h>
#include <intrin.h>
typedef unsigned char u8;
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static void *find(const char *fn) {
  u8 *peb = (u8 *)__readfsdword(0x30), *ldr = *(u8 **)(peb + 0x0C), *head = ldr + 0x14;
  for (u8 *n = *(u8 **)head; n != head; n = *(u8 **)n) {
    u8 *base = *(u8 **)(n - 8 + 0x18); const WCHAR *w = *(const WCHAR **)(n - 8 + 0x30);
    if (!w || (w[0] | 32) != 'k' || (w[6] | 0) != '3') continue;   // kernel32
    u8 *pe = base + *(DWORD *)(base + 0x3C), *ex = base + *(DWORD *)(pe + 24 + 96);
    DWORD *funcs = (DWORD *)(base + *(DWORD *)(ex + 28)), *names = (DWORD *)(base + *(DWORD *)(ex + 32));
    WORD *ords = (WORD *)(base + *(DWORD *)(ex + 36));
    for (DWORD i = 0; i < *(DWORD *)(ex + 24); i++) if (same((char *)base + names[i], fn)) return base + funcs[ords[i]];
  }
  return 0;
}
void start(void) {
  HANDLE (WINAPI *std)(DWORD) = find("GetStdHandle");
  BOOL (WINAPI *write)(HANDLE, const void *, DWORD, DWORD *, void *) = find("WriteFile");
  DWORD w;
  if (std && write) write(std((DWORD)-11), "found and called\n", 17, &w, 0);
  ExitProcess(std && write ? 0 : 1);
}
