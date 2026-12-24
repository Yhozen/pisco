// SPDX-License-Identifier: GPL-2.0-or-later
// ole32 for 64-bit programs, besides COM's start and its classes (wic.c): who may call what, and data taken from a
// clipboard or a drag given back.
#include "../rt.h"
#define E_INVALIDARG 0x80070057u

// Who may call this process's objects, and who a proxy calls as: every object is in this process, so there is no one to
// check and no proxy. CoInitializeSecurity can be called once: RPC_E_TOO_LATE after that
IMP(ole32, CoInitializeSecurity) { static int done; RET(__atomic_exchange_n(&done, 1, __ATOMIC_RELAXED) ? 0x80010119u : 0); }
IMP(ole32, CoSetProxyBlanket) { RET(ARG(0) ? 0 : E_INVALIDARG); }
// (STGMEDIUM *: its kind, what it holds (+8), who releases it or 0 (+16)): a memory block is freed, a stream or a storage released
void imp_kernel32_GlobalFree(Cpu *c);
IMP(ole32, ReleaseStgMedium) {
  u64 m = ARG(0); if (!m) return;
  u32 kind = M32(m); u64 held = M64(m + 8), owner = M64(m + 16);
  if (owner) rt_guest_call(c, MP(MP(owner) + 16), owner, 0, 0, 0);
  else if (held && kind == 1) { R[RCX] = held; imp_kernel32_GlobalFree(c); }
  else if (held && (kind == 4 || kind == 8)) rt_guest_call(c, MP(MP(held) + 16), held, 0, 0, 0);
  else if (held && kind == 2) free((void *)GP(held));   // TYMED_FILE: the name, CoTaskMemAlloc's
  M32(m) = 0; M64(m + 8) = 0; M64(m + 16) = 0;
}
