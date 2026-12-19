// SPDX-License-Identifier: GPL-2.0-or-later
// ole32 for Windows desktop apps: COM starts and stops, and the only classes registered are DirectSound's, when the
// app has that library (dsound.c): CoCreateInstance makes its device, which the app then initialises
// (IDirectSound8::Initialize). Every other class is not registered: the caller's fallback runs, as on a machine
// without it (the DirectX SDK's check for XInput pads asks WMI; an app that asks for Core Audio's device enumerator
// finds none, as on Windows XP).
#include "../rt.h"

#define S_OK 0u
#define E_POINTER 0x80004003u
#define CO_E_CLASSSTRING 0x800401F3u
#define REGDB_E_CLASSNOTREG 0x80040154u
IMP(ole32, CoInitialize) { RET(S_OK); }
IMP(ole32, CoInitializeEx) { RET(S_OK); }
IMP(ole32, CoUninitialize) {}
// dsound.c, in an app that has it: the object for CLSID_DirectSound or CLSID_DirectSound8 and the interface asked for
__attribute__((weak)) u32 rt_dsound_class(Cpu *c, u64 clsid, u64 iid, u64 out);
IMP(ole32, CoCreateInstance) { // (clsid, outer, context, iid, &object)
  if (!ARG(4)) { RET(E_POINTER); return; }
  MP(ARG(4)) = 0;
  if (rt_dsound_class && ARG(0)) { u32 hr = rt_dsound_class(c, ARG(0), ARG(3), ARG(4)); if (hr != REGDB_E_CLASSNOTREG) { RET(hr); return; } }
  if (rt_trace && ARG(0)) { const u8 *g = (const u8 *)GP(ARG(0)); rt_log("ole32: CoCreateInstance of a class not registered here ({%08x-...})", g[0] | g[1] << 8 | g[2] << 16 | (u32)g[3] << 24); }
  RET(REGDB_E_CLASSNOTREG);
}
// The memory COM hands out, and PROPVARIANT's (its type at 0, its value at 8; strings and blobs are CoTaskMemAlloc's)
IMP(ole32, CoTaskMemAlloc) { RET((uptr)malloc(ARG(0) ? ARG(0) : 1)); }
IMP(ole32, CoTaskMemFree) { if (ARG(0)) free((void *)GP(ARG(0))); }
IMP(ole32, CoTaskMemRealloc) { RET((uptr)realloc(ARG(0) ? (void *)GP(ARG(0)) : 0, ARG(1) ? ARG(1) : 1)); }
IMP(ole32, PropVariantClear) {
  u64 v = ARG(0); if (!v) { RET(S_OK); return; }
  u16 vt = M16(v);
  if ((vt == 31 || vt == 30) && M32(v + 8)) free((void *)GP(M32(v + 8)));    // VT_LPWSTR, VT_LPSTR
  if (vt == 65 && M32(v + 12)) free((void *)GP(M32(v + 12)));                // VT_BLOB: size, then the bytes
  memset((void *)GP(v), 0, 16); RET(S_OK);
}
// "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" (UTF-16) -> the 16 bytes of the GUID; ProgIDs are not registered either
IMP(ole32, CLSIDFromString) {
  u64 s = ARG(0), out = ARG(1);
  if (!out) { RET(E_POINTER); return; }
  char t[40] = {0};
  for (int i = 0; s && i < 38; i++) { u16 ch = M16(s + 2 * i); if (!ch || ch > 127) break; t[i] = (char)ch; }
  unsigned v[11];
  if (strlen(t) != 38 || t[0] != '{' || t[37] != '}' || sscanf(t, "{%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10]) != 11) {
    memset((void *)GP(out), 0, 16); RET(CO_E_CLASSSTRING); return;
  }
  M32(out) = v[0]; M16(out + 4) = (u16)v[1]; M16(out + 6) = (u16)v[2];
  for (int i = 0; i < 8; i++) M8(out + 8 + i) = (u8)v[3 + i];
  RET(S_OK);
}
