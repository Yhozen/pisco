// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d9/interval.c (tests/gfx/d3d9-interval.sh): how long Direct3D 9's Present waits for the display. A device
// made full screen at 640x480 and 60 Hz, then reset once for each presentation interval (D3DPRESENT_PARAMETERS'
// PresentationInterval); after each reset it presents empty frames for about half a second and says how many of the
// display's vertical blanks, 1/60 s each, a frame took, to the nearest whole one. Last, with D3DPRESENT_INTERVAL_ONE,
// frames in which the program itself sleeps 18 ms: an app slower than the display. On Windows, on a 60 Hz display:
// 0 for IMMEDIATE, 1 for DEFAULT and ONE, 2, 3 and 4 for TWO, THREE and FOUR, and 2 for the slow frames, each shown
// at the blank after it was ready. Here the slow frames are 1: a frame later than its blank is shown at once
// (rt/clock.c rt_clock_vblank_wait).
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
// `paced` as an argument (d3d9-interval.sh's parts with a display): these runs only, longer, and their times
static void paced(void); static int has(const char *s, const char *what) { for (; *s; s++) { int i = 0; while (what[i] && s[i] == what[i]) i++; if (!what[i]) return 1; } return 0; }
static D3DPRESENT_PARAMETERS pp;
// `frames` frames after one that sets the time to count from; each sleeps `sleep` ms first
static void run(const char *name, UINT interval, int frames, DWORD sleep) {
  D3DPRESENT_PARAMETERS p = pp; p.PresentationInterval = interval;
  check(IDirect3DDevice9_Reset(dev, &p), "Reset");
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

static void time_of(const char *name, UINT interval, int frames) {
  D3DPRESENT_PARAMETERS p = pp; p.PresentationInterval = interval; check(IDirect3DDevice9_Reset(dev, &p), "Reset"); LONGLONG t0 = 0;
  for (int f = 0; f <= frames; f++) {
    check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET, 0xFF101820 + (DWORD)f, 1.0f, 0), "Clear"); check(IDirect3DDevice9_Present(dev, 0, 0, 0, 0), "Present");
    if (!f) t0 = now_us();
  }
  sprintf(line, "d3d9interval: paced: %s %d frames %d ms\n", name, frames, (int)((now_us() - t0) / 1000)); out(line);
}
static void paced(void) { time_of("one", D3DPRESENT_INTERVAL_ONE, 240); time_of("four", D3DPRESENT_INTERVAL_FOUR, 30); time_of("again", D3DPRESENT_INTERVAL_ONE, 60); }
// `two` as an argument: two threads, each with a window and a device of its own, and what 240 frames at ONE take each
static IDirect3D9 *d3d;
static DWORD WINAPI alone(LPVOID name) {
  HWND w = CreateWindowExA(0, "d3d9fixture", name, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, W, H, 0, 0, GetModuleHandleA(0), 0); IDirect3DDevice9 *mine = 0; LONGLONG t0 = 0; char said[80];
  D3DPRESENT_PARAMETERS p = pp; p.hDeviceWindow = w; p.Windowed = TRUE; p.BackBufferFormat = D3DFMT_UNKNOWN; p.FullScreen_RefreshRateInHz = 0; p.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
  check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, w, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED, &p, &mine), "CreateDevice");
  for (int f = 0; f <= 240; f++) { check(IDirect3DDevice9_Present(mine, 0, 0, 0, 0), "Present"); if (!f) t0 = now_us(); }
  sprintf(said, "d3d9interval: paced: %s 240 frames %d ms\n", (const char *)name, (int)((now_us() - t0) / 1000)); out(said); return 0;
}
static void two(void) {
  HANDLE t[2]; for (int i = 0; i < 2; i++) t[i] = CreateThread(0, 0, alone, i ? "second" : "first", 0, 0);
  WaitForMultipleObjects(2, t, TRUE, INFINITE);
}

void start(void) {   // (the entry point: build.sh)
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d9fixture";
  RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "d3d9fixture", "d3d9interval", WS_POPUP | WS_VISIBLE, 0, 0, W, H, 0, 0, wc.hInstance, 0);
  d3d = Direct3DCreate9(D3D_SDK_VERSION);
  if (!hwnd || !d3d) { out("d3d9interval: no window or no Direct3D 9\n"); ExitProcess(1); }
  pp.BackBufferWidth = W; pp.BackBufferHeight = H; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1; pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.hDeviceWindow = hwnd; pp.Windowed = FALSE; pp.FullScreen_RefreshRateInHz = 60; pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
  if (has(GetCommandLineA(), " two")) { two(); ExitProcess(0); }
  check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev), "CreateDevice");
  // (the display's mode is the one the full-screen device set: the back buffer's size)
  D3DDISPLAYMODE mode = {0}, adapter = {0}; check(IDirect3DDevice9_GetDisplayMode(dev, 0, &mode), "GetDisplayMode"); check(IDirect3D9_GetAdapterDisplayMode(d3d, D3DADAPTER_DEFAULT, &adapter), "GetAdapterDisplayMode");
  sprintf(line, "d3d9interval: the display's mode %ux%u (the adapter's %ux%u), the back buffer %dx%d\n", mode.Width, mode.Height, adapter.Width, adapter.Height, W, H); out(line);
  if (has(GetCommandLineA(), " paced")) { paced(); ExitProcess(0); }
  run("D3DPRESENT_INTERVAL_IMMEDIATE", D3DPRESENT_INTERVAL_IMMEDIATE, 60, 0);
  run("D3DPRESENT_INTERVAL_DEFAULT", D3DPRESENT_INTERVAL_DEFAULT, 30, 0);
  run("D3DPRESENT_INTERVAL_ONE", D3DPRESENT_INTERVAL_ONE, 30, 0);
  run("D3DPRESENT_INTERVAL_TWO", D3DPRESENT_INTERVAL_TWO, 15, 0);
  run("D3DPRESENT_INTERVAL_THREE", D3DPRESENT_INTERVAL_THREE, 10, 0);
  run("D3DPRESENT_INTERVAL_FOUR", D3DPRESENT_INTERVAL_FOUR, 8, 0);
  // slower than the display: 18 ms of its own a frame. Shown at its next blank it would be a frame every 2
  run("D3DPRESENT_INTERVAL_ONE, frames of 18 ms", D3DPRESENT_INTERVAL_ONE, 28, 18);
  out("d3d9interval: done\n");
  ExitProcess(0);
}
