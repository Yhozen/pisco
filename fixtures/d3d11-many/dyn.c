// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/dyn.c: the dynamic vertex and index buffers of a level, for what they cost in memory
// (docs/ezengine.md, "What Direct3D 11's buffers cost"). One program for 32-bit and 64-bit Windows, its two shaders
// written here (sm4.h). BioShock Remastered makes 1,363 dynamic vertex and index buffers when a new game starts, 81
// MiB by their sizes, 1,327 of them within a second; this program makes 1,400, 83 MiB, at its start:
// - buffer k < 1,050 a vertex buffer: 1 MiB when k % 25 == 7, 96 KiB when k % 5 == 1, else 24 KiB
// - buffer k >= 1,050 an index buffer of 8 KiB (16-bit indices: 0, 1, 2, 3 over and over)
// Each is written when made (Map with DISCARD). A frame of 320 x 240 is a grid of 64 x 48 cells of 5 x 5 pixels, a
// square each, drawn as a strip of four indices from a vertex buffer at an offset (a vertex: x, y and a colour):
// - rows 0 to 39 (2,560 cells): buffers written once: cell i's square in one of 985 vertex buffers, its indices in
//   one of 348 index buffers
// - rows 40 to 45 (384 cells): 64 vertex buffers written twice a frame with DISCARD (rows 40 to 42's squares, drawn,
//   then rows 43 to 45's: the GPU still has the first to draw), and an index buffer written once a frame: each cell's
//   square is there twice, its colour and magenta, and the frame's indices pick the one of the frame
// - rows 46 and 47 (128 cells): a vertex buffer of 1 MiB written with DISCARD when the frame starts, then a square at
//   a time after the last with NO_OVERWRITE, each drawn after it is written
// After the last frame the frame is read back and every cell checked: "dyn: gpu cells: 3072 of 3072 right". The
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
#define VBS 1050
#define IBS 350
#define HOT 64
#define HOT_ROW 40
#define STREAM_ROW 46
#define STREAM 7          // the vertex buffer written a square at a time (1 MiB)
#define HOT_FIRST 900     // the 64 vertex buffers written twice a frame: from here, the ones of 24 KiB (up to 984)
#define SQUARE 96         // four vertices of 24 bytes

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("dyn: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the two shaders ----
// vertex: the position is the vertex's (x, y), already in clip space; the colour is the vertex's
static unsigned make_vs(unsigned char *out) {
  static const Sig in[] = {{"POSITION", 0, 0, 0, 3, 3}, {"COLOR", 0, 0, 1, 15, 15}};
  static const Sig o[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"COLOR", 0, 0, 1, 15, 15}};
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_input(&s, 1, 15);
  sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 15);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_IN, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_imm4(&s, 0, 0, 0.5f, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 1, 15); sm4_src(&s, T_IN, 1, XYZW);
  sm4_op(&s, OP_RET);
  sm4_end(&s);
  return dxbc_build(out, in, 2, o, 2, &s);
}
// pixel: the vertex's colour
static unsigned make_ps(unsigned char *out) {
  static const Sig in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"COLOR", 0, 0, 1, 15, 15}};
  static const Sig o[] = {{"SV_Target", 0, 0, 0, 15, 15}};
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_input_ps(&s, 1, 15); sm4_dcl_output(&s, 0, 15);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_IN, 1, XYZW);
  sm4_op(&s, OP_RET);
  sm4_end(&s);
  return dxbc_build(out, in, 2, o, 1, &s);
}

