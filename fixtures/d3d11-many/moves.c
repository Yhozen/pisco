// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/moves.c: default vertex and index buffers written with UpdateSubresource again and again within a
// frame, a draw after each write (docs/ezengine.md, "Small default buffers written many times a frame"). One program
// for 32-bit and 64-bit Windows, its two shaders written here (sm4.h). The frame is 320 x 240, cells of 5 x 5 pixels,
// 64 a row, a square each, its positions from slot 0 and its colours (64 bytes) from slot 1. Rise of the Tomb Raider
// writes such a buffer of 64 bytes three times or more in a batch, and waited twice a frame for the GPU.
//
// moves (this file alone): buffers the runtime moves to its slabs, and what must hold after that. Rows:
//   0  positions and colours written whole before each draw: each draw has the bytes written before it
//   1  colours, bound to slot 1 once and never again while they are written 64 times
//   2  an index buffer, bound once, written 64 times: it picks the cell's square of 64
//   3  colours bound once; every 8 cells the state is cleared and set again from what IAGetVertexBuffers gave, or
//      kept over a command list (ExecuteCommandList with TRUE)
//   4  a buffer of 8 squares' colours, one written at a time (a box): the others keep theirs
//   5  a new buffer every 4 cells, written 4 times and released while the draws with it are not sent
// stays (stays.c, with STAYS): what waits, or does not move. Rows:
//   0  copies, 8 cells a group: three whole writes; CopyResource from the buffer, which is then written again;
//      CopySubresourceRegion into its second square; the first written alone; the second drawn again
//   1  16 cells each of a buffer that is a shader resource too, an unordered access view (every fourth cell's colours
//      cleared to by the GPU; another fourth's cleared to and then the first half written: the clear must not be lost),
//      a stream output target, and one with raw views
//   2 to 17  a buffer of 64 KiB written 1,024 times in a batch
// After the last frame the frame is read back and every cell checked at its middle. How often the runtime waited for
// the GPU to write a buffer, what it moved, and the memory of the slabs are the runtime's to say (SW_D3D11_STATS=1).
// --late (moves): every other frame a buffer is read back after each 16 cells, in a batch of its own (late.h); the
// frames between are one batch, which the page sends in two parts.
// --frames N (default 12; 4 for stays). The lines with " gpu " are what the GPU made.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "sm4.h"

#ifdef STAYS
#define NAME "stays"
#define ROWS 18
#define FRAMES 4
#else
#define NAME "moves"
#define ROWS 6
#define FRAMES 12
#endif
#define W 320
#define H 240
#define CELL 5
#define COLS (W / CELL)
#define POS 32            // a square's four positions (x, y)
#define COL 64            // ... and four colours

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf(NAME ": %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the two shaders: the vertex's position (in clip space) and colour ----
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

static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11VertexShader *vs; static ID3D11PixelShader *ps; static ID3D11InputLayout *layout; static ID3D11RasterizerState *rs;
static ID3D11RenderTargetView *back;
static ID3D11Buffer *places;                 // every cell's positions, written once
static int writes, draws;
// a cell's colour in frame f: every channel a whole number of 255ths
static void colour(int cell, int f, float c[4]) { c[0] = (cell % COLS * 3) / 255.0f; c[1] = (cell / COLS * 11) / 255.0f; c[2] = (40 + (cell * 13 + f * 29) % 160) / 255.0f; c[3] = 1; }
static void colours(int cell, int f, float *v) { float c[4]; colour(cell, f, c); for (int k = 0; k < 4; k++) memcpy(v + 4 * k, c, 16); }
static void positions(int cell, float *v) {
  float sx = 2.0f * CELL / W, sy = -2.0f * CELL / H, x = -1 + (cell % COLS) * sx, y = 1 + (cell / COLS) * sy;
  static const float corner[8] = {0, 0, 1, 0, 0, 1, 1, 1};
  for (int k = 0; k < 4; k++) { v[2 * k] = x + corner[2 * k] * sx; v[2 * k + 1] = y + corner[2 * k + 1] * sy; }
}
static ID3D11Buffer *make(UINT bytes, UINT bind, UINT misc, const void *data) {
  D3D11_BUFFER_DESC d = {0}; d.ByteWidth = bytes; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = bind; d.MiscFlags = misc;
  D3D11_SUBRESOURCE_DATA init = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, data ? &init : 0, &b), "CreateBuffer"); return b;
}
static void write(ID3D11Buffer *b, const void *data) { ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)b, 0, 0, data, 0, 0); writes++; }
static void write_part(ID3D11Buffer *b, UINT lo, UINT n, const void *data) {
  D3D11_BOX box = {lo, 0, 0, lo + n, 1, 1}; ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)b, 0, &box, data, 0, 0); writes++;
}
static void bind(UINT slot, ID3D11Buffer *b, UINT off) { UINT stride = slot ? 16 : 8; ID3D11DeviceContext_IASetVertexBuffers(ctx, slot, 1, &b, &stride, &off); }
static void at_cell(int cell) { bind(0, places, (UINT)cell * POS); }
static void draw(UINT first) { ID3D11DeviceContext_Draw(ctx, 4, first); draws++; }
static void state(void) {
  D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1};
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
  ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_RSSetState(ctx, rs);
  ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
}
static int late;                             // (--late, and this frame is one with copies)
#include "late.h"
static int from[ROWS * COLS];                // the cell whose colour a cell has (itself but for a few of stays)

