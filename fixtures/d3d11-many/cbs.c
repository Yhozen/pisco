// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/cbs.c: the constant buffers of a level, for what they cost in memory (docs/ezengine.md,
// "Constant buffers' slots"). One program for 32-bit and 64-bit Windows, its two shaders written here (sm4.h).
// It makes 50,000 constant buffers, as BioShock Remastered makes 50,176, and writes a fifth of them:
// - buffer k is 32 bytes (1,024 when k % 8 == 3, 4,096 when k % 64 == 7)
// - k % 5 == 0: written, dynamic (Map with DISCARD) when k / 5 is even, default (UpdateSubresource) when odd
// - k % 5 == 4: immutable, made with its data; the others (dynamic or default) are made without data, never written
// A frame of 320 x 240 is a grid of 64 x 48 cells of 5 x 5 pixels, 3,072 draws of a square, each with its own vertex
// shader constants (where the cell is, its colour):
// - rows 0 to 45: written buffers, each written before its draw: a frame writes 2,944 of the 10,000 (none twice),
//   12 frames all of them
// - row 46: two buffers written before each of their draws, 32 times a frame each (a dynamic one with DISCARD, a
//   default one with UpdateSubresource), as a game's most written buffer is
// - row 47: immutable buffers, never written, their data the cell's
// The pixel shader adds its constants to the colour: a default buffer written once a frame (a tint of the frame's);
// for the last cell a buffer never written (zeros).
// After the last frame the frame is read back and every cell checked: "cbs: gpu cells: 3072 of 3072 right". The
// memory the buffers take and how often the runtime waited for the GPU are the runtime's to say (SW_D3D11_STATS=1)
// and the back end's (the GPU buffers it makes: its "gpu sent" line).
// --frames N (default 12). The lines with " gpu " are what the GPU made (Node's null back end draws nothing).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "sm4.h"

#define W 320
#define H 240
#define CELL 5
#define COLS (W / CELL)
#define ROWS (H / CELL)
#define CBS 50000
#define HOT_ROW 46
#define FIXED_ROW 47

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("cbs: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the two shaders (pools.c's) ----
// vertex: the position is the vertex's (x, y) placed by cb0[0] (x and y scale, x and y offset); the colour is cb0[1]
// times the vertex's weight
static unsigned make_vs(unsigned char *out) {
  static const Sig in[] = {{"POSITION", 0, 0, 0, 3, 3}, {"TEXCOORD", 0, 0, 1, 3, 1}};
  static const Sig o[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"COLOR", 0, 0, 1, 15, 15}};
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_cb(&s, 0, 2);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_input(&s, 1, 1);
  sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 15);
  sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX); sm4_cb(&s, 0, 0, XYXX); sm4_cb(&s, 0, 0, SWZ(2, 3, 2, 2));
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_TEMP, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_imm4(&s, 0, 0, 0.5f, 1);
  sm4_op(&s, OP_MUL); sm4_dst(&s, T_OUT, 1, 15); sm4_cb(&s, 0, 1, XYZW); sm4_src(&s, T_IN, 1, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_RET);
  sm4_end(&s);
  return dxbc_build(out, in, 2, o, 2, &s);
}
// pixel: the vertex's colour plus cb0[0]
static unsigned make_ps(unsigned char *out) {
  static const Sig in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"COLOR", 0, 0, 1, 15, 15}};
  static const Sig o[] = {{"SV_Target", 0, 0, 0, 15, 15}};
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_cb(&s, 0, 1);
  sm4_dcl_input_ps(&s, 1, 15); sm4_dcl_output(&s, 0, 15);
  sm4_op(&s, OP_ADD); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_IN, 1, XYZW); sm4_cb(&s, 0, 0, XYZW);
  sm4_op(&s, OP_RET);
  sm4_end(&s);
  return dxbc_build(out, in, 2, o, 1, &s);
}

