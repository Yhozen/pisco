// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/rawinput: a Windows program, 64-bit and 32-bit, that reads the keyboard and the mouse as ezEngine does (raw input:
// RegisterRawInputDevices, then WM_INPUT read with GetRawInputData) and prints every input message its window gets,
// raw and legacy, and the WM_CHAR and WM_SYSCHAR that TranslateMessage makes of its keys. A Direct3D 11 swap chain presents a cleared frame each turn, so a session's steps are played
// (rt/input.c plays them once a frame). When Q comes up it registers the keyboard again with RIDEV_NOLEGACY and
// removes the mouse: from then on keys come only as WM_INPUT and the mouse only as legacy messages.
// tests/rawinput.sh plays sessions/keys.json; the session's end ends the program.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <stdio.h>

static void out(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); fflush(stdout); }
static int phase = 1;

static void reregister(void) {
  RAWINPUTDEVICE r[2] = {{0x01, 0x06, RIDEV_NOLEGACY, 0}, {0x01, 0x02, RIDEV_REMOVE, 0}};
  BOOL ok = RegisterRawInputDevices(r, 2, sizeof r[0]);
  out("phase 2: keyboard with RIDEV_NOLEGACY, mouse removed: %d\n", ok);
  phase = 2;
}
static void raw(LPARAM lp) {
  HRAWINPUT h = (HRAWINPUT)lp; UINT size = 0, hsize = 0;
  UINT r0 = GetRawInputData(h, RID_INPUT, NULL, &size, sizeof(RAWINPUTHEADER));
  UINT r1 = GetRawInputData(h, RID_HEADER, NULL, &hsize, sizeof(RAWINPUTHEADER));
  BYTE buf[64] = {0}; UINT small = size - 1;
  UINT r2 = GetRawInputData(h, RID_INPUT, buf, &small, sizeof(RAWINPUTHEADER)); DWORD e2 = GetLastError();
  UINT got = GetRawInputData(h, RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER));
  RAWINPUT *ri = (RAWINPUT *)buf;
  out("WM_INPUT: size %u (returned %u), header %u (returned %u), one byte short %d (error %lu), read %u: type %lu dwSize %lu device %s wParam %llu",
      size, r0, hsize, r1, (int)r2, e2, got, ri->header.dwType, ri->header.dwSize, ri->header.hDevice ? "set" : "null", (unsigned long long)ri->header.wParam);
  if (ri->header.dwType == RIM_TYPEKEYBOARD) {
    RAWKEYBOARD *k = &ri->data.keyboard;
    out(" | key MakeCode 0x%02x Flags 0x%x VKey 0x%02x Message 0x%x\n", k->MakeCode, k->Flags, k->VKey, k->Message);
    if (phase == 1 && k->MakeCode == 0x10 && (k->Flags & RI_KEY_BREAK)) reregister();
  } else if (ri->header.dwType == RIM_TYPEMOUSE) {
    RAWMOUSE *m = &ri->data.mouse;
    out(" | mouse usFlags 0x%x usButtonFlags 0x%x usButtonData %d lLastX %ld lLastY %ld\n", m->usFlags, m->usButtonFlags, (SHORT)m->usButtonData, m->lLastX, m->lLastY);
  } else out("\n");
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  POINT p;
  switch (m) {
  case WM_INPUT: raw(lp); break;
  case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
    out("%s: vk 0x%02llx lParam 0x%08llx\n", m == WM_KEYDOWN ? "WM_KEYDOWN" : m == WM_KEYUP ? "WM_KEYUP" : m == WM_SYSKEYDOWN ? "WM_SYSKEYDOWN" : "WM_SYSKEYUP", (unsigned long long)wp, (unsigned long long)(ULONG_PTR)lp);
    return 0;
  case WM_CHAR: case WM_SYSCHAR:
    out("%s: 0x%02llx lParam 0x%08llx\n", m == WM_CHAR ? "WM_CHAR" : "WM_SYSCHAR", (unsigned long long)wp, (unsigned long long)(ULONG_PTR)lp);
    return 0;
  case WM_MOUSEMOVE: GetCursorPos(&p); out("WM_MOUSEMOVE: %d,%d keys 0x%llx (cursor %ld,%ld)\n", (short)LOWORD(lp), (short)HIWORD(lp), (unsigned long long)wp, p.x, p.y); return 0;
  case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    out("%s: %d,%d keys 0x%llx\n", m == WM_LBUTTONDOWN ? "WM_LBUTTONDOWN" : m == WM_LBUTTONUP ? "WM_LBUTTONUP" : m == WM_RBUTTONDOWN ? "WM_RBUTTONDOWN" : "WM_RBUTTONUP", (short)LOWORD(lp), (short)HIWORD(lp), (unsigned long long)wp);
    return 0;
  case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}

int main(void) {
  WNDCLASSEXW wc = {sizeof wc}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(0); wc.lpszClassName = L"rawinput";
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowExW(0, L"rawinput", L"rawinput", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 320, 240, 0, 0, wc.hInstance, 0);

  RAWINPUTDEVICE r[2] = {{0x01, 0x06, 0, 0}, {0x01, 0x02, 0, 0}};   // ezEngine's: the keyboard, the mouse, no window
  SetLastError(0); BOOL bad = RegisterRawInputDevices(r, 2, sizeof *r - 4); DWORD e = GetLastError();
  out("RegisterRawInputDevices with a size of %d: %d (error %lu)\n", (int)sizeof *r - 4, bad, e);
  out("RegisterRawInputDevices: %d\n", RegisterRawInputDevices(r, 2, sizeof r[0]));
  UINT size = 0; SetLastError(0); UINT none = GetRawInputData((HRAWINPUT)(ULONG_PTR)0x1234, RID_INPUT, NULL, &size, sizeof(RAWINPUTHEADER)); e = GetLastError();
  out("GetRawInputData of a handle that is not one: %d (error %lu)\n", (int)none, e);
  SetLastError(0); none = GetRawInputData((HRAWINPUT)(ULONG_PTR)0x1234, RID_INPUT, NULL, &size, sizeof(RAWINPUTHEADER) - 8); e = GetLastError();
  out("GetRawInputData with a header size of %d: %d (error %lu)\n", (int)sizeof(RAWINPUTHEADER) - 8, (int)none, e);

  DXGI_SWAP_CHAIN_DESC sd = {0};
  sd.BufferDesc.Width = 320; sd.BufferDesc.Height = 240; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  IDXGISwapChain *sc; ID3D11Device *dev; ID3D11DeviceContext *ctx;
  HRESULT hr = D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, 0, &ctx);
  if (FAILED(hr)) { out("D3D11CreateDeviceAndSwapChain failed: 0x%08lx\n", (unsigned long)hr); return 1; }
  ID3D11Texture2D *back; IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back);
  ID3D11RenderTargetView *rtv; ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv);
  const float clear[4] = {0.1f, 0.2f, 0.3f, 1};
  for (int frame = 0; frame < 3000; frame++) {   // the session ends the program long before
    MSG m; while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) return 0; TranslateMessage(&m); DispatchMessageW(&m); }
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    IDXGISwapChain_Present(sc, 1, 0);
  }
  out("the session did not end\n");
  return 1;
}
