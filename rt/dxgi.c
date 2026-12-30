// SPDX-License-Identifier: GPL-2.0-or-later
// DXGI's objects every Windows-family runtime uses: a Direct3D device's IDXGIDevice (QueryInterface on the device:
// D3D12.X's on the console, Direct3D 12's and 11's on the desktop), its adapter (GetDesc with the device's LUID) and
// the vtables of dxgi.dll's classes, for a guest of either width (dxgi.h). No outputs unless a runtime has its display
// as one (rt_dxgi_output: otherwise the page's canvas is the display). A Windows desktop title's factory, outputs and
// swap chains are rt/windows/dxgi_swapchain.c; Media Foundation's device manager is rt/gdk/mfplat.c.
#include "rt.h"
#include "dxgi.h"
#include "dxgi_layout.gen.h"

#define S_OK 0
#define E_NOINTERFACE 0x80004002u
#define E_INVALIDARG 0x80070057u
#define E_POINTER 0x80004003u
#define DXGI_ERROR_NOT_FOUND 0x887A0002u
#define DXGI_ERROR_INVALID_CALL 0x887A0001u

// rt/gdk/d3d12.c, in the runtimes that have Direct3D 12 (the 64-bit ones): elsewhere there is no such function
__attribute__((weak)) int rt_d3d12_is_device_iid(u64 riid);
int (*rt_dxgi_device_iid_hook)(u64 riid); // a Windows runtime's Direct3D 11 device (rt/windows/d3d11.c), when there is one
static int iid(u64 riid, u32 a, u16 b, u16 c2, u64 d) {
  u8 g[16]; memcpy(g, &a, 4); memcpy(g + 4, &b, 2); memcpy(g + 6, &c2, 2);
  for (int i = 0; i < 8; i++) g[8 + i] = (u8)(d >> (56 - 8 * i));
  return riid && !memcmp((void *)GP(riid), g, 16);
}
#define DMAGIC 0x44584749u
// ---- vtables from a layout (dxgi.h): Direct3D 11's and DXGI's ----
u64 rt_method_import(const char *dll, const char *name);   // process.c: an IMP by name, 0 when the runtime has none
void rt_import_set_pop(u64 addr, int bytes);               // process.c: the bytes a 32-bit guest's call of it removes
static pthread_mutex_t layout_lock = PTHREAD_MUTEX_INITIALIZER;
u64 rt_com_layout_vtable(const char *dll, const ComLayout *l, const char *alt) {
  void *vt = calloc(l->count, PTR_SIZE);
  for (unsigned i = 0; i < l->count; i++) {
    char n[200]; snprintf(n, sizeof n, "%s_%s", l->cls, l->methods[i]);
    u64 a = rt_method_import(dll, n);
    if (!a && alt) { snprintf(n, sizeof n, "%s_%s", alt, l->methods[i]); a = rt_method_import(dll, n); }
    if (!a) { snprintf(n, sizeof n, "%s.dll!%s::%s", dll, l->iface, l->methods[i]); a = rt_stub_import(n); }
    if (PTR_SIZE == 4) rt_import_set_pop(a, l->bytes[i]);
    MP((uptr)vt + PTR_SIZE * i) = a;
  }
  return (uptr)vt;
}
static int guid_text(const char *s, u8 out[16]) {
  unsigned a, b, c2, d[8];
  if (sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &a, &b, &c2, &d[0], &d[1], &d[2], &d[3], &d[4], &d[5], &d[6], &d[7]) != 11) return 0;
  memcpy(out, &a, 4); u16 bb = (u16)b, cc = (u16)c2; memcpy(out + 4, &bb, 2); memcpy(out + 6, &cc, 2);
  for (int i = 0; i < 8; i++) out[8 + i] = (u8)d[i];
  return 1;
}
int rt_com_layout_has_iid(const ComLayout *l, u64 riid) {
  u8 g[16]; if (!riid) return 0;
  for (unsigned i = 0; i < l->iid_count; i++) if (guid_text(l->iids[i], g) && !memcmp((void *)GP(riid), g, 16)) return 1;
  return 0;
}
const ComLayout *const rt_dxgi_layouts = dxgi_layouts;
u64 rt_dxgi_vtable(int cls) {
  static u64 vt[DXGI_CLASSES];
  pthread_mutex_lock(&layout_lock);
  if (!vt[cls]) vt[cls] = rt_com_layout_vtable("dxgi", &dxgi_layouts[cls], 0);
  pthread_mutex_unlock(&layout_lock);
  return vt[cls];
}
static DxgiObj *dev_obj, *adapter_obj;
DxgiObj *rt_dxgi_object(int cls, u64 device) {
  DxgiObj *o = calloc(1, sizeof *o); o->vtbl = (gptr)rt_dxgi_vtable(cls); o->magic = DMAGIC; o->refs = 1; o->device = device;
  return o;
}
u64 rt_dxgi_device(u64 d3d_device) {
  if (!dev_obj) dev_obj = rt_dxgi_object(DXGI_DEVICE, d3d_device);
  dev_obj->refs++;
  return (uptr)dev_obj;
}
u64 rt_dxgi_device_of(u64 p) { return dev_obj && p == (uptr)dev_obj ? dev_obj->device : p; }
u64 rt_dxgi_adapter(void) {
  if (!adapter_obj) adapter_obj = rt_dxgi_object(DXGI_ADAPTER, 0);
  adapter_obj->refs++;
  return (uptr)adapter_obj;
}
static DxgiObj *self_of(Cpu *c) { return (DxgiObj *)GP(ARG(0)); }
IMP(dxgi, Device_QueryInterface) {
  DxgiObj *o = self_of(c); u64 riid = ARG(1), ppv = ARG(2);
  if (!ppv) { RET(E_POINTER); return; }
  if (rt_d3d12_is_device_iid && rt_d3d12_is_device_iid(riid)) { MP(ppv) = o->device; RET(S_OK); return; } // back to the D3D12 device itself
  if (rt_dxgi_device_iid_hook && rt_dxgi_device_iid_hook(riid)) { MP(ppv) = o->device; RET(S_OK); return; } // or the D3D11 one
  if (iid(riid, 0x00000000, 0, 0, 0xC000000000000046ull) || iid(riid, 0xaec22fb8, 0x76f3, 0x4639, 0x9be028eb43a67a2eull) || iid(riid, 0x54ec77fa, 0x1377, 0x44e6, 0x8c3288fd5f44c84cull) || iid(riid, 0x77db970f, 0x6276, 0x48ba, 0xba28070143b4392cull)) { o->refs++; MP(ppv) = ARG(0); RET(S_OK); return; }
  MP(ppv) = 0; RET(E_NOINTERFACE);
}
IMP(dxgi, Device_AddRef) { RET(++self_of(c)->refs); }
IMP(dxgi, Device_Release) { DxgiObj *o = self_of(c); RET(o->refs > 1 ? --o->refs : 1); } // the device's own: kept
IMP(dxgi, Device_GetParent) { if (ARG(2)) MP(ARG(2)) = rt_dxgi_adapter(); RET(S_OK); }
IMP(dxgi, Device_GetAdapter) { if (!ARG(1)) { RET(E_INVALIDARG); return; } MP(ARG(1)) = rt_dxgi_adapter(); RET(S_OK); }
IMP(dxgi, Device_SetGPUThreadPriority) { RET(S_OK); }
IMP(dxgi, Device_GetGPUThreadPriority) { if (ARG(1)) M32(ARG(1)) = 0; RET(S_OK); }
// (frames, 1 to 16; 0 is the default again): kept for GetMaximumFrameLatency. The page shows a frame when it is presented
static u32 frame_latency = 2;
IMP(dxgi, Device_SetMaximumFrameLatency) { u32 n = (u32)ARG(1); if (n > 16) { RET(DXGI_ERROR_INVALID_CALL); return; } frame_latency = n ? n : 2; RET(S_OK); }
IMP(dxgi, Device_GetMaximumFrameLatency) { if (ARG(1)) M32(ARG(1)) = frame_latency; RET(S_OK); }
IMP(dxgi, Device_SetPrivateData) { RET(S_OK); }
IMP(dxgi, Device_GetPrivateData) { RET(DXGI_ERROR_NOT_FOUND); }
IMP(dxgi, Adapter_QueryInterface) {
  u64 riid = ARG(1), ppv = ARG(2); if (!ppv) { RET(E_POINTER); return; }
  // IUnknown, IDXGIObject, IDXGIAdapter, IDXGIAdapter1 to 4 (the vtable is IDXGIAdapter4's)
  if (iid(riid, 0x00000000, 0, 0, 0xC000000000000046ull) || iid(riid, 0xaec22fb8, 0x76f3, 0x4639, 0x9be028eb43a67a2eull) || iid(riid, 0x2411e7e1, 0x12ac, 0x4ccf, 0xbd149798e8534dc0ull) || iid(riid, 0x29038f61, 0x3839, 0x4626, 0x91fd086879011a05ull)
      || iid(riid, 0x0aa1ae0a, 0xfa0e, 0x4b84, 0x8644e05ff8e5acb5ull) || iid(riid, 0x645967a4, 0x1392, 0x4310, 0xa7988053ce3e93fdull) || iid(riid, 0x3c8d99d1, 0x4fbf, 0x4181, 0xa82caf66bf7bd24eull)) { self_of(c)->refs++; MP(ppv) = ARG(0); RET(S_OK); return; }
  MP(ppv) = 0; RET(E_NOINTERFACE);
}
IMP(dxgi, Adapter_AddRef) { RET(++self_of(c)->refs); }
IMP(dxgi, Adapter_Release) { DxgiObj *o = self_of(c); RET(o->refs > 1 ? --o->refs : 1); }
// (index, &output): the runtime's display when it has one (rt_dxgi_output, dxgi.h); else none, the canvas is not a DXGI output
IMP(dxgi, Adapter_EnumOutputs) {
  u64 o = rt_dxgi_output ? rt_dxgi_output((u32)ARG(1)) : 0;
  if (ARG(2)) MP(ARG(2)) = o;
  RET(o && ARG(2) ? S_OK : DXGI_ERROR_NOT_FOUND);
}
// The adapter's own video memory. A desktop's (a runtime with rt_dxgi_output) is what the host says for a 64-bit program, or a fixed
// figure where it says none, as WebGPU does not: 4 GiB; and 1 GiB for a 32-bit one, which may keep it as a signed number. A game sizes
// its texture streaming by it: with none, BioShock Remastered's budget is 0 and its textures stay at 64 texels; with 4 GiB
// Gothic 1 Remake's stay blurred at its "High" settings. The console's: none, its memory is shared
__attribute__((weak)) u32 rt_gpu_memory(void);
static u64 own_memory(void) {
  if (!rt_dxgi_output || PTR_SIZE == 4) return rt_dxgi_output ? 1ull << 30 : 0;
  u64 told = rt_gpu_memory ? rt_gpu_memory() : 0; return told ? told << 20 : 4ull << 30;
}
// DXGI_ADAPTER_DESC(1): description (128 UTF-16 units), four ids, three memory sizes (SIZE_T: the guest's width), the
// LUID (the device's), then DESC1's flags. Returns where the flags are.
static u64 adapter_desc(Cpu *c) {
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return 0; }
  u64 luid = d + 272 + 3 * PTR_SIZE;
  memset((void *)GP(d), 0, (size_t)(luid + 8 - d));
  const char *name = rt_dxgi_output ? "pisco WebGPU" : "pisco WebGPU (D3D12.X)";
  for (int i = 0; name[i]; i++) M16(d + 2 * i) = (u8)name[i];
  // vendor and device: a PC's card has both, and Metro Exodus takes a Direct3D 12 adapter whose device is 0 for none. WebGPU
  // does not tell the card's. These are nobody's: a game that knows a maker's cards takes its way for an unknown one
  if (rt_dxgi_output) { M32(d + 256) = 0x5357; M32(d + 260) = 0x5357; }
  // dedicated video memory; dedicated system memory: none; shared system memory: the console's (all a 32-bit SIZE_T holds, there)
  u64 shared = 13824ull << 20;
  MP(d + 272) = own_memory(); MP(d + 272 + PTR_SIZE) = 0; MP(d + 272 + 2 * PTR_SIZE) = PTR_SIZE == 4 && shared > 0xFFFFFFFFu ? 0xFFFFFFFFu : shared;
  M32(luid) = 0x5357; M32(luid + 4) = 0;                            // Device_GetAdapterLuid's LUID
  RET(S_OK);
  return luid + 8;
}
IMP(dxgi, Adapter_GetDesc) { adapter_desc(c); }
IMP(dxgi, Adapter_GetDesc1) { u64 f = adapter_desc(c); if (f) M32(f) = 0; } // flags: a hardware adapter
IMP(dxgi, Adapter_GetDesc2) { u64 f = adapter_desc(c); if (f) { M32(f) = 0; M32(f + 4) = 0; M32(f + 8) = 0; } }
IMP(dxgi, Adapter_GetDesc3) { u64 f = adapter_desc(c); if (f) { M32(f) = 0; M32(f + 4) = 0; M32(f + 8) = 0; } }
IMP(dxgi, Adapter_QueryVideoMemoryInfo) {   // (node, segment group, &info): budget (the adapter's own memory; the console's 4 GiB), usage, available, reserved
  u64 o = ARG(3), n = own_memory() ? own_memory() : 4ull << 30; if (!o) { RET(E_INVALIDARG); return; }
  M64(o) = n; M64(o + 8) = 0; M64(o + 16) = n; M64(o + 24) = 0; RET(S_OK);
}
IMP(dxgi, Adapter_SetVideoMemoryReservation) { RET(S_OK); }
// (event, &cookie) and (cookie): the budget told above never changes, so the event is never set
IMP(dxgi, Adapter_RegisterVideoMemoryBudgetChangeNotificationEvent) {
  static u32 cookies;
  if (!ARG(1) || !ARG(2)) { RET(DXGI_ERROR_INVALID_CALL); return; }
  M32(ARG(2)) = __atomic_add_fetch(&cookies, 1, __ATOMIC_RELAXED); RET(S_OK);
}
IMP(dxgi, Adapter_UnregisterVideoMemoryBudgetChangeNotification) { RET(0); }   // (returns nothing)

IMP(dxgi, Adapter_CheckInterfaceSupport) { RET(0x887A0004u); }
