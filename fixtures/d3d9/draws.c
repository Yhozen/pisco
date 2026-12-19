// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d9/draws.c, a benchmark (tests/gfx/picture.sh does not run it): what a draw costs the GPU back end's
// explicit records (web/gpu/explicit.js), which Direct3D 9 and OpenGL apps draw through. DRAWS small squares a frame
// on a grid 64 wide, each with its own world matrix (a uniform block a draw), from one vertex buffer, depth tested;
// the texture changes every 8th draw among four. A Windows program only, built as scene.c is (build.sh).
// To run it (the page prints the frames a second between the session's two shots; GPU=host: this machine's GPU):
//   fixtures/d3d9/build.sh out/d3d9 && tools/build-app.sh out/d3d9/d3d9draws.exe out/d3d9/bench-draws
//   SW_CLOCK=16667 SW_SESSION=fixtures/d3d9/sessions/d3d9draws.json \
//     node tools/run-chrome.mjs out/d3d9/bench-draws/app.wasm out/d3d9/d3d9draws.exe
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);
#ifndef DRAWS
#define DRAWS 2000
#endif
#define W 640
#define H 480
static char line[256];
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { sprintf(line, "d3d9draws: %s failed: 0x%08lx\n", what, (unsigned long)hr); out(line); ExitProcess(1); } }
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
typedef struct { float x, y, z, u, v; } Vertex;   // D3DFVF_XYZ | D3DFVF_TEX1

void start(void) {   // (the entry point: build.sh)
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d9fixture";
  RegisterClassA(&wc);
  RECT wr = {0, 0, W, H}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d9fixture", "d3d9draws", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
  if (!hwnd || !d3d) { out("d3d9draws: no window or no Direct3D 9\n"); ExitProcess(1); }
  D3DPRESENT_PARAMETERS pp = {0};
  pp.BackBufferWidth = W; pp.BackBufferHeight = H; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1; pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.hDeviceWindow = hwnd; pp.Windowed = TRUE; pp.EnableAutoDepthStencil = TRUE; pp.AutoDepthStencilFormat = D3DFMT_D24S8;
  IDirect3DDevice9 *dev; check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev), "CreateDevice");
  IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
  IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  // four 8x8 textures, each one colour with a darker border
  static const DWORD colors[4] = {0xFFE04030, 0xFF30C050, 0xFF3060E0, 0xFFE0C030};
  IDirect3DTexture9 *tex[4];
  for (int t = 0; t < 4; t++) {
    D3DLOCKED_RECT lr; check(IDirect3DDevice9_CreateTexture(dev, 8, 8, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &tex[t], 0), "CreateTexture");
    check(IDirect3DTexture9_LockRect(tex[t], 0, &lr, 0, 0), "LockRect");
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) *(DWORD *)((unsigned char *)lr.pBits + y * lr.Pitch + 4 * x) = x == 0 || y == 0 || x == 7 || y == 7 ? (colors[t] >> 1 & 0x7F7F7F) | 0xFF000000 : colors[t];
    IDirect3DTexture9_UnlockRect(tex[t], 0);
  }
  static const Vertex square[4] = {{0.1f, 0.1f, 0, 0, 0}, {0.9f, 0.1f, 0, 1, 0}, {0.1f, 0.9f, 0, 0, 1}, {0.9f, 0.9f, 0, 1, 1}};
  IDirect3DVertexBuffer9 *vb; void *bytes;
  check(IDirect3DDevice9_CreateVertexBuffer(dev, sizeof square, D3DUSAGE_WRITEONLY, D3DFVF_XYZ | D3DFVF_TEX1, D3DPOOL_MANAGED, &vb, 0), "CreateVertexBuffer");
  check(IDirect3DVertexBuffer9_Lock(vb, 0, sizeof square, &bytes, 0), "Lock");
  for (unsigned i = 0; i < sizeof square; i++) ((char *)bytes)[i] = ((const char *)square)[i];
  IDirect3DVertexBuffer9_Unlock(vb);
  // the grid's 64 columns across the frame, its rows from the top; depth by the row
  int rows = (DRAWS + 63) / 64;
  D3DMATRIX id = {{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}}}, proj = id, world = id;
  proj.m[0][0] = 2.0f / 64; proj.m[1][1] = -2.0f / (float)rows; proj.m[3][0] = -1; proj.m[3][1] = 1;
  IDirect3DDevice9_SetTransform(dev, D3DTS_VIEW, &id); IDirect3DDevice9_SetTransform(dev, D3DTS_PROJECTION, &proj);
  IDirect3DDevice9_SetStreamSource(dev, 0, vb, 0, sizeof(Vertex)); IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZ | D3DFVF_TEX1);
  for (unsigned f = 0;; f++) {
    MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
    check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF101820, 1.0f, 0), "Clear");
    IDirect3DDevice9_BeginScene(dev);
    for (int i = 0; i < DRAWS; i++) {
      if (i % 8 == 0) IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex[(i / 8 + f / 30) & 3]);
      world.m[3][0] = (float)(i % 64); world.m[3][1] = (float)(i / 64); world.m[3][2] = 0.5f;
      IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &world);
      IDirect3DDevice9_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 2);
    }
    IDirect3DDevice9_EndScene(dev);
    check(IDirect3DDevice9_Present(dev, 0, 0, 0, 0), "Present");
  }
}
