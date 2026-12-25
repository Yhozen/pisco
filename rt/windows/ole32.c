// SPDX-License-Identifier: GPL-2.0-or-later
// ole32's functions both Windows desktop runtimes answer the same way: COM's task memory (the C heap), GUIDs made
// and read from text, and a PROPVARIANT cleared (moved from the 64-bit runtime's desktop.c when a 32-bit app asked
// for them: BioShock Remastered). COM's start and its classes are each runtime's own.
#include <ctype.h>
#include "../rt.h"
#define E_INVALIDARG 0x80070057u

IMP(ole32, CoTaskMemFree) { free((void *)GP(ARG(0))); }
IMP(ole32, CoTaskMemAlloc) { RET((uptr)malloc(ARG(0) ? ARG(0) : 1)); }
// (GUID *): version 4, from the runtime's random numbers
IMP(ole32, CoCreateGuid) {
  u64 g = ARG(0); for (int i = 0; i < 16; i++) M8(g + i) = (u8)rand();
  M8(g + 7) = (M8(g + 7) & 0x0F) | 0x40; M8(g + 8) = (M8(g + 8) & 0x3F) | 0x80;
  RET(0);
}
// (PROPVARIANT *): its type at 0, its value at 8; a string or a blob is the callee's CoTaskMemAlloc, freed here (as
// wasapi.c's weak one does: this one is linked when both are, and a device's name read by FMOD was left allocated)
IMP(ole32, PropVariantClear) {
  u64 v = ARG(0); if (!v) { RET(0); return; }
  u16 vt = M16(v);
  if (vt == 31 || vt == 30) free((void *)GP(MP(v + 8)));             // VT_LPWSTR, VT_LPSTR
  if (vt == 65) free((void *)GP(MP(v + 8 + PTR_SIZE)));               // VT_BLOB: size, then the bytes
  memset((void *)GP(v), 0, 8 + 2 * PTR_SIZE); RET(0);   // 16 bytes in a 32-bit app, 24 in a 64-bit one
}
// (text, &CLSID): "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" read; no text is CLSID_NULL. Anything else would be a
// ProgID, which the registry here does not list: CO_E_CLASSSTRING, as Windows answers for one it does not know
IMP(ole32, CLSIDFromString) {
  u64 s = ARG(0), g = ARG(1); u8 b[16] = {0}; int ok = 1;
  if (!g) { RET(E_INVALIDARG); return; }
  if (s && M16(s)) {
    static const u8 at[16] = {1, 3, 5, 7, 10, 12, 15, 17, 20, 22, 25, 27, 29, 31, 33, 35};   // each byte's two digits, as text
    ok = M16(s) == '{' && M16(s + 2 * 37) == '}' && M16(s + 2 * 38) == 0;
    for (int i = 0; ok && i < 37; i++) {
      u16 ch = M16(s + 2 * i); int dash = i == 9 || i == 14 || i == 19 || i == 24;
      if (i && (dash ? ch != '-' : !(ch < 128 && isxdigit(ch)))) ok = 0;
    }
    for (int i = 0; ok && i < 16; i++) { char h[3] = {(char)M16(s + 2 * at[i]), (char)M16(s + 2 * at[i] + 2), 0}; b[i] = (u8)strtoul(h, 0, 16); }
    // Data1, Data2 and Data3 are little-endian numbers; the last eight bytes are as written
    u8 o[16] = {b[3], b[2], b[1], b[0], b[5], b[4], b[7], b[6]}; memcpy(o + 8, b + 8, 8); memcpy(b, o, 16);
  }
  if (!ok) { memset((void *)GP(g), 0, 16); RET(0x800401F3u); return; }   // CO_E_CLASSSTRING
  memcpy((void *)GP(g), b, 16); RET(0);
}
// (CLSID *, &text): the same text made, in upper-case digits, in CoTaskMemAlloc's memory
IMP(ole32, StringFromCLSID) {
  u64 g = ARG(0); char t[40];
  if (!g || !ARG(1)) { RET(E_INVALIDARG); return; }
  snprintf(t, sizeof t, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", M32(g), M16(g + 4), M16(g + 6), M8(g + 8), M8(g + 9),
           M8(g + 10), M8(g + 11), M8(g + 12), M8(g + 13), M8(g + 14), M8(g + 15));
  u64 w = (uptr)malloc(2 * 39); for (int i = 0; i < 39; i++) M16(w + 2 * i) = (u8)t[i];
  MP(ARG(1)) = w; RET(0);
}
// (text, &IID): as CLSIDFromString, but an interface's id has no other name: E_INVALIDARG for any other text
IMP(ole32, IIDFromString) { imp_ole32_CLSIDFromString(c); if ((u32)R[RAX]) RET(E_INVALIDARG); }
// (GUID *, text, characters): StringFromCLSID's text in the caller's buffer: 39 characters with its zero, or 0 when they do not fit
IMP(ole32, StringFromGUID2) {
  u64 g = ARG(0), out = ARG(1); char t[40]; if (!g || !out || (s32)ARG(2) < 39) { RET(0); return; }
  snprintf(t, sizeof t, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", M32(g), M16(g + 4), M16(g + 6), M8(g + 8), M8(g + 9),
           M8(g + 10), M8(g + 11), M8(g + 12), M8(g + 13), M8(g + 14), M8(g + 15));
  for (int i = 0; i < 39; i++) M16(out + 2 * i) = (u8)t[i];
  RET(39);
}
