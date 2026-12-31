// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/below-root/loads: a program that loads a DLL from a folder that is neither its own nor below it, as Unreal
// Engine loads its plugins' (<root>\Engine\Plugins\Sound\sound.dll, by its whole path), and that DLL imports from another
// beside itself. For [code] load of a whole path (tests/below-root.sh)
#include <windows.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  char root[MAX_PATH], b[MAX_PATH], at[MAX_PATH]; GetModuleFileNameA(0, root, sizeof root);
  for (int i = 0; i < 4; i++) { char *s = strrchr(root, '\\'); if (s) *s = 0; }
  snprintf(b, sizeof b, "%s\\Engine\\Plugins\\Sound\\sound.dll", root);
  HMODULE m = LoadLibraryExA(b, 0, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (!m) { printf("sound.dll: error %lu\n", GetLastError()); return 1; }
  int (*play)(int) = (int (*)(int))(void *)GetProcAddress(m, "play"); printf("play(5): %d\n", play ? play(5) : -1);
  GetModuleFileNameA(m, at, sizeof at); printf("sound.dll is where it was loaded from: %d\n", !_stricmp(at, b));
  HMODULE p = GetModuleHandleA("part.dll"); snprintf(b, sizeof b, "%s\\Engine\\Plugins\\Sound\\part.dll", root);
  GetModuleFileNameA(p, at, sizeof at); printf("part.dll is beside it: %d\n", p && !_stricmp(at, b));
  snprintf(b, sizeof b, "%s\\Below\\Content\\..\\..\\Engine\\Plugins\\Sound\\sound.dll", root); printf("the same by another name: %d\n", LoadLibraryA(b) == m);
  return 0;
}
