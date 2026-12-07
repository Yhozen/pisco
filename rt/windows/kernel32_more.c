// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32's small functions both Windows desktop runtimes answer the same way (moved from the 32-bit runtime's
// kernel32_desktop.c when 64-bit apps asked for them: Microsoft's d3dcompiler_47.dll).
#include <strings.h>
#include "../rt.h"

// A private heap is the process heap under another name: HeapAlloc and HeapFree take any heap handle
IMP(kernel32, HeapCreate) { RET((uptr)calloc(1, 64)); }
IMP(kernel32, HeapDestroy) { RET(1); }
IMP(kernel32, lstrcmpiA) { int r = strcasecmp(GSTR(ARG(0)), GSTR(ARG(1))); RET((u32)(r < 0 ? -1 : r > 0)); }
// (text, out, characters): no variables are set, so the text is copied as it is; the length with its terminator
IMP(kernel32, ExpandEnvironmentStringsA) {
  const char *s = GSTR(ARG(0)); u32 need = (u32)strlen(s) + 1;
  if (ARG(1) && (u32)ARG(2) >= need) memcpy(GSTR(ARG(1)), s, need);
  RET(need);
}
IMP(kernel32, ExpandEnvironmentStringsW) {
  u64 s = ARG(0); u32 need = 1; while (M16(s + 2ull * (need - 1))) need++;
  if (ARG(1) && (u32)ARG(2) >= need) memcpy((void *)GP(ARG(1)), (void *)GP(s), 2ull * need);
  RET(need);
}