// ---- the buffers ----
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Buffer *cb[CBS];
static UINT cb_bytes(int k) { return k % 64 == 7 ? 4096 : k % 8 == 3 ? 1024 : 32; }
static D3D11_USAGE cb_usage(int k) { return k % 5 == 4 ? D3D11_USAGE_IMMUTABLE : k % 5 == 0 ? (k / 5 % 2 ? D3D11_USAGE_DEFAULT : D3D11_USAGE_DYNAMIC) : k % 5 == 3 ? D3D11_USAGE_DEFAULT : D3D11_USAGE_DYNAMIC; }
// a cell's colour in frame f, and the frame's tint: every channel a whole number of 255ths, their sum at most 255
static void cell_colour(int i, int f, float c[4]) { c[0] = (i % COLS * 3) / 255.0f; c[1] = (i / COLS * 5) / 255.0f; c[2] = (40 + (i * 13 + f * 29) % 160) / 255.0f; c[3] = 1; }
static void tint_of(int f, float t[4]) { t[0] = (f % 4 * 16) / 255.0f; t[1] = 0; t[2] = (f % 3 * 10) / 255.0f; t[3] = 0; }
// cell i's vertex constants: where it goes (clip space), its colour
static void cell_constants(int i, int f, float v[8]) {
  float sx = 2.0f * CELL / W, sy = -2.0f * CELL / H;
  v[0] = sx; v[1] = sy; v[2] = -1 + (i % COLS) * sx; v[3] = 1 + (i / COLS) * sy; cell_colour(i, f, v + 4);
}
static int maps, updates;
static unsigned char ever[CBS];   // (written at least once)
// buffer k's constants written: with Map (DISCARD) or UpdateSubresource (all of it: Direct3D 11.0 updates a constant
// buffer only whole), its first 32 bytes v
static void write_cb(int k, const float v[8]) {
  static float whole[1024];
  if (cb_usage(k) == D3D11_USAGE_DYNAMIC) {
    D3D11_MAPPED_SUBRESOURCE m;
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cb[k], 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (DISCARD)");
    memcpy(m.pData, v, 32); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cb[k], 0); maps++;
  } else {
    memcpy(whole, v, 32); ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb[k], 0, 0, whole, 0, 0); updates++;
  }
  ever[k] = 1;
}
// the written buffer cell i (rows 0 to 45) draws with in frame f: the frame's run of 2,944 of the 10,000
static int written_of(int i, int f) { return 5 * ((f * HOT_ROW * COLS + i * 7) % (CBS / 5)); }
// the immutable buffer cell i of the last row draws with
static int fixed_of(int i) { return 5 * (i - FIXED_ROW * COLS) + 4; }

