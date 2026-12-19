// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/many.c: what a Direct3D 11 game of 2016 does at its start and in a frame, as one program for
// 32-bit and 64-bit Windows that needs no shader compiler (its shaders are written here: sm4.h).
// The start: dxgi.dll loaded and its factory function found by name, the adapters listed; then
// D3D11CreateDevice with a list of feature levels and no swap chain; the device's IDXGIDevice and
// IDXGIDevice1, its adapter, the adapter's factory as IDXGIFactory, IDXGIFactory1 and IDXGIFactory2; a swap chain
// by IDXGIFactory::CreateSwapChain, released, then one by IDXGIFactory2::CreateSwapChainForHwnd of the window's
// size; GetDesc, GetDesc1, GetFullscreenDesc, GetHwnd, MakeWindowAssociation.
// The shaders: 7 vertex shaders and 302 pixel shaders made at run time from bytecode, each different.
// A frame: 300 cells of 16 x 16 pixels drawn into a texture, each with its own pixel shader: a colour; a texture
// wrapped or clamped; ten textures with ten samplers; a level of a texture whose levels GenerateMips made; half the
// cell discarded. Vertices go into a dynamic buffer with Map (NO_OVERWRITE until it is full, then DISCARD), the
// vertex shader's constants into a dynamic buffer (DISCARD), the pixel shader's by UpdateSubresource. Some cells
// add to what is there (a blend state), some are drawn mirrored with their back or front faces culled, some cut by
// a scissor rectangle, some covered or not by a second square nearer or further (a depth state). Two occlusion
// queries count a hidden and a visible square, an event query the frame's end. A square is drawn into a 4-sample
// target and resolved. The texture is copied (CopyResource) and the copy and the resolved square drawn into the
// back buffer. Presented with Present and Present1 in turn; after a third of the frames the back buffers become
// 400 x 300 (ResizeBuffers), after two thirds the window's size again (ResizeBuffers with 0 x 0).
// --display (where the desktop is an output: the 32-bit base): the output's description and modes, the closest
// mode; the sizes change by ResizeTarget and the WM_SIZE that follows, and the swap chain goes full screen and back.
// --frames N (default 12). The last frame is read back: its checksum and some of its pixels are printed.
// The lines with " gpu " are what the GPU made (Node's null back end draws nothing); those with " display" are
// printed with --display only.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "sm4.h"

