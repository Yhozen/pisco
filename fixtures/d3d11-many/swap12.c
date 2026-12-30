// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/swap12.c: what DXGI answers a Direct3D 12 app, a 64-bit program: the factory, its adapter, a
// swap chain for a command queue made three ways (CreateSwapChainForHwnd with a size and with 0 x 0, the older
// CreateSwapChain), its descriptions, its back buffers and which one is current over eight presents (one of them
// DXGI_PRESENT_TEST, which shows nothing), ResizeBuffers, full screen asked for. Nothing is drawn. The swap chain's
// code (rt/windows/dxgi_swapchain.c) serves Direct3D 11 for both widths and Direct3D 12 for this one: these lines
// are what it answered before it was shared, but for what it could not answer then (GetHwnd, GetFullscreenDesc,
// GetParent, GetWindowAssociation, the window in GetDesc) and DXGI_PRESENT_TEST, which presented.
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>
#include <stdio.h>
static void say(const char *what, HRESULT hr) { printf("swap12: %s: %08lx\n", what, (unsigned long)hr); fflush(stdout); }
static void desc1(const char *what, IDXGISwapChain3 *sc) {
  DXGI_SWAP_CHAIN_DESC1 d; memset(&d, 0xEE, sizeof d); HRESULT hr = IDXGISwapChain3_GetDesc1(sc, &d);
  printf("swap12: %s: GetDesc1 %08lx: %ux%u format %u stereo %d samples %u/%u usage %x buffers %u scaling %u effect %u alpha %u flags %x\n", what, (unsigned long)hr, d.Width, d.Height, (unsigned)d.Format, d.Stereo, d.SampleDesc.Count, d.SampleDesc.Quality, (unsigned)d.BufferUsage, d.BufferCount, (unsigned)d.Scaling, (unsigned)d.SwapEffect, (unsigned)d.AlphaMode, d.Flags);
  DXGI_SWAP_CHAIN_DESC o; memset(&o, 0xEE, sizeof o); hr = IDXGISwapChain3_GetDesc(sc, &o);
  printf("swap12: %s: GetDesc %08lx: %ux%u refresh %u/%u format %u order %u scaling %u samples %u/%u usage %x buffers %u window %s windowed %d effect %u flags %x\n", what, (unsigned long)hr, o.BufferDesc.Width, o.BufferDesc.Height, o.BufferDesc.RefreshRate.Numerator, o.BufferDesc.RefreshRate.Denominator,
         (unsigned)o.BufferDesc.Format, (unsigned)o.BufferDesc.ScanlineOrdering, (unsigned)o.BufferDesc.Scaling, o.SampleDesc.Count, o.SampleDesc.Quality, (unsigned)o.BufferUsage, o.BufferCount, o.OutputWindow ? "set" : "null", o.Windowed, (unsigned)o.SwapEffect, o.Flags);
  for (UINT i = 0; i < d.BufferCount && i < 4; i++) {
    ID3D12Resource *r = 0; hr = IDXGISwapChain3_GetBuffer(sc, i, &IID_ID3D12Resource, (void **)&r);
    if (r) { D3D12_RESOURCE_DESC rd = ID3D12Resource_GetDesc(r); printf("swap12: %s: buffer %u: %ux%u format %u dim %u flags %x\n", what, i, (unsigned)rd.Width, rd.Height, (unsigned)rd.Format, (unsigned)rd.Dimension, (unsigned)rd.Flags); ID3D12Resource_Release(r); }
    else printf("swap12: %s: buffer %u: %08lx\n", what, i, (unsigned long)hr);
  }
  fflush(stdout);
}
int main(void) {
  WNDCLASSA wc; memset(&wc, 0, sizeof wc); wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "swap12"; RegisterClassA(&wc);
  RECT r = {0, 0, 640, 360}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "swap12", "swap12", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  RECT cr; GetClientRect(hwnd, &cr); printf("swap12: the window's client area %ldx%ld\n", cr.right, cr.bottom);
  ID3D12Device *dev = 0; say("D3D12CreateDevice", D3D12CreateDevice(0, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev));
  D3D12_COMMAND_QUEUE_DESC qd; memset(&qd, 0, sizeof qd); ID3D12CommandQueue *q = 0; say("CreateCommandQueue", ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&q));
  IDXGIFactory5 *f = 0; say("CreateDXGIFactory2 as IDXGIFactory5", CreateDXGIFactory2(0, &IID_IDXGIFactory5, (void **)&f));
  if (!f) return 1;
  IDXGIAdapter1 *ad = 0; HRESULT hr = IDXGIFactory5_EnumAdapters1(f, 0, &ad); say("EnumAdapters1(0)", hr);
  if (ad) {
    DXGI_ADAPTER_DESC1 a; memset(&a, 0, sizeof a); hr = IDXGIAdapter1_GetDesc1(ad, &a); printf("swap12: adapter: %08lx vendor %x device %x flags %x, video memory %s, a name %s\n", (unsigned long)hr, a.VendorId, a.DeviceId, a.Flags, a.DedicatedVideoMemory ? "some" : "none", a.Description[0] ? "yes" : "no");
    IDXGIOutput *o = 0; hr = IDXGIAdapter1_EnumOutputs(ad, 0, &o); say("EnumOutputs(0)", hr);
    LARGE_INTEGER v; hr = IDXGIAdapter1_CheckInterfaceSupport(ad, &IID_IDXGIDevice, &v); say("CheckInterfaceSupport(IDXGIDevice)", hr);
    IDXGIFactory1 *pf = 0; hr = IDXGIAdapter1_GetParent(ad, &IID_IDXGIFactory1, (void **)&pf); printf("swap12: the adapter's parent: %08lx, %s\n", (unsigned long)hr, pf ? "a factory" : "none"); if (pf) IDXGIFactory1_Release(pf);
  }
  IDXGIAdapter1 *ad2 = 0; say("EnumAdapters1(1)", IDXGIFactory5_EnumAdapters1(f, 1, &ad2));
  BOOL tearing = 77; hr = IDXGIFactory5_CheckFeatureSupport(f, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing); printf("swap12: tearing: %08lx %d\n", (unsigned long)hr, tearing);
  say("MakeWindowAssociation", IDXGIFactory5_MakeWindowAssociation(f, hwnd, DXGI_MWA_NO_ALT_ENTER));
  HWND assoc = (HWND)1; hr = IDXGIFactory5_GetWindowAssociation(f, &assoc); printf("swap12: GetWindowAssociation: %08lx %s\n", (unsigned long)hr, assoc == hwnd ? "ours" : assoc ? "another" : "null");

  for (int pass = 0; pass < 2; pass++) {
    const char *name = pass ? "sized 0x0, 3 buffers" : "800x450, 2 buffers";
    DXGI_SWAP_CHAIN_DESC1 d; memset(&d, 0, sizeof d);
    d.Width = pass ? 0 : 800; d.Height = pass ? 0 : 450; d.Format = pass ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = pass ? 3 : 2; d.SwapEffect = pass ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL : DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Scaling = pass ? DXGI_SCALING_NONE : DXGI_SCALING_STRETCH; d.Flags = pass ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    IDXGISwapChain1 *sc1 = 0; hr = IDXGIFactory5_CreateSwapChainForHwnd(f, (IUnknown *)q, hwnd, &d, 0, 0, &sc1); printf("swap12: %s: CreateSwapChainForHwnd %08lx\n", name, (unsigned long)hr);
    if (!sc1) continue;
    IDXGISwapChain3 *sc = 0; hr = IDXGISwapChain1_QueryInterface(sc1, &IID_IDXGISwapChain3, (void **)&sc); printf("swap12: %s: as IDXGISwapChain3 %08lx\n", name, (unsigned long)hr);
    IDXGISwapChain4 *sc4 = 0; hr = IDXGISwapChain1_QueryInterface(sc1, &IID_IDXGISwapChain4, (void **)&sc4); printf("swap12: %s: as IDXGISwapChain4 %08lx\n", name, (unsigned long)hr); if (sc4) IDXGISwapChain4_Release(sc4);
    if (!sc) continue;
    desc1(name, sc);
    HWND h = 0; hr = IDXGISwapChain3_GetHwnd(sc, &h); printf("swap12: %s: GetHwnd %08lx %s\n", name, (unsigned long)hr, h == hwnd ? "ours" : "another");
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fd; memset(&fd, 0xEE, sizeof fd); hr = IDXGISwapChain3_GetFullscreenDesc(sc, &fd); printf("swap12: %s: GetFullscreenDesc %08lx refresh %u/%u order %u scaling %u windowed %d\n", name, (unsigned long)hr, fd.RefreshRate.Numerator, fd.RefreshRate.Denominator, (unsigned)fd.ScanlineOrdering, (unsigned)fd.Scaling, fd.Windowed);
    BOOL fs = 77; IDXGIOutput *out = (IDXGIOutput *)1; hr = IDXGISwapChain3_GetFullscreenState(sc, &fs, &out); printf("swap12: %s: GetFullscreenState %08lx %d %s\n", name, (unsigned long)hr, fs, out ? "an output" : "no output");
    IDXGIFactory1 *pf = 0; hr = IDXGISwapChain3_GetParent(sc, &IID_IDXGIFactory1, (void **)&pf); printf("swap12: %s: GetParent %08lx %s\n", name, (unsigned long)hr, pf ? "a factory" : "none"); if (pf) IDXGIFactory1_Release(pf);
    ID3D12CommandQueue *dq = 0; hr = IDXGISwapChain3_GetDevice(sc, &IID_ID3D12CommandQueue, (void **)&dq); printf("swap12: %s: GetDevice as a queue %08lx %s\n", name, (unsigned long)hr, dq == q ? "ours" : dq ? "another" : "none"); if (dq) ID3D12CommandQueue_Release(dq);
    printf("swap12: %s: back buffer index", name);
    for (int i = 0; i < 7; i++) { printf(" %u", IDXGISwapChain3_GetCurrentBackBufferIndex(sc)); hr = i & 1 ? IDXGISwapChain3_Present(sc, 1, 0) : IDXGISwapChain3_Present(sc, 0, i == 4 ? DXGI_PRESENT_TEST : 0); printf(" (%08lx)", (unsigned long)hr); }
    DXGI_PRESENT_PARAMETERS pp; memset(&pp, 0, sizeof pp); hr = IDXGISwapChain3_Present1(sc, 1, 0, &pp); printf(" Present1 %08lx, then %u\n", (unsigned long)hr, IDXGISwapChain3_GetCurrentBackBufferIndex(sc));
    UINT count = 77; hr = IDXGISwapChain3_GetLastPresentCount(sc, &count); printf("swap12: %s: GetLastPresentCount %08lx %u\n", name, (unsigned long)hr, count);
    UINT lat = 77; hr = IDXGISwapChain3_GetMaximumFrameLatency(sc, &lat); printf("swap12: %s: GetMaximumFrameLatency %08lx %u\n", name, (unsigned long)hr, lat);
    hr = IDXGISwapChain3_SetMaximumFrameLatency(sc, 3); lat = 77; IDXGISwapChain3_GetMaximumFrameLatency(sc, &lat); printf("swap12: %s: SetMaximumFrameLatency(3) %08lx, then %u\n", name, (unsigned long)hr, lat);
    UINT cs = 77; hr = IDXGISwapChain3_CheckColorSpaceSupport(sc, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, &cs); printf("swap12: %s: CheckColorSpaceSupport %08lx %x; SetColorSpace1 %08lx\n", name, (unsigned long)hr, cs, (unsigned long)IDXGISwapChain3_SetColorSpace1(sc, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709));
    hr = IDXGISwapChain3_ResizeBuffers(sc, 0, 1024, 576, DXGI_FORMAT_UNKNOWN, d.Flags); printf("swap12: %s: ResizeBuffers(0, 1024x576, UNKNOWN) %08lx, index %u\n", name, (unsigned long)hr, IDXGISwapChain3_GetCurrentBackBufferIndex(sc)); desc1(name, sc);
    hr = IDXGISwapChain3_Present(sc, 1, 0);
    hr = IDXGISwapChain3_ResizeBuffers(sc, 2, 0, 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0); printf("swap12: %s: ResizeBuffers(2, 0x0, R8G8B8A8) %08lx, index %u\n", name, (unsigned long)hr, IDXGISwapChain3_GetCurrentBackBufferIndex(sc)); desc1(name, sc);
    // (the window takes the mode's size: Windows 11 prints the same line)
    { DXGI_MODE_DESC m; memset(&m, 0, sizeof m); m.Width = pass ? 640 : 960; m.Height = pass ? 360 : 540; hr = IDXGISwapChain3_ResizeTarget(sc, &m); RECT t; GetClientRect(hwnd, &t); printf("swap12: %s: ResizeTarget(%ux%u) %08lx, the client area %ldx%ld\n", name, m.Width, m.Height, (unsigned long)hr, t.right, t.bottom); }
    hr = IDXGISwapChain3_SetFullscreenState(sc, TRUE, 0); fs = 77; out = (IDXGIOutput *)1; HRESULT hr2 = IDXGISwapChain3_GetFullscreenState(sc, &fs, &out); printf("swap12: %s: SetFullscreenState(TRUE) %08lx, then %08lx %d %s\n", name, (unsigned long)hr, (unsigned long)hr2, fs, out ? "an output" : "no output");
    hr = IDXGISwapChain3_SetFullscreenState(sc, FALSE, 0); printf("swap12: %s: SetFullscreenState(FALSE) %08lx\n", name, (unsigned long)hr);
    for (int i = 0; i < 3; i++) IDXGISwapChain3_Present(sc, 1, 0);
    printf("swap12: %s: released: %lu then %lu\n", name, (unsigned long)IDXGISwapChain3_Release(sc), (unsigned long)IDXGISwapChain1_Release(sc1));
    fflush(stdout);
  }
  // the older way: IDXGIFactory::CreateSwapChain with the queue
  DXGI_SWAP_CHAIN_DESC o; memset(&o, 0, sizeof o); o.BufferDesc.Width = 640; o.BufferDesc.Height = 360; o.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; o.BufferDesc.RefreshRate.Numerator = 60; o.BufferDesc.RefreshRate.Denominator = 1;
  o.SampleDesc.Count = 1; o.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; o.BufferCount = 2; o.OutputWindow = hwnd; o.Windowed = TRUE; o.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  IDXGISwapChain *old = 0; hr = IDXGIFactory5_CreateSwapChain(f, (IUnknown *)q, &o, &old); say("CreateSwapChain with the queue", hr);
  if (old) { IDXGISwapChain3 *sc = 0; IDXGISwapChain_QueryInterface(old, &IID_IDXGISwapChain3, (void **)&sc); if (sc) { desc1("the older way", sc); for (int i = 0; i < 3; i++) IDXGISwapChain3_Present(sc, 1, 0); IDXGISwapChain3_Release(sc); } IDXGISwapChain_Release(old); }
  printf("swap12: done\n");
  return 0;
}