#ifndef STAYS
static ID3D11Buffer *pos, *col, *once, *index, *kept, *eight, *row2; static ID3D11CommandList *list;
static void setup(void) {
  pos = make(POS, D3D11_BIND_VERTEX_BUFFER, 0, 0); col = make(COL, D3D11_BIND_VERTEX_BUFFER, 0, 0);
  once = make(COL, D3D11_BIND_VERTEX_BUFFER, 0, 0); kept = make(COL, D3D11_BIND_VERTEX_BUFFER, 0, 0);
  index = make(8, D3D11_BIND_INDEX_BUFFER, 0, 0); eight = make(8 * COL, D3D11_BIND_VERTEX_BUFFER, 0, 0);
  float v[16 * COLS]; for (int i = 0; i < COLS; i++) colours(2 * COLS + i, 0, v + 16 * i);
  row2 = make(sizeof v, D3D11_BIND_VERTEX_BUFFER, 0, v);      // (row 2's colours: frame 0's, written once)
  ID3D11DeviceContext *later; check(ID3D11Device_CreateDeferredContext(dev, 0, &later), "CreateDeferredContext");
  D3D11_VIEWPORT vp = {0, 0, 1, 1, 0, 1}; ID3D11DeviceContext_RSSetViewports(later, 1, &vp);
  check(ID3D11DeviceContext_FinishCommandList(later, FALSE, &list), "FinishCommandList"); ID3D11DeviceContext_Release(later);
}
static void read_back(int c, ID3D11Buffer *b, const void *has) { if (late && c % 16 == 15) late_copy(b, has); }
static void frame(int f) {
  float v[16], p[8], o[16]; int c = 0;
  for (; c < COLS; c++) { positions(c, p); write(pos, p); colours(c, f, v); write(col, v); bind(0, pos, 0); bind(1, col, 0); draw(0); read_back(c, col, v); }
  bind(1, once, 0);
  for (; c < 2 * COLS; c++) { colours(c, f, o); write(once, o); at_cell(c); draw(0); read_back(c, once, o); }
  bind(0, places, 2 * COLS * POS); bind(1, row2, 0); ID3D11DeviceContext_IASetIndexBuffer(ctx, index, DXGI_FORMAT_R16_UINT, 0);
  for (; c < 3 * COLS; c++) {
    unsigned short ix[4]; for (int n = 0; n < 4; n++) ix[n] = (unsigned short)(4 * (c % COLS) + n);
    write(index, ix); ID3D11DeviceContext_DrawIndexed(ctx, 4, 0, 0); draws++; read_back(c, once, o);
  }
  bind(1, kept, 0);
  for (; c < 4 * COLS; c++) {
    if (c % 16 == 8) {
      ID3D11Buffer *b; UINT stride, off; ID3D11DeviceContext_IAGetVertexBuffers(ctx, 1, 1, &b, &stride, &off);
      ID3D11DeviceContext_ClearState(ctx); state(); ID3D11DeviceContext_IASetVertexBuffers(ctx, 1, 1, &b, &stride, &off); if (b) ID3D11Buffer_Release(b);
    } else if (c % 16 == 0) ID3D11DeviceContext_ExecuteCommandList(ctx, list, TRUE);
    colours(c, f, v); write(kept, v); at_cell(c); draw(0); read_back(c, kept, v);
  }
  bind(1, eight, 0);
  for (; c < 5 * COLS; c++) {   // (the second eight of 16: drawn again from what the first wrote)
    if (c % 16 < 8) { colours(c, f, v); write_part(eight, (UINT)(c % 8) * COL, COL, v); }
    // (the square's vertices are 4 * (c % 8) and on: the positions begin so much earlier)
    bind(0, places, (UINT)(c - c % 8) * POS); draw((UINT)(c % 8) * 4); read_back(c, once, o);
  }
  for (ID3D11Buffer *b = 0; c < 6 * COLS; c++) {
    if (c % 4 == 0) { b = make(COL, D3D11_BIND_VERTEX_BUFFER, 0, 0); bind(1, b, 0); }
    colours(c, f, v); write(b, v); at_cell(c); draw(0); read_back(c, b, v);
    if (c % 4 == 3) { bind(1, 0, 0); ID3D11Buffer_Release(b); }
  }
}
static void expect(void) { for (int c = 4 * COLS; c < 5 * COLS; c++) if (c % 16 >= 8) from[c] = c - 8; }
static int frame_of(int cell, int last) { return cell / COLS == 2 ? 0 : last; }
#else
static ID3D11Buffer *a, *copy, *source, *others[4], *large; static ID3D11UnorderedAccessView *view; static float big[16384];
static void setup(void) {
  a = make(2 * COL, D3D11_BIND_VERTEX_BUFFER, 0, 0); copy = make(2 * COL, D3D11_BIND_VERTEX_BUFFER, 0, 0); source = make(COL, D3D11_BIND_VERTEX_BUFFER, 0, 0);
  others[0] = make(COL, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_SHADER_RESOURCE, 0, 0);
  others[1] = make(COL, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_UNORDERED_ACCESS, 0, 0);
  others[2] = make(COL, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_STREAM_OUTPUT, 0, 0);
  others[3] = make(COL, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0);
  D3D11_UNORDERED_ACCESS_VIEW_DESC d; memset(&d, 0, sizeof d); d.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; d.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; d.Buffer.NumElements = 4;
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)others[1], &d, &view), "CreateUnorderedAccessView");
  large = make(sizeof big, D3D11_BIND_VERTEX_BUFFER, 0, 0);
}
static void frame(int f) {
  float v[32]; int c = 0;
  for (; c < COLS; c++) {
    int k = c % 8, second = 0; ID3D11Buffer *b = a;
    if (k < 3 || k == 4) { colours(c, f, v); colours(c, f, v + 16); write(a, v); }
    else if (k == 3) { ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)a); b = copy; }
    else if (k == 5) {
      D3D11_BOX box = {0, 0, 0, COL, 1, 1}; colours(c, f, v); write(source, v); second = 1;
      ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)a, 0, COL, 0, 0, (ID3D11Resource *)source, 0, &box);
    } else if (k == 6) { colours(c, f, v); write_part(a, 0, COL, v); }
    else second = 1;
    at_cell(c); bind(1, b, second ? COL : 0); draw(0);
    if (k == 3) { colours(c, f, v); colours(c, f, v + 16); write(a, v); }   // (what was copied is not what is there now)
  }
  for (; c < 2 * COLS; c++) {
    int k = c % COLS / 16; ID3D11Buffer *b = others[k]; colours(c, f, v);
    if (k == 1 && c % 2) ID3D11DeviceContext_ClearUnorderedAccessViewFloat(ctx, view, v);
    if (k == 1 && c % 4 == 1) write_part(b, 0, COL / 2, v); else if (k != 1 || c % 4 != 3) write(b, v);
    at_cell(c); bind(1, b, 0); draw(0);
  }
  bind(1, large, 0);
  for (; c < ROWS * COLS; c++) { colours(c, f, big); write(large, big); at_cell(c); draw(0); }
}
static void expect(void) { for (int c = 0; c < COLS; c++) if (c % 8 == 3) from[c] = c - 1; else if (c % 8 == 7) from[c] = c - 2; }
static int frame_of(int cell, int last) { (void)cell; return last; }
#endif

