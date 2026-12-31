// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-pipes/pipes.c: a Direct3D 11 program of our own that meets thousands of pipeline states over its
// frames, as a game meets them while it plays, for 32-bit and 64-bit Windows. Its shaders are written here
// (../d3d11-many/sm4.h): no shader compiler and no shader of anyone else's.
// Pipeline j (0 to N - 1, --pipelines N, default 3000) draws with pixel shader j / 4, vertex shader j / 4 % 4, blend
// state j % 2 (off, or adding to what is there) and topology j / 2 % 2 (a strip of 4 vertices, or a list of 6
// indices), its vertices 16 or 32 bytes apart (j / 16 % 2). So N pipelines are N / 2 pipeline states of Direct3D 11
// (the topology and the stride are not part of one) and N different pipelines of WebGPU. A pixel shader is 24
// multiply-adds that end multiplied by a constant the program sets to 0, and then its colour: every channel a whole
// number of 255ths, the same on any GPU.
// Frame f draws pipelines j from max(0, h - 300) to h - 1, h = min(N, (f + 1) * K) (--new K, default 30), each in
// cell j % 300 of 20 x 15 cells of 16 x 16 pixels: K pipelines are new in each frame, the other draws use pipelines
// met before. After the last new one, --tail frames (default 10) draw the last 300 again. The last frame is read back:
// its checksum and some cells. The lines with " gpu " are what the GPU made (Node's null back end draws nothing).
// --seed S (default 0) changes the pixel shaders' constants but not the picture: other shaders, which no cache of the
// browser's or the system's has compiled before (a measurement of the first run). --vsync: each present waits for the
// display's next frame (an interval of 1), as a game's does, rather than none. --queries: an occlusion query around
// each frame's last draw, whose pipeline is new, and at the end how many of them saw nothing: none, also when a draw
// is skipped as its pipeline is not made (a game takes a count of 0 for a hidden thing, and stops drawing it).
// Its depth state is let go and made again in every frame, and it says whether a state made twice is one object: it is on
// Direct3D 11, and the number of pipelines stays N.
// --apart: the four pipelines of a pixel shader come N / 4 pipelines after each other, not one after the other: a
// shader met long before gets a new pipeline (a back end that let go of its module makes it again). Then each cell of
// the last frame is compared with its pipeline's colour, and how many are right is said.
// --compute C: frame 2 begins with C dispatches (64 at most) of C new compute shaders. Shader c stores a colour of its own
// in texture c, which it declares as four floats and which is bound with a view of R8G8B8A8_UNORM. How many textures
// have their shader's colour at the end is said.
// --read F: frame 3 begins with a read of 4 KiB at 2 MiB of the file F, in this thread, as a game that waits for its data.
// --back: frame 5 begins with the frame before it read back (a staging texture, mapped to be read), as a game does that
// looks at its own picture. The middle of the last cell is said: with fewer than 300 pipelines, the colour of the clear.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../d3d11-many/sm4.h"

