// SPDX-License-Identifier: GPL-2.0-or-later
// ole32 for Windows desktop apps: COM starts and stops, and the classes registered are WMI's locator (wmi.c) and, when
// the app has those libraries, DirectSound's (dsound.c), DirectInput 8's (dinput8.c) and XAudio2 2.7's (xaudio2_7.c):
// CoCreateInstance makes the device or the object, which the app then initialises (IDirectSound8::Initialize,
// IXAudio2::Initialize). Every other class is not registered: the caller's fallback runs, as on a machine without it (an
// app that asks for Core Audio's device enumerator finds none, as on Windows XP).
#include "../rt.h"

#define S_OK 0u
#define E_POINTER 0x80004003u
#define CO_E_CLASSSTRING 0x800401F3u
#define REGDB_E_CLASSNOTREG 0x80040154u
IMP(ole32, CoInitialize) { RET(S_OK); }
IMP(ole32, CoInitializeEx) { RET(S_OK); }
IMP(ole32, CoUninitialize) {}
IMP(ole32, OleInitialize) { RET(S_OK); }
IMP(ole32, OleUninitialize) {}
// Drag and drop: nothing is ever dragged onto a window here, so the target is not kept (nor held)
IMP(ole32, RegisterDragDrop) { RET(ARG(1) ? S_OK : 0x80070057u); }   // (window, IDropTarget *)
IMP(ole32, RevokeDragDrop) { RET(S_OK); }
// dsound.c, in an app that has it: the object for CLSID_DirectSound or CLSID_DirectSound8 and the interface asked for
__attribute__((weak)) u32 rt_dsound_class(Cpu *c, u64 clsid, u64 iid, u64 out);
__attribute__((weak)) u32 rt_dinput8_class(u64 clsid, u64 iid, u64 out);   // dinput8.c: CLSID_DirectInput8's
__attribute__((weak)) u32 rt_xaudio2_class(u64 clsid, u64 iid, u64 out);   // xaudio2_7.c, in an app that has it
u32 rt_wmi_class(u64 clsid, u64 iid, u64 out);   // wmi.c: the object for CLSID_WbemLocator
IMP(ole32, CoSetProxyBlanket) { RET(S_OK); }     // who a proxy calls as: every object is in this process
IMP(ole32, CoCreateInstance) { // (clsid, outer, context, iid, &object)
  if (!ARG(4)) { RET(E_POINTER); return; }
  MP(ARG(4)) = 0;
  if (rt_dsound_class && ARG(0)) { u32 hr = rt_dsound_class(c, ARG(0), ARG(3), ARG(4)); if (hr != REGDB_E_CLASSNOTREG) { RET(hr); return; } }
  if (rt_dinput8_class && ARG(0)) { u32 hr = rt_dinput8_class(ARG(0), ARG(3), ARG(4)); if (hr != REGDB_E_CLASSNOTREG) { RET(hr); return; } }
  if (rt_xaudio2_class && ARG(0)) { u32 hr = rt_xaudio2_class(ARG(0), ARG(3), ARG(4)); if (hr != REGDB_E_CLASSNOTREG) { RET(hr); return; } }
  if (ARG(0)) { u32 hr = rt_wmi_class(ARG(0), ARG(3), ARG(4)); if (hr != REGDB_E_CLASSNOTREG) { RET(hr); return; } }
  if (rt_trace && ARG(0)) { const u8 *g = (const u8 *)GP(ARG(0)); rt_log("ole32: CoCreateInstance of a class not registered here ({%08x-...})", g[0] | g[1] << 8 | g[2] << 16 | (u32)g[3] << 24); }
  RET(REGDB_E_CLASSNOTREG);
}
// The memory COM hands out (CoTaskMemAlloc, CoTaskMemFree), PropVariantClear and CLSIDFromString are the shared file's
// (rt/windows/ole32.c: the 64-bit runtime answers them the same way)
IMP(ole32, CoTaskMemRealloc) { RET((uptr)realloc(ARG(0) ? (void *)GP(ARG(0)) : 0, ARG(1) ? ARG(1) : 1)); }
