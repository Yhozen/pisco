// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/ddraw/ddraw.c: a DirectDraw 4 and Direct3D 6 program of our own, as a game of 1998 is written: full screen in
// 16 bits, a flipping chain, pixels written by locking a surface, Blt with and without a colour key, and a scene
// drawn with Direct3D that is locked, read and written over before it is shown. It prints what it reads back.
// Lines "ddraw: cpu:" need no GPU; those of "ddraw: gpu:" are pixels Direct3D drew. expected.txt is what it prints under
// Wine (tools/oracle-wine). Colours are ones 5 and 6 bits hold exactly, so a 16-bit target and a 32-bit one agree.
// tests/gfx/ddraw.sh runs it. No C runtime of its own (build.sh): its C functions are msvcrt.dll's.
#define COBJMACROS
#define INITGUID
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);
__declspec(dllimport) int vsprintf(char *, const char *, __builtin_va_list);

static char line[1024];
static void say(const char *f, ...) {
  __builtin_va_list a; __builtin_va_start(a, f); int n = sprintf(line, "ddraw: "); n += vsprintf(line + n, f, a); __builtin_va_end(a);
  line[n++] = '\n'; DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, (DWORD)n, &w, 0);
}
static void must(HRESULT hr, const char *what) { if (FAILED(hr)) { say("%s failed: 0x%08lx", what, (unsigned long)hr); ExitProcess(1); } }
#define DO(call) must(call, #call)

static IDirectDraw4 *dd; static IDirectDrawSurface4 *front, *back, *depth;
static DDSURFACEDESC2 desc(void) { DDSURFACEDESC2 d; memset(&d, 0, sizeof d); d.dwSize = sizeof d; return d; }
static WORD get(IDirectDrawSurface4 *s, int x, int y) {
  DDSURFACEDESC2 d = desc(); DO(IDirectDrawSurface4_Lock(s, 0, &d, DDLOCK_WAIT | DDLOCK_READONLY, 0));
  WORD v = *(WORD *)((BYTE *)d.lpSurface + y * d.lPitch + 2 * x); DO(IDirectDrawSurface4_Unlock(s, 0)); return v;
}
static void put(IDirectDrawSurface4 *s, int x, int y, int w, int h, WORD v) {
  DDSURFACEDESC2 d = desc(); DO(IDirectDrawSurface4_Lock(s, 0, &d, DDLOCK_WAIT, 0));
  for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) *(WORD *)((BYTE *)d.lpSurface + j * d.lPitch + 2 * i) = v;
  DO(IDirectDrawSurface4_Unlock(s, 0));
}
static void fill(IDirectDrawSurface4 *s, RECT *r, DWORD v) { DDBLTFX fx; memset(&fx, 0, sizeof fx); fx.dwSize = sizeof fx; fx.dwFillColor = v; DO(IDirectDrawSurface4_Blt(s, r, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fx)); }
static IDirectDrawSurface4 *surface(DWORD caps, int w, int h, const DDPIXELFORMAT *f) {
  DDSURFACEDESC2 d = desc(); d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | (f ? DDSD_PIXELFORMAT : 0); d.dwWidth = (DWORD)w; d.dwHeight = (DWORD)h; d.ddsCaps.dwCaps = caps; if (f) d.ddpfPixelFormat = *f;
  IDirectDrawSurface4 *s = 0; DO(IDirectDraw4_CreateSurface(dd, &d, &s, 0)); return s;
}

