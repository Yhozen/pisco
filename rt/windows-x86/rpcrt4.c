// SPDX-License-Identifier: GPL-2.0-or-later
// rpcrt4 for 32-bit desktop apps: a UUID as text (a crash reporter names its reports with one).
#include "../rt.h"

// (UUID *, &text): the 36 characters, lower-case, in memory RpcStringFree frees: RPC_S_OK
IMP(rpcrt4, UuidToStringA) {
  static const u8 none[16]; const u8 *u = ARG(0) ? (const u8 *)GP(ARG(0)) : none; char *t = malloc(37);
  if (!t) { RET(1734); return; }   // RPC_S_OUT_OF_MEMORY
  u32 a; u16 b[2]; memcpy(&a, u, 4); memcpy(b, u + 4, 4);
  snprintf(t, 37, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", a, b[0], b[1], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
  M32(ARG(1)) = (u32)(uptr)t; RET(0);
}
IMP(rpcrt4, RpcStringFreeA) { u64 p = ARG(0); if (p) { free((void *)GP(M32(p))); M32(p) = 0; } RET(0); }   // (&text)
