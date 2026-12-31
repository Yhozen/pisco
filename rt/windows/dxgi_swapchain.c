// SPDX-License-Identifier: GPL-2.0-or-later
// DXGI for Windows desktop apps, of either width (rt/dxgi.h): the factory, the display as an output, and swap chains
// whose back buffers are textures of the Direct3D 11 front end (d3d11.c), or of the D3D12 one (rt/gdk/d3d12.c) for a
// swap chain made for a command queue.
//
// What differs between the two Windows runtimes is asked of them, not of the guest's width:
// - Direct3D 12 is the 64-bit runtime's (HAS_D3D12): only there can a swap chain be a queue's.
// - The window layer says a window's client size (rt_window_size: rt/gdk/window.c, rt/windows-x86/user32.c). One that
//   also has a display with a mode (rt_screen_size), windows it can resize with their messages (rt_window_resize) and
//   full screen (rt_window_fullscreen) defines those: rt/windows-x86/user32.c does. Then the adapter has one output
//   with display modes, ResizeTarget and SetFullscreenState act, and a swap chain made with Windowed FALSE starts
//   full screen. The 64-bit runtime, whose window is the page's canvas, has the display and its modes
//   (rt/windows-x64/desktop.c) and the resizing (rt/gdk/window.c), not full screen: SetFullscreenState only answers S_OK.
#include "input.h"
#include "../gpu_ring.h"
#include "../dxgi.h"
#define HAS_D3D12 (GUEST_BITS == 64)
#if HAS_D3D12
#include "../gdk/d3d12.h"
#define pace_off d3d12_pace_off
#else
#include <time.h>
#define S_OK 0
#define E_NOINTERFACE 0x80004002u
#define E_NOTIMPL 0x80004001u
#define E_INVALIDARG 0x80070057u
#define rec_words rt_gpu_rec_words
static int pace_off(void) { static int off = -1; if (off < 0) { const char *e = getenv("SW_PACE"); off = e && !strcmp(e, "off"); } return off; }   // SW_PACE=off, as rt/gdk/d3d12.c reads it
#endif
#define E_POINTER 0x80004003u
#define DXGI_ERROR_NOT_FOUND 0x887A0002u
#define DXGI_ERROR_INVALID_CALL 0x887A0001u

// ---- the window layer ----
void rt_window_size(u64 hwnd, u32 *w, u32 *h);   // a window's client area (the 64-bit runtime: 1920x1080 when unknown)
__attribute__((weak)) void rt_screen_size(u32 *w, u32 *h);                               // the display's mode
__attribute__((weak)) int rt_window_resize(Cpu *c, u64 hwnd, u32 w, u32 h);              // the client area made w x h; 0: no such window
__attribute__((weak)) int rt_window_fullscreen(Cpu *c, u64 hwnd, int on, u32 w, u32 h);  // the mode made w x h and the window over it, or back

// ---- the factory (CreateDXGIFactory / 1 / 2): one adapter (the page's WebGPU device), swap chains for windows ----
u64 rt_dxgi_swapchain(u64 queue, u64 desc1, u32 win_w, u32 win_h); // below
static u64 factory; static u64 associated;   // MakeWindowAssociation's window
static void make_factory(Cpu *c, u64 ppv) {
  if (!factory) factory = (uptr)rt_dxgi_object(DXGI_FACTORY, 0);
  if (!ppv) { RET(E_POINTER); return; }
  MP(ppv) = factory; RET(S_OK);
}
IMP(dxgi, CreateDXGIFactory) { make_factory(c, ARG(1)); }  // (riid, ppv)
IMP(dxgi, CreateDXGIFactory1) { make_factory(c, ARG(1)); }
IMP(dxgi, CreateDXGIFactory2) { make_factory(c, ARG(2)); } // (flags, riid, ppv)
IMP(dxgi, DXGIGetDebugInterface1) { if (ARG(2)) MP(ARG(2)) = 0; RET(E_NOINTERFACE); }
IMP(dxgi, Factory_QueryInterface) { if (!ARG(2)) { RET(E_POINTER); return; } MP(ARG(2)) = ARG(0); RET(S_OK); } // IDXGIFactory .. IDXGIFactory7
IMP(dxgi, Factory_AddRef) { RET(2); }
IMP(dxgi, Factory_Release) { RET(1); }
static void one_adapter(Cpu *c, u32 i, u64 out) { if (!out) { RET(E_POINTER); return; } if (i) { MP(out) = 0; RET(DXGI_ERROR_NOT_FOUND); return; } MP(out) = rt_dxgi_adapter(); RET(S_OK); }
IMP(dxgi, Factory_EnumAdapters) { one_adapter(c, (u32)ARG(1), ARG(2)); }
IMP(dxgi, Factory_EnumAdapters1) { one_adapter(c, (u32)ARG(1), ARG(2)); }
IMP(dxgi, Factory_EnumAdapterByGpuPreference) { one_adapter(c, (u32)ARG(1), ARG(4)); } // (index, preference, riid, ppv)
IMP(dxgi, Factory_EnumAdapterByLuid) { one_adapter(c, 0, ARG(PTR_SIZE == 4 ? 4 : 3)); } // (luid: 8 bytes by value, two of a 32-bit guest's arguments; riid, ppv)
IMP(dxgi, Factory_EnumWarpAdapter) { if (ARG(2)) MP(ARG(2)) = 0; RET(DXGI_ERROR_NOT_FOUND); }
IMP(dxgi, Factory_MakeWindowAssociation) { associated = ARG(1); RET(S_OK); }   // (window, flags): Alt+Enter is the page's, whatever the flags
IMP(dxgi, Factory_GetWindowAssociation) { if (!ARG(1)) { RET(E_INVALIDARG); return; } MP(ARG(1)) = associated; RET(S_OK); }
IMP(dxgi, Factory_IsCurrent) { RET(1); }
IMP(dxgi, Factory_GetCreationFlags) { RET(0); }
IMP(dxgi, Factory_CheckFeatureSupport) { if (ARG(2)) memset((void *)GP(ARG(2)), 0, (size_t)(u32)ARG(3)); RET(S_OK); } // no tearing
// Direct3D 11 (d3d11.c): its device, a back buffer, a texture's id, and the context's words sent before a present
int rt_d3d11_is_device(u64 p);
u64 rt_d3d11_backbuffer(u32 w, u32 h, u32 format);
u32 rt_d3d11_id(u64 p);
u32 rt_d3d11_give(u64 p, u64 riid, u64 ppv);
void rt_d3d11_release(u64 p);
void rt_d3d11_present(void);
u64 rt_dxgi_swapchain_d3d11(Cpu *c, u64 device, u64 desc);

