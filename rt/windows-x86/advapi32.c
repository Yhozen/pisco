// SPDX-License-Identifier: GPL-2.0-or-later
// advapi32.dll for 32-bit desktop apps: the user's name. The registry is rt/windows/registry.c, which both Windows
// runtimes link.
#include "../rt.h"

IMP(advapi32, GetUserNameA) { // (buffer, &size): the size with the zero
  const char *n = "player"; u32 need = (u32)strlen(n) + 1;
  if (!ARG(1) || M32(ARG(1)) < need) { if (ARG(1)) M32(ARG(1)) = need; SET_LAST_ERROR(122); RET(0); return; }
  strcpy(GSTR(ARG(0)), n); M32(ARG(1)) = need; RET(1);
}