// ---- the display, surfaces ----
static int drivers, modes16;
static BOOL WINAPI driver(GUID *g, LPSTR text, LPSTR name, LPVOID p) { (void)text; (void)name; if (!g && p == &drivers) drivers++; return TRUE; }
static HRESULT WINAPI mode(LPDDSURFACEDESC2 d, LPVOID p) { if (d->ddpfPixelFormat.dwRGBBitCount == 16 && ((d->dwWidth == 640 && d->dwHeight == 480) || (d->dwWidth == 800 && d->dwHeight == 600))) ++*(int *)p; return DDENUMRET_OK; }
static void display(HWND hwnd) {
  IDirectDraw *one, *again; DO(DirectDrawEnumerateA(driver, &drivers)); say("cpu: display: %d driver without a GUID", drivers);
  DO(DirectDrawCreate(0, &one, 0)); DO(IDirectDraw_QueryInterface(one, &IID_IDirectDraw4, (void **)&dd)); DO(IDirectDraw4_QueryInterface(dd, &IID_IDirectDraw, (void **)&again));
  say("cpu: display: the first interface again: %s", one == again ? "the same" : "another"); IDirectDraw_Release(again); IDirectDraw_Release(one);
  DO(IDirectDraw4_EnumDisplayModes(dd, 0, 0, &modes16, mode)); say("cpu: display: %d of 640x480 and 800x600 in 16 bits", modes16);
  DO(IDirectDraw4_SetCooperativeLevel(dd, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)); DO(IDirectDraw4_SetDisplayMode(dd, 640, 480, 16, 0, 0));
  DDSURFACEDESC2 d = desc(); DO(IDirectDraw4_GetDisplayMode(dd, &d)); RECT r; GetClientRect(hwnd, &r);
  say("cpu: display: mode %lux%lu, %lu bits, masks %lx %lx %lx, the window %ldx%ld", d.dwWidth, d.dwHeight, d.ddpfPixelFormat.dwRGBBitCount, d.ddpfPixelFormat.dwRBitMask, d.ddpfPixelFormat.dwGBitMask, d.ddpfPixelFormat.dwBBitMask, r.right, r.bottom);
  d = desc(); d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT; d.dwBackBufferCount = 1; d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
  DO(IDirectDraw4_CreateSurface(dd, &d, &front, 0)); DDSCAPS2 c; memset(&c, 0, sizeof c); c.dwCaps = DDSCAPS_BACKBUFFER; DO(IDirectDrawSurface4_GetAttachedSurface(front, &c, &back));
  d = desc(); DO(IDirectDrawSurface4_GetSurfaceDesc(back, &d)); say("cpu: chain: the back buffer %lux%lu, %lu bits, caps %lx", d.dwWidth, d.dwHeight, d.ddpfPixelFormat.dwRGBBitCount, d.ddsCaps.dwCaps & (DDSCAPS_BACKBUFFER | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE | DDSCAPS_PRIMARYSURFACE));
  fill(front, 0, 0); fill(back, 0, 0);
}
static void chain(void) {
  put(front, 10, 10, 4, 4, 0x1111); put(back, 10, 10, 4, 4, 0x2222);
  say("cpu: chain: front %04x, back %04x", get(front, 11, 11), get(back, 11, 11));
  DO(IDirectDrawSurface4_Flip(front, 0, DDFLIP_WAIT)); say("cpu: chain: after a flip front %04x, back %04x", get(front, 11, 11), get(back, 11, 11));
  put(back, 11, 11, 1, 1, 0x3333); DO(IDirectDrawSurface4_Flip(front, 0, DDFLIP_WAIT)); say("cpu: chain: after another front %04x and %04x, back %04x", get(front, 11, 11), get(front, 10, 10), get(back, 11, 11));
  DDSURFACEDESC2 d = desc(); RECT r = {10, 10, 14, 14}; DO(IDirectDrawSurface4_Lock(front, &r, &d, DDLOCK_WAIT, 0)); say("cpu: chain: a rectangle locked begins with %04x", *(WORD *)d.lpSurface); DO(IDirectDrawSurface4_Unlock(front, &r));
  say("cpu: chain: Unlock of what is not locked 0x%08lx, IsLost 0x%lx", (unsigned long)IDirectDrawSurface4_Unlock(front, 0), (unsigned long)IDirectDrawSurface4_IsLost(front));
}
static void blits(void) {
  IDirectDrawSurface4 *s = surface(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY, 8, 8, 0); put(s, 0, 0, 8, 8, 0xF81F); put(s, 2, 2, 4, 4, 0x07E0);
  fill(back, 0, 0x001F); RECT part = {100, 100, 120, 120}; fill(back, &part, 0xF800); say("cpu: blit: filled %04x, a rectangle of it %04x %04x", get(back, 99, 100), get(back, 100, 100), get(back, 120, 120));
  DO(IDirectDrawSurface4_BltFast(back, 200, 100, s, 0, DDBLTFAST_WAIT)); say("cpu: blit: fast %04x %04x", get(back, 200, 100), get(back, 203, 103));
  say("cpu: blit: fast with a key that was not set 0x%08lx", (unsigned long)IDirectDrawSurface4_BltFast(back, 220, 120, s, 0, DDBLTFAST_WAIT | DDBLTFAST_SRCCOLORKEY));
  DDCOLORKEY k = {0xF81F, 0xF81F}; DO(IDirectDrawSurface4_SetColorKey(s, DDCKEY_SRCBLT, &k)); DO(IDirectDrawSurface4_BltFast(back, 200, 120, s, 0, DDBLTFAST_WAIT | DDBLTFAST_SRCCOLORKEY));
  say("cpu: blit: keyed %04x %04x", get(back, 200, 120), get(back, 203, 123));
  RECT key_to = {240, 120, 248, 128}; IDirectDrawSurface4 *none = surface(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY, 8, 8, 0); say("cpu: blit: a key that was not set 0x%08lx", (unsigned long)IDirectDrawSurface4_Blt(back, &key_to, none, 0, DDBLT_WAIT | DDBLT_KEYSRC, 0)); IDirectDrawSurface4_Release(none);
  RECT to = {300, 100, 316, 116}; DO(IDirectDrawSurface4_Blt(back, &to, s, 0, DDBLT_WAIT, 0)); say("cpu: blit: stretched %04x %04x %04x", get(back, 303, 103), get(back, 304, 104), get(back, 312, 112));
  DDPIXELFORMAT dxt; memset(&dxt, 0, sizeof dxt); dxt.dwSize = sizeof dxt; dxt.dwFlags = DDPF_FOURCC; dxt.dwFourCC = 0x31545844; dxt.dwRGBBitCount = 16; IDirectDrawSurface4 *small = surface(DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY, 64, 64, &dxt);
  DDBLTFX fx; memset(&fx, 0, sizeof fx); fx.dwSize = sizeof fx; fx.dwFillColor = 0x5A5A5A; say("cpu: blit: a colour fill of a compressed surface 0x%08lx", (unsigned long)IDirectDrawSurface4_Blt(small, 0, 0, 0, DDBLT_COLORFILL | DDBLT_WAIT, &fx)); IDirectDrawSurface4_Release(small);
  say("cpu: blit: past the edge 0x%08lx", (unsigned long)IDirectDrawSurface4_BltFast(back, 636, 100, s, 0, DDBLTFAST_WAIT));
  IDirectDrawSurface4_Release(s);
}