// ---- what a swap chain is made from, out of either description ----
typedef struct { u32 w, h, format, count, flags, usage, effect, scaling, alpha, refresh_n, refresh_d, samples, windowed; u64 hwnd; } Made;
// DXGI_SWAP_CHAIN_DESC: the mode {w, h, refresh rate n / d, format, scanline order, scaling}, samples {count, quality},
// usage, buffer count, then the window (a pointer: at 48 for a 64-bit guest, at 44 for a 32-bit one), windowed, swap
// effect, flags
#define DESC_WINDOW (PTR_SIZE == 8 ? 48 : 44)
#define DESC_BYTES (DESC_WINDOW + PTR_SIZE + 12 + (PTR_SIZE == 8 ? 4 : 0))
static Made made_of_desc(u64 d) {
  u64 after = d + DESC_WINDOW + PTR_SIZE;
  return (Made){.w = M32(d), .h = M32(d + 4), .refresh_n = M32(d + 8), .refresh_d = M32(d + 12), .format = M32(d + 16), .samples = M32(d + 28), .usage = M32(d + 36),
                .count = M32(d + 40), .hwnd = MP(d + DESC_WINDOW), .windowed = M32(after), .effect = M32(after + 4), .flags = M32(after + 8)};
}
// DXGI_SWAP_CHAIN_DESC1 {w, h, format, stereo, samples {count, quality}, usage, buffer count, scaling, swap effect,
// alpha mode, flags} and DXGI_SWAP_CHAIN_FULLSCREEN_DESC {refresh rate n / d, scanline order, scaling, windowed}
// (without one: windowed)
static Made made_of_desc1(u64 d, u64 fs, u64 hwnd) {
  return (Made){.w = M32(d), .h = M32(d + 4), .format = M32(d + 8), .samples = M32(d + 16), .usage = M32(d + 24), .count = M32(d + 28), .scaling = M32(d + 32), .effect = M32(d + 36),
                .alpha = M32(d + 40), .flags = M32(d + 44), .hwnd = hwnd, .refresh_n = fs ? M32(fs) : 0, .refresh_d = fs ? M32(fs + 4) : 0, .windowed = fs ? M32(fs + 16) : 1};
}
// (device, DXGI_SWAP_CHAIN_DESC*, &swap chain): a D3D11 device (or its IDXGIDevice), or a D3D12 queue (the description made a DESC1)
static void sc_window(u64 sc, u64 hwnd);   // the window a queue's swap chain was made for (GetDesc, GetHwnd)
IMP(dxgi, Factory_CreateSwapChain) {
  u64 dev = rt_dxgi_device_of(ARG(1)), d = ARG(2);
  if (!dev || !d || !ARG(3)) { RET(E_INVALIDARG); return; }
  if (rt_d3d11_is_device(dev)) { MP(ARG(3)) = rt_dxgi_swapchain_d3d11(c, dev, d); RET(S_OK); return; }
#if HAS_D3D12
  u32 w = M32(d), h = M32(d + 4); if (!w || !h) rt_window_size(M64(d + 48), &w, &h);
  if (!w) w = 1; if (!h) h = 1;   // a window of no size (SetWindowPos to 0x0): one pixel
  u32 *d1 = calloc(1, 48); d1[0] = w; d1[1] = h; d1[2] = M32(d + 16); d1[4] = M32(d + 28); d1[5] = M32(d + 32); d1[6] = M32(d + 36); d1[7] = M32(d + 40); d1[9] = M32(d + 60); d1[11] = M32(d + 64);
  u64 sc = rt_dxgi_swapchain(dev, (uptr)d1, w, h); free(d1); sc_window(sc, M64(d + 48));
  MP(ARG(3)) = sc; RET(S_OK);
#else
  MP(ARG(3)) = 0; RET(DXGI_ERROR_INVALID_CALL);   // (no other kind of device here)
#endif
}
// IDXGIAdapter::GetParent: the factory (Direct3D 11 apps reach it from their device)
IMP(dxgi, Adapter_GetParent) { u64 out = ARG(2); if (!out) { RET(E_POINTER); return; } make_factory(c, out); }

