// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/device-lost/d3d9.c: a Direct3D 9 program of our own that goes on when its device is lost while a render
// target is read back (tests/gfx/device-lost.sh: the page ends the device at the second one). No C runtime of its own.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);
static char line[256];
static void out(void) { DWORD n = 0, w; while (line[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, n, &w, 0); }
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { sprintf(line, "lost: %s failed: 0x%08lx\n", what, (unsigned long)hr); out(); ExitProcess(1); } }
static IDirect3DDevice9 *dev; static IDirect3DSurface9 *target, *copy;
static HRESULT read(DWORD color, DWORD *px) {
  D3DLOCKED_RECT lr; HRESULT hr; check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET, color, 1, 0), "Clear");
  hr = IDirect3DDevice9_GetRenderTargetData(dev, target, copy);
  check(IDirect3DSurface9_LockRect(copy, &lr, 0, D3DLOCK_READONLY), "LockRect"); *px = *(DWORD *)lr.pBits; IDirect3DSurface9_UnlockRect(copy); return hr;
}
void start(void) {   // (the entry point: build.sh)
  WNDCLASSA wc = {0}; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "devicelost"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "devicelost", "lost", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, 0, 0, wc.hInstance, 0); DWORD px; HRESULT hr;
  IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION); D3DPRESENT_PARAMETERS pp = {0};
  pp.BackBufferWidth = pp.BackBufferHeight = 64; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1; pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = hwnd; pp.Windowed = TRUE;
  check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev), "CreateDevice");
  check(IDirect3DDevice9_CreateRenderTarget(dev, 32, 32, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &target, 0), "CreateRenderTarget");
  check(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 32, 32, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, 0), "CreateOffscreenPlainSurface");
  check(IDirect3DDevice9_SetRenderTarget(dev, 0, target), "SetRenderTarget");
  hr = read(0xFF204060, &px); check(hr, "GetRenderTargetData"); hr = IDirect3DDevice9_TestCooperativeLevel(dev); sprintf(line, "lost: before: %08lx, the device %08lx\n", (unsigned long)px, (unsigned long)hr); out();
  for (int i = 0; i < 2000; i++) { hr = read(0xFFC08040, &px); if (hr != D3D_OK) break; Sleep(5); }   // (until the device is lost)
  sprintf(line, "lost: GetRenderTargetData: %08lx\n", (unsigned long)hr); out();
  hr = read(0xFFC08040, &px); sprintf(line, "lost: once more: %08lx, the device %08lx\n", (unsigned long)hr, (unsigned long)IDirect3DDevice9_TestCooperativeLevel(dev)); out();
  IDirect3DDevice9 *again = 0; hr = IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &again);
  sprintf(line, "lost: Reset: %08lx, a new device: %08lx, %s\n", (unsigned long)IDirect3DDevice9_Reset(dev, &pp), (unsigned long)hr, again ? "one" : "none"); out();
  for (int i = 0; i < 5; i++) { IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET, 0, 1, 0); IDirect3DDevice9_Present(dev, 0, 0, 0, 0); }
  sprintf(line, "lost: five frames more, done\n"); out(); ExitProcess(0);
}