// ---- Direct3D 6 ----
typedef struct { float x, y, z, rhw; DWORD diffuse, specular; float u, v; } Vertex;   // D3DFVF_TLVERTEX
enum { FVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1 };
static IDirect3DDevice3 *dev; static int found[2]; static Vertex quad[4];
static HRESULT WINAPI device(GUID *g, LPSTR text, LPSTR name, LPD3DDEVICEDESC hal, LPD3DDEVICEDESC hel, LPVOID p) {
  (void)text; (void)name; (void)hel; if (p != found) return D3DENUMRET_CANCEL;
  if (IsEqualGUID(g, &IID_IDirect3DHALDevice)) found[0] = hal->dwSize == sizeof *hal && hal->dwFlags; if (IsEqualGUID(g, &IID_IDirect3DRGBDevice)) found[1] = 1; return D3DENUMRET_OK;
}
static DDPIXELFORMAT format1555, format4444, format16; static int formats;
static HRESULT WINAPI texture_format(LPDDPIXELFORMAT f, LPVOID p) {
  (void)p; if (f->dwRGBBitCount == 16 && f->dwFlags == (DDPF_RGB | DDPF_ALPHAPIXELS)) { if (f->dwRGBAlphaBitMask == 0x8000) format1555 = *f, formats++; if (f->dwRGBAlphaBitMask == 0xF000) format4444 = *f, formats++; } return D3DENUMRET_OK;
}
static HRESULT WINAPI depth_format(LPDDPIXELFORMAT f, LPVOID p) { (void)p; if (f->dwZBufferBitDepth == 16 && f->dwFlags == DDPF_ZBUFFER) format16 = *f, formats++; return D3DENUMRET_OK; }
static void rect(float x, float y, float w, float h, float z, DWORD c) {   // a fan's corners
  static const float u[4] = {0, 1, 1, 0}, v[4] = {0, 0, 1, 1}; for (int i = 0; i < 4; i++) quad[i] = (Vertex){x + u[i] * w, y + v[i] * h, z, 1, c, 0, u[i], v[i]};
}
static void fan(void) { DO(IDirect3DDevice3_DrawPrimitive(dev, D3DPT_TRIANGLEFAN, FVF, quad, 4, D3DDP_DONOTLIGHT | D3DDP_DONOTCLIP | D3DDP_DONOTUPDATEEXTENTS)); }
static void rs(D3DRENDERSTATETYPE s, DWORD v) { DO(IDirect3DDevice3_SetRenderState(dev, s, v)); }
static void tss(DWORD n, D3DTEXTURESTAGESTATETYPE s, DWORD v) { DO(IDirect3DDevice3_SetTextureStageState(dev, n, s, v)); }
static IDirect3DTexture2 *texture(const DDPIXELFORMAT *f, WORD a, WORD b) {   // 4x4: the left half a, the right half b; loaded from system memory, as games do
  IDirectDrawSurface4 *s = surface(DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY, 4, 4, f), *t = surface(DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_ALLOCONLOAD, 4, 4, f); IDirect3DTexture2 *from, *to;
  put(s, 0, 0, 2, 4, a); put(s, 2, 0, 2, 4, b); DO(IDirectDrawSurface4_QueryInterface(s, &IID_IDirect3DTexture2, (void **)&from)); DO(IDirectDrawSurface4_QueryInterface(t, &IID_IDirect3DTexture2, (void **)&to));
  DO(IDirect3DTexture2_Load(to, from)); IDirect3DTexture2_Release(from); IDirectDrawSurface4_Release(s); IDirectDrawSurface4_Release(t); return to;
}
static void scene(void) {
  IDirect3D3 *d3d; IDirect3DViewport3 *view; IDirect3DMaterial3 *m; DO(IDirectDraw4_QueryInterface(dd, &IID_IDirect3D3, (void **)&d3d));
  DO(IDirect3D3_EnumDevices(d3d, device, found)); DO(IDirect3D3_EnumZBufferFormats(d3d, &IID_IDirect3DHALDevice, depth_format, 0)); say("cpu: device: HAL %d, RGB %d, a 16-bit depth format %d", found[0], found[1], formats);
  depth = surface(DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY, 640, 480, &format16); DO(IDirectDrawSurface4_AddAttachedSurface(back, depth)); DO(IDirect3D3_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &dev, 0));
  formats = 0; DO(IDirect3DDevice3_EnumTextureFormats(dev, texture_format, 0)); DWORD z, op, op1; DO(IDirect3DDevice3_GetRenderState(dev, D3DRENDERSTATE_ZENABLE, &z)); DO(IDirect3DDevice3_GetTextureStageState(dev, 0, D3DTSS_COLOROP, &op)); DO(IDirect3DDevice3_GetTextureStageState(dev, 1, D3DTSS_COLOROP, &op1));
  say("cpu: device: 16-bit textures with alpha %d; it starts with depth %lu, the stages' operations %lu and %lu", formats, z, op, op1);
  DO(IDirect3D3_CreateViewport(d3d, &view, 0)); DO(IDirect3DDevice3_AddViewport(dev, view)); D3DVIEWPORT2 vp; memset(&vp, 0, sizeof vp); vp.dwSize = sizeof vp; vp.dwWidth = 640; vp.dwHeight = 480; vp.dvClipX = -1; vp.dvClipY = 1; vp.dvClipWidth = vp.dvClipHeight = 2; vp.dvMaxZ = 1;
  DO(IDirect3DViewport3_SetViewport2(view, &vp)); DO(IDirect3DDevice3_SetCurrentViewport(dev, view));
  D3DMATERIAL mat; D3DMATERIALHANDLE h; memset(&mat, 0, sizeof mat); mat.dwSize = sizeof mat; mat.diffuse.b = 1; DO(IDirect3D3_CreateMaterial(d3d, &m, 0)); DO(IDirect3DMaterial3_SetMaterial(m, &mat)); DO(IDirect3DMaterial3_GetHandle(m, dev, &h)); DO(IDirect3DViewport3_SetBackground(view, h));
  D3DRECT all = {{0}, {0}, {640}, {480}}; put(back, 0, 0, 640, 480, 0xFFFF); DO(IDirect3DViewport3_Clear(view, 1, &all, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER)); say("gpu: clear: the background's %04x", get(back, 5, 5));

  DO(IDirect3DDevice3_BeginScene(dev)); rs(D3DRENDERSTATE_CULLMODE, D3DCULL_NONE); tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2); tss(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE); tss(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
  rect(10, 10, 20, 20, 0.5f, 0xFFFF0000); fan(); rect(20, 20, 20, 20, 0.75f, 0xFF00FF00); fan(); rect(5, 5, 10, 10, 0.25f, 0xFFFFFFFF); fan();
  say("gpu: depth: red %04x, behind it red %04x, beside it green %04x, before it white %04x, outside %04x", get(back, 18, 12), get(back, 25, 25), get(back, 35, 35), get(back, 12, 12), get(back, 9, 20));
  rect(100, 10, 10, 10, 0.5f, 0xFFFF0000); say("gpu: edges: the first pixel %04x, the last %04x, the next %04x", (fan(), get(back, 100, 10)), get(back, 109, 19), get(back, 110, 10));
  static WORD index[6] = {0, 1, 2, 0, 2, 3}; rect(120, 10, 10, 10, 0.5f, 0xFFFFFF00); DO(IDirect3DDevice3_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, FVF, quad, 4, index, 6, 0)); say("gpu: indexed: %04x %04x", get(back, 121, 18), get(back, 128, 11));
  put(back, 200, 10, 10, 10, 0x07E0); rs(D3DRENDERSTATE_ALPHABLENDENABLE, TRUE); rs(D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE); rs(D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE); rect(205, 10, 10, 10, 0.5f, 0xFFFF0000); fan(); rs(D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
  say("gpu: over pixels written: %04x, added to them %04x, beside them %04x", get(back, 202, 12), get(back, 207, 12), get(back, 212, 12));

  IDirect3DTexture2 *t = texture(&format1555, 0xFC00, 0x03E0), *u = texture(&format4444, 0xFFFF, 0xF00F); DO(IDirect3DDevice3_SetTexture(dev, 0, t)); tss(0, D3DTSS_COLORARG1, D3DTA_TEXTURE); tss(0, D3DTSS_COLOROP, D3DTOP_MODULATE); tss(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE); tss(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  tss(0, D3DTSS_MAGFILTER, D3DTFG_POINT); rect(300, 10, 16, 16, 0.5f, 0xFFFFFFFF); fan(); say("gpu: texture: 1555 %04x %04x", get(back, 303, 15), get(back, 312, 15));
  rs(D3DRENDERSTATE_ALPHATESTENABLE, TRUE); rs(D3DRENDERSTATE_ALPHAREF, 1); rs(D3DRENDERSTATE_ALPHAFUNC, D3DCMP_GREATEREQUAL); rect(320, 10, 16, 16, 0.5f, 0xFFFFFFFF); fan(); say("gpu: texture: with the alpha test %04x %04x", get(back, 323, 15), get(back, 332, 15)); rs(D3DRENDERSTATE_ALPHATESTENABLE, FALSE);
  DO(IDirect3DDevice3_SetTexture(dev, 1, u)); tss(1, D3DTSS_COLOROP, D3DTOP_MODULATE); tss(1, D3DTSS_COLORARG1, D3DTA_TEXTURE); tss(1, D3DTSS_COLORARG2, D3DTA_CURRENT); tss(1, D3DTSS_TEXCOORDINDEX, 0); tss(1, D3DTSS_MAGFILTER, D3DTFG_POINT); rect(340, 10, 16, 16, 0.5f, 0xFFFFFFFF); fan();
  say("gpu: texture: two stages %04x %04x", get(back, 343, 15), get(back, 352, 15)); tss(1, D3DTSS_COLOROP, D3DTOP_DISABLE); DO(IDirect3DDevice3_SetTexture(dev, 1, 0));
  DO(IDirect3DDevice3_SetTexture(dev, 0, 0)); tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2); rs(D3DRENDERSTATE_FOGENABLE, TRUE); rs(D3DRENDERSTATE_FOGCOLOR, 0x00FF); rect(400, 10, 10, 10, 0.5f, 0xFFFF0000); fan(); for (int i = 0; i < 4; i++) quad[i].x += 20, quad[i].specular = 0xFF000000; fan(); rs(D3DRENDERSTATE_FOGENABLE, FALSE);
  say("gpu: fog: a vertex of factor 0 %04x, of factor 1 %04x", get(back, 405, 15), get(back, 425, 15));
  DO(IDirect3DDevice3_EndScene(dev)); DO(IDirectDrawSurface4_Flip(front, 0, DDFLIP_WAIT)); say("gpu: flip: the scene is on the front %04x, the back is what the front was %04x", get(front, 18, 12), get(back, 11, 11));
  DO(IDirect3DViewport3_Clear2(view, 1, &all, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFFFF00FF, 1, 0)); say("gpu: flip: a clear goes to the new back buffer %04x, not the front %04x", get(back, 18, 12), get(front, 18, 12));
  // all of a drawn surface written over with what it held before the draw, by a fill and by a copy: nothing drawn is left (the small
  // quad after it makes the pixels come from the target)
  IDirectDrawSurface4 *blue = surface(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY, 640, 480, 0); fill(blue, 0, 0x001F); WORD over[2];
  for (int i = 0; i < 2; i++) {
    for (int k = 0; k < 2; k++) {
      if (i) DO(IDirectDrawSurface4_BltFast(back, 0, 0, blue, 0, DDBLTFAST_WAIT)); else fill(back, 0, 0x001F);
      DO(IDirect3DDevice3_BeginScene(dev)); if (k) rect(50, 50, 5, 5, 0.5f, 0xFFFFFFFF); else rect(10, 10, 20, 20, 0.5f, 0xFFFF0000); fan(); DO(IDirect3DDevice3_EndScene(dev));
    }
    over[i] = get(back, 18, 12);
  }
  say("gpu: replaced: a fill over what was drawn %04x, a copy over it %04x, what was drawn after %04x", over[0], over[1], get(back, 52, 52)); IDirectDrawSurface4_Release(blue);
  // a part of the target, of the depth alone, and past the edge
  D3DRECT part = {{100}, {100}, {120}, {110}}, low = {{100}, {200}, {120}, {210}}, edge = {{630}, {470}, {700}, {500}}; DO(IDirect3DViewport3_Clear2(view, 1, &part, D3DCLEAR_TARGET, 0xFF00FF00, 1, 0)); DO(IDirect3DViewport3_Clear2(view, 1, &edge, D3DCLEAR_TARGET, 0xFF0000FF, 1, 0));
  DO(IDirect3DViewport3_Clear2(view, 1, &all, D3DCLEAR_ZBUFFER, 0, 0, 0)); DO(IDirect3DViewport3_Clear2(view, 1, &low, D3DCLEAR_ZBUFFER, 0, 1, 0));
  DO(IDirect3DDevice3_BeginScene(dev)); rect(90, 195, 40, 20, 0.5f, 0xFFFFFFFF); fan(); DO(IDirect3DDevice3_EndScene(dev));
  say("gpu: clear: a part %04x %04x, beside it %04x %04x, at the edge %04x", get(back, 100, 100), get(back, 119, 109), get(back, 99, 100), get(back, 120, 109), get(back, 639, 479));
  say("gpu: clear: the depth of a part: drawn there %04x %04x, not beside it %04x %04x", get(back, 100, 200), get(back, 119, 209), get(back, 99, 205), get(back, 120, 205));
  IDirect3DTexture2_Release(t); IDirect3DTexture2_Release(u); IDirect3DMaterial3_Release(m); IDirect3DViewport3_Release(view); say("cpu: device: references left %lu", IDirect3DDevice3_Release(dev)); IDirect3D3_Release(d3d);
}

