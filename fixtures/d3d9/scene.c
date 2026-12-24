// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d9/scene.c: a Direct3D 9 program of our own (fixed function, no shader compiler) for the host's picture
// options (docs/rendering.md): the render scale, the anisotropy and what must not change with either. A 320x240
// window; no C runtime of its own (build.sh), every C function from msvcrt.dll. It draws, and prints one line each:
//   fill    a 32x32 render target filled by ColorFill (bytes the app wrote: sent as its pixels), a square drawn on it
//           on whole pixels, read back by GetRenderTargetData: its checksum. The same at any render scale.
//   level   level 1 (16x16) of a render target texture with three levels, with a depth buffer: three squares on
//           whole pixels at three depths, read back: its checksum. A texture with levels is never drawn larger, its
//           depth buffer is: the same at any render scale.
//   target  a 64x64 render target texture with a slanted triangle, read back: a pixel inside, one outside, and how
//           many pixels are neither colour (none at scale 1; the edge's, averaged, at a larger one).
//   strips  a 32x32 render target with two squares drawn as indexed triangle strips, one with 32-bit indices and one
//           with 16-bit ones, and a third drawn with the first texture stage disabled while a texture is bound (the
//           vertex's colour): its checksum, a pixel of each and one between. The same at any render scale.
//   plain   an off-screen plain surface copied by StretchRect to another of its size: the two checksums, the same;
//           and a stretched copy, which Direct3D 9 refuses between such surfaces.
//   frame   every frame: a ground plane to the horizon with a texture whose seven levels are seven colours (level 0
//           white), a slanted triangle, and `target` shown. The last frame read back: how many of the ground's pixels
//           are white (more with anisotropy) and how many pixels of the triangle's box are neither its colour nor the
//           background's (none at scale 1).
// --frames <n> (default 60): frames presented before it reads the last one, prints and ends.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);

#define W 320
#define H 240
static char line[256];
static void out(const char *s) { DWORD n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &w, 0); }
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { sprintf(line, "d3d9scene: %s failed: 0x%08lx\n", what, (unsigned long)hr); out(line); ExitProcess(1); } }
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

typedef struct { float x, y, z, rhw; DWORD color; } Flat;        // D3DFVF_XYZRHW | D3DFVF_DIFFUSE
typedef struct { float x, y, z, rhw, u, v; } Shown;              // D3DFVF_XYZRHW | D3DFVF_TEX1
typedef struct { float x, y, z, u, v; } Ground;                  // D3DFVF_XYZ | D3DFVF_TEX1
static IDirect3DDevice9 *dev;

static void stage(DWORD source) {   // stage 0 gives the vertex colour (D3DTA_DIFFUSE) or the texture (D3DTA_TEXTURE)
  IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLORARG1, source);
  IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, source);
}
// the pixels x0..x1-1, y0..y1-1, whole (Direct3D 9's pixel centres are at whole coordinates)
static void square(float x0, float y0, float x1, float y1, float z, DWORD color) {
  Flat v[4] = {{x0 - 0.5f, y0 - 0.5f, z, 1, color}, {x1 - 0.5f, y0 - 0.5f, z, 1, color}, {x0 - 0.5f, y1 - 0.5f, z, 1, color}, {x1 - 0.5f, y1 - 0.5f, z, 1, color}};
  IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE); check(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]), "DrawPrimitiveUP");
}
static void triangle(float ox, float oy, float k, DWORD color) {
  Flat v[3] = {{ox + 40.25f * k, oy + 20.75f * k, 0.5f, 1, color}, {ox + 150.5f * k, oy + 60.25f * k, 0.5f, 1, color}, {ox + 70.75f * k, oy + 110.5f * k, 0.5f, 1, color}};
  IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE); check(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, v, sizeof v[0]), "DrawPrimitiveUP");
}
// a render target's pixels (32-bit): read back into a system-memory surface, which stays locked for the caller
static IDirect3DSurface9 *read_back(IDirect3DSurface9 *target, UINT w, UINT h, D3DFORMAT format, D3DLOCKED_RECT *lr) {
  IDirect3DSurface9 *copy; check(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, w, h, format, D3DPOOL_SYSTEMMEM, &copy, 0), "CreateOffscreenPlainSurface");
  check(IDirect3DDevice9_GetRenderTargetData(dev, target, copy), "GetRenderTargetData");
  check(IDirect3DSurface9_LockRect(copy, lr, 0, D3DLOCK_READONLY), "LockRect");
  return copy;
}
static unsigned checksum(const D3DLOCKED_RECT *lr, UINT w, UINT h) {   // FNV-1a over the rows' red, green and blue
  unsigned hash = 2166136261u; const unsigned char *p = lr->pBits;
  for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) for (int c = 0; c < 3; c++) hash = (hash ^ p[y * lr->Pitch + 4 * x + c]) * 16777619u;
  return hash;
}
static DWORD rgb(const D3DLOCKED_RECT *lr, UINT x, UINT y) { return *(const DWORD *)((const unsigned char *)lr->pBits + y * lr->Pitch + 4 * x) & 0xFFFFFF; }