// ---- DXGI swap chains (PC apps): back buffers are textures of the queue's device; Present presents the
// current one through the same path as PresentX, then the next buffer is current ----
typedef struct {
  gptr vtbl; u32 magic; s32 refs; u32 count, index, w, h, format, flags, console; u64 frames; u64 buffers[16]; u64 d3d11; // d3d11: its device
  u64 hwnd; u32 usage, effect, scaling, alpha, refresh_n, refresh_d, fullscreen;   // as it was made, for GetDesc; fullscreen: SetFullscreenState's
} SwapChain;
#define SMAGIC 0x53574150u
static SwapChain *swapchain(u64 p) { SwapChain *s = (SwapChain *)GP(p); return p && s->magic == SMAGIC ? s : 0; }
static void sc_window(u64 sc, u64 hwnd) { SwapChain *s = swapchain(sc); if (s) s->hwnd = hwnd; }
static void session_shot(const char *name, u32 frame);
static void make_buffers(SwapChain *s) {
  // Direct3D 11: buffer 0 is always the one drawn into, whatever the count (the runtime turns them round)
  if (s->d3d11) { s->buffers[0] = rt_d3d11_backbuffer(s->w, s->h, s->format); s->index = 0; return; }
#if HAS_D3D12
  for (u32 i = 0; i < s->count && i < 16; i++) {
    u8 desc[56] = {0}; u32 dim = 3, fmt = s->format, flags = 1; u64 w = s->w; u16 one = 1;
    memcpy(desc, &dim, 4); memcpy(desc + 16, &w, 8); memcpy(desc + 24, &s->h, 4); memcpy(desc + 28, &one, 2); memcpy(desc + 30, &one, 2);
    memcpy(desc + 32, &fmt, 4); u32 q = 1; memcpy(desc + 36, &q, 4); memcpy(desc + 48, &flags, 4);
    u64 out = 0; d3d12_create_resource(&d3d12_device(s->console)->o, 1, 0, (uptr)desc, 0, 0, (uptr)&out);
    s->buffers[i] = out;
  }
#endif
  s->index = 0;
}
// full screen and back, where the window layer has it: the display's mode becomes the back buffer's size (the page's
// canvas is the display, as for Direct3D 9's full screen on the 32-bit runtime) and the window covers it; its
// procedure gets the messages (WM_SIZE), from which an app calls ResizeBuffers
// Where the window layer has no full screen (the 64-bit runtime: a window is the whole display already), a Direct3D 11
// swap chain still says what it was asked for: Metro Exodus compares GetFullscreenState with its setting at every
// frame, and makes its swap chain and all its targets again while they differ.
static void set_fullscreen(Cpu *c, SwapChain *s, int on) {
  if (!s->hwnd || s->fullscreen == (u32)on) return;
  if (!rt_window_fullscreen) { if (s->d3d11) s->fullscreen = (u32)on; return; }
  s->fullscreen = (u32)on;
  rt_window_fullscreen(c, s->hwnd, on, s->w, s->h);
}
#if HAS_D3D12
// (queue, DXGI_SWAP_CHAIN_DESC1*, window size): CreateSwapChainForHwnd's and CreateSwapChain's for a D3D12 queue
u64 rt_dxgi_swapchain(u64 queue, u64 d, u32 win_w, u32 win_h) {
  Obj *q = d3d12_obj(queue);
  SwapChain *s = calloc(1, sizeof *s); s->vtbl = rt_dxgi_vtable(DXGI_SWAPCHAIN); s->magic = SMAGIC; s->refs = 1; s->console = q && q->console;
  s->w = M32(d) ? M32(d) : win_w; s->h = M32(d + 4) ? M32(d + 4) : win_h; s->format = M32(d + 8); s->count = M32(d + 28); s->flags = M32(d + 44);
  s->usage = 0x20; s->effect = 3; s->refresh_n = 60; s->refresh_d = 1;
  if (!s->count) s->count = 2; if (s->count > 16) s->count = 16;
  make_buffers(s);
  rt_log("dxgi: swap chain %ux%u format %u, %u buffers", s->w, s->h, s->format, s->count);
  return (uptr)s;
}
#endif
// a swap chain for a D3D11 device: its window's size when the description names none; full screen at once when the
// description says not windowed
static u64 swapchain_d3d11(Cpu *c, u64 device, const Made *m) {
  SwapChain *s = calloc(1, sizeof *s); s->vtbl = (gptr)rt_dxgi_vtable(DXGI_SWAPCHAIN); s->magic = SMAGIC; s->refs = 1; s->d3d11 = device;
  s->w = m->w; s->h = m->h; s->format = m->format; s->count = m->count; s->flags = m->flags;
  s->hwnd = m->hwnd; s->usage = m->usage; s->effect = m->effect; s->scaling = m->scaling; s->alpha = m->alpha;
  s->refresh_n = m->refresh_n ? m->refresh_n : 60; s->refresh_d = m->refresh_n && m->refresh_d ? m->refresh_d : 1;
  if (!s->w || !s->h) rt_window_size(m->hwnd, &s->w, &s->h);
  if (!s->w) s->w = 1; if (!s->h) s->h = 1;
  if (!s->count) s->count = 1; if (s->count > 16) s->count = 16;
  if (m->samples > 1) { static int told; if (!told++) rt_log("dxgi: a swap chain of %u samples is made with 1 (draw into a multisampled texture and resolve it)", m->samples); }
  make_buffers(s);
  rt_log("dxgi: swap chain %ux%u format %u, %u buffers, for Direct3D 11", s->w, s->h, s->format, s->count);
  if (!rt_session_shot_hook) rt_session_shot_hook = session_shot;
  if (!m->windowed) set_fullscreen(c, s, 1);
  return (uptr)s;
}
// (D3D11 device, DXGI_SWAP_CHAIN_DESC*): D3D11CreateDeviceAndSwapChain's and the factory's CreateSwapChain
u64 rt_dxgi_swapchain_d3d11(Cpu *c, u64 device, u64 d) { Made m = made_of_desc(d); return swapchain_d3d11(c, device, &m); }
// (device, window, DXGI_SWAP_CHAIN_DESC1*, DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, output, &swap chain): a D3D11 device (or its
// IDXGIDevice), or a D3D12 queue
IMP(dxgi, Factory_CreateSwapChainForHwnd) {
  u64 dev = rt_dxgi_device_of(ARG(1));
  if (!ARG(3) || !ARG(6)) { RET(E_INVALIDARG); return; }
  if (rt_d3d11_is_device(dev)) { Made m = made_of_desc1(ARG(3), ARG(4), ARG(2)); MP(ARG(6)) = swapchain_d3d11(c, dev, &m); RET(S_OK); return; }
#if HAS_D3D12
  u64 sc = rt_dxgi_swapchain(dev, ARG(3), 1920, 1080); sc_window(sc, ARG(2));
  MP(ARG(6)) = sc; RET(S_OK);
#else
  MP(ARG(6)) = 0; RET(DXGI_ERROR_INVALID_CALL);
#endif
}
#define SC SwapChain *self = swapchain(ARG(0)); if (!self) { RET(E_INVALIDARG); return; }
IMP(dxgi, SwapChain_QueryInterface) { SC; self->refs++; MP(ARG(2)) = ARG(0); RET(S_OK); } // IDXGISwapChain1..4, IDXGIObject, IUnknown
IMP(dxgi, SwapChain_AddRef) { SC; RET(++self->refs); }
IMP(dxgi, SwapChain_Release) { SC; RET(self->refs > 1 ? --self->refs : 0); }
IMP(dxgi, SwapChain_GetParent) { SC; u64 out = ARG(2); if (!out) { RET(E_POINTER); return; } make_factory(c, out); }   // (riid, ppv): the factory
IMP(dxgi, SwapChain_GetBuffer) {
  SC; u32 i = (u32)ARG(1); if (self->d3d11) { RET(rt_d3d11_give(self->buffers[0], ARG(2), ARG(3))); return; }
#if HAS_D3D12
  if (i >= self->count) { RET(E_INVALIDARG); return; } Obj *b = d3d12_obj(self->buffers[i]); b->refs++; RET(d3d12_give(b, ARG(2), ARG(3)));
#else
  (void)i; RET(E_INVALIDARG);
#endif
}
// (sync interval, flags): with an interval, the present waits for the next vertical blank, 60 a second or the host's display's (SW_PACE=off: none).
// SW_EXIT_FRAMES=N ends the process after N presents (pisco build's shader step: the run only lists the shaders)
void rt_exit_process(u32 code);
void rt_call_stats_print(const char *title, const char *dlls); // process.c (SW_CALL_STATS)
// a session's `shot` step (rt/input.c): the checkpoint line, with the Direct3D, DXGI and Vulkan calls made since the
// last one (SW_CALL_STATS=1), and the frame just presented marked for the host to save
static void session_shot(const char *name, u32 frame) {
  char title[96]; snprintf(title, sizeof title, "checkpoint %s frame %u", name, frame); rt_log("%s", title);
  snprintf(title, sizeof title, "calls before checkpoint %s", name); rt_call_stats_print(title, "d3d11.dll,d3d12.dll,dxgi.dll,d3dcompiler_47.dll,vulkan-1.dll,vulkan_1.dll");
  if (!rt_gpu_ring) return;
  char text[64]; int n = snprintf(text, sizeof text, "shot %s", name);
  u8 *p = rt_gpu_rec_begin(GPU_R_MARK, (u32)n); memcpy(p, text, (size_t)n); rt_gpu_rec_end();
}
#if GUEST_BITS == 64
// The 64-bit runtime's one answer (DXGI's and Vulkan's presents both end in rt_desktop_present). On the 32-bit one
// Direct3D 9 has its own (rt/windows-x86/d3d9_gpu.c) when an app links it, and otherwise the first swap chain sets
// rt/input.c's hook to the same function.
void rt_session_shot(const char *name, u32 frame) { session_shot(name, frame); }
#endif
// A desktop app's frame shown: the texture presented (frame: the count of frames so far, from 1), then SW_EXIT_FRAMES,
// the page's input, the session's steps, and the frame's time. DXGI's Present and Vulkan's vkQueuePresentKHR
// (rt/windows-x64/vulkan_wsi.c) both end here.
void rt_desktop_present(u32 resource, u64 frame, u32 interval) {
  rt_gpu_present(resource, frame, interval);
  static s64 exit_after = -1; if (exit_after < 0) { const char *e = getenv("SW_EXIT_FRAMES"); exit_after = e ? atoll(e) : 0; }
  if (exit_after && frame >= (u64)exit_after) { rt_log("exit after %llu frames (SW_EXIT_FRAMES)", (unsigned long long)frame); rt_exit_process(0); }
  // a desktop app's session plays on (rt/input.c); on a virtual clock (SW_CLOCK) a frame is its time, nothing waits
  input_poll();
  session_frame((u32)frame);
  if (rt_clock_virtual()) { rt_clock_advance_frame(); return; }
  if (interval && !pace_off() && !rt_gpu_refresh(interval > 4 ? 4 : interval)) {
    static u32 hz; if (!hz) { s32 w, h; hz = 60; rt_host_display(&w, &h, &hz); }
    static u64 next; u64 now = (u64)host_now_us(), period = (1000000ull + hz / 2) / hz * (interval > 4 ? 4 : interval);
    // (a frame that comes later than its time is shown at once: the wait is only what is left of the period. An app
    // slower than the display, Testing Chambers at 58 ms a frame, used to wait a whole period more after every frame)
    if (!next) next = now;
    next += period;
    if (next > now) { struct timespec ts = {(time_t)((next - now) / 1000000), (long)((next - now) % 1000000) * 1000}; nanosleep(&ts, 0); }
    else next = now;
  }
  rt_clock_advance_frame();   // (a clock held by the recipe's [quirks] longest_frame: the frame ends here)
}
IMP(dxgi, SwapChain_Present) {
  SC; u32 interval = (u32)ARG(1);
  if ((u32)ARG(2) & 1) { RET(S_OK); return; }   // DXGI_PRESENT_TEST: nothing is presented, the window is not occluded
  if (self->d3d11) { rt_d3d11_present(); rt_desktop_present(rt_d3d11_id(self->buffers[0]), ++self->frames, interval); }
#if HAS_D3D12
  else { u32 id = d3d12_id_of(self->buffers[self->index]); self->index = (self->index + 1) % self->count; rt_desktop_present(id, ++self->frames, interval); }
#endif
  RET(S_OK);
}
IMP(dxgi, SwapChain_Present1) { imp_dxgi_SwapChain_Present(c); }   // (sync interval, flags, DXGI_PRESENT_PARAMETERS*): the whole frame, whatever the dirty rectangles
IMP(dxgi, SwapChain_GetCurrentBackBufferIndex) { SC; RET(self->index); }
// (count, width, height, format, flags). A count or format of 0 keeps the current one. A Direct3D 11 swap chain's width
// or height of 0 is its window's client area, as DXGI has it, and the flags are its flags from then on; a D3D12 one
// keeps its size, as before
IMP(dxgi, SwapChain_ResizeBuffers) {
  SC; if (ARG(1)) self->count = (u32)ARG(1) > 16 ? 16 : (u32)ARG(1); if (ARG(2)) self->w = (u32)ARG(2); if (ARG(3)) self->h = (u32)ARG(3); if ((u32)ARG(4)) self->format = (u32)ARG(4);
  if (self->d3d11) {
    if (self->hwnd && (!(u32)ARG(2) || !(u32)ARG(3))) { u32 w = 0, h = 0; rt_window_size(self->hwnd, &w, &h); if (!(u32)ARG(2) && w) self->w = w; if (!(u32)ARG(3) && h) self->h = h; }
    self->flags = (u32)ARG(5);
    rt_d3d11_release(self->buffers[0]); make_buffers(self); RET(S_OK); return;
  }
#if HAS_D3D12
  for (u32 i = 0; i < 16; i++) if (self->buffers[i]) { Obj *b = d3d12_obj(self->buffers[i]); if (b && --b->refs <= 0) { u32 id = b->id; rec_words(GPU_R_DESTROY, &id, 1); } self->buffers[i] = 0; }
#endif
  make_buffers(self); RET(S_OK);
}
IMP(dxgi, SwapChain_ResizeBuffers1) { imp_dxgi_SwapChain_ResizeBuffers(c); }
static void sc_desc1(SwapChain *s, u64 d) { memset((void *)GP(d), 0, 48); M32(d) = s->w; M32(d + 4) = s->h; M32(d + 8) = s->format; M32(d + 16) = 1; M32(d + 24) = s->usage; M32(d + 28) = s->count; M32(d + 32) = s->scaling; M32(d + 36) = s->effect; M32(d + 40) = s->alpha; M32(d + 44) = s->flags; }
IMP(dxgi, SwapChain_GetDesc1) { SC; sc_desc1(self, ARG(1)); RET(S_OK); }
IMP(dxgi, SwapChain_GetDesc) { // DXGI_SWAP_CHAIN_DESC (made_of_desc): as it was made, one sample, the size and count it has now
  SC; u64 d = ARG(1), after = d + DESC_WINDOW + PTR_SIZE; memset((void *)GP(d), 0, DESC_BYTES); M32(d) = self->w; M32(d + 4) = self->h; M32(d + 8) = self->refresh_n; M32(d + 12) = self->refresh_d; M32(d + 16) = self->format;
  M32(d + 28) = 1; M32(d + 36) = self->usage; M32(d + 40) = self->count; MP(d + DESC_WINDOW) = self->hwnd; M32(after) = !self->fullscreen; M32(after + 4) = self->effect; M32(after + 8) = self->flags; RET(S_OK);
}
// (DXGI_SWAP_CHAIN_FULLSCREEN_DESC*): the refresh rate, scanline order and scaling unspecified, windowed or not
IMP(dxgi, SwapChain_GetFullscreenDesc) { SC; u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; } memset((void *)GP(d), 0, 20); M32(d) = self->refresh_n; M32(d + 4) = self->refresh_d; M32(d + 16) = !self->fullscreen; RET(S_OK); }
IMP(dxgi, SwapChain_GetHwnd) { SC; if (!ARG(1)) { RET(E_INVALIDARG); return; } MP(ARG(1)) = self->hwnd; RET(S_OK); }