#define W 320
#define H 240
#define CELL 16
#define COLS (W / CELL)
#define CELLS (COLS * (H / CELL))
#define N_VS 4
#define CHAIN 24   // a pixel shader's multiply-adds

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("pipes: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the shaders ----
static const Sig vs_in[] = {{"POSITION", 0, 0, 0, 3, 3}, {"TEXCOORD", 0, 0, 1, 3, 3}};
static const Sig vs_out[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"TEXCOORD", 0, 0, 1, 3, 3}, {"COLOR", 0, 0, 2, 15, 15}};
static const Sig ps_in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"TEXCOORD", 0, 0, 1, 3, 3}, {"COLOR", 0, 0, 2, 15, 15}};
static const Sig ps_out[] = {{"SV_Target", 0, 0, 0, 15, 15}};
// vertex shader k: the unit cell's position placed by cb0[0] (x and y scale, x and y offset), at depth 0.5; the
// texture coordinate goes through; the colour is (1, 1, 1, 1) times 1 + k * cb0[1].x (0 at run time)
static unsigned make_vs(unsigned char *out, int k) {
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_cb(&s, 0, 2);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_input(&s, 1, 3);
  sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 3); sm4_dcl_output(&s, 2, 15);
  sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX); sm4_cb(&s, 0, 0, XYXX); sm4_cb(&s, 0, 0, SWZ(2, 3, 2, 2));
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_TEMP, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_imm4(&s, 0, 0, 0.5f, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 1, 3); sm4_src(&s, T_IN, 1, XYXX);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_OUT, 2, 15); sm4_cb(&s, 0, 1, SWZ(0, 0, 0, 0)); sm4_imm4(&s, (float)k, (float)k, (float)k, (float)k); sm4_imm4(&s, 1, 1, 1, 1);
  sm4_op(&s, OP_RET);
  sm4_end(&s);
  return dxbc_build(out, vs_in, 2, vs_out, 3, &s);
}
// pipeline j's colour: each channel a whole number of 255ths
static void colour(int j, int rgb[3]) { rgb[0] = 20 + j * 7 % 200; rgb[1] = 10 + j * 13 % 220; rgb[2] = 30 + j / 4 * 29 % 190; }
// pixel shader i: r0 from the texture coordinate through CHAIN multiply-adds of its own constants (r0 stays in 0..1),
// then r0 * cb0[1].x (0) + the colour of pipeline 4 * i, times the vertex's colour, plus cb0[0] (0)
static unsigned seed;
static unsigned make_ps(unsigned char *out, int i) {
  Sm4 s; int c[3]; colour(4 * i, c);
  sm4_begin(&s, 0);
  sm4_dcl_cb(&s, 0, 2);
  sm4_dcl_input_ps(&s, 1, 3); sm4_dcl_input_ps(&s, 2, 15); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 1, SWZ(0, 1, 0, 1));
  for (int k = 0; k < CHAIN; k++) {
    unsigned h = (unsigned)(i * 2654435761u) ^ (unsigned)(k * 40503u) ^ seed * 2246822519u;
    float a = (h & 255) / 512.0f, b = (h >> 8 & 255) / 512.0f, d = (h >> 16 & 255) / 512.0f, e = (h >> 24) / 512.0f;
    sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, SWZ(1, 2, 3, 0)); sm4_imm4(&s, 0.5f, 0.5f, 0.5f, 0.5f); sm4_imm4(&s, a, b, d, e);
  }
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_cb(&s, 0, 1, SWZ(0, 0, 0, 0)); sm4_imm4(&s, c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, 1);
  sm4_op(&s, OP_MUL); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_IN, 2, XYZW);
  sm4_op(&s, OP_ADD); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_cb(&s, 0, 0, XYZW);
  sm4_op(&s, OP_RET);
  sm4_end(&s);
  return dxbc_build(out, ps_in, 3, ps_out, 1, &s);
}

// compute shader c (5.0, groups of 8 x 8): u0[thread] = its colour
static void compute_colour(int c, int rgb[3]) { rgb[0] = 3 + 4 * c; rgb[1] = 250 - 3 * c; rgb[2] = 7 * c % 251; }
static unsigned make_cs(unsigned char *out, int c) {
  enum { T_UAV = 30, T_THREAD = 32, DCL_GLOBAL = 106, DCL_GROUP = 155, DCL_UAV_TYPED = 156, OP_STORE_UAV = 164 };
  Sm4 s; int rgb[3]; compute_colour(c, rgb);
  sm4_begin(&s, 0); s.w[0] = 0x00050050;
  sm4_op(&s, DCL_GLOBAL | 1 << 11);
  sm4_op(&s, DCL_UAV_TYPED | 3 << 11); sm4_reg(&s, T_UAV, 0); sm4_word(&s, 0x5555);
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020032);   // (vThreadID.xy)
  sm4_op(&s, DCL_GROUP); sm4_word(&s, 8); sm4_word(&s, 8); sm4_word(&s, 1);
  sm4_op(&s, OP_STORE_UAV); sm4_dst(&s, T_UAV, 0, 15); sm4_word(&s, 0x00020546); sm4_imm4(&s, rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1);   // (at vThreadID.xyyy)
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, 0, 0, 0, 0, &s);
}

