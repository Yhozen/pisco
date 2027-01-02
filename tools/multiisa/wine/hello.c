// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
#include <windows.h>
#include <stdio.h>
int main(void) {
  char p[MAX_PATH]; GetModuleFileNameA(0, p, sizeof p); BOOL wow = 0; IsWow64Process(GetCurrentProcess(), &wow);
  printf("hello from a %d-bit Windows program (wow64 %d), tick %lu, %s\n", (int)sizeof(void *) * 8, wow, GetTickCount(), p);
  return 0;
}
