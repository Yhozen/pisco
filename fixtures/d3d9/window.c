// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d9/window.c (tests/gfx/d3d9-window.sh): a window, the display's mode and the mouse around a full-screen
// Direct3D 9 device and DirectInput's exclusive mouse. It prints a line for each thing it looks at; what it must
// print is expected-window.txt. Four parts:
//   frame  AdjustWindowRect's rectangle for a client area of 640x480 given to CreateWindowEx, for five styles: the
//          client area the window has. Microsoft: "The window rectangle can then be passed to the CreateWindow
//          function to create a window whose client area is the desired size."
//   style  a captioned window taken full screen at 640x480 by a device: the display's mode and the client area are
//          640x480. A style written while it is full screen (its own, then one with no caption) leaves the client
//          area the mode's; the window has that style's frame once a Reset makes the device windowed.
//   mode   the display's mode, asked of user32 (GetSystemMetrics, EnumDisplaySettings) and of Direct3D
//          (GetAdapterDisplayMode): the desktop's again once the full-screen device is released (Microsoft:
//          "Exclusive mode is released when the last full-screen device owned by that Direct3D9 object is either
//          reset to windowed mode or destroyed"), and once a window is destroyed in full screen with its device
//          still there. A full-screen device made again has its mode; a windowed one finds the window as it was
//          before full screen.
//   mouse  the window gets WM_MOUSEMOVE while the session moves the mouse; none while DirectInput holds the mouse
//          exclusively (Microsoft: "Windows is not allowed any access and no mouse messages are generated"), when
//          DirectInput reads the motion; and again once that device is released, without Unacquire first or with.
// By Microsoft's description the frame part prints the same on Windows. The other parts say what this runtime does,
// and their sizes are its own: a window gets its place and frame back when its device becomes windowed, and is left
// as it is when its full-screen device is released. What Windows does with the window in those two places was not
// established, and the program was not run on Windows or under Wine.
// A Windows program only, built as scene.c is (build.sh): no C runtime of its own. Run with the session
// sessions/d3d9window.json, which moves the mouse for longer than the program runs: each present is one of its frames.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#define INITGUID
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <d3d9.h>
#include <dinput.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);
static char line[512];
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { sprintf(line, "d3d9window: %s failed: 0x%08lx\n", what, (unsigned long)hr); out(line); ExitProcess(1); } }
static int moves;   // WM_MOUSEMOVE the window procedure got
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_MOUSEMOVE) moves++;
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }
static HINSTANCE inst;
// a window whose client area is cw x ch, by AdjustWindowRect
static HWND window(DWORD style, int x, int y, int cw, int ch) {
  RECT r = {0, 0, cw, ch}; AdjustWindowRect(&r, style, FALSE);
  return CreateWindowExA(0, "d3d9fixture", "d3d9window", style, x, y, r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
}
static IDirect3D9 *d3d; static IDirect3DDevice9 *dev;
// the display's mode as user32 says it, two ways
static const char *screen(void) {
  static char s[96]; DEVMODEA dm = {0}; dm.dmSize = sizeof dm; EnumDisplaySettingsA(0, ENUM_CURRENT_SETTINGS, &dm);
  sprintf(s, "the screen %dx%d (the current settings' %lux%lu)", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), (unsigned long)dm.dmPelsWidth, (unsigned long)dm.dmPelsHeight);
  return s;
}
// and as Direct3D says it, with a window's client area
static const char *seen(HWND w) {
  static char s[224]; RECT c = {0}; D3DDISPLAYMODE mode = {0}; GetClientRect(w, &c); check(IDirect3D9_GetAdapterDisplayMode(d3d, D3DADAPTER_DEFAULT, &mode), "GetAdapterDisplayMode");
  sprintf(s, "%s, Direct3D's mode %ux%u, the client area %ldx%ld", screen(), mode.Width, mode.Height, (long)c.right, (long)c.bottom);
  return s;
}
// a device's parameters: full screen at bw x bh, or windowed with a back buffer of that size (0: the client area's)
static D3DPRESENT_PARAMETERS pp;
static void parameters(HWND w, BOOL windowed, UINT bw, UINT bh) {
  D3DPRESENT_PARAMETERS p = {0}; p.BackBufferWidth = bw; p.BackBufferHeight = bh; p.BackBufferFormat = windowed ? D3DFMT_UNKNOWN : D3DFMT_X8R8G8B8; p.BackBufferCount = 1;
  p.SwapEffect = D3DSWAPEFFECT_DISCARD; p.hDeviceWindow = w; p.Windowed = windowed; p.FullScreen_RefreshRateInHz = windowed ? 0 : 60;
  pp = p;
}
static void create(HWND w, BOOL windowed, UINT bw, UINT bh) { parameters(w, windowed, bw, bh); check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, w, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev), "CreateDevice"); }
static void reset(HWND w, BOOL windowed, UINT bw, UINT bh) { parameters(w, windowed, bw, bh); check(IDirect3DDevice9_Reset(dev, &pp), "Reset"); }
static void release(void) { ULONG n = IDirect3DDevice9_Release(dev); dev = 0; if (n) { sprintf(line, "d3d9window: the device has %lu references left\n", (unsigned long)n); out(line); ExitProcess(1); } }