void start(void) {   // (the entry point: build.sh)
  const char *args = GetCommandLineA(), *fa = strstr(args, "--frames "); int frames = fa ? atoi(fa + 9) : 60;
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d9fixture";
  RegisterClassA(&wc);
  RECT wr = {0, 0, W, H}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d9fixture", "d3d9scene", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  if (!hwnd) { out("d3d9scene: no window\n"); ExitProcess(1); }
  IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
  if (!d3d) { out("d3d9scene: no Direct3D 9\n"); ExitProcess(1); }
  D3DPRESENT_PARAMETERS pp = {0};
  pp.BackBufferWidth = W; pp.BackBufferHeight = H; pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1; pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.hDeviceWindow = hwnd; pp.Windowed = TRUE; pp.EnableAutoDepthStencil = TRUE; pp.AutoDepthStencilFormat = D3DFMT_D24S8;
  check(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev), "CreateDevice");
  IDirect3DSurface9 *back, *depth;
  check(IDirect3DDevice9_GetRenderTarget(dev, 0, &back), "GetRenderTarget"); check(IDirect3DDevice9_GetDepthStencilSurface(dev, &depth), "GetDepthStencilSurface");
  IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE); IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
  IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_FALSE);
  D3DLOCKED_RECT lr;

  // fill: bytes written by the app, then a square drawn on whole pixels
  IDirect3DSurface9 *fill; check(IDirect3DDevice9_CreateRenderTarget(dev, 32, 32, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &fill, 0), "CreateRenderTarget");
  RECT part = {4, 6, 20, 18};
  check(IDirect3DDevice9_ColorFill(dev, fill, 0, 0xFF204060), "ColorFill"); check(IDirect3DDevice9_ColorFill(dev, fill, &part, 0xFFC08040), "ColorFill");
  check(IDirect3DDevice9_SetRenderTarget(dev, 0, fill), "SetRenderTarget"); check(IDirect3DDevice9_SetDepthStencilSurface(dev, 0), "SetDepthStencilSurface");
  IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_SetTexture(dev, 0, 0); stage(D3DTA_DIFFUSE);
  square(8, 8, 16, 16, 0.5f, 0xFF00FF00);
  IDirect3DDevice9_EndScene(dev);
  IDirect3DSurface9 *copy = read_back(fill, 32, 32, D3DFMT_A8R8G8B8, &lr);
  sprintf(line, "d3d9scene: fill 32x32 checksum %08x (1,1)=%06lx (5,7)=%06lx (10,10)=%06lx\n", checksum(&lr, 32, 32), (unsigned long)rgb(&lr, 1, 1), (unsigned long)rgb(&lr, 5, 7), (unsigned long)rgb(&lr, 10, 10)); out(line);
  IDirect3DSurface9_UnlockRect(copy); IDirect3DSurface9_Release(copy);

  // level: a level of a texture with three, and a depth buffer of its size; three squares at three depths
  IDirect3DTexture9 *levels; check(IDirect3DDevice9_CreateTexture(dev, 32, 32, 3, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &levels, 0), "CreateTexture (three levels)");
  IDirect3DSurface9 *level, *level_depth; check(IDirect3DTexture9_GetSurfaceLevel(levels, 1, &level), "GetSurfaceLevel");
  check(IDirect3DDevice9_CreateDepthStencilSurface(dev, 16, 16, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &level_depth, 0), "CreateDepthStencilSurface");
  check(IDirect3DDevice9_SetRenderTarget(dev, 0, level), "SetRenderTarget"); check(IDirect3DDevice9_SetDepthStencilSurface(dev, level_depth), "SetDepthStencilSurface");
  check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0), "Clear");
  IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_TRUE);
  IDirect3DDevice9_BeginScene(dev);
  square(0, 0, 16, 16, 0.75f, 0xFF2040C0); square(0, 0, 8, 16, 0.25f, 0xFFC04020); square(0, 0, 16, 8, 0.5f, 0xFF20C040);   // (the last one stays behind the second)
  IDirect3DDevice9_EndScene(dev);
  IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_FALSE);
  copy = read_back(level, 16, 16, D3DFMT_A8R8G8B8, &lr);
  sprintf(line, "d3d9scene: level 16x16 checksum %08x (2,2)=%06lx (12,2)=%06lx (12,12)=%06lx\n", checksum(&lr, 16, 16), (unsigned long)rgb(&lr, 2, 2), (unsigned long)rgb(&lr, 12, 2), (unsigned long)rgb(&lr, 12, 12)); out(line);
  IDirect3DSurface9_UnlockRect(copy); IDirect3DSurface9_Release(copy);

  // target: a slanted triangle in a texture
  IDirect3DTexture9 *target; check(IDirect3DDevice9_CreateTexture(dev, 64, 64, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &target, 0), "CreateTexture (target)");
  IDirect3DSurface9 *target0; check(IDirect3DTexture9_GetSurfaceLevel(target, 0, &target0), "GetSurfaceLevel");
  check(IDirect3DDevice9_SetRenderTarget(dev, 0, target0), "SetRenderTarget"); check(IDirect3DDevice9_SetDepthStencilSurface(dev, 0), "SetDepthStencilSurface");
  check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET, 0xFF102040, 1.0f, 0), "Clear");
  IDirect3DDevice9_BeginScene(dev); triangle(-14, -4, 0.4f, 0xFFFF8000); IDirect3DDevice9_EndScene(dev);
  copy = read_back(target0, 64, 64, D3DFMT_A8R8G8B8, &lr);
  int mixed = 0; for (UINT y = 0; y < 64; y++) for (UINT x = 0; x < 64; x++) { DWORD c = rgb(&lr, x, y); if (c != 0xFF8000 && c != 0x102040) mixed++; }
  sprintf(line, "d3d9scene: target 64x64 inside (20,20)=%06lx outside (60,60)=%06lx, %d pixels neither\n", (unsigned long)rgb(&lr, 20, 20), (unsigned long)rgb(&lr, 60, 60), mixed); out(line);
  IDirect3DSurface9_UnlockRect(copy); IDirect3DSurface9_Release(copy);
  check(IDirect3DDevice9_SetRenderTarget(dev, 0, back), "SetRenderTarget"); check(IDirect3DDevice9_SetDepthStencilSurface(dev, depth), "SetDepthStencilSurface");

  // the ground's texture: 64x64, each of its seven levels one colour
  static const DWORD level_color[7] = {0xFFFFFFFF, 0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF, 0xFF00FFFF};
  IDirect3DTexture9 *ground; check(IDirect3DDevice9_CreateTexture(dev, 64, 64, 0, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &ground, 0), "CreateTexture (ground)");
  for (UINT l = 0; l < 7; l++) {
    check(IDirect3DTexture9_LockRect(ground, l, &lr, 0, 0), "LockRect (ground)");
    for (UINT y = 0; y < 64u >> l; y++) for (UINT x = 0; x < 64u >> l; x++) *(DWORD *)((unsigned char *)lr.pBits + y * lr.Pitch + 4 * x) = level_color[l];
    IDirect3DTexture9_UnlockRect(ground, l);
  }
  // the camera one unit above the ground, looking along +z: 60 degrees up and down, 4:3, from 0.1 to 100
  static const D3DMATRIX world = {{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}}}, view = {{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1}}},
    projection = {{{1.2990381f, 0, 0, 0, 0, 1.7320508f, 0, 0, 0, 0, 1.001001f, 1, 0, 0, -0.1001001f, 0}}};
  static const Ground plane[4] = {{-30, 0, 0.5f, -15, 0.25f}, {30, 0, 0.5f, 15, 0.25f}, {-30, 0, 60, -15, 30}, {30, 0, 60, 15, 30}};
  static const Shown shown[4] = {{229.5f, 19.5f, 0.5f, 1, 0, 0}, {293.5f, 19.5f, 0.5f, 1, 1, 0}, {229.5f, 83.5f, 0.5f, 1, 0, 1}, {293.5f, 83.5f, 0.5f, 1, 1, 1}};

  // strips: two squares as indexed triangle strips out of one vertex buffer, the first with a 32-bit index buffer and
  // the second with a 16-bit one, and a third square with the first texture stage disabled while a texture is bound
  IDirect3DSurface9 *strips; check(IDirect3DDevice9_CreateRenderTarget(dev, 32, 32, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &strips, 0), "CreateRenderTarget (strips)");
  static const Flat corners[8] = {{1.5f, 1.5f, 0.5f, 1, 0xFFC020A0}, {9.5f, 1.5f, 0.5f, 1, 0xFFC020A0}, {1.5f, 9.5f, 0.5f, 1, 0xFFC020A0}, {9.5f, 9.5f, 0.5f, 1, 0xFFC020A0},           // pixels 2 to 9
                                  {19.5f, 1.5f, 0.5f, 1, 0xFF20A0C0}, {27.5f, 1.5f, 0.5f, 1, 0xFF20A0C0}, {19.5f, 9.5f, 0.5f, 1, 0xFF20A0C0}, {27.5f, 9.5f, 0.5f, 1, 0xFF20A0C0}};   // pixels 20 to 27
  IDirect3DVertexBuffer9 *vb; check(IDirect3DDevice9_CreateVertexBuffer(dev, sizeof corners, 0, D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_MANAGED, &vb, 0), "CreateVertexBuffer");
  void *bytes; check(IDirect3DVertexBuffer9_Lock(vb, 0, 0, &bytes, 0), "Lock (vertices)");
  for (UINT i = 0; i < sizeof corners; i++) ((unsigned char *)bytes)[i] = ((const unsigned char *)corners)[i];
  IDirect3DVertexBuffer9_Unlock(vb);
  IDirect3DIndexBuffer9 *wide, *narrow;
  check(IDirect3DDevice9_CreateIndexBuffer(dev, 4 * sizeof(DWORD), 0, D3DFMT_INDEX32, D3DPOOL_MANAGED, &wide, 0), "CreateIndexBuffer (32-bit)");
  check(IDirect3DIndexBuffer9_Lock(wide, 0, 0, &bytes, 0), "Lock (32-bit indices)"); for (DWORD i = 0; i < 4; i++) ((DWORD *)bytes)[i] = i; IDirect3DIndexBuffer9_Unlock(wide);
  check(IDirect3DDevice9_CreateIndexBuffer(dev, 4 * sizeof(WORD), 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &narrow, 0), "CreateIndexBuffer (16-bit)");
  check(IDirect3DIndexBuffer9_Lock(narrow, 0, 0, &bytes, 0), "Lock (16-bit indices)"); for (WORD i = 0; i < 4; i++) ((WORD *)bytes)[i] = (WORD)(4 + i); IDirect3DIndexBuffer9_Unlock(narrow);
  check(IDirect3DDevice9_SetRenderTarget(dev, 0, strips), "SetRenderTarget"); check(IDirect3DDevice9_SetDepthStencilSurface(dev, 0), "SetDepthStencilSurface");
  check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET, 0xFF102040, 1.0f, 0), "Clear");
  IDirect3DDevice9_BeginScene(dev); IDirect3DDevice9_SetTexture(dev, 0, 0); stage(D3DTA_DIFFUSE);
  IDirect3DDevice9_SetStreamSource(dev, 0, vb, 0, sizeof corners[0]); IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
  IDirect3DDevice9_SetIndices(dev, wide); check(IDirect3DDevice9_DrawIndexedPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 0, 8, 0, 2), "DrawIndexedPrimitive (a strip, 32-bit indices)");
  IDirect3DDevice9_SetIndices(dev, narrow); check(IDirect3DDevice9_DrawIndexedPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 0, 8, 0, 2), "DrawIndexedPrimitive (a strip, 16-bit indices)");
  // (the stage disabled: "To disable texture mapping, set this as the color operation for the first texture stage". The vertex's colour)
  IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)ground); IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_DISABLE);
  square(12, 18, 20, 26, 0.5f, 0xFFE0E020);
  IDirect3DDevice9_SetTexture(dev, 0, 0); stage(D3DTA_DIFFUSE);
  IDirect3DDevice9_EndScene(dev);
  copy = read_back(strips, 32, 32, D3DFMT_A8R8G8B8, &lr);
  sprintf(line, "d3d9scene: strips 32x32 checksum %08x 32-bit indices (5,5)=%06lx 16-bit (23,5)=%06lx between (15,5)=%06lx stage off (15,21)=%06lx\n", checksum(&lr, 32, 32),
          (unsigned long)rgb(&lr, 5, 5), (unsigned long)rgb(&lr, 23, 5), (unsigned long)rgb(&lr, 15, 5), (unsigned long)rgb(&lr, 15, 21)); out(line);
  IDirect3DSurface9_UnlockRect(copy); IDirect3DSurface9_Release(copy);
  check(IDirect3DDevice9_SetRenderTarget(dev, 0, back), "SetRenderTarget"); check(IDirect3DDevice9_SetDepthStencilSurface(dev, depth), "SetDepthStencilSurface");

  // plain: an off-screen plain surface copied by StretchRect to another of its size, the one copy it makes onto a
  // surface that is no render target; stretched, it is refused
  IDirect3DSurface9 *plain[2];
  for (int i = 0; i < 2; i++) {
    check(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 16, 16, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &plain[i], 0), "CreateOffscreenPlainSurface (plain)");
    check(IDirect3DSurface9_LockRect(plain[i], &lr, 0, 0), "LockRect (plain)");
    for (UINT y = 0; y < 16; y++) for (UINT x = 0; x < 16; x++) *(DWORD *)((unsigned char *)lr.pBits + y * lr.Pitch + 4 * x) = i ? 0xFF000000 : 0xFF000000 | (x * 16) << 16 | (y * 16) << 8 | ((x ^ y) * 16);
    IDirect3DSurface9_UnlockRect(plain[i]);
  }
  RECT quarter = {0, 0, 8, 8};
  HRESULT copied = IDirect3DDevice9_StretchRect(dev, plain[0], 0, plain[1], 0, D3DTEXF_NONE), stretched = IDirect3DDevice9_StretchRect(dev, plain[0], &quarter, plain[1], 0, D3DTEXF_NONE);
  unsigned sums[2];
  for (int i = 0; i < 2; i++) { check(IDirect3DSurface9_LockRect(plain[i], &lr, 0, D3DLOCK_READONLY), "LockRect (plain)"); sums[i] = checksum(&lr, 16, 16); IDirect3DSurface9_UnlockRect(plain[i]); }
  sprintf(line, "d3d9scene: plain 16x16 checksum %08x, its copy by StretchRect %s (%08x), a stretched one %s\n", sums[0], SUCCEEDED(copied) ? "made" : "refused", sums[1], FAILED(stretched) ? "refused" : "made"); out(line);

  int white = 0, edge = 0;
  for (int f = 0; f < frames; f++) {
    pump();
    check(IDirect3DDevice9_Clear(dev, 0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF102040, 1.0f, 0), "Clear");
    IDirect3DDevice9_BeginScene(dev);
    // the ground: the texture as it is, filtered linearly in every way
    IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &world); IDirect3DDevice9_SetTransform(dev, D3DTS_VIEW, &view); IDirect3DDevice9_SetTransform(dev, D3DTS_PROJECTION, &projection);
    IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_TRUE);
    IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)ground); stage(D3DTA_TEXTURE);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZ | D3DFVF_TEX1); check(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, plane, sizeof plane[0]), "DrawPrimitiveUP (ground)");
    IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_FALSE);
    // the triangle, in the sky
    IDirect3DDevice9_SetTexture(dev, 0, 0); stage(D3DTA_DIFFUSE); triangle(0, 0, 1, 0xFFFF8000);
    // the target's texture, a texel a pixel
    IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)target); stage(D3DTA_TEXTURE);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX1); check(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, shown, sizeof shown[0]), "DrawPrimitiveUP (target)");
    IDirect3DDevice9_SetTexture(dev, 0, 0);
    IDirect3DDevice9_EndScene(dev);
    if (f == frames - 1) {
      copy = read_back(back, W, H, D3DFMT_X8R8G8B8, &lr);
      for (UINT y = 121; y < H; y++) for (UINT x = 0; x < W; x++) { DWORD c = rgb(&lr, x, y); if ((c & 0xFF) >= 200 && (c >> 8 & 0xFF) >= 200 && (c >> 16) >= 200) white++; }
      for (UINT y = 16; y < 116; y++) for (UINT x = 36; x < 156; x++) { DWORD c = rgb(&lr, x, y); if (c != 0xFF8000 && c != 0x102040) edge++; }
      IDirect3DSurface9_UnlockRect(copy); IDirect3DSurface9_Release(copy);
    }
    check(IDirect3DDevice9_Present(dev, 0, 0, 0, 0), "Present");
  }
  sprintf(line, "d3d9scene: frame %dx%d ground white on %d pixels, the triangle's edge on %d pixels\n", W, H, white, edge); out(line);
  sprintf(line, "d3d9scene: %d frames\n", frames); out(line);
  ExitProcess(0);
}