#define W 320
#define H 240
#define CELL 16
#define COLS (W / CELL)
#define ROWS (H / CELL)
#define N_PS (COLS * ROWS)   // a pixel shader a cell
#define N_VS 7
#define QUADS 32             // the dynamic vertex buffer's room

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("many: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static int size_messages, size_w, size_h;
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  if (m == WM_SIZE) { size_messages++; size_w = LOWORD(lp); size_h = HIWORD(lp); }
  return DefWindowProcA(w, m, wp, lp);
}
static HWND make_window(void) {
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11many"; wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
  RegisterClassA(&wc);
  RECT r = {0, 0, W, H}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
  HWND h = CreateWindowExA(0, "d3d11many", "many", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  if (!h) { printf("many: CreateWindowExA failed: %lu\n", GetLastError()); ExitProcess(1); }
  return h;
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the shaders ----
static const Sig vs_in[] = {{"POSITION", 0, 0, 0, 3, 3}, {"TEXCOORD", 0, 0, 1, 3, 3}};
static const Sig vs_out[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"TEXCOORD", 0, 0, 1, 3, 3}, {"COLOR", 0, 0, 2, 15, 15}};
static const Sig ps_in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"TEXCOORD", 0, 0, 1, 3, 3}, {"COLOR", 0, 0, 2, 15, 15}};
static const Sig ps_out[] = {{"SV_Target", 0, 0, 0, 15, 15}};
// vertex shader k: the position is the vertex's placed by cb0[0] (x and y scale, x and y offset), its depth and w
// are cb0[1].xy; the texture coordinate goes through; the colour is cb0[2] with the channels of k + 1's bits
static unsigned make_vs(unsigned char *out, int k) {
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_cb(&s, 0, 3);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_input(&s, 1, 3);
  sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 3); sm4_dcl_output(&s, 2, 15);
  sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX); sm4_cb(&s, 0, 0, XYXX); sm4_cb(&s, 0, 0, SWZ(2, 3, 2, 2));
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_TEMP, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_cb(&s, 0, 1, SWZ(0, 0, 0, 1));
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 1, 3); sm4_src(&s, T_IN, 1, XYXX);
  sm4_op(&s, OP_MUL); sm4_dst(&s, T_OUT, 2, 15); sm4_cb(&s, 0, 2, XYZW); sm4_imm4(&s, (float)((k + 1) & 1), (float)((k + 1) >> 1 & 1), (float)((k + 1) >> 2 & 1), 1);
  sm4_op(&s, OP_RET);
  sm4_end(&s);
  return dxbc_build(out, vs_in, 2, vs_out, 3, &s);
}
// a cell's colour: every channel a whole number of 255ths, so that the pixel is that number on any GPU
static void cell_colour(int i, int rgb[3]) { rgb[0] = 5 + i % COLS * 12; rgb[1] = 3 + i / COLS * 16; rgb[2] = 20 + i * 7 % 200; }
static void tail(Sm4 *s) {   // every cell's end: times the vertex's colour, plus cb0[0]
  sm4_op(s, OP_MUL); sm4_dst(s, T_TEMP, 0, 15); sm4_src(s, T_TEMP, 0, XYZW); sm4_src(s, T_IN, 2, XYZW);
  sm4_op(s, OP_ADD); sm4_dst(s, T_OUT, 0, 15); sm4_src(s, T_TEMP, 0, XYZW); sm4_cb(s, 0, 0, XYZW);
  sm4_op(s, OP_RET);
}
static void head(Sm4 *s, int first_sampler, int samplers, int textures) {
  sm4_begin(s, 0);
  sm4_dcl_cb(s, 0, 1);
  for (int k = 0; k < samplers; k++) sm4_dcl_sampler(s, (unsigned)(first_sampler + k));
  for (int k = 0; k < textures; k++) sm4_dcl_texture2d(s, (unsigned)k);
  sm4_dcl_input_ps(s, 1, 3); sm4_dcl_input_ps(s, 2, 15); sm4_dcl_output(s, 0, 15); sm4_dcl_temps(s, 2);
}
// pixel shader i, of the kind i % 6:
// 0, 1  the cell's colour
// 2     t0 at twice the coordinate through s0 (wraps) or s1 (clamps); its green too or the cell's; the cell's blue
// 3     t0 to t9 through s0 to s9, each added or not (the bits of i * 37 + 1)
// 4     t0's level 1, 2 or 3 (sample_l), with the cell's green and blue as kind 2
// 5     nothing where the coordinate's x is under a half (discard), the cell's colour elsewhere
static unsigned make_ps(unsigned char *out, int i) {
  Sm4 s; int kind = i % 6, c[3], a = i / 6 & 1; cell_colour(i, c);
  float r = c[0] / 255.0f, g = c[1] / 255.0f, b = c[2] / 255.0f;
  switch (kind) {
  default:
    head(&s, 0, 0, 0);
    if (kind == 5) {
      sm4_op(&s, OP_LT); sm4_dst(&s, T_TEMP, 1, 1); sm4_one(&s, T_IN, 1, 0); sm4_imm1(&s, 0.5f);
      sm4_op(&s, OP_DISCARD | 1 << 18); sm4_one(&s, T_TEMP, 1, 0);   // discard_nz
    }
    sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, r, g, b, 1);
    break;
  case 2: case 4:
    head(&s, kind == 2 ? a : 0, 1, 1);
    if (kind == 2) {
      sm4_op(&s, OP_MUL); sm4_dst(&s, T_TEMP, 1, 3); sm4_src(&s, T_IN, 1, XYXX); sm4_imm4(&s, 2, 2, 0, 0);
      sm4_op(&s, OP_SAMPLE); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 1, XYXX); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, (unsigned)a);
    } else {
      sm4_op(&s, OP_SAMPLE_L); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 1, XYXX); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 0); sm4_imm1(&s, (float)(1 + i / 6 % 3));
    }
    sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_imm4(&s, 1, (float)a, 0, 1); sm4_imm4(&s, 0, a ? 0 : g, b, 0);
    break;
  case 3:
    head(&s, 0, 10, 10);
    sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, 0, 0, 0, 1);
    for (unsigned k = 0; k < 10; k++) {
      float w = (float)((i * 37 + 1) >> k & 1);
      sm4_op(&s, OP_SAMPLE); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_IN, 1, XYXX); sm4_src(&s, T_TEXTURE, k, XYZW); sm4_reg(&s, T_SAMPLER, k);
      sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 7); sm4_src(&s, T_TEMP, 1, SWZ(0, 1, 2, 0)); sm4_imm4(&s, w, w, w, 0); sm4_src(&s, T_TEMP, 0, SWZ(0, 1, 2, 0));
    }
    break;
  }
  tail(&s);
  sm4_end(&s);
  return dxbc_build(out, ps_in, 3, ps_out, 1, &s);
}
// the two others: one colour (r, g, b of 255) times the vertex's; t0 through s1 as it is
static unsigned make_solid_ps(unsigned char *out, int r, int g, int b) {
  Sm4 s; head(&s, 0, 0, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, r / 255.0f, g / 255.0f, b / 255.0f, 1);
  tail(&s); sm4_end(&s);
  return dxbc_build(out, ps_in, 3, ps_out, 1, &s);
}
static unsigned make_blit_ps(unsigned char *out) {
  static const Sig in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"TEXCOORD", 0, 0, 1, 3, 3}, {"COLOR", 0, 0, 2, 15, 0}};
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_sampler(&s, 1); sm4_dcl_texture2d(&s, 0); sm4_dcl_input_ps(&s, 1, 3); sm4_dcl_output(&s, 0, 15);
  sm4_op(&s, OP_SAMPLE); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_IN, 1, XYXX); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 1);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, in, 3, ps_out, 1, &s);
}

// ---- what the frames use ----
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static IDXGISwapChain1 *swap;
static ID3D11VertexShader *vs[N_VS]; static ID3D11PixelShader *ps[N_PS], *solid_ps, *blit_ps;
static ID3D11Buffer *quads, *vs_cb, *ps_cb, *unit_vb, *unit_ib;
static ID3D11RenderTargetView *back_rtv; static UINT back_w, back_h;
static UINT quad_at = QUADS;   // the next free quad of `quads`; full at first, so that the first Map discards
static int maps_discard, maps_no_overwrite;