// ---- the display as an output, where the window layer has one (rt_screen_size) ----
// One output: the display's modes at 60 Hz, progressive, for the formats a display shows; the desktop is the mode the
// window layer is in. The list is what a display of 2016 offers; the page's canvas shows any of them. A recipe that
// names its display (run.display) has that display's modes: the listed ones that fit it, and its own size last when
// that is none of them. An app that takes the largest mode it is offered (BioShock Remastered at its first start)
// then draws at the size the recipe chose, not at 1920x1200. A host that says which display it is on (rt_host_display:
// the native host's window) has that one's modes, whatever the recipe says: the desktop is that display.
static const u16 modes[][2] = {{640, 480}, {800, 600}, {1024, 768}, {1152, 864}, {1280, 720}, {1280, 800}, {1280, 960}, {1280, 1024}, {1360, 768}, {1366, 768}, {1440, 900},
                               {1600, 900}, {1600, 1200}, {1680, 1050}, {1920, 1080}, {1920, 1200}};
#define ALL_MODES (sizeof modes / sizeof modes[0])
static u16 offered[ALL_MODES + 1][2]; static u32 MODES;
static void list_modes(void) {
  if (MODES) return;
  s32 w = rt_display_w, h = rt_display_h; u32 hz = 0, has = 0; rt_host_display(&w, &h, &hz);
  for (u32 i = 0; i < ALL_MODES; i++) if (!w || (modes[i][0] <= w && modes[i][1] <= h)) {
    offered[MODES][0] = modes[i][0]; offered[MODES][1] = modes[i][1]; MODES++; has |= modes[i][0] == w && modes[i][1] == h;
  }
  if (w && !has) { offered[MODES][0] = (u16)w; offered[MODES][1] = (u16)h; MODES++; }
}
static int scanout_format(u32 f) { return f == 28 || f == 29 || f == 87 || f == 91 || f == 24 || f == 10; }   // R8G8B8A8, B8G8R8A8 (and sRGB), R10G10B10A2, R16G16B16A16_FLOAT
static void put_mode(u64 d, u32 i, u32 format) { M32(d) = offered[i][0]; M32(d + 4) = offered[i][1]; M32(d + 8) = 60; M32(d + 12) = 1; M32(d + 16) = format; M32(d + 20) = 1; M32(d + 24) = 0; }   // DXGI_MODE_DESC, 28 bytes
static DxgiObj *output_obj;
u64 rt_dxgi_output(u32 i) {   // IDXGIAdapter::EnumOutputs (rt/dxgi.c), with a reference added
  if (i || !rt_screen_size) return 0;
  if (!output_obj) output_obj = rt_dxgi_object(DXGI_OUTPUT, 0);
  output_obj->refs++;
  return (uptr)output_obj;
}
IMP(dxgi, Output_QueryInterface) {
  u64 riid = ARG(1), ppv = ARG(2); if (!ppv) { RET(E_POINTER); return; }
  if (rt_com_layout_has_iid(&rt_dxgi_layouts[DXGI_OUTPUT], riid)) { output_obj->refs++; MP(ppv) = ARG(0); RET(S_OK); return; }   // IDXGIOutput1, IDXGIOutput, IDXGIObject, IUnknown
  MP(ppv) = 0; RET(E_NOINTERFACE);
}
IMP(dxgi, Output_AddRef) { RET(++output_obj->refs); }
IMP(dxgi, Output_Release) { RET(output_obj->refs > 1 ? --output_obj->refs : 1); }   // the display's own: kept
IMP(dxgi, Output_GetParent) { if (!ARG(2)) { RET(E_POINTER); return; } MP(ARG(2)) = rt_dxgi_adapter(); RET(S_OK); }
// DXGI_OUTPUT_DESC: the device's name (32 UTF-16 units), the desktop's rectangle, attached, rotation (1: none), the monitor
// (the HMONITOR user32 gives for the one screen, rt/windows-x64/desktop.c)
IMP(dxgi, Output_GetDesc) {
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  u32 w = 0, h = 0; rt_screen_size(&w, &h);
  memset((void *)GP(d), 0, 88 + PTR_SIZE);
  const char *name = "\\\\.\\DISPLAY1"; for (int i = 0; name[i]; i++) M16(d + 2 * i) = (u8)name[i];
  M32(d + 72) = w; M32(d + 76) = h; M32(d + 80) = 1; M32(d + 84) = 1; MP(d + 88) = 0x00010001u;
  RET(S_OK);
}
// (format, flags, &count, modes): without `modes` the count; with it, the list when *count holds it (else DXGI_ERROR_MORE_DATA)
IMP(dxgi, Output_GetDisplayModeList) {
  u32 format = (u32)ARG(1); u64 pn = ARG(3), out = ARG(4); if (!pn) { RET(E_INVALIDARG); return; }
  list_modes();
  u32 n = scanout_format(format) ? MODES : 0;
  if (!out) { M32(pn) = n; RET(S_OK); return; }
  if (M32(pn) < n) { RET(0x887A0003u); return; }
  for (u32 i = 0; i < n; i++) put_mode(out + 28 * i, i, format);
  M32(pn) = n; RET(S_OK);
}
// (mode to match, &closest, device): the listed mode of that size, else the smallest that holds it, else the largest;
// a size of 0 is the desktop's; a format of 0 is R8G8B8A8_UNORM
IMP(dxgi, Output_FindClosestMatchingMode) {
  u64 m = ARG(1), out = ARG(2); if (!m || !out) { RET(E_INVALIDARG); return; }
  u32 w = M32(m), h = M32(m + 4), format = M32(m + 16) ? M32(m + 16) : 28;
  if (!scanout_format(format)) { RET(DXGI_ERROR_NOT_FOUND); return; }
  if (!w || !h) rt_screen_size(&w, &h);
  list_modes();
  u32 best = MODES - 1;
  for (u32 i = MODES; i-- > 0;) if (offered[i][0] >= w && offered[i][1] >= h) best = i;
  for (u32 i = 0; i < MODES; i++) if (offered[i][0] == w && offered[i][1] == h) best = i;
  put_mode(out, best, format); RET(S_OK);
}
// IDXGIOutput1's: the same with DXGI_MODE_DESC1 (32 bytes: as DXGI_MODE_DESC, then stereo, which no mode here is)
IMP(dxgi, Output_GetDisplayModeList1) {
  u32 format = (u32)ARG(1); u64 pn = ARG(3), out = ARG(4); if (!pn) { RET(E_INVALIDARG); return; }
  list_modes();
  u32 n = scanout_format(format) ? MODES : 0;
  if (!out) { M32(pn) = n; RET(S_OK); return; }
  if (M32(pn) < n) { RET(0x887A0003u); return; }
  for (u32 i = 0; i < n; i++) { put_mode(out + 32 * i, i, format); M32(out + 32 * i + 28) = 0; }
  M32(pn) = n; RET(S_OK);
}
IMP(dxgi, Output_FindClosestMatchingMode1) { imp_dxgi_Output_FindClosestMatchingMode(c); if ((u32)R[RAX] == S_OK) M32(ARG(2) + 28) = 0; }
IMP(dxgi, Output_WaitForVBlank) { static VBlank waited; rt_clock_vblank_wait(&waited, (u32)rt_display_hz, 1); RET(S_OK); }
IMP(dxgi, Output_TakeOwnership) { RET(S_OK); }
IMP(dxgi, Output_ReleaseOwnership) {}
// gamma: the page shows the frame as it is. The capabilities say a ramp of 1025 points without scale and offset; a
// ramp set is not applied (said once), and the one read back is the identity
IMP(dxgi, Output_GetGammaControlCapabilities) { // DXGI_GAMMA_CONTROL_CAPABILITIES {scale and offset, max, min, points, positions[1025]}
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  memset((void *)GP(d), 0, 16 + 4 * 1025); MF32(d + 4) = 1; MF32(d + 8) = 0; M32(d + 12) = 1025;
  for (u32 i = 0; i < 1025; i++) MF32(d + 16 + 4 * i) = (float)i / 1024;
  RET(S_OK);
}
IMP(dxgi, Output_SetGammaControl) { static int told; if (!told++) rt_log("dxgi: SetGammaControl: the gamma ramp is not applied"); RET(S_OK); }
IMP(dxgi, Output_GetGammaControl) { // DXGI_GAMMA_CONTROL {scale rgb, offset rgb, curve[1025] rgb}
  u64 d = ARG(1); if (!d) { RET(E_INVALIDARG); return; }
  for (u32 i = 0; i < 3; i++) { MF32(d + 4 * i) = 1; MF32(d + 12 + 4 * i) = 0; }
  for (u32 i = 0; i < 1025; i++) for (u32 k = 0; k < 3; k++) MF32(d + 24 + 12 * i + 4 * k) = (float)i / 1024;
  RET(S_OK);
}

