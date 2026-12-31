// SPDX-License-Identifier: GPL-2.0-or-later
// ole32 for 64-bit programs, besides COM's start and its classes (wic.c): who may call what, and data taken from a
// clipboard or a drag given back.
#include "../rt.h"
#define E_INVALIDARG 0x80070057u

// Who may call this process's objects, and who a proxy calls as: every object is in this process, so there is no one to
// check and no proxy. CoInitializeSecurity can be called once: RPC_E_TOO_LATE after that
IMP(ole32, CoInitializeSecurity) { static int done; RET(__atomic_exchange_n(&done, 1, __ATOMIC_RELAXED) ? 0x80010119u : 0); }
IMP(ole32, CoSetProxyBlanket) { RET(ARG(0) ? 0 : E_INVALIDARG); }
// (STGMEDIUM *: its kind, what it holds (+8), who releases it or 0 (+16)): a stream or a storage is released and a file's
// name freed whoever owns it; a memory block or a bitmap is freed only when nobody does, else the owner is released
void imp_kernel32_GlobalFree(Cpu *c), imp_gdi32_DeleteObject(Cpu *c);
IMP(ole32, ReleaseStgMedium) {
  u64 m = ARG(0); if (!m) return;
  u32 kind = M32(m); u64 held = M64(m + 8), owner = M64(m + 16);
  M32(m) = 0; M64(m + 8) = 0; M64(m + 16) = 0;
  if (held && (kind == 4 || kind == 8)) rt_guest_call(c, MP(MP(held) + 16), held, 0, 0, 0);
  else if (held && kind == 2) free((void *)GP(held));   // TYMED_FILE: the name, CoTaskMemAlloc's
  else if (held && !owner && kind == 1) { R[RCX] = held; imp_kernel32_GlobalFree(c); }
  else if (held && !owner && kind == 16) { R[RCX] = held; imp_gdi32_DeleteObject(c); }
  if (owner) rt_guest_call(c, MP(MP(owner) + 16), owner, 0, 0, 0);
}

// CoCreateFreeThreadedMarshaler(outer or 0, &IUnknown): the object an app gives its own objects so that any thread may use
// their pointers as they are, which is so for every pointer here (no apartments). Its IMarshal's methods are what COM itself
// calls, so nothing calls them; one that does stops the run by its name
static u32 *marshaler_refs(u64 o) { return (u32 *)GP(o + 8); }
IMP(ole32, FreeMarshaler_QueryInterface) { // IUnknown, IMarshal
  u64 iid = ARG(1), out = ARG(2); if (!iid || !out) { RET(0x80004003u); return; }
  int known = (M32(iid) == 0 || M32(iid) == 3) && M32(iid + 4) == 0 && M32(iid + 8) == 0xC0 && M32(iid + 12) == 0x46000000u;
  M64(out) = known ? ARG(0) : 0; if (known) __atomic_add_fetch(marshaler_refs(ARG(0)), 1, __ATOMIC_SEQ_CST); RET(known ? 0 : 0x80004002u);
}
IMP(ole32, FreeMarshaler_AddRef) { RET(__atomic_add_fetch(marshaler_refs(ARG(0)), 1, __ATOMIC_SEQ_CST)); }
IMP(ole32, FreeMarshaler_Release) { u32 n = __atomic_sub_fetch(marshaler_refs(ARG(0)), 1, __ATOMIC_SEQ_CST); if (!n) free((void *)GP(ARG(0))); RET(n); }
IMP(ole32, CoCreateFreeThreadedMarshaler) {
  static u64 vt; static const char *const names[] = {"QueryInterface", "AddRef", "Release", "GetUnmarshalClass", "GetMarshalSizeMax", "MarshalInterface", "UnmarshalInterface", "ReleaseMarshalData", "DisconnectObject"};
  if (!ARG(1)) { RET(E_INVALIDARG); return; }
  if (!vt) vt = rt_com_vtable("ole32", "FreeMarshaler_", names, 9);
  u64 *o = calloc(2, 8); o[0] = vt; *(u32 *)&o[1] = 1; M64(ARG(1)) = (uptr)o; RET(0);
}