// ---- the buffers ----
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Buffer *buf[VBS + IBS];
static UINT vb_bytes(int k) { return k % 25 == 7 ? 1u << 20 : k % 5 == 1 ? 96u << 10 : 24u << 10; }
static int hot_vb(int j) { int k = HOT_FIRST - 1; for (int n = -1; n < j; ) { k++; if (vb_bytes(k) == 24u << 10) n++; } return k; }
static int is_hot(int k) { return k >= HOT_FIRST && k <= hot_vb(HOT - 1) && vb_bytes(k) == 24u << 10; }
static int statics[VBS], n_static;   // the vertex buffers written once
// a cell's colour in frame f (rows 0 to 39: frame 0's): every channel a whole number of 255ths
static void cell_colour(int i, int f, float c[4]) { c[0] = (i % COLS * 3) / 255.0f; c[1] = (i / COLS * 5) / 255.0f; c[2] = (40 + (i * 13 + f * 29) % 160) / 255.0f; c[3] = 1; }
// cell i's square, in colour c: four vertices of x, y and the colour
static void square_of(int i, const float c[4], float *v) {
  float sx = 2.0f * CELL / W, sy = -2.0f * CELL / H, x = -1 + (i % COLS) * sx, y = 1 + (i / COLS) * sy;
  static const float corner[8] = {0, 0, 1, 0, 0, 1, 1, 1};
  for (int k = 0; k < 4; k++) { v[6 * k] = x + corner[2 * k] * sx; v[6 * k + 1] = y + corner[2 * k + 1] * sy; memcpy(v + 6 * k + 2, c, 16); }
}
static int discards, nooverwrites;
static void *map(ID3D11Buffer *b, D3D11_MAP how) {
  D3D11_MAPPED_SUBRESOURCE m;
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, how, 0, &m), how == D3D11_MAP_WRITE_DISCARD ? "Map (DISCARD)" : "Map (NO_OVERWRITE)");
  if (how == D3D11_MAP_WRITE_DISCARD) discards++; else nooverwrites++;
  return m.pData;
}
static void unmap(ID3D11Buffer *b) { ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }

int main(int argc, char **argv) {
  int frames = 12;
  for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]);
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11dyn"; RegisterClassA(&wc);
  RECT wr = {0, 0, W, H}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11dyn", "dyn", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; IDXGISwapChain *swap;
  sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  ID3D11Texture2D *bb; ID3D11RenderTargetView *back;
  check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");

  unsigned char code[2048]; unsigned size; ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11InputLayout *layout;
  size = make_vs(code); check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs), "CreateVertexShader");
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, elems, 2, code, size, &layout), "CreateInputLayout");
  size = make_ps(code); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps), "CreatePixelShader");
  ID3D11RasterizerState *rs; D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");

  // ---- the 1,400 buffers, each written when made ----
  unsigned long long asked = 0; float v[48];
  for (int k = 0; k < VBS; k++) if (k != STREAM && !is_hot(k)) statics[n_static++] = k;
  for (int k = 0; k < VBS + IBS; k++) {
    D3D11_BUFFER_DESC d = {0}; d.ByteWidth = k < VBS ? vb_bytes(k) : 8u << 10; d.Usage = D3D11_USAGE_DYNAMIC;
    d.BindFlags = k < VBS ? D3D11_BIND_VERTEX_BUFFER : D3D11_BIND_INDEX_BUFFER; d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    HRESULT hr = ID3D11Device_CreateBuffer(dev, &d, 0, &buf[k]);
    if (FAILED(hr)) { printf("dyn: CreateBuffer failed at buffer %d (%llu KiB asked for before it): 0x%08lx\n", k, asked / 1024, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
    asked += d.ByteWidth;
    unsigned char *p = map(buf[k], D3D11_MAP_WRITE_DISCARD);
    if (k >= VBS) for (unsigned n = 0; n < d.ByteWidth / 2; n++) ((unsigned short *)p)[n] = (unsigned short)(n % 4);
    else for (int s = 0; s < n_static; s++) if (statics[s] == k)   // cells s, s + 985, s + 1970 of rows 0 to 39
      for (int i = s, at = 0; i < HOT_ROW * COLS; i += n_static, at += SQUARE) { float c[4]; cell_colour(i, 0, c); square_of(i, c, v); memcpy(p + at, v, SQUARE); }
    unmap(buf[k]);
  }
  printf("dyn: %d dynamic buffers made (%llu KiB): %d vertex buffers, %d index buffers, each written once; %d written again each frame\n", VBS + IBS, asked / 1024, VBS, IBS, HOT + 2);
  ID3D11Buffer *stream = buf[STREAM], *hot_ib = buf[VBS];

  // ---- the frames ----
  for (int f = 0; f < frames; f++) {
    pump();
    static const float black[4] = {0, 0, 0, 1}, magenta[4] = {1, 0, 1, 1};
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; UINT stride = 24, off;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, back, black);
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_RSSetState(ctx, rs);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
    // rows 0 to 39: from the buffers written once
    for (int i = 0; i < HOT_ROW * COLS; i++) {
      off = (UINT)(i / n_static * SQUARE);
      ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &buf[statics[i % n_static]], &stride, &off);
      ID3D11DeviceContext_IASetIndexBuffer(ctx, buf[VBS + 2 + i % (IBS - 2)], DXGI_FORMAT_R16_UINT, 0);   // (not the two drawn with below)
      ID3D11DeviceContext_DrawIndexed(ctx, 4, 4 * (UINT)(i / (IBS - 2) % 1024), 0);
    }
    // rows 40 to 45: the frame's indices (squares 0 or 1 of a cell's two), then each hot buffer twice
    unsigned short *ix = map(hot_ib, D3D11_MAP_WRITE_DISCARD);
    for (int n = 0; n < 4; n++) ix[n] = (unsigned short)(4 * (f % 2) + n);
    unmap(hot_ib);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, hot_ib, DXGI_FORMAT_R16_UINT, 0);
    for (int j = 0; j < HOT; j++) for (int half = 0; half < 2; half++) {
      ID3D11Buffer *b = buf[hot_vb(j)];
      unsigned char *p = map(b, D3D11_MAP_WRITE_DISCARD);
      for (int r = 0; r < 3; r++) {   // a cell: its square in its colour as square f % 2, in magenta as the other
        int i = (HOT_ROW + 3 * half + r) * COLS + j; float c[4]; cell_colour(i, f, c);
        square_of(i, c, v); memcpy(p + (2 * r + f % 2) * SQUARE, v, SQUARE);
        square_of(i, magenta, v); memcpy(p + (2 * r + 1 - f % 2) * SQUARE, v, SQUARE);
      }
      unmap(b);
      off = 0; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &b, &stride, &off);
      for (int r = 0; r < 3; r++) ID3D11DeviceContext_DrawIndexed(ctx, 4, 0, 8 * r);
    }
    // rows 46 and 47: a square at a time after the last (the first with DISCARD)
    ID3D11DeviceContext_IASetIndexBuffer(ctx, buf[VBS + 1], DXGI_FORMAT_R16_UINT, 0);
    for (int i = STREAM_ROW * COLS, at = 0; i < ROWS * COLS; i++, at += SQUARE) {
      unsigned char *p = map(stream, at ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD);
      float c[4]; cell_colour(i, f, c); square_of(i, c, v); memcpy(p + at, v, SQUARE);
      unmap(stream);
      off = (UINT)at; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &stream, &stride, &off);
      ID3D11DeviceContext_DrawIndexed(ctx, 4, 0, 0);
    }
    check(IDXGISwapChain_Present(swap, 1, 0), "Present");
  }
  printf("dyn: %d frames of %d draws: %d writes with Map (DISCARD) and %d with NO_OVERWRITE\n", frames, ROWS * COLS, discards, nooverwrites);

  // ---- the last frame, read back (waiting), every cell checked ----
  ID3D11Texture2D *copy; D3D11_TEXTURE2D_DESC bd; D3D11_MAPPED_SUBRESOURCE m;
  ID3D11Texture2D_GetDesc(bb, &bd); bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &bd, 0, &copy), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const unsigned char *p = m.pData; unsigned hash = 2166136261u; int right = 0, said = 0, last = frames - 1;
  for (unsigned y = 0; y < bd.Height; y++) for (unsigned x = 0; x < 4 * bd.Width; x++) hash = (hash ^ p[y * m.RowPitch + x]) * 16777619u;
  for (int i = 0; i < ROWS * COLS; i++) {
    float c[4]; unsigned char want[4];
    cell_colour(i, i < HOT_ROW * COLS ? 0 : last, c);
    for (int j = 0; j < 4; j++) want[j] = (unsigned char)(c[j] * 255 + 0.5f);
    const unsigned char *q = p + (unsigned)(i / COLS * CELL + 2) * m.RowPitch + 4 * (i % COLS * CELL + 2);
    if (!memcmp(q, want, 4)) right++;
    else if (said++ < 4) printf("dyn: gpu cell %d: %u,%u,%u,%u, not %u,%u,%u,%u\n", i, q[0], q[1], q[2], q[3], want[0], want[1], want[2], want[3]);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
  printf("dyn: gpu cells: %d of %d right\n", right, ROWS * COLS);
  printf("dyn: gpu frame %ux%u checksum %08x\n", bd.Width, bd.Height, hash);
  for (int k = 0; k < VBS + IBS; k++) ID3D11Buffer_Release(buf[k]);
  printf("dyn: done\n");
  fflush(stdout);
  return 0;
}