// ---- full screen, and the window's size as the swap chain's target ----
// a method the runtime's window layer cannot do: as an import that is not implemented (it stops a strict run, else is
// said once and answers E_NOTIMPL)
static u32 not_here(Cpu *c, const char *what, int *told) {
  const char *e = getenv("SW_STRICT");
  if (e && *e == '1') rt_fatal("import not implemented: dxgi.dll!%s (called from 0x%llx)", what, (u64)MP(R[RSP]));
  if (!(*told)++) rt_log("stub: dxgi.dll!%s (called from 0x%llx) returns 0x%x", what, (u64)MP(R[RSP]), E_NOTIMPL);
  return E_NOTIMPL;
}
IMP(dxgi, SwapChain_SetFullscreenState) { SwapChain *self = swapchain(ARG(0)); if (self) set_fullscreen(c, self, ARG(1) != 0); RET(S_OK); }   // (full screen, output)
IMP(dxgi, SwapChain_GetFullscreenState) { // (&full screen, &output)
  SwapChain *self = swapchain(ARG(0)); u32 on = self ? self->fullscreen : 0;
  if (ARG(1)) M32(ARG(1)) = on; if (ARG(2)) MP(ARG(2)) = on ? rt_dxgi_output(0) : 0; RET(S_OK);
}
// (DXGI_MODE_DESC*): in a window, its client area becomes the mode's size; full screen, the display's mode does too.
// The window's procedure gets WM_SIZE either way
IMP(dxgi, SwapChain_ResizeTarget) {
  SC; u64 m = ARG(1); static int told;
  if (!rt_window_resize) { RET(not_here(c, "IDXGISwapChain4::ResizeTarget", &told)); return; }
  if (!m || !self->hwnd) { RET(DXGI_ERROR_INVALID_CALL); return; }
  u32 w = M32(m), h = M32(m + 4); if (!w || !h) { RET(DXGI_ERROR_INVALID_CALL); return; }
  if (self->fullscreen && rt_window_fullscreen) rt_window_fullscreen(c, self->hwnd, 1, w, h); else rt_window_resize(c, self->hwnd, w, h);
  RET(S_OK);
}
// (&output): the display, where it is one; else DXGI_ERROR_NOT_FOUND, the canvas is no output
IMP(dxgi, SwapChain_GetContainingOutput) { u64 o = rt_dxgi_output(0); if (ARG(1)) MP(ARG(1)) = o; RET(o && ARG(1) ? S_OK : DXGI_ERROR_NOT_FOUND); }
IMP(dxgi, SwapChain_GetLastPresentCount) { SC; M32(ARG(1)) = (u32)self->frames; RET(S_OK); }
IMP(dxgi, SwapChain_CheckColorSpaceSupport) { if (ARG(2)) M32(ARG(2)) = (u32)ARG(1) == 0 ? 1 : 0; RET(S_OK); } // sRGB (G22, P709) only
IMP(dxgi, SwapChain_SetColorSpace1) { RET((u32)ARG(1) == 0 ? S_OK : E_INVALIDARG); }
IMP(dxgi, SwapChain_SetHDRMetaData) { RET(S_OK); }
IMP(dxgi, SwapChain_SetMaximumFrameLatency) { RET(S_OK); }
IMP(dxgi, SwapChain_GetMaximumFrameLatency) { if (ARG(1)) M32(ARG(1)) = 2; RET(S_OK); }
IMP(dxgi, SwapChain_SetPrivateData) { RET(S_OK); }
IMP(dxgi, SwapChain_SetBackgroundColor) { RET(S_OK); }
IMP(dxgi, SwapChain_SetRotation) { RET(S_OK); }
IMP(dxgi, SwapChain_GetDevice) {
  SC; if (self->d3d11) { RET(rt_d3d11_give(self->d3d11, ARG(1), ARG(2))); return; }
#if HAS_D3D12
  Device *d = d3d12_device(self->console); d->o.refs++; RET(d3d12_give(&d->o, ARG(1), ARG(2)));
#else
  RET(E_NOINTERFACE);
#endif
}