static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Buffer *buffer(UINT bytes, UINT bind, int dynamic, const void *data) {
  D3D11_BUFFER_DESC d = {0}; d.ByteWidth = bytes; d.BindFlags = bind; d.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT; d.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
  D3D11_SUBRESOURCE_DATA init = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, data ? &init : 0, &b), "CreateBuffer");
  return b;
}

int main(int argc, char **argv) {
  int n = 3000, per = 30, tail = 10, vsync = 0, queries = 0, apart = 0, n_cs = 0, look = 0; const char *late = 0;
  for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "--vsync")) vsync = 1; if (!strcmp(argv[i], "--queries")) queries = 1; if (!strcmp(argv[i], "--apart")) apart = 1; if (!strcmp(argv[i], "--back")) look = 1; }
  for (int i = 1; i + 1 < argc; i++) {
    if (!strcmp(argv[i], "--pipelines")) n = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "--new")) per = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "--tail")) tail = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "--compute")) n_cs = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "--read")) late = argv[i + 1];
    if (!strcmp(argv[i], "--seed")) seed = (unsigned)strtoul(argv[i + 1], 0, 10);
  }
  if (n < 4) n = 4;
  if (per < 1) per = 1;
  n = n / 4 * 4;
  int n_ps = n / 4, frames = (n + per - 1) / per + tail;

  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11pipes";
  RegisterClassA(&wc);
  RECT r = {0, 0, W, H}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11pipes", "pipes", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  if (!hwnd) { printf("pipes: CreateWindowExA failed: %lu\n", GetLastError()); return 1; }
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, 0, &ctx), "D3D11CreateDevice");
  IDXGIDevice *xdev; IDXGIAdapter *adapter; IDXGIFactory2 *factory; IDXGISwapChain1 *swap;
  check(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&xdev), "QueryInterface (IDXGIDevice)");
  check(IDXGIDevice_GetAdapter(xdev, &adapter), "GetAdapter");
  check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory), "GetParent (IDXGIFactory2)");
  DXGI_SWAP_CHAIN_DESC1 d1 = {0};
  d1.Width = W; d1.Height = H; d1.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d1.SampleDesc.Count = 1; d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d1.BufferCount = 1; d1.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  check(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)dev, hwnd, &d1, 0, 0, &swap), "CreateSwapChainForHwnd");
  ID3D11Texture2D *bb; ID3D11RenderTargetView *back;
  check(IDXGISwapChain1_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");

  // ---- the shaders, each from its bytecode ----
  unsigned char *code = malloc(4096), *first_vs = malloc(4096); unsigned size, first_size = 0, bytes = 0;
  ID3D11VertexShader *vs[N_VS]; ID3D11PixelShader **ps = calloc((size_t)n_ps, sizeof *ps);
  for (int k = 0; k < N_VS; k++) {
    size = make_vs(code, k); bytes += size;
    if (!k) { memcpy(first_vs, code, size); first_size = size; }
    check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs[k]), "CreateVertexShader");
  }
  for (int i = 0; i < n_ps; i++) { size = make_ps(code, i); bytes += size; check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps[i]), "CreatePixelShader"); }
  printf("pipes: %d shaders made from bytecode (%d vertex, %d pixel), %u bytes\n", N_VS + n_ps, N_VS, n_ps, bytes);
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  ID3D11InputLayout *layout; check(ID3D11Device_CreateInputLayout(dev, elems, 2, first_vs, first_size, &layout), "CreateInputLayout");

  // ---- buffers and states ----
  // the unit square's four vertices (x, y, u, v), 16 bytes apart and 32 bytes apart; its two triangles as a list
  static const float unit16[16] = {0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1};
  float unit32[32] = {0}; for (int v = 0; v < 4; v++) { memcpy(unit32 + 8 * v, unit16 + 4 * v, 16); unit32[8 * v + 4] = 9; }   // (the padding is never read)
  static const unsigned short six[6] = {0, 1, 2, 2, 1, 3};
  ID3D11Buffer *vb16 = buffer(sizeof unit16, D3D11_BIND_VERTEX_BUFFER, 0, unit16), *vb32 = buffer(sizeof unit32, D3D11_BIND_VERTEX_BUFFER, 0, unit32);
  ID3D11Buffer *ib = buffer(sizeof six, D3D11_BIND_INDEX_BUFFER, 0, six), *vs_cb = buffer(32, D3D11_BIND_CONSTANT_BUFFER, 1, 0), *ps_cb;
  static const float zeros[8] = {0};
  ps_cb = buffer(32, D3D11_BIND_CONSTANT_BUFFER, 0, zeros);
  ID3D11RasterizerState *rs; ID3D11BlendState *bs[2]; ID3D11DepthStencilState *ds;
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");
  D3D11_BLEND_DESC bd = {0}; bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
  bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  check(ID3D11Device_CreateBlendState(dev, &bd, &bs[0]), "CreateBlendState");
  bd.RenderTarget[0].BlendEnable = TRUE; bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
  check(ID3D11Device_CreateBlendState(dev, &bd, &bs[1]), "CreateBlendState (add)");
  D3D11_DEPTH_STENCIL_DESC zd = {0}; zd.DepthFunc = D3D11_COMPARISON_ALWAYS;
  check(ID3D11Device_CreateDepthStencilState(dev, &zd, &ds), "CreateDepthStencilState");
  // a state made again while the first is there is that one, of each kind; another description is another state
  ID3D11DepthStencilState *ds2, *ds3; ID3D11BlendState *bs2; ID3D11RasterizerState *rs2; ID3D11SamplerState *ss, *ss2;
  D3D11_SAMPLER_DESC sd = {0}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxAnisotropy = 1; sd.ComparisonFunc = D3D11_COMPARISON_NEVER; sd.MaxLOD = D3D11_FLOAT32_MAX;
  check(ID3D11Device_CreateDepthStencilState(dev, &zd, &ds2), "CreateDepthStencilState (again)"); check(ID3D11Device_CreateBlendState(dev, &bd, &bs2), "CreateBlendState (again)");
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs2), "CreateRasterizerState (again)"); check(ID3D11Device_CreateSamplerState(dev, &sd, &ss), "CreateSamplerState"); check(ID3D11Device_CreateSamplerState(dev, &sd, &ss2), "CreateSamplerState (again)");
  D3D11_DEPTH_STENCIL_DESC other = zd; other.DepthFunc = D3D11_COMPARISON_LESS; check(ID3D11Device_CreateDepthStencilState(dev, &other, &ds3), "CreateDepthStencilState (other)");
  printf("pipes: a state made again is the one there is: depth %s, blend %s, rasterizer %s, sampler %s; one of another description: %s\n", ds2 == ds ? "yes" : "no", bs2 == bs[1] ? "yes" : "no", rs2 == rs ? "yes" : "no", ss2 == ss ? "yes" : "no", ds3 == ds ? "yes" : "no");
  ID3D11DepthStencilState_Release(ds2); ID3D11DepthStencilState_Release(ds3); ID3D11BlendState_Release(bs2); ID3D11RasterizerState_Release(rs2); ID3D11SamplerState_Release(ss2); ID3D11SamplerState_Release(ss);

  // ---- the compute shaders' textures, 8 x 8 ----
  if (n_cs > 64) n_cs = 64;
  static ID3D11ComputeShader *cs[64]; static ID3D11Texture2D *cs_tex[64]; static ID3D11UnorderedAccessView *cs_uav[64];
  D3D11_TEXTURE2D_DESC cd = {8, 8, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, 0};
  for (int c = 0; c < n_cs; c++) {
    size = make_cs(code, c); check(ID3D11Device_CreateComputeShader(dev, code, size, 0, &cs[c]), "CreateComputeShader");
    check(ID3D11Device_CreateTexture2D(dev, &cd, 0, &cs_tex[c]), "CreateTexture2D (a compute shader's)");
    check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)cs_tex[c], 0, &cs_uav[c]), "CreateUnorderedAccessView");
  }

  // ---- the frames ----
  static const float clear[4] = {16 / 255.0f, 32 / 255.0f, 48 / 255.0f, 1};
  UINT zero = 0, s16 = 16, s32 = 32; int draws = 0;
  ID3D11Query **seen = queries ? calloc((size_t)frames, sizeof *seen) : 0; static const D3D11_QUERY_DESC qd = {D3D11_QUERY_OCCLUSION, 0};
  if (queries) for (int f = 0; f < frames; f++) check(ID3D11Device_CreateQuery(dev, &qd, &seen[f]), "CreateQuery");
  for (int f = 0; f < frames; f++) {
    pump();
    if (f == 2) for (int c = 0; c < n_cs; c++) {
      ID3D11DeviceContext_CSSetShader(ctx, cs[c], 0, 0); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &cs_uav[c], 0);
      ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1);
    }
    if (f == 3 && late) {
      static char part[4096]; DWORD got = 0; HANDLE h = CreateFileA(late, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
      SetFilePointer(h, 2 << 20, 0, FILE_BEGIN); if (!ReadFile(h, part, sizeof part, &got, 0)) got = 0;
      printf("pipes: %lu bytes read of %s in frame 3\n", (unsigned long)got, late); CloseHandle(h);
    }
    if (f == 5 && look) {
      ID3D11Texture2D *t; D3D11_TEXTURE2D_DESC sd2; D3D11_MAPPED_SUBRESOURCE m;
      ID3D11Texture2D_GetDesc(bb, &sd2); sd2.Usage = D3D11_USAGE_STAGING; sd2.BindFlags = 0; sd2.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      check(ID3D11Device_CreateTexture2D(dev, &sd2, 0, &t), "CreateTexture2D (staging, in frame 5)");
      ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)t, (ID3D11Resource *)bb);
      check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)t, 0, D3D11_MAP_READ, 0, &m), "Map (in frame 5)");
      const unsigned char *q = (const unsigned char *)m.pData + (H - CELL / 2) * m.RowPitch + 4 * (W - CELL / 2);
      printf("pipes: gpu the last cell, read back in frame 5: %u,%u,%u,%u\n", q[0], q[1], q[2], q[3]);
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)t, 0); ID3D11Texture2D_Release(t);
    }
    int hi = (f + 1) * per; if (hi > n) hi = n;
    int lo = hi - CELLS; if (lo < 0) lo = 0;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0);
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, back, clear);
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &vs_cb); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &ps_cb);
    // the depth state let go and made again in every frame, as a game does: no new pipeline state comes of it
    ID3D11DepthStencilState_Release(ds); check(ID3D11Device_CreateDepthStencilState(dev, &zd, &ds), "CreateDepthStencilState (in a frame)");
    ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_OMSetDepthStencilState(ctx, ds, 0);
    for (int at = lo; at < hi; at++) {
      int j = apart ? at % n_ps * 4 + at / n_ps : at, i = j / 4, cell = at % CELLS, strip = j / 2 % 2, wide = j / 16 % 2;
      float sx = 2.0f * CELL / W, sy = -2.0f * CELL / H, place[8] = {sx, sy, -1 + (cell % COLS) * sx, 1 + (cell / COLS) * sy, 0, 0, 0, 0};
      D3D11_MAPPED_SUBRESOURCE m;
      check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)vs_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (constants)");
      memcpy(m.pData, place, sizeof place);
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)vs_cb, 0);
      ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, wide ? &vb32 : &vb16, wide ? &s32 : &s16, &zero);
      ID3D11DeviceContext_IASetPrimitiveTopology(ctx, strip ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ID3D11DeviceContext_OMSetBlendState(ctx, bs[j % 2], 0, 0xFFFFFFFFu);
      ID3D11DeviceContext_VSSetShader(ctx, vs[i % N_VS], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps[i], 0, 0);
      if (queries && at == hi - 1) ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)seen[f]);
      if (strip) ID3D11DeviceContext_Draw(ctx, 4, 0); else ID3D11DeviceContext_DrawIndexed(ctx, 6, 0, 0);
      if (queries && at == hi - 1) ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)seen[f]);
      draws++;
    }
    check(IDXGISwapChain1_Present(swap, (UINT)vsync, 0), "Present");
  }
  printf("pipes: %d pipelines (%d pipeline states of Direct3D 11) met over %d frames, %d new a frame; %d draws\n", n, n / 2, frames, per, draws);
  if (queries) {
    int none = 0;
    for (int f = 0; f < frames; f++) {
      UINT64 count = 0; HRESULT hr;
      while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)seen[f], &count, sizeof count, 0)) == S_FALSE) Sleep(1);
      check(hr, "GetData"); none += !count;
    }
    printf("pipes: gpu %d of %d occlusion queries saw nothing\n", none, frames);
  }

  // ---- the last frame, read back ----
  ID3D11Texture2D *staging; D3D11_TEXTURE2D_DESC td; D3D11_MAPPED_SUBRESOURCE m;
  if (n_cs) {
    int right = 0; cd.Usage = D3D11_USAGE_STAGING; cd.BindFlags = 0; cd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(ID3D11Device_CreateTexture2D(dev, &cd, 0, &staging), "CreateTexture2D (staging, a compute shader's)");
    for (int c = 0; c < n_cs; c++) {
      int want[3], ok = 1; compute_colour(c, want);
      ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)cs_tex[c]);
      check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map (a compute shader's)");
      for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { const unsigned char *q = (const unsigned char *)m.pData + y * m.RowPitch + 4 * x; ok &= q[0] == want[0] && q[1] == want[1] && q[2] == want[2] && q[3] == 255; }
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0); right += ok;
    }
    printf("pipes: gpu %d of %d compute shaders' textures have their colour\n", right, n_cs); ID3D11Texture2D_Release(staging);
  }
  ID3D11Texture2D_GetDesc(bb, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &staging), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const unsigned char *p = m.pData; unsigned hash = 2166136261u;
  for (unsigned y = 0; y < td.Height; y++) for (unsigned x = 0; x < 4 * td.Width; x++) hash = (hash ^ p[y * m.RowPitch + x]) * 16777619u;
  printf("pipes: gpu frame %ux%u checksum %08x\n", td.Width, td.Height, hash);
  // the middle of some cells, and what pipeline drew each last
  static const short cells[] = {0, 1, 2, 3, 17, 150, 298, 299};
  printf("pipes: gpu cells:");
  for (unsigned k = 0; k < sizeof cells / sizeof *cells; k++) {
    int c = cells[k]; const unsigned char *q = p + (unsigned)(c / COLS * CELL + 8) * m.RowPitch + 4 * (c % COLS * CELL + 8);
    printf(" %d=%u,%u,%u,%u", c, q[0], q[1], q[2], q[3]);
  }
  printf("\n");
  if (apart) {
    int right = 0, first = n > CELLS ? n - CELLS : 0;
    for (int at = first; at < n; at++) {
      int j = at % n_ps * 4 + at / n_ps, c = at % CELLS, want[3], ok = 1; const unsigned char *q = p + (unsigned)(c / COLS * CELL + 8) * m.RowPitch + 4 * (c % COLS * CELL + 8);
      colour(j / 4 * 4, want);
      for (int k = 0; k < 3; k++) { int w = want[k] + (j % 2 ? 16 * (k + 1) : 0); ok &= q[k] == (w > 255 ? 255 : w); }   // (blended: added to what the frame was cleared with)
      right += ok;
    }
    printf("pipes: gpu %d of %d cells have their pipeline's colour\n", right, n - first);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
  printf("pipes: done\n");
  fflush(stdout);
  return 0;
}