int main(int argc, char **argv) {
  int frames = 12;
  for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]);
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11cbs"; RegisterClassA(&wc);
  RECT wr = {0, 0, W, H}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11cbs", "cbs", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; IDXGISwapChain *swap;
  sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  ID3D11Texture2D *bb; ID3D11RenderTargetView *back;
  check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");

  unsigned char code[2048]; unsigned size; ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11InputLayout *layout;
  size = make_vs(code); check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs), "CreateVertexShader");
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, elems, 2, code, size, &layout), "CreateInputLayout");
  size = make_ps(code); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps), "CreatePixelShader");
  ID3D11RasterizerState *rs; D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");

  // a square: four corners of the unit cell (a triangle strip's order), weight 1
  static const float square[16] = {0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1, 0, 1, 1, 1, 0};
  D3D11_BUFFER_DESC d = {0}; D3D11_SUBRESOURCE_DATA init = {square, 0, 0}; ID3D11Buffer *vb;
  d.ByteWidth = sizeof square; d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  check(ID3D11Device_CreateBuffer(dev, &d, &init, &vb), "CreateBuffer (vertices)");

  // ---- the 50,000 constant buffers ----
  unsigned long long asked = 0; int written = 0, fixed = 0;
  static float data[1024]; // (an immutable buffer's data: the cell's constants, then zeros)
  for (int k = 0; k < CBS; k++) {
    D3D11_BUFFER_DESC c = {0}; c.ByteWidth = cb_bytes(k); c.Usage = cb_usage(k); c.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    c.CPUAccessFlags = c.Usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : 0;
    D3D11_SUBRESOURCE_DATA in = {data, 0, 0};
    if (c.Usage == D3D11_USAGE_IMMUTABLE) { int i = (k - 4) / 5 + FIXED_ROW * COLS; memset(data, 0, sizeof data); if (i < ROWS * COLS) cell_constants(i, 0, data); fixed++; }
    HRESULT hr = ID3D11Device_CreateBuffer(dev, &c, c.Usage == D3D11_USAGE_IMMUTABLE ? &in : 0, &cb[k]);
    if (FAILED(hr)) { printf("cbs: CreateBuffer failed at constant buffer %d (%llu KiB asked for before it): 0x%08lx\n", k, asked / 1024, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
    asked += c.ByteWidth; if (k % 5 == 0) written++;
  }
  printf("cbs: %d constant buffers made (%llu KiB): %d to be written, %d immutable, the others never written\n", CBS, asked / 1024, written, fixed);

  // the pixel shader's: the frame's tint (default, written once a frame); zeros (never written)
  ID3D11Buffer *tint; const int hot_dyn = 0, hot_def = 5;   // (two written buffers: cells of rows 0 to 45 use them too)
  d.ByteWidth = 16; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  check(ID3D11Device_CreateBuffer(dev, &d, 0, &tint), "CreateBuffer (tint)");
  ID3D11Buffer *zeros = cb[1];

  // ---- the frames ----
  for (int f = 0; f < frames; f++) {
    pump();
    static const float black[4] = {0, 0, 0, 1};
    float t[4], v[8]; tint_of(f, t);
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; UINT stride = 16, zero = 0;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, back, black);
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_RSSetState(ctx, rs);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)tint, 0, 0, t, 0, 0); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &tint);
    for (int i = 0; i < HOT_ROW * COLS; i++) {
      int k = written_of(i, f); cell_constants(i, f, v); write_cb(k, v);
      ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb[k]); ID3D11DeviceContext_Draw(ctx, 4, 0);
    }
    for (int i = HOT_ROW * COLS; i < FIXED_ROW * COLS; i++) {
      int k = i % 2 ? hot_def : hot_dyn; cell_constants(i, f, v); write_cb(k, v);
      ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb[k]); ID3D11DeviceContext_Draw(ctx, 4, 0);
    }
    for (int i = FIXED_ROW * COLS; i < ROWS * COLS; i++) {
      if (i == ROWS * COLS - 1) ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &zeros);
      ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb[fixed_of(i)]); ID3D11DeviceContext_Draw(ctx, 4, 0);
    }
    check(IDXGISwapChain_Present(swap, 1, 0), "Present");
  }
  int touched = 0; for (int k = 0; k < CBS; k++) touched += ever[k];
  printf("cbs: %d frames of %d draws: %d writes with Map (DISCARD) and %d with UpdateSubresource, to %d buffers\n", frames, ROWS * COLS, maps, updates, touched);

  // ---- the last frame, read back (waiting), every cell checked ----
  ID3D11Texture2D *copy; D3D11_TEXTURE2D_DESC bd; D3D11_MAPPED_SUBRESOURCE m;
  ID3D11Texture2D_GetDesc(bb, &bd); bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &bd, 0, &copy), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const unsigned char *p = m.pData; unsigned hash = 2166136261u; int right = 0, said = 0, last = frames - 1;
  for (unsigned y = 0; y < bd.Height; y++) for (unsigned x = 0; x < 4 * bd.Width; x++) hash = (hash ^ p[y * m.RowPitch + x]) * 16777619u;
  for (int i = 0; i < ROWS * COLS; i++) {
    float c[4], t[4]; unsigned char want[4];
    cell_colour(i, i >= FIXED_ROW * COLS ? 0 : last, c); tint_of(last, t);
    if (i == ROWS * COLS - 1) memset(t, 0, sizeof t);
    for (int j = 0; j < 4; j++) { float s = c[j] + t[j]; want[j] = (unsigned char)(s >= 1 ? 255 : s * 255 + 0.5f); }
    const unsigned char *q = p + (unsigned)(i / COLS * CELL + 2) * m.RowPitch + 4 * (i % COLS * CELL + 2);
    if (!memcmp(q, want, 4)) right++;
    else if (said++ < 4) printf("cbs: gpu cell %d: %u,%u,%u,%u, not %u,%u,%u,%u\n", i, q[0], q[1], q[2], q[3], want[0], want[1], want[2], want[3]);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
  printf("cbs: gpu cells: %d of %d right\n", right, ROWS * COLS);
  printf("cbs: gpu frame %ux%u checksum %08x\n", bd.Width, bd.Height, hash);
  for (int k = 0; k < CBS; k++) ID3D11Buffer_Release(cb[k]);
  printf("cbs: done\n");
  fflush(stdout);
  return 0;
}