// a square of the unit cell, `inset` 16ths in from its edges, into the dynamic buffer: its first vertex
static UINT quad(int inset) {
  D3D11_MAPPED_SUBRESOURCE m; float a = inset / 16.0f, b = 1 - a;
  if (quad_at == QUADS) { quad_at = 0; maps_discard++; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)quads, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (DISCARD)"); }
  else { maps_no_overwrite++; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)quads, 0, D3D11_MAP_WRITE_NO_OVERWRITE, 0, &m), "Map (NO_OVERWRITE)"); }
  float v[16] = {a, a, a, a, b, a, b, a, a, b, a, b, b, b, b, b};
  memcpy((char *)m.pData + 64 * quad_at, v, 64);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)quads, 0);
  return 4 * quad_at++;
}
// the vertex shader's constants: where the unit cell goes (clip space), its depth, the colour 1
static void place(float sx, float sy, float ox, float oy, float z) {
  D3D11_MAPPED_SUBRESOURCE m; float v[12] = {sx, sy, ox, oy, z, 1, 0, 0, 1, 1, 1, 1};
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)vs_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (constants)");
  memcpy(m.pData, v, sizeof v);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)vs_cb, 0);
}
static void place_cell(int i, int mirrored, float z) {
  float sx = 2.0f * CELL / W, sy = -2.0f * CELL / H, ox = -1 + (i % COLS) * sx, oy = 1 + (i / COLS) * sy;
  if (mirrored) place(-sx, sy, ox + sx, oy, z); else place(sx, sy, ox, oy, z);
}
static void viewport(UINT x, UINT y, UINT w, UINT h) { D3D11_VIEWPORT v = {(float)x, (float)y, (float)w, (float)h, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v); }
static ID3D11Texture2D *texture(UINT w, UINT h, UINT mips, UINT samples, UINT bind, UINT misc, const void *data) {
  D3D11_TEXTURE2D_DESC d = {0}; d.Width = w; d.Height = h; d.MipLevels = mips; d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = samples; d.BindFlags = bind; d.MiscFlags = misc;
  D3D11_SUBRESOURCE_DATA init = {data, 4 * w, 0}; ID3D11Texture2D *t;
  check(ID3D11Device_CreateTexture2D(dev, &d, data ? &init : 0, &t), "CreateTexture2D");
  return t;
}
static ID3D11ShaderResourceView *srv_of(ID3D11Texture2D *t) { ID3D11ShaderResourceView *v; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, 0, &v), "CreateShaderResourceView"); return v; }
static ID3D11RenderTargetView *rtv_of(ID3D11Texture2D *t) { ID3D11RenderTargetView *v; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &v), "CreateRenderTargetView"); return v; }
static ID3D11Buffer *buffer(UINT bytes, UINT bind, int dynamic, const void *data) {
  D3D11_BUFFER_DESC d = {0}; d.ByteWidth = bytes; d.BindFlags = bind; d.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT; d.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
  D3D11_SUBRESOURCE_DATA init = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, data ? &init : 0, &b), "CreateBuffer");
  return b;
}
// the back buffer's view again (after the swap chain is made, and after its buffers changed size)
static void take_back_buffer(void) {
  ID3D11Texture2D *t; DXGI_SWAP_CHAIN_DESC1 d;
  check(IDXGISwapChain1_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&t), "GetBuffer");
  back_rtv = rtv_of(t); ID3D11Texture2D_Release(t);
  check(IDXGISwapChain1_GetDesc1(swap, &d), "GetDesc1"); back_w = d.Width; back_h = d.Height;
}
static void resize(UINT w, UINT h) {
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); ID3D11RenderTargetView_Release(back_rtv);
  check(IDXGISwapChain1_ResizeBuffers(swap, 0, w, h, DXGI_FORMAT_UNKNOWN, 0), "ResizeBuffers");
  take_back_buffer();
}
static UINT64 wait_query(ID3D11Query *q, const char *what) {
  UINT64 v = 0; HRESULT hr;   // (asked until the GPU has it, as a game's loop does)
  while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &v, ID3D11Query_GetDataSize(q), 0)) == S_FALSE) Sleep(0);
  check(hr, what);
  return v;
}