// ---- the mouse ----
static IDirectInput8A *di; static IDirectInputDevice8A *mouse; static int di_motion;
// up to `n` frames, each after the window's messages are read (and the mouse, while DirectInput has one acquired);
// `until_move`: no further than the first WM_MOUSEMOVE
static void frames(int n, int until_move) {
  for (int f = 0; f < n; f++) {
    pump(); if (until_move && moves) return;
    if (mouse) { DIMOUSESTATE st = {0}; if (SUCCEEDED(IDirectInputDevice8_GetDeviceState(mouse, sizeof st, &st)) && (st.lX || st.lY)) di_motion = 1; }
    check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET, 0xFF101820, 1.0f, 0), "Clear");
    IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_EndScene(dev);
    check(IDirect3DDevice9_Present(dev, 0, 0, 0, 0), "Present");
  }
  pump();
}
// the system mouse, exclusive and in the foreground, acquired
static void hold_mouse(HWND w) {
  check(IDirectInput8_CreateDevice(di, &GUID_SysMouse, &mouse, 0), "DirectInput's CreateDevice");
  check(IDirectInputDevice8_SetDataFormat(mouse, &c_dfDIMouse), "SetDataFormat");
  check(IDirectInputDevice8_SetCooperativeLevel(mouse, w, DISCL_EXCLUSIVE | DISCL_FOREGROUND), "SetCooperativeLevel");
  pump(); moves = 0; di_motion = 0;   // (what moved before is read)
  check(IDirectInputDevice8_Acquire(mouse), "Acquire");
}

