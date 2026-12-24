// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d9/interval.c (tests/gfx/d3d9-interval.sh): how long Direct3D 9's Present waits for the display. A device
// made full screen at 640x480 and 60 Hz with D3DPRESENT_INTERVAL_ONE, which presents as it was made and is then
// reset once for each presentation interval (D3DPRESENT_PARAMETERS' PresentationInterval); each time it presents
// empty frames for about half a second and says how many of the display's vertical blanks, 1/60 s each, a frame
// took, to the nearest whole one. Then, with D3DPRESENT_INTERVAL_ONE, frames in which the program itself sleeps
// 18 ms: an app slower than the display; twelve in which it sleeps 60 ms; and quick ones again after those. On
// Windows, on a 60 Hz display: 0 for IMMEDIATE, 1 for DEFAULT and ONE, 2, 3 and 4 for TWO, THREE and FOUR (full
// screen, where the driver's PresentationIntervals offers them), 2 for the frames of 18 ms and 4 for those of 60,
// each shown at the blank after it was ready, and 1 again after them. Here the frames of 18 ms are 1: a frame later
// than its blank is shown at once, and the blanks are counted again from it (rt/clock.c rt_clock_vblank_wait), so
// the quick frames after the slow ones wait for theirs as before.
// A Windows program only, built as scene.c is (build.sh): no C runtime of its own.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);
#define W 640
#define H 480
static char line[256];
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { sprintf(line, "d3d9interval: %s failed: 0x%08lx\n", what, (unsigned long)hr); out(line); ExitProcess(1); } }
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static LONGLONG now_us(void) { LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return t.QuadPart * 1000000 / f.QuadPart; }
static IDirect3DDevice9 *dev;
static D3DPRESENT_PARAMETERS pp;
// `frames` frames after one that sets the time to count from; each sleeps `sleep` ms first. `reset`: the device is
// reset with `interval` before them (0: it presents as it is)
static void run(const char *name, int reset, UINT interval, int frames, DWORD sleep) {
  D3DPRESENT_PARAMETERS p = pp; p.PresentationInterval = interval;
  if (reset) check(IDirect3DDevice9_Reset(dev, &p), "Reset");
  LONGLONG t0 = 0;
  for (int f = 0; f <= frames; f++) {
    MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
    if (sleep) Sleep(sleep);
    check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET, 0xFF101820 + (DWORD)f, 1.0f, 0), "Clear");
    IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_EndScene(dev);
    check(IDirect3DDevice9_Present(dev, 0, 0, 0, 0), "Present");
    if (!f) t0 = now_us();
  }
  LONGLONG us = now_us() - t0;
  // (in sixtieths of a second a frame, to the nearest whole one)
  int blanks = (int)((us * 60 + (LONGLONG)frames * 500000) / ((LONGLONG)frames * 1000000));
  sprintf(line, "d3d9interval: %s: a frame every %d of the display's blanks\n", name, blanks); out(line);
}

void start(void) {   // (the entry point: build.sh)
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d9fixture";
  RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "d3d9fixture", "d3d9interval", WS_POPUP | WS_VISIBLE, 0, 0, W, H, 0, 0, wc.hInstance, 0);
  IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
  if (!hwnd || !d3d) { out("d3d9interval: no window or no Direct3D 9\n"); ExitProcess(1); }
  pp.BackBufferWidth = W; pp.BackBufferHeight = H; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1; pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.hDeviceWindow = hwnd; pp.Windowed = FALSE; pp.FullScreen_RefreshRateInHz = 60; pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
  check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev), "CreateDevice");
  // (the display's mode is the one the full-screen device set: the back buffer's size)
  D3DDISPLAYMODE mode = {0}, adapter = {0}; check(IDirect3DDevice9_GetDisplayMode(dev, 0, &mode), "GetDisplayMode"); check(IDirect3D9_GetAdapterDisplayMode(d3d, D3DADAPTER_DEFAULT, &adapter), "GetAdapterDisplayMode");
  sprintf(line, "d3d9interval: the display's mode %ux%u (the adapter's %ux%u), the back buffer %dx%d\n", mode.Width, mode.Height, adapter.Width, adapter.Height, W, H); out(line);
  run("as the device was made, with D3DPRESENT_INTERVAL_ONE", 0, 0, 30, 0);
  run("D3DPRESENT_INTERVAL_IMMEDIATE", 1, D3DPRESENT_INTERVAL_IMMEDIATE, 60, 0);
  run("D3DPRESENT_INTERVAL_DEFAULT", 1, D3DPRESENT_INTERVAL_DEFAULT, 30, 0);
  run("D3DPRESENT_INTERVAL_ONE", 1, D3DPRESENT_INTERVAL_ONE, 30, 0);
  run("D3DPRESENT_INTERVAL_TWO", 1, D3DPRESENT_INTERVAL_TWO, 15, 0);
  run("D3DPRESENT_INTERVAL_THREE", 1, D3DPRESENT_INTERVAL_THREE, 10, 0);
  run("D3DPRESENT_INTERVAL_FOUR", 1, D3DPRESENT_INTERVAL_FOUR, 8, 0);
  // slower than the display: 18 ms of its own a frame. Shown at its next blank it would be a frame every 2
  run("D3DPRESENT_INTERVAL_ONE, frames of 18 ms", 1, D3DPRESENT_INTERVAL_ONE, 28, 18);
  // far slower, and then quick again: the quick frames wait for their blank as those before the slow ones did
  run("D3DPRESENT_INTERVAL_ONE, frames of 60 ms", 1, D3DPRESENT_INTERVAL_ONE, 12, 60);
  run("D3DPRESENT_INTERVAL_ONE, after them", 1, D3DPRESENT_INTERVAL_ONE, 30, 0);
  out("d3d9interval: done\n");
  ExitProcess(0);
}
