// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/pointer/pointer.c: when and where the page draws the mouse pointer, as a 32-bit Windows program of our own
// (tests/pointer.sh). First each call that shows, hides or places the cursor, over a window without a frame, blank cursors among them. Then a
// window with a frame and four motions of the mouse (sessions/motion.json): one free, one into ClipCursor's corner, one with
// which the program hides the cursor as Windows asks for it (WM_SETCURSOR), as games do that draw their own, and one with
// the mouse captured, when Windows does not ask. Last, a motion the program posts itself, and another display mode.
// Prints what the calls answer; the runtime's log, with SW_TRACE=2, says where the pointer is drawn and when not.
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>

static int asked, wrong, hide, moved, captured; static HWND framed; static HCURSOR arrow;
static void say(const char *name) { fflush(stdout); fprintf(stderr, "step: %s\n", name); fflush(stderr); }
static void step(const char *name) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m); say(name); }
static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_SETCURSOR) { // for the window, over its client area, before the motion it comes with
    if (GetCapture()) captured++;
    asked++; if ((HWND)wp != w || LOWORD(lp) != HTCLIENT || HIWORD(lp) != WM_MOUSEMOVE || asked != moved + 1) wrong++;
    SetCursor(hide ? 0 : arrow); return TRUE;
  }
  return DefWindowProcA(w, msg, wp, lp);
}
// a cursor of 20x20: its mask keeps every pixel, its colours (or the mask's lower half) are zero, but for one pixel when asked
static HCURSOR made(int colours, int pixel) {   // (colours 2: with a mask of 40 lines all the same)
  static BYTE mask[4 * 40]; static DWORD colour[20 * 20]; memset(mask, 0, sizeof mask); memset(colour, 0, sizeof colour);
  for (int y = 0; y < 20; y++) { mask[4 * y] = mask[4 * y + 1] = 0xFF; mask[4 * y + 2] = 0xF0; }   // (the bits past the 20th are no pixels)
  if (pixel) { colour[399] = 0xFF00FF00; mask[4 * 39 + 2] = 0x10; }
  ICONINFO i = {FALSE, 0, 0, CreateBitmap(20, colours == 1 ? 20 : 40, 1, 1, mask), colours ? CreateBitmap(20, 20, 1, 32, colour) : 0};
  HCURSOR h = CreateIconIndirect(&i); DeleteObject(i.hbmMask); if (i.hbmColor) DeleteObject(i.hbmColor); return h;
}
int main(void) {
  WNDCLASSA k = {0}; k.lpfnWndProc = proc; k.hInstance = GetModuleHandleA(0); k.lpszClassName = "pointer"; k.hCursor = arrow = LoadCursorA(0, (LPCSTR)IDC_ARROW);
  RegisterClassA(&k);
  HWND w = CreateWindowExA(0, "pointer", "pointer", WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, 0, 0, k.hInstance, 0);
  HCURSOR cross = LoadCursorA(0, (LPCSTR)IDC_CROSS); POINT p; RECT r;
  SetForegroundWindow(w); SetCursorPos(100, 110); step("a window, no cursor set yet");
  HCURSOR first = SetCursor(arrow); step("SetCursor of the arrow");
  int hidden = ShowCursor(FALSE); step("ShowCursor(FALSE)");
  int shown = ShowCursor(TRUE); step("ShowCursor(TRUE)");
  SetCursorPos(400, 100); step("SetCursorPos outside the window");
  SetCursorPos(20, 30); GetCursorPos(&p); step("SetCursorPos inside again");
  HCURSOR was = SetCursor(0); step("SetCursor of none");
  HCURSOR none = SetCursor(cross); step("SetCursor of the cross");
  SetCursor(made(1, 0)); step("a blank cursor made of a mask and colours");
  SetCursor(cross); SetCursor(made(2, 0)); step("one whose mask has a lower half beside the colours");
  SetCursor(made(1, 1)); step("one with a pixel in it");
  SetCursor(made(0, 0)); step("a blank cursor made of a mask alone");
  SetCursor(made(0, 1)); step("one with a pixel in it, of a mask alone");
  BYTE ones[128], zeros[128] = {0}; memset(ones, 0xFF, sizeof ones);
  HCURSOR blank = CreateCursor(0, 0, 0, 32, 32, ones, zeros); SetCursor(blank); step("a blank one of CreateCursor's");
  int gone = DestroyCursor(blank); step("destroyed while it is set");
  SetCursor(cross); step("SetCursor of the cross again");
  SetLastError(0); HCURSOR refused = SetCursor(blank); DWORD why = GetLastError(); HCURSOR kept = SetCursor(cross); step("SetCursor of the destroyed one");
  HCURSOR two = made(1, 0); SetCursor(two); step("a blank one of a mask and colours again");
  gone += DestroyIcon(two); SetCursor(cross); refused = refused ? refused : SetCursor(two); step("destroyed, the cross set, and the destroyed one");
  printf("destroyed %d; a destroyed one is refused %d, error %lu, and the cross stays %d\n", gone, refused == 0, why, kept == cross);
  DestroyWindow(w); say("the window destroyed, before any message is read");
  printf("before the first cursor: none %d; ShowCursor %d, then %d; the cursor at %ld,%ld; before none: the arrow %d; before the cross: none %d\n",
         first == 0, hidden, shown, p.x, p.y, was == arrow, none == 0);

  framed = CreateWindowExA(0, "pointer", "pointer", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 20, 400, 300, 0, 0, k.hInstance, 0);
  POINT at = {100, 90}, corner = {40, 50}; ClientToScreen(framed, &at); ClientToScreen(framed, &corner);
  SetCursorPos(at.x, at.y); step("a window with a frame, the cursor at 100,90 of its client area");
  // (the session's motions come with the frames a program presents)
  DXGI_SWAP_CHAIN_DESC sd = {0}; sd.BufferDesc.Width = 320; sd.BufferDesc.Height = 240; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = framed; sd.Windowed = TRUE;
  IDXGISwapChain *sc; ID3D11Device *dev; ID3D11DeviceContext *ctx;
  if (FAILED(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, 0, &ctx))) { printf("no swap chain\n"); return 1; }
  for (int frame = 0; moved < 4 && frame < 600; frame++) {
    MSG m;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
      if (m.message == WM_MOUSEMOVE) {
        moved++; say(moved == 1 ? "moved by 30,10" : moved == 2 ? "moved far up and left, held at 40,50" : moved == 3 ? "moved, and hidden as Windows asked" : "moved with the mouse captured, and not asked");
        if (moved == 1) { RECT hold = {corner.x, corner.y, corner.x + 200, corner.y + 100}; ClipCursor(&hold); }
        if (moved == 3) { SetCursor(arrow); SetCapture(framed); say("the arrow again, the mouse captured"); }
        if (moved == 2) { GetClipCursor(&r); ClipCursor(0); hide = 1; }
      }
      DispatchMessageA(&m);
    }
    IDXGISwapChain_Present(sc, 1, 0);
  }
  printf("asked for the cursor %d times, %d wrong, %d with the mouse captured; the rectangle that held it %d; then the screen's %d\n", asked, wrong, captured,
         r.left == corner.x && r.top == corner.y && r.right == corner.x + 200 && r.bottom == corner.y + 100, GetClipCursor(&r) && r.left == 0 && r.top == 0 && r.right == GetSystemMetrics(SM_CXSCREEN));
  // a message of the mouse's that the program posts itself: not asked for either
  ReleaseCapture(); asked = 0; PostMessageA(framed, WM_MOUSEMOVE, 0, 0); step("a motion the program posts itself");
  // another display mode ends ClipCursor's rectangle
  RECT hold = {corner.x, corner.y, corner.x + 200, corner.y + 100}; ClipCursor(&hold);
  DEVMODEA mode = {0}; mode.dmSize = sizeof mode; mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT; mode.dmPelsWidth = 640; mode.dmPelsHeight = 480;
  LONG set = ChangeDisplaySettingsA(&mode, CDS_FULLSCREEN); GetClipCursor(&r); step("another display mode");
  printf("asked for its own motion %d times; the mode set %d; then the cursor's rectangle %ld,%ld %ldx%ld\n", asked, set == DISP_CHANGE_SUCCESSFUL, r.left, r.top, r.right - r.left, r.bottom - r.top);
  return 0;
}