// The free video memory falls by a texture at least when one is made, and is back once it is gone: Thief Gold measures
// what its textures take this way
static DWORD available(void) { DDSCAPS2 c; memset(&c, 0, sizeof c); c.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM; DWORD all = 0, left = 0; DO(IDirectDraw4_GetAvailableVidMem(dd, &c, &all, &left)); return left; }
static void memory(void) {
  DWORD before = available(); IDirectDrawSurface4 *s = surface(DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY, 256, 256, &format1555); DWORD with = available(); IDirectDrawSurface4_Release(s);
  say("cpu: memory: a texture takes its 128 KiB or more %d, all back after it %d", before - with >= 0x20000 && before > with, available() == before);
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }
// `paced` as an argument (ddraw.sh's part with a display): what 120 turns take that flip, that wait for the display's
// blank, that do the one after the other, and that flip at once
static int has(const char *s, const char *what) { for (; *s; s++) { int i = 0; while (what[i] && s[i] == what[i]) i++; if (!what[i]) return 1; } return 0; }
static void turns(const char *name, int wait, int flip, DWORD flags) {
  LARGE_INTEGER t0, t, f; QueryPerformanceFrequency(&f); t0.QuadPart = 0;
  for (int i = 0; i <= 120; i++) {
    if (wait) DO(IDirectDraw4_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, 0));
    if (flip) DO(IDirectDrawSurface4_Flip(front, 0, flags));
    if (!i) QueryPerformanceCounter(&t0);
  }
  QueryPerformanceCounter(&t); say("paced: %s %d ms", name, (int)((t.QuadPart - t0.QuadPart) * 1000 / f.QuadPart));
}
void start(void) {   // (the entry point: build.sh)
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "ddraw"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "ddraw", "ddraw", WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, 0, 0, wc.hInstance, 0); if (!hwnd) ExitProcess(1);
  display(hwnd); chain();
  if (has(GetCommandLineA(), " paced")) { turns("flip", 0, 1, DDFLIP_WAIT); turns("wait", 1, 0, 0); turns("both", 1, 1, DDFLIP_WAIT); turns("at-once", 0, 1, DDFLIP_WAIT | DDFLIP_NOVSYNC); ExitProcess(0); }
  blits(); scene(); memory();
  DO(IDirectDrawSurface4_DeleteAttachedSurface(back, 0, depth)); IDirectDrawSurface4_Release(depth); IDirectDrawSurface4_Release(back); say("cpu: end: the chain's references left %lu", IDirectDrawSurface4_Release(front));
  DO(IDirectDraw4_RestoreDisplayMode(dd)); say("done"); ExitProcess(0);
}
