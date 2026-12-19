// SPDX-License-Identifier: GPL-2.0-or-later
// Media Foundation's DXGI device manager (IMFDXGIDeviceManager, mfplat.dll), which console apps reset with the
// D3D12.X device (it was part of rt/gdk/dxgi.c: DXGI's device and adapter are now rt/dxgi.c, for every Windows
// runtime).
#include "rt.h"

#define S_OK 0
#define E_NOINTERFACE 0x80004002u
#define E_INVALIDARG 0x80070057u
#define E_POINTER 0x80004003u

// ---- MFPlat: the DXGI device manager (IMFDXGIDeviceManager) and its console reset ----
typedef struct { u64 vtbl; u32 magic; s32 refs; u32 token; u64 device; } MfManager;
#define MFMAGIC 0x4D464D47u
IMP(mfplat, MFStartup) { RET(S_OK); }
IMP(mfplat, MFShutdown) { RET(S_OK); }
IMP(mfplat, MFCreateDXGIDeviceManager) { // (&reset token, &manager)
  static const char *const names[] = {"QueryInterface", "AddRef", "Release", "CloseDeviceHandle", "GetVideoService", "LockDevice", "OpenDeviceHandle", "ResetDevice", "TestDevice", "UnlockDevice"};
  static u64 vt; static u32 next = 0x5357;
  if (!ARG(0) || !ARG(1)) { RET(E_POINTER); return; }
  if (!vt) vt = rt_com_vtable("mfplat", "Manager_", names, 10);
  MfManager *m = calloc(1, sizeof *m); m->vtbl = vt; m->magic = MFMAGIC; m->refs = 1; m->token = next++;
  M32(ARG(0)) = m->token; M64(ARG(1)) = (uptr)m; RET(S_OK);
}
static MfManager *mgr(u64 p) { MfManager *m = (MfManager *)GP(p); return p && m->magic == MFMAGIC ? m : 0; }
static void reset(Cpu *c) { MfManager *m = mgr(ARG(0)); if (!m || !ARG(1) || (u32)ARG(2) != m->token) { RET(E_INVALIDARG); return; } m->device = ARG(1); RET(S_OK); }
IMP(mfplat, MFResetDXGIDeviceManagerX) { reset(c); } // (manager, device, token)
IMP(mfplat, Manager_ResetDevice) { reset(c); }
IMP(mfplat, Manager_QueryInterface) { if (ARG(2)) { M64(ARG(2)) = ARG(0); mgr(ARG(0))->refs++; } RET(S_OK); }
IMP(mfplat, Manager_AddRef) { RET(++mgr(ARG(0))->refs); }
IMP(mfplat, Manager_Release) { MfManager *m = mgr(ARG(0)); if (!m) { RET(0); return; } s32 r = --m->refs; if (!r) { m->magic = 0; free(m); } RET(r < 0 ? 0 : r); }
// a device handle names the manager's device; 0x887A0001 (MF_E_DXGI_DEVICE_NOT_INITIALIZED) without one
IMP(mfplat, Manager_OpenDeviceHandle) { MfManager *m = mgr(ARG(0)); if (!m || !ARG(1)) { RET(E_POINTER); return; } if (!m->device) { RET(0xC00D36D8u); return; } M64(ARG(1)) = 0x4D460001ull; RET(S_OK); }
IMP(mfplat, Manager_CloseDeviceHandle) { RET(ARG(1) == 0x4D460001ull ? S_OK : E_INVALIDARG); }
IMP(mfplat, Manager_TestDevice) { MfManager *m = mgr(ARG(0)); RET(m && m->device && ARG(1) == 0x4D460001ull ? S_OK : E_INVALIDARG); }
IMP(mfplat, Manager_LockDevice) { MfManager *m = mgr(ARG(0)); if (!m || !m->device) { RET(E_INVALIDARG); return; } if (ARG(3)) M64(ARG(3)) = m->device; RET(S_OK); }
IMP(mfplat, Manager_UnlockDevice) { RET(S_OK); }
IMP(mfplat, Manager_GetVideoService) { if (ARG(3)) M64(ARG(3)) = 0; RET(E_NOINTERFACE); }