void start(void) {   // (the entry point: build.sh)
  inst = GetModuleHandleA(0);
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = inst; wc.lpszClassName = "d3d9fixture";
  RegisterClassA(&wc);
  d3d = Direct3DCreate9(D3D_SDK_VERSION);
  if (!d3d) { out("d3d9window: no Direct3D 9\n"); ExitProcess(1); }

  // ---- frame ----
  static const struct { DWORD style; const char *name; } styles[] = {{WS_OVERLAPPEDWINDOW, "WS_OVERLAPPEDWINDOW"}, {WS_POPUP, "WS_POPUP"}, {WS_POPUP | WS_CAPTION, "WS_POPUP | WS_CAPTION"},
    {WS_POPUP | WS_BORDER, "WS_POPUP | WS_BORDER"}, {WS_POPUP | WS_DLGFRAME, "WS_POPUP | WS_DLGFRAME"}};
  int same = 1;
  for (int i = 0; i < 5; i++) {
    RECT r = {0, 0, 640, 480}, e = {0, 0, 640, 480}, c = {0};
    AdjustWindowRect(&r, styles[i].style, FALSE); AdjustWindowRectEx(&e, styles[i].style, FALSE, 0);
    same &= r.left == e.left && r.top == e.top && r.right == e.right && r.bottom == e.bottom;
    HWND w = CreateWindowExA(0, "d3d9fixture", "d3d9window", styles[i].style, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, inst, 0);
    GetClientRect(w, &c); DestroyWindow(w);
    sprintf(line, "d3d9window: frame: AdjustWindowRect for 640x480, then CreateWindowEx, %s: the client area %ldx%ld\n", styles[i].name, (long)c.right, (long)c.bottom); out(line);
  }
  sprintf(line, "d3d9window: frame: AdjustWindowRectEx with no extended style gives the same rectangles: %d\n", same); out(line);

  // ---- style ----
  HWND w1 = window(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 320, 240); RECT c = {0}, wr = {0};
  if (!w1) { out("d3d9window: no window\n"); ExitProcess(1); }
  sprintf(line, "d3d9window: style: a captioned window: %s\n", seen(w1)); out(line);
  create(w1, FALSE, 640, 480);
  sprintf(line, "d3d9window: style: full screen at 640x480: %s\n", seen(w1)); out(line);
  SetWindowLongA(w1, GWL_STYLE, GetWindowLongA(w1, GWL_STYLE));
  sprintf(line, "d3d9window: style: its own style written back: %s\n", seen(w1)); out(line);
  reset(w1, TRUE, 0, 0);
  sprintf(line, "d3d9window: style: reset to a window: %s, the back buffer %ux%u\n", seen(w1), pp.BackBufferWidth, pp.BackBufferHeight); out(line);
  reset(w1, FALSE, 640, 480); SetWindowLongA(w1, GWL_STYLE, WS_POPUP | WS_VISIBLE);
  sprintf(line, "d3d9window: style: full screen again, a style with no caption written: %s\n", seen(w1)); out(line);
  reset(w1, TRUE, 0, 0); GetClientRect(w1, &c); GetWindowRect(w1, &wr);
  sprintf(line, "d3d9window: style: reset to a window: the client area is the whole window %d\n", c.right == wr.right - wr.left && c.bottom == wr.bottom - wr.top); out(line);
  SetWindowLongA(w1, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE); GetClientRect(w1, &c);
  sprintf(line, "d3d9window: style: the captioned style written in a window: the client area %ldx%ld\n", (long)c.right, (long)c.bottom); out(line);

  // ---- mode ----
  reset(w1, FALSE, 640, 480);
  sprintf(line, "d3d9window: mode: full screen at 640x480: %s\n", seen(w1)); out(line);
  release();
  sprintf(line, "d3d9window: mode: that device released: %s\n", seen(w1)); out(line);
  create(w1, FALSE, 640, 480);
  sprintf(line, "d3d9window: mode: a full-screen device of the same mode made: %s\n", seen(w1)); out(line);
  reset(w1, TRUE, 0, 0);
  sprintf(line, "d3d9window: mode: reset to a window: %s, the back buffer %ux%u\n", seen(w1), pp.BackBufferWidth, pp.BackBufferHeight); out(line);
  release();
  create(w1, FALSE, 800, 600);
  sprintf(line, "d3d9window: mode: a full-screen device of 800x600: %s\n", seen(w1)); out(line);
  release();
  sprintf(line, "d3d9window: mode: that device released: %s\n", seen(w1)); out(line);
  create(w1, TRUE, 0, 0);
  sprintf(line, "d3d9window: mode: a windowed device made: %s, the back buffer %ux%u\n", seen(w1), pp.BackBufferWidth, pp.BackBufferHeight); out(line);
  release();
  HWND w2 = window(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 320, 240);
  create(w2, FALSE, 800, 600);
  sprintf(line, "d3d9window: mode: a second window full screen at 800x600: %s\n", seen(w2)); out(line);
  DestroyWindow(w2);
  sprintf(line, "d3d9window: mode: that window destroyed, its device still there: %s\n", seen(w1)); out(line);
  release();
  create(w1, FALSE, 640, 480); reset(w1, TRUE, 0, 0);
  sprintf(line, "d3d9window: mode: the first window full screen at 640x480 and back: %s\n", seen(w1)); out(line);

  // ---- mouse ---- (the device is windowed, on the first window; its presents are the session's frames)
  check(DirectInput8Create(inst, DIRECTINPUT_VERSION, &IID_IDirectInput8A, (void **)&di, 0), "DirectInput8Create");
  moves = 0; frames(120, 1);
  sprintf(line, "d3d9window: mouse: no DirectInput: the window gets mouse messages %d\n", moves > 0); out(line);
  hold_mouse(w1); frames(20, 0);
  sprintf(line, "d3d9window: mouse: held exclusively by DirectInput for 20 frames: mouse messages %d, DirectInput read motion %d\n", moves, di_motion); out(line);
  ULONG left = IDirectInputDevice8_Release(mouse); mouse = 0;   // (no Unacquire)
  moves = 0; frames(120, 1);
  sprintf(line, "d3d9window: mouse: that device released while acquired (references left %lu): the window gets mouse messages %d\n", (unsigned long)left, moves > 0); out(line);
  hold_mouse(w1); frames(20, 0);
  HRESULT first = IDirectInputDevice8_Unacquire(mouse), second = IDirectInputDevice8_Unacquire(mouse); int held = moves;
  left = IDirectInputDevice8_Release(mouse); mouse = 0;
  moves = 0; frames(120, 1);
  sprintf(line, "d3d9window: mouse: a second one held for 20 frames: mouse messages %d; Unacquire 0x%lx, again 0x%lx; released (references left %lu): the window gets mouse messages %d\n",
    held, (unsigned long)first, (unsigned long)second, (unsigned long)left, moves > 0); out(line);
  IDirectInput8_Release(di);
  release();
  out("d3d9window: done\n");
  ExitProcess(0);
}