int main(int argc, char **argv) {
  int frames = FRAMES, reads = 0;
  for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]); else if (!strcmp(argv[i], "--late")) reads = 1;
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11" NAME; RegisterClassA(&wc);
  RECT wr = {0, 0, W, H}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11" NAME, NAME, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; IDXGISwapChain *swap;
  sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  ID3D11Texture2D *bb; check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");
  unsigned char code[2048]; unsigned size;
  size = make_vs(code); check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs), "CreateVertexShader");
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, elems, 2, code, size, &layout), "CreateInputLayout");
  size = make_ps(code); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps), "CreatePixelShader");
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");
  static float all[ROWS * COLS * 8]; for (int c = 0; c < ROWS * COLS; c++) { positions(c, all + 8 * c); from[c] = c; }
  places = make(sizeof all, D3D11_BIND_VERTEX_BUFFER, 0, all);
  setup(); expect();

  for (int f = 0; f < frames; f++) {
    static const float black[4] = {0, 0, 0, 1};
    late = reads && (frames - f) % 2; pump(); state(); ID3D11DeviceContext_ClearRenderTargetView(ctx, back, black); frame(f);
    check(IDXGISwapChain_Present(swap, 1, 0), "Present");
  }
  printf(NAME ": %d frames: %d writes with UpdateSubresource, %d draws\n", frames, writes, draws);

  if (reads) late_end(NAME);
  (void)late_copy;   // (stays has none)

  // ---- the last frame, read back (waiting), every cell checked ----
  ID3D11Texture2D *shot; D3D11_TEXTURE2D_DESC bd; D3D11_MAPPED_SUBRESOURCE m;
  ID3D11Texture2D_GetDesc(bb, &bd); bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &bd, 0, &shot), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)shot, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)shot, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  for (int r = 0; r < ROWS; r++) {
    int right = 0, said = 0;
    for (int c = r * COLS; c < (r + 1) * COLS; c++) {
      float w[4]; unsigned char want[4]; colour(from[c], frame_of(c, frames - 1), w);
      for (int j = 0; j < 4; j++) want[j] = (unsigned char)(w[j] * 255 + 0.5f);
      const unsigned char *q = (const unsigned char *)m.pData + (unsigned)(r * CELL + 2) * m.RowPitch + 4 * (c % COLS * CELL + 2);
      if (!memcmp(q, want, 4)) right++;
      else if (said++ < 2) printf(NAME ": gpu cell %d of row %d: %u,%u,%u,%u, not %u,%u,%u,%u\n", c % COLS, r, q[0], q[1], q[2], q[3], want[0], want[1], want[2], want[3]);
    }
    printf(NAME ": gpu row %d: %d of %d right\n", r, right, COLS);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)shot, 0);
  printf(NAME ": done\n");
  fflush(stdout);
  return 0;
}
