// SPDX-License-Identifier: GPL-2.0-or-later
// DXGI's objects (rt/dxgi.c), for the Windows runtimes' factory and swap chains (rt/windows/dxgi_swapchain.c) and
// Direct3D 11 (rt/windows/d3d11.c), and what those files share to serve a guest of either width: one source for
// base/windows-x64 and base/windows-x86.
//
// The guest's width is the base's (GUEST_BITS, rt.h): a COM object starts with a pointer of the guest's size (gptr),
// a vtable is PTR_SIZE-byte slots, a pointer in a structure is read with MP, and a 32-bit guest's method is stdcall:
// its arguments are on the stack (rt.h's ARG reads them), a 64-bit one takes two slots, and the method removes them
// when it returns, so each slot of a vtable knows how many bytes that is (the layouts, *_layout.gen.h, from
// tools/gen-d3d11-layout.py).
#pragma once
#include "rt.h"
#if GUEST_BITS == 32
typedef u32 gptr;
#else
typedef u64 gptr;
#endif
// A class of COM objects: its newest interface's methods in vtable order, the bytes of arguments a 32-bit stdcall
// caller pushed for each (`this` included), and the IIDs it answers QueryInterface for.
typedef struct { const char *cls, *iface; unsigned count; const char *const *methods; const unsigned char *bytes; unsigned iid_count; const char *const *iids; } ComLayout;
// The vtable of `l` served by `dll` ("d3d11"), in guest memory: slot i calls IMP(dll, <cls>_<method>) when the
// runtime has it, else IMP(dll, <alt>_<method>) (alt: a class whose methods others inherit, or 0), else a stub named
// "<dll>.dll!<interface>::<method>" that logs (or stops, in strict mode). A 32-bit guest's call removes its arguments
// either way.
u64 rt_com_layout_vtable(const char *dll, const ComLayout *l, const char *alt);
int rt_com_layout_has_iid(const ComLayout *l, u64 riid);   // riid (16 bytes of guest memory) is one of l's

enum { DXGI_DEVICE, DXGI_ADAPTER, DXGI_FACTORY, DXGI_SWAPCHAIN, DXGI_OUTPUT, DXGI_CLASSES };
extern const ComLayout *const rt_dxgi_layouts;   // by class (rt/dxgi_layout.gen.h)
u64 rt_dxgi_vtable(int cls);                     // dxgi.dll's vtable of a class, made once
typedef struct { gptr vtbl; u32 magic; s32 refs; u64 device; } DxgiObj;
DxgiObj *rt_dxgi_object(int cls, u64 device);    // a COM object of dxgi.dll's methods
u64 rt_dxgi_adapter(void);   // the one adapter, with a reference added
u64 rt_dxgi_device(u64 d3d_device);   // a Direct3D device's IDXGIDevice, with a reference added
u64 rt_dxgi_device_of(u64 p);         // the Direct3D device behind p when p is that IDXGIDevice, else p
// The desktop's display as an output, with a reference added, 0 when there is none (IDXGIAdapter::EnumOutputs): the
// Windows runtimes' rt/windows/dxgi_swapchain.c has it; a runtime without that file (the console's) has no outputs.
__attribute__((weak)) u64 rt_dxgi_output(u32 i);