int main(int argc, char **argv) {
  int frames = 12, display = 0;
  for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]); if (!strcmp(argv[i], "--display")) display = 1; }
  HWND hwnd = make_window();

  // ---- the start ----
  // what a game's look at the machine does before it makes a device: dxgi.dll loaded by name, its factory function
  // found by name (the newer one, else the older), the adapters listed
  typedef HRESULT (WINAPI *MakeFactory)(REFIID, void **);
  HMODULE dxgi = LoadLibraryW(L"dxgi.dll"); const char *by = "CreateDXGIFactory1";
  MakeFactory make = dxgi ? (MakeFactory)(void *)GetProcAddress(dxgi, by) : 0;
  if (dxgi && !make) make = (MakeFactory)(void *)GetProcAddress(dxgi, by = "CreateDXGIFactory");
  IDXGIFactory *listed = 0; IDXGIAdapter *one = 0; DXGI_ADAPTER_DESC first; UINT adapters = 0; HRESULT end;
  check(make ? make(&IID_IDXGIFactory, (void **)&listed) : E_NOINTERFACE, "the factory function of dxgi.dll, by name");
  memset(&first, 0, sizeof first);
  while ((end = IDXGIFactory_EnumAdapters(listed, adapters, &one)) == S_OK) { if (!adapters) check(IDXGIAdapter_GetDesc(one, &first), "IDXGIAdapter::GetDesc"); IDXGIAdapter_Release(one); adapters++; }
  printf("many: dxgi.dll loaded and %s found by name: %s, the first %s a name; after the last: %08lx\n", by, adapters ? "it lists adapters" : "it lists no adapter", first.Description[0] ? "with" : "without", (unsigned long)end);
  IDXGIFactory_Release(listed);
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
  D3D_FEATURE_LEVEL level = 0;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 3, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  printf("many: device at feature level %x (asked for b000, a100, a000; the device says %x)\n", (unsigned)level, (unsigned)ID3D11Device_GetFeatureLevel(dev));
  IDXGIDevice *xdev; IDXGIDevice1 *xdev1; IDXGIAdapter *adapter, *adapter1; IDXGIFactory *factory; IDXGIFactory1 *factory1; IDXGIFactory2 *factory2;
  check(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&xdev), "QueryInterface (IDXGIDevice)");
  check(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice1, (void **)&xdev1), "QueryInterface (IDXGIDevice1)");
  check(IDXGIDevice1_SetMaximumFrameLatency(xdev1, 1), "SetMaximumFrameLatency");
  UINT latency = 0; check(IDXGIDevice1_GetMaximumFrameLatency(xdev1, &latency), "GetMaximumFrameLatency");
  check(IDXGIDevice_GetAdapter(xdev, &adapter), "GetAdapter");
  check(IDXGIDevice1_GetParent(xdev1, &IID_IDXGIAdapter, (void **)&adapter1), "GetParent (the device's adapter)");
  DXGI_ADAPTER_DESC ad; memset(&ad, 0xEE, sizeof ad); check(IDXGIAdapter_GetDesc(adapter, &ad), "IDXGIAdapter::GetDesc");
  check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory, (void **)&factory), "GetParent (IDXGIFactory)");
  check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory1, (void **)&factory1), "GetParent (IDXGIFactory1)");
  check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory2), "GetParent (IDXGIFactory2)");
  ID3D11Device *again = 0; check(IDXGIDevice_QueryInterface(xdev, &IID_ID3D11Device, (void **)&again), "QueryInterface (back to the device)");
  printf("many: IDXGIDevice and IDXGIDevice1 (frame latency %u), the device back from it %s; its adapter %s by GetAdapter and GetParent, %s a name and %s video memory; the adapter's factory as IDXGIFactory, 1 and 2\n",
         latency, again == dev ? "the same" : "another", adapter == adapter1 ? "the same" : "another", ad.Description[0] && ad.Description[0] != 0xEEEE ? "with" : "without",
         ad.DedicatedVideoMemory || ad.SharedSystemMemory ? "some" : "no");
  // the card's own memory, as a game takes it for its texture budget: 1 GiB or more, not negative as a signed number of
  // the program's width, and what IDXGIAdapter3 gives as the budget
  IDXGIAdapter3 *adapter3; DXGI_QUERY_VIDEO_MEMORY_INFO vm; memset(&vm, 0xEE, sizeof vm);
  check(IDXGIAdapter_QueryInterface(adapter, &IID_IDXGIAdapter3, (void **)&adapter3), "QueryInterface (IDXGIAdapter3)");
  check(IDXGIAdapter3_QueryVideoMemoryInfo(adapter3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vm), "QueryVideoMemoryInfo");
  printf("many: the adapter's own video memory: %s, its budget %s\n", (SSIZE_T)ad.DedicatedVideoMemory >= (SSIZE_T)1 << 30 ? "1 GiB or more" : ad.DedicatedVideoMemory ? "too little, or negative" : "none",
         vm.Budget == ad.DedicatedVideoMemory ? "the same" : "another");
  IDXGIAdapter3_Release(adapter3);
  ID3D11Device_Release(again); IDXGIAdapter_Release(adapter1);
  if (display) {
    IDXGIOutput *output, *none = 0; DXGI_OUTPUT_DESC od; UINT n = 0, n2;
    check(IDXGIAdapter_EnumOutputs(adapter, 0, &output), "EnumOutputs");
    HRESULT hr = IDXGIAdapter_EnumOutputs(adapter, 1, &none);
    check(IDXGIOutput_GetDesc(output, &od), "IDXGIOutput::GetDesc");
    printf("many: display: output 0: the desktop %ldx%ld at %ld,%ld, %s; output 1: %08lx\n", od.DesktopCoordinates.right - od.DesktopCoordinates.left, od.DesktopCoordinates.bottom - od.DesktopCoordinates.top,
           od.DesktopCoordinates.left, od.DesktopCoordinates.top, od.AttachedToDesktop ? "attached" : "not attached", (unsigned long)hr);
    check(IDXGIOutput_GetDisplayModeList(output, DXGI_FORMAT_R8G8B8A8_UNORM, 0, &n, 0), "GetDisplayModeList (the count)");
    DXGI_MODE_DESC *modes = calloc(n + 1, sizeof *modes), want = {0}, got = {0}; n2 = n;
    check(IDXGIOutput_GetDisplayModeList(output, DXGI_FORMAT_R8G8B8A8_UNORM, 0, &n2, modes), "GetDisplayModeList");
    UINT has_720 = 0, bc = 7; for (UINT i = 0; i < n2; i++) if (modes[i].Width == 1280 && modes[i].Height == 720 && modes[i].Format == DXGI_FORMAT_R8G8B8A8_UNORM) has_720 = modes[i].RefreshRate.Numerator / modes[i].RefreshRate.Denominator;
    check(IDXGIOutput_GetDisplayModeList(output, DXGI_FORMAT_BC1_UNORM, 0, &bc, 0), "GetDisplayModeList (BC1)");
    want.Width = 1300; want.Height = 700; want.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    check(IDXGIOutput_FindClosestMatchingMode(output, &want, &got, (IUnknown *)dev), "FindClosestMatchingMode");
    printf("many: display: %u modes of R8G8B8A8_UNORM (%u read), 1280x720 at %u Hz among them, %u of BC1_UNORM; the closest to 1300x700 is %ux%u at %u/%u\n", n, n2, has_720, bc, got.Width, got.Height,
           got.RefreshRate.Numerator, got.RefreshRate.Denominator);
    free(modes); IDXGIOutput_Release(output);
  }
  // a swap chain the first way: IDXGIFactory::CreateSwapChain with a size
  DXGI_SWAP_CHAIN_DESC sd = {0}, sd2; IDXGISwapChain *old;
  sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.BufferDesc.RefreshRate.Numerator = 60; sd.BufferDesc.RefreshRate.Denominator = 1;
  sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
  check(IDXGIFactory_CreateSwapChain(factory, (IUnknown *)dev, &sd, &old), "CreateSwapChain");
  memset(&sd2, 0xEE, sizeof sd2); check(IDXGISwapChain_GetDesc(old, &sd2), "GetDesc");
  printf("many: CreateSwapChain: %ux%u format %u, %u buffer, %u sample, %s, %s, flags %u\n", sd2.BufferDesc.Width, sd2.BufferDesc.Height, (unsigned)sd2.BufferDesc.Format, sd2.BufferCount, sd2.SampleDesc.Count,
         sd2.OutputWindow == hwnd ? "our window" : "another window", sd2.Windowed ? "windowed" : "full screen", sd2.Flags);
  IDXGISwapChain_Release(old);
  // and the one the frames use: IDXGIFactory2::CreateSwapChainForHwnd, of the window's size
  DXGI_SWAP_CHAIN_DESC1 d1 = {0}, got1; DXGI_SWAP_CHAIN_FULLSCREEN_DESC fd; HWND its = 0, assoc = 0; IDXGIFactory2 *parent = 0;
  d1.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d1.SampleDesc.Count = 1; d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d1.BufferCount = 1; d1.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  d1.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
  check(IDXGIFactory2_CreateSwapChainForHwnd(factory2, (IUnknown *)dev, hwnd, &d1, 0, 0, &swap), "CreateSwapChainForHwnd");
  check(IDXGIFactory_MakeWindowAssociation(factory, hwnd, DXGI_MWA_NO_ALT_ENTER), "MakeWindowAssociation");
  check(IDXGIFactory_GetWindowAssociation(factory, &assoc), "GetWindowAssociation");
  memset(&got1, 0xEE, sizeof got1); check(IDXGISwapChain1_GetDesc1(swap, &got1), "GetDesc1");
  memset(&fd, 0xEE, sizeof fd); check(IDXGISwapChain1_GetFullscreenDesc(swap, &fd), "GetFullscreenDesc");
  check(IDXGISwapChain1_GetHwnd(swap, &its), "GetHwnd");
  check(IDXGISwapChain1_GetParent(swap, &IID_IDXGIFactory2, (void **)&parent), "GetParent (the swap chain's factory)");
  printf("many: CreateSwapChainForHwnd: %ux%u (the window's) format %u, %u buffer, %u sample, flags %u, %s, %s; the window associated is %s; its factory is %s\n", got1.Width, got1.Height, (unsigned)got1.Format,
         got1.BufferCount, got1.SampleDesc.Count, got1.Flags, fd.Windowed ? "windowed" : "full screen", its == hwnd ? "our window" : "another window", assoc == hwnd ? "ours" : "another", parent == factory2 ? "the adapter's" : "another");
  IDXGIFactory2_Release(parent);
  take_back_buffer();

  // ---- the shaders, each from its bytecode ----
  unsigned char *code = malloc(4096), *first_vs = malloc(4096), (*sums)[16] = malloc(16 * (N_VS + N_PS + 2)); unsigned size, first_size = 0, made = 0, different = 0;
  for (int k = 0; k < N_VS; k++) {
    size = make_vs(code, k); memcpy(sums[made++], code + 4, 16);
    if (!k) { memcpy(first_vs, code, size); first_size = size; }
    check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs[k]), "CreateVertexShader");
  }
  for (int i = 0; i < N_PS; i++) { size = make_ps(code, i); memcpy(sums[made++], code + 4, 16); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps[i]), "CreatePixelShader"); }
  size = make_solid_ps(code, 200, 160, 240); memcpy(sums[made++], code + 4, 16); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &solid_ps), "CreatePixelShader (one colour)");
  size = make_blit_ps(code); memcpy(sums[made++], code + 4, 16); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &blit_ps), "CreatePixelShader (a texture as it is)");
  for (unsigned i = 0; i < made; i++) { unsigned j = 0; while (j < i && memcmp(sums[i], sums[j], 16)) j++; different += j == i; }
  printf("many: %u shaders made from bytecode (%d vertex, %d pixel), %u of them different\n", made, N_VS, N_PS + 2, different);
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  ID3D11InputLayout *layout; check(ID3D11Device_CreateInputLayout(dev, elems, 2, first_vs, first_size, &layout), "CreateInputLayout");

  // ---- buffers, textures, samplers, states ----
  static const float unit[16] = {0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1}; static const unsigned short six[6] = {0, 1, 2, 2, 1, 3};
  quads = buffer(64 * QUADS, D3D11_BIND_VERTEX_BUFFER, 1, 0); vs_cb = buffer(48, D3D11_BIND_CONSTANT_BUFFER, 1, 0); ps_cb = buffer(16, D3D11_BIND_CONSTANT_BUFFER, 0, 0);
  unit_vb = buffer(sizeof unit, D3D11_BIND_VERTEX_BUFFER, 0, unit); unit_ib = buffer(sizeof six, D3D11_BIND_INDEX_BUFFER, 0, six);
  // t0 of kind 2: 4 x 4 texels, each its own colour, given at creation
  unsigned char px[8 * 8 * 4];
  for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) { unsigned char *p = px + 4 * (4 * y + x); p[0] = (unsigned char)(10 + 60 * x); p[1] = (unsigned char)(15 + 60 * y); p[2] = (unsigned char)(7 + 40 * (x ^ y)); p[3] = 255; }
  ID3D11ShaderResourceView *pattern = srv_of(texture(4, 4, 1, 1, D3D11_BIND_SHADER_RESOURCE, 0, px)), *flat[10], *mipped, *target_srv, *copy_srv, *resolved_srv;
  // the ten of kind 3: 2 x 2 texels of one colour, written with UpdateSubresource (the last one texel by texel, with a box)
  for (int k = 0; k < 10; k++) {
    ID3D11Texture2D *t = texture(2, 2, 1, 1, D3D11_BIND_SHADER_RESOURCE, 0, 0);
    for (int j = 0; j < 4; j++) { px[4 * j] = (unsigned char)(2 * k + 1); px[4 * j + 1] = (unsigned char)(20 - 2 * k); px[4 * j + 2] = (unsigned char)(k * k % 23 + 1); px[4 * j + 3] = 255; }
    if (k < 9) ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, 0, 0, px, 8, 0);
    else for (UINT j = 0; j < 4; j++) { D3D11_BOX box = {j & 1, j >> 1, 0, (j & 1) + 1, (j >> 1) + 1, 1}; ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, 0, &box, px + 4 * j, 4, 0); }
    flat[k] = srv_of(t);
  }
  // t0 of kind 4: 8 x 8 texels in two colours by turns, whose mean is 100, 80, 60 in every level GenerateMips makes
  for (int j = 0; j < 64; j++) { int odd = (j ^ j >> 3) & 1; px[4 * j] = odd ? 200 : 0; px[4 * j + 1] = odd ? 100 : 60; px[4 * j + 2] = odd ? 40 : 80; px[4 * j + 3] = 255; }
  ID3D11Texture2D *mip_tex = texture(8, 8, 0, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, D3D11_RESOURCE_MISC_GENERATE_MIPS, 0);
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)mip_tex, 0, 0, px, 32, 0);
  mipped = srv_of(mip_tex); ID3D11DeviceContext_GenerateMips(ctx, mipped);
  D3D11_TEXTURE2D_DESC md; ID3D11Texture2D_GetDesc(mip_tex, &md);
  // the cells' target with its depth, its copy, the 4-sample target and what it resolves into
  ID3D11Texture2D *target = texture(W, H, 1, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, 0), *copy = texture(W, H, 1, 1, D3D11_BIND_SHADER_RESOURCE, 0, 0);
  ID3D11Texture2D *ms = texture(64, 64, 1, 4, D3D11_BIND_RENDER_TARGET, 0, 0), *resolved = texture(64, 64, 1, 1, D3D11_BIND_SHADER_RESOURCE, 0, 0), *depth;
  UINT ms_levels = 0; check(ID3D11Device_CheckMultisampleQualityLevels(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 4, &ms_levels), "CheckMultisampleQualityLevels");
  UINT support = 0; check(ID3D11Device_CheckFormatSupport(dev, DXGI_FORMAT_D24_UNORM_S8_UINT, &support), "CheckFormatSupport");
  ID3D11RenderTargetView *target_rtv = rtv_of(target), *ms_rtv = rtv_of(ms); ID3D11DepthStencilView *dsv;
  target_srv = srv_of(target); copy_srv = srv_of(copy); resolved_srv = srv_of(resolved); (void)target_srv;
  D3D11_TEXTURE2D_DESC dd = {0}; dd.Width = W; dd.Height = H; dd.MipLevels = 1; dd.ArraySize = 1; dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.SampleDesc.Count = 1; dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
  check(ID3D11Device_CreateTexture2D(dev, &dd, 0, &depth), "CreateTexture2D (depth)");
  check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth, 0, &dsv), "CreateDepthStencilView");
  printf("many: 14 textures (the one with %u levels), 4 samples of R8G8B8A8_UNORM at %u quality level, D24_UNORM_S8_UINT %s a depth buffer\n", md.MipLevels, ms_levels, support & D3D11_FORMAT_SUPPORT_DEPTH_STENCIL ? "is" : "is not");
  ID3D11SamplerState *samplers[10];
  for (int k = 0; k < 10; k++) {   // s0 wraps and s1 clamps, both without filtering; the others each differ
    static const unsigned char filter[10] = {0, 0, 0x15, 0x15, 0x15, 0, 0x15, 0x15, 0, 0}, u[10] = {1, 3, 1, 3, 2, 2, 1, 3, 1, 3}, v[10] = {1, 3, 1, 3, 2, 2, 3, 1, 3, 2};
    D3D11_SAMPLER_DESC d = {0}; d.Filter = filter[k]; d.AddressU = u[k]; d.AddressV = v[k]; d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; d.MaxAnisotropy = 1; d.ComparisonFunc = D3D11_COMPARISON_NEVER; d.MaxLOD = D3D11_FLOAT32_MAX;
    check(ID3D11Device_CreateSamplerState(dev, &d, &samplers[k]), "CreateSamplerState");
  }
  ID3D11RasterizerState *rs_none, *rs_back, *rs_front, *rs_scissor; ID3D11BlendState *bs_off, *bs_add; ID3D11DepthStencilState *ds_less, *ds_off;
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs_none), "CreateRasterizerState");
  rd.CullMode = D3D11_CULL_BACK; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs_back), "CreateRasterizerState (back)");
  rd.CullMode = D3D11_CULL_FRONT; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs_front), "CreateRasterizerState (front)");
  rd.CullMode = D3D11_CULL_NONE; rd.ScissorEnable = TRUE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs_scissor), "CreateRasterizerState (scissor)");
  D3D11_BLEND_DESC bd = {0}; bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
  bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  check(ID3D11Device_CreateBlendState(dev, &bd, &bs_off), "CreateBlendState");
  bd.RenderTarget[0].BlendEnable = TRUE; bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
  check(ID3D11Device_CreateBlendState(dev, &bd, &bs_add), "CreateBlendState (add)");
  D3D11_DEPTH_STENCIL_DESC zd = {0}; zd.DepthEnable = TRUE; zd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; zd.DepthFunc = D3D11_COMPARISON_LESS;
  check(ID3D11Device_CreateDepthStencilState(dev, &zd, &ds_less), "CreateDepthStencilState");
  zd.DepthEnable = FALSE; zd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; zd.DepthFunc = D3D11_COMPARISON_ALWAYS;
  check(ID3D11Device_CreateDepthStencilState(dev, &zd, &ds_off), "CreateDepthStencilState (off)");
  ID3D11Query *hidden, *visible, *event; D3D11_QUERY_DESC qd = {D3D11_QUERY_OCCLUSION, 0};
  check(ID3D11Device_CreateQuery(dev, &qd, &hidden), "CreateQuery"); check(ID3D11Device_CreateQuery(dev, &qd, &visible), "CreateQuery");
  qd.Query = D3D11_QUERY_EVENT; check(ID3D11Device_CreateQuery(dev, &qd, &event), "CreateQuery (event)");

  // ---- the frames ----
  UINT64 seen_hidden = 0, seen_visible = 0; BOOL ended = FALSE; int presents = 0, size_before = size_messages;
  for (int f = 0; f < frames; f++) {
    pump();
    if (f == frames / 3) {
      if (display) {   // the window's client area becomes the mode's size; its WM_SIZE is the app's sign to resize the buffers
        DXGI_MODE_DESC m = {0}; m.Width = 400; m.Height = 300; m.Format = DXGI_FORMAT_R8G8B8A8_UNORM; int before = size_messages;
        check(IDXGISwapChain1_ResizeTarget(swap, &m), "ResizeTarget"); pump();
        RECT r; GetClientRect(hwnd, &r); resize(0, 0);
        printf("many: display: ResizeTarget 400x300: %s, the client area %ldx%ld, the back buffer %ux%u\n", size_messages > before && size_w == 400 && size_h == 300 ? "WM_SIZE 400x300" : "no WM_SIZE of that size", r.right, r.bottom, back_w, back_h);
      } else resize(400, 300);
      printf("many: frame %d: the back buffer is %ux%u\n", f, back_w, back_h);
    }
    if (display && f == frames / 2) {   // full screen in the mode of the back buffer's size, then back
      BOOL on = 0; IDXGIOutput *o = 0, *o2 = 0; DXGI_OUTPUT_DESC od; DXGI_SWAP_CHAIN_DESC sd3; DXGI_SWAP_CHAIN_FULLSCREEN_DESC fd3; RECT r;
      check(IDXGISwapChain1_SetFullscreenState(swap, TRUE, 0), "SetFullscreenState"); pump();
      check(IDXGISwapChain1_GetFullscreenState(swap, &on, &o), "GetFullscreenState"); check(IDXGISwapChain1_GetContainingOutput(swap, &o2), "GetContainingOutput");
      check(IDXGIOutput_GetDesc(o2, &od), "IDXGIOutput::GetDesc"); check(IDXGISwapChain1_GetDesc(swap, &sd3), "GetDesc"); check(IDXGISwapChain1_GetFullscreenDesc(swap, &fd3), "GetFullscreenDesc");
      GetClientRect(hwnd, &r);
      printf("many: display: full screen: state %d with %s output, GetDesc and GetFullscreenDesc say %s and %s, the desktop is %ldx%ld, the client area %ldx%ld\n", (int)on, o && o == o2 ? "its" : "no", sd3.Windowed ? "windowed" : "full screen",
             fd3.Windowed ? "windowed" : "full screen", od.DesktopCoordinates.right, od.DesktopCoordinates.bottom, r.right, r.bottom);
      if (o) IDXGIOutput_Release(o); IDXGIOutput_Release(o2);
      resize(0, 0);
      check(IDXGISwapChain1_SetFullscreenState(swap, FALSE, 0), "SetFullscreenState (back)"); pump(); o = 0;
      check(IDXGISwapChain1_GetFullscreenState(swap, &on, &o), "GetFullscreenState"); check(IDXGISwapChain1_GetContainingOutput(swap, &o2), "GetContainingOutput");
      check(IDXGIOutput_GetDesc(o2, &od), "IDXGIOutput::GetDesc"); GetClientRect(hwnd, &r); resize(0, 0);
      printf("many: display: and back: state %d with %s output, the desktop is %ldx%ld, the client area %ldx%ld, the back buffer %ux%u\n", (int)on, o ? "an" : "no", od.DesktopCoordinates.right, od.DesktopCoordinates.bottom, r.right, r.bottom, back_w, back_h);
      IDXGIOutput_Release(o2);
    }
    if (f == 2 * frames / 3 && f != frames / 3) {
      if (display) { DXGI_MODE_DESC m = {0}; m.Width = W; m.Height = H; m.Format = DXGI_FORMAT_R8G8B8A8_UNORM; check(IDXGISwapChain1_ResizeTarget(swap, &m), "ResizeTarget (back)"); pump(); }
      resize(0, 0);   // the window's client area
      printf("many: frame %d: the back buffer is %ux%u\n", f, back_w, back_h);
    }

    // the cells, into the target
    static const float clear[4] = {16 / 255.0f, 32 / 255.0f, 48 / 255.0f, 1}, none[4] = {0, 0, 0, 0}, some[4] = {8 / 255.0f, 0, 4 / 255.0f, 0}, black[4] = {0, 0, 0, 1}, sky[4] = {40 / 255.0f, 80 / 255.0f, 120 / 255.0f, 1};
    UINT stride = 16, zero = 0; const float *added = 0;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &target_rtv, dsv); viewport(0, 0, W, H);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, target_rtv, clear); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &quads, &stride, &zero);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &vs_cb); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &ps_cb);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 10, samplers);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, ds_less, 0);
    for (int i = 0; i < N_PS; i++) {
      int kind = i % 6, scissor = i % 17 == 8, back = i % 11 == 5, front = i % 11 == 6;
      const float *add = i % 9 == 1 ? some : none;
      if (add != added) { ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)ps_cb, 0, 0, add, 0, 0); added = add; }
      place_cell(i, back || front, 0.5f);
      ID3D11DeviceContext_RSSetState(ctx, scissor ? rs_scissor : back ? rs_back : front ? rs_front : rs_none);
      if (scissor) { D3D11_RECT r = {i % COLS * CELL, i / COLS * CELL, i % COLS * CELL + CELL, i / COLS * CELL + CELL / 2}; ID3D11DeviceContext_RSSetScissorRects(ctx, 1, &r); }
      ID3D11DeviceContext_OMSetBlendState(ctx, i % 7 == 3 ? bs_add : bs_off, 0, 0xFFFFFFFFu);
      ID3D11DeviceContext_VSSetShader(ctx, vs[i % N_VS], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps[i], 0, 0);
      if (kind == 3) ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 10, flat); else ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, kind == 4 ? &mipped : &pattern);
      ID3D11DeviceContext_Draw(ctx, 4, quad(i % 3));
      if (i % 10 == 9 || i % 10 == 4) {   // a smaller square in one colour: nearer (it shows), or further (it does not)
        if (added != none) { ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)ps_cb, 0, 0, none, 0, 0); added = none; }
        place_cell(i, 0, i % 10 == 9 ? 0.25f : 0.75f);
        ID3D11DeviceContext_RSSetState(ctx, rs_none); ID3D11DeviceContext_OMSetBlendState(ctx, bs_off, 0, 0xFFFFFFFFu);
        ID3D11DeviceContext_VSSetShader(ctx, vs[6], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, solid_ps, 0, 0);
        ID3D11DeviceContext_Draw(ctx, 4, quad(5));
      }
    }
    // counted: a square behind cell 0 (no sample passes), one of 8 x 8 pixels before cell 1 (64 pass)
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)ps_cb, 0, 0, none, 0, 0);
    ID3D11DeviceContext_RSSetState(ctx, rs_none); ID3D11DeviceContext_OMSetBlendState(ctx, bs_off, 0, 0xFFFFFFFFu);
    ID3D11DeviceContext_VSSetShader(ctx, vs[6], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, solid_ps, 0, 0);
    ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)hidden); place_cell(0, 0, 0.75f); ID3D11DeviceContext_Draw(ctx, 4, quad(0)); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)hidden);
    ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)visible); place_cell(1, 0, 0.25f); ID3D11DeviceContext_Draw(ctx, 4, quad(4)); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)visible);

    // a square from x = 16.5 to 48.5 in the 4-sample target: its left and right columns are half covered
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &ms_rtv, 0); viewport(0, 0, 64, 64); ID3D11DeviceContext_OMSetDepthStencilState(ctx, ds_off, 0);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, ms_rtv, sky);
    place(1, -1, -1 + 16.5f * 2 / 64, 0.5f, 0); ID3D11DeviceContext_Draw(ctx, 4, quad(0));
    ID3D11DeviceContext_ResolveSubresource(ctx, (ID3D11Resource *)resolved, 0, (ID3D11Resource *)ms, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)target);

    // the copy over the whole back buffer, the resolved square in its top right corner
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back_rtv, 0); viewport(0, 0, back_w, back_h);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, back_rtv, black);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &unit_vb, &stride, &zero); ID3D11DeviceContext_IASetIndexBuffer(ctx, unit_ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_PSSetShader(ctx, blit_ps, 0, 0); place(2, -2, -1, 1, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &copy_srv); ID3D11DeviceContext_DrawIndexed(ctx, 6, 0, 0);
    viewport(back_w - 64, 0, 64, 64);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &resolved_srv); ID3D11DeviceContext_DrawIndexed(ctx, 6, 0, 0);
    ID3D11ShaderResourceView *no_srv = 0; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &no_srv);
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)event);

    if (f & 1) { DXGI_PRESENT_PARAMETERS pp = {0}; check(IDXGISwapChain1_Present1(swap, 1, 0, &pp), "Present1"); }
    else check(IDXGISwapChain1_Present(swap, 1, 0), "Present");
    presents++;
    if (f == frames - 1) { ended = (BOOL)wait_query(event, "GetData (event)"); seen_hidden = wait_query(hidden, "GetData (hidden)"); seen_visible = wait_query(visible, "GetData (visible)"); }
  }
  UINT last = 0; check(IDXGISwapChain1_GetLastPresentCount(swap, &last), "GetLastPresentCount");
  printf("many: %d frames presented (the swap chain counts %u), %d draws each; the vertex buffer was mapped %d times with DISCARD and %d with NO_OVERWRITE\n", presents, last, N_PS + 2 * (N_PS / 10) + 5,
         maps_discard, maps_no_overwrite);
  if (display) printf("many: display: %d WM_SIZE since the first frame\n", size_messages - size_before);
  printf("many: the event query is %s\n", ended ? "done" : "not done");
  // (Direct3D counts the samples, 0 and 64 here; WebGPU only says whether any passed, and a GPU may answer 1 for 64)
  printf("many: gpu queries: of the hidden square %s passed, of the visible one %s\n", seen_hidden ? "samples" : "no sample", seen_visible ? "samples" : "no sample");

  // ---- the last frame, read back ----
  ID3D11Texture2D *bb, *staging; D3D11_TEXTURE2D_DESC td; D3D11_MAPPED_SUBRESOURCE m;
  check(IDXGISwapChain1_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  ID3D11Texture2D_GetDesc(bb, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &staging), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const unsigned char *p = m.pData; unsigned hash = 2166136261u;
  for (unsigned y = 0; y < td.Height; y++) for (unsigned x = 0; x < 4 * td.Width; x++) hash = (hash ^ p[y * m.RowPitch + x]) * 16777619u;
  printf("many: gpu frame %ux%u checksum %08x\n", td.Width, td.Height, hash);
  // three pixels of some cells: 3 and 12 pixels in from the cell's corner (beside the smaller squares), and its middle
  static const short cells[] = {0, 1, 2, 3, 4, 6, 8, 9, 10, 11, 25, 27, 104, 150, 213, 299};
  for (unsigned k = 0; k < sizeof cells / sizeof *cells; k++) {
    int i = cells[k]; printf("many: gpu cell %d:", i);
    for (int j = 0; j < 3; j++) { int o = j == 0 ? 3 : j == 1 ? 8 : 12; const unsigned char *q = p + (unsigned)(i / COLS * CELL + o) * m.RowPitch + 4 * (i % COLS * CELL + o); printf(" %u,%u,%u,%u", q[0], q[1], q[2], q[3]); }
    printf("\n");
  }
  if (td.Width >= 64) {
    printf("many: gpu resolved:");
    for (int j = 0; j < 4; j++) { static const unsigned char at[4][2] = {{8, 8}, {16, 32}, {32, 32}, {48, 32}}; const unsigned char *q = p + at[j][1] * m.RowPitch + 4 * (td.Width - 64 + at[j][0]); printf(" %u,%u,%u,%u", q[0], q[1], q[2], q[3]); }
    printf("\n");
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
  printf("many: done\n");
  fflush(stdout);
  return 0;
}
