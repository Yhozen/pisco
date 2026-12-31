// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/offs.c: where a draw's constants are, for the back end that gives a pipeline's constant buffers
// their places with the draw and not with a bind group of its own (docs/rendering.md#constants). One program for 32-bit
// and 64-bit Windows, its shaders written here (sm4.h).
// A frame of 160 x 90 is a grid of 16 x 9 cells of 10 x 10 pixels, a draw of a square each, with its own vertex shader
// constants (where the cell is, its colour), written with DISCARD. The pixel shaders add theirs to the colour:
// - row 0: one buffer written before each draw: the same buffers in all, at other places
// - row 1: shaders with 0 to 12 constant buffers in turn (13 with the vertex shader's): a device allows 8 to 10 at
//   places of the draw's, so pipelines of both ways take turns in one pass. One of a draw's buffers is written before it
// - row 2: two buffers, then the same two the other way round
// - row 3: a slot with a buffer, then empty (zeros)
// - row 4: pieces of one buffer of 4 KiB (PSSetConstantBuffers1)
// - row 5: draws into another target between the cells', all with the same constants
// - row 6: a shader that declares 512 bytes, with a buffer of 512 and with one of 256 that was made for vertices that
//   the GPU may write (stream output), so no part of a slab, and has nothing behind it: the first are drawn. The others (even cells) are not, and take no other draw with them
//   (Direct3D itself leaves open what such a binding reads)
// - row 7: shaders without constants of their own
// - row 8: 13 constant buffers in a draw, six of them the vertex shader's; one of the pixel shader's has 8 KiB and is
//   read near its end. Some are written before each draw, and the buffers change slots between the draws: more than a
//   device takes at places of the draw's as uniform buffers, so the page has the shaders read some as storage buffers
// --late: after each 8 draws a buffer is read back, in a batch of its own (late.h).
// --frames N (default 12). Every cell of the last frame is checked: "offs: gpu cells: 136 of 136 right, 8 of 8 left
// out". The lines with " gpu " are what the GPU made (Node's null back end draws nothing).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11_1.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "sm4.h"

#define COLS 16
#define ROWS 9
#define CELL 10
#define W (COLS * CELL)
#define H (ROWS * CELL)
#define MOST 12   // (constant buffers of a pixel shader in row 1)
#define LARGE 512 // (elements of the large one in row 8: 8 KiB)

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("offs: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the shaders ----
// vertex: the position is the vertex's (x, y) placed by cb0[0] (x and y scale, x and y offset); the colour is cb0[1],
// and the first element of each of `more` buffers after that
static unsigned make_vs(unsigned char *out, int more) {
  static const Sig in[] = {{"POSITION", 0, 0, 0, 3, 3}};
  static const Sig o[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"COLOR", 0, 0, 1, 15, 15}};
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_cb(&s, 0, 2); for (int k = 1; k <= more; k++) sm4_dcl_cb(&s, k, 1);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX); sm4_cb(&s, 0, 0, XYXX); sm4_cb(&s, 0, 0, SWZ(2, 3, 2, 2));
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_TEMP, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_imm4(&s, 0, 0, 0.5f, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_cb(&s, 0, 1, XYZW);
  for (int k = 1; k <= more; k++) { sm4_op(&s, OP_ADD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_cb(&s, k, 0, XYZW); }
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 1, 15); sm4_src(&s, T_TEMP, 0, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, in, 1, o, 2, &s);
}
// pixel: the vertex's colour plus element `elem` of each of n constant buffers, which have elem + 1 (elems) each; the
// second with its components moved round when `turned`; and the element before the last of `large` in one buffer more, of
// that many (0: none)
static unsigned make_ps(unsigned char *out, int n, int elem, int elems, int turned, int large) {
  static const Sig in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"COLOR", 0, 0, 1, 15, 15}};
  static const Sig o[] = {{"SV_Target", 0, 0, 0, 15, 15}};
  Sm4 s; sm4_begin(&s, 0);
  for (int k = 0; k < n; k++) sm4_dcl_cb(&s, k, elems);
  if (large) sm4_dcl_cb(&s, n, large);
  sm4_dcl_input_ps(&s, 1, 15); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 1, XYZW);
  for (int k = 0; k < n; k++) { sm4_op(&s, OP_ADD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_cb(&s, k, elem, turned && k == 1 ? SWZ(1, 2, 0, 3) : XYZW); }
  if (large) { sm4_op(&s, OP_ADD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_cb(&s, n, large - 2, XYZW); }
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, in, 2, o, 1, &s);
}

static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static ID3D11DeviceContext1 *ctx1;
static ID3D11Buffer *buffer(UINT bytes, D3D11_USAGE usage, UINT bind, const void *data) {
  D3D11_BUFFER_DESC d = {0}; D3D11_SUBRESOURCE_DATA init = {data, 0, 0}; ID3D11Buffer *b;
  d.ByteWidth = bytes; d.Usage = usage; d.BindFlags = bind; d.CPUAccessFlags = usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : 0;
  check(ID3D11Device_CreateBuffer(dev, &d, data ? &init : 0, &b), "CreateBuffer"); return b;
}
static void discard(ID3D11Buffer *b, const float *v, unsigned bytes) {
  D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (DISCARD)");
  memcpy(m.pData, v, bytes); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0);
}
static ID3D11PixelShader *pixel(int n, int elem, int elems, int turned, int large) {
  static unsigned char code[4096]; ID3D11PixelShader *ps; unsigned size = make_ps(code, n, elem, elems, turned, large);
  check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps), "CreatePixelShader"); return ps;
}
#include "late.h"
// a colour of whole 255ths
static void rgb(float v[4], int r, int g, int b) { v[0] = r / 255.0f; v[1] = g / 255.0f; v[2] = b / 255.0f; v[3] = 0; }

int main(int argc, char **argv) {
  int frames = 12, late = 0;
  for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]); else if (!strcmp(argv[i], "--late")) late = 1;
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11offs"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "d3d11offs", "offs", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 240, 160, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; IDXGISwapChain *swap;
  sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1};
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  check(ID3D11DeviceContext_QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void **)&ctx1), "ID3D11DeviceContext1");
  ID3D11Texture2D *bb, *other; ID3D11RenderTargetView *back, *aside; D3D11_TEXTURE2D_DESC td;
  check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");
  ID3D11Texture2D_GetDesc(bb, &td); td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET; td.CPUAccessFlags = td.MiscFlags = 0;
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &other), "CreateTexture2D"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)other, 0, &aside), "CreateRenderTargetView");

  static unsigned char code[4096]; unsigned size = make_vs(code, 5); ID3D11VertexShader *vs, *vs_more; ID3D11InputLayout *layout; ID3D11RasterizerState *rs;
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs_more), "CreateVertexShader"); size = make_vs(code, 0);
  check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs), "CreateVertexShader"); check(ID3D11Device_CreateInputLayout(dev, elems, 1, code, size, &layout), "CreateInputLayout");
  ID3D11PixelShader *sum[MOST + 1], *turned = pixel(2, 0, 1, 1, 0), *wide = pixel(1, 1, 32, 0, 0), *seven = pixel(6, 0, 1, 0, LARGE);
  for (int n = 0; n <= MOST; n++) sum[n] = pixel(n, 0, 1, 0, 0);
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");

  static const float square[8] = {0, 0, 1, 0, 0, 1, 1, 1}; static float bytes256[64], bytes512[128], pieces[1024], larges[4 * LARGE];
  ID3D11Buffer *vb = buffer(sizeof square, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, square), *place = buffer(32, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, 0);
  ID3D11Buffer *one = buffer(16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0), *cb[MOST], *a, *b, *piece = buffer(sizeof pieces, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0), *large = buffer(sizeof larges, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, 0);
  float v[8]; int in_cb[MOST][3];
  for (int k = 0; k < MOST; k++) cb[k] = buffer(16, k % 2 ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0);
  rgb(v, 70, 20, 5); a = buffer(16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, v); rgb(v, 11, 33, 90); b = buffer(16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, v);
  rgb(bytes512 + 4, 60, 30, 90); rgb(bytes256 + 4, 90, 90, 90);
  ID3D11Buffer *fits = buffer(sizeof bytes512, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, bytes512), *vertices = buffer(sizeof bytes256, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_STREAM_OUTPUT, bytes256);

  static int want[COLS * ROWS][3]; int draws = 0, in_large[3] = {0, 0, 0}; float has[4] = {0};   // (has: what `one` has)
  for (int f = 0; f < frames; f++) {
    pump();
    static const float black[4] = {0, 0, 0, 1};
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; UINT stride = 8, zero = 0;
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, back, black); ID3D11DeviceContext_ClearRenderTargetView(ctx, aside, black);
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_RSSetState(ctx, rs);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &place);
    // the buffers of row 1 and the pieces of row 4, for the frame
    for (int k = 0; k < MOST; k++) {
      for (int c = 0; c < 3; c++) in_cb[k][c] = 1 + (k * (3 + c) + f) % 7;
      rgb(v, in_cb[k][0], in_cb[k][1], in_cb[k][2]); if (k % 2) discard(cb[k], v, 16); else ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb[k], 0, 0, v, 0, 0);
    }
    for (int k = 0; k < 16; k++) rgb(pieces + 64 * k, 5 * k, 80 - 5 * k, (9 * k + f) % 90);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)piece, 0, 0, pieces, 0, 0);
    for (int i = 0; i < COLS * ROWS; i++) {
      int row = i / COLS, col = i % COLS, *w = want[i], own[3] = {3 * col, 9 * row, 20 + (i * 13 + f * 29) % 60};
      memcpy(w, own, sizeof own);
      v[0] = 2.0f * CELL / W; v[1] = -2.0f * CELL / H; v[2] = -1 + col * v[0]; v[3] = 1 + row * v[1]; rgb(v + 4, own[0], own[1], own[2]); v[7] = 1; discard(place, v, 32);
      float t[4];
#define ADD(r, g, b) (w[0] += (r), w[1] += (g), w[2] += (b))
#define PS(shader) ID3D11DeviceContext_PSSetShader(ctx, shader, 0, 0)
#define CB(slot, buf) do { ID3D11Buffer *x_ = (buf); ID3D11DeviceContext_PSSetConstantBuffers(ctx, slot, 1, &x_); } while (0)
      switch (row) {
      case 0: { int r = (i * 7 + f) % 60, g = (i * 11 + f) % 60, bl = (i * 3 + f) % 60; rgb(t, r, g, bl); ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)one, 0, 0, t, 0, 0); memcpy(has, t, 16); CB(0, one); PS(sum[1]); ADD(r, g, bl); break; }
      case 1: {
        int n = (5 * i) % (MOST + 1); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, n, cb);
        if (n) {
          int k = i % n; in_cb[k][0] = 1 + (i + f) % 9; rgb(t, in_cb[k][0], in_cb[k][1], in_cb[k][2]);
          if (k % 2) discard(cb[k], t, 16); else ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb[k], 0, 0, t, 0, 0);
        }
        for (int k = 0; k < n; k++) ADD(in_cb[k][0], in_cb[k][1], in_cb[k][2]);
        PS(sum[n]); break;
      }
      case 2: if (col % 2) { CB(0, b); CB(1, a); ADD(11 + 20, 33 + 5, 90 + 70); } else { CB(0, a); CB(1, b); ADD(70 + 33, 20 + 90, 5 + 11); } PS(turned); break;
      case 3: if (col % 2) CB(0, 0); else { CB(0, a); ADD(70, 20, 5); } PS(sum[1]); break;
      case 4: { UINT first = 16 * ((col * 5) % 16), count = 16; int k = (col * 5) % 16; ID3D11DeviceContext1_PSSetConstantBuffers1(ctx1, 0, 1, &piece, &first, &count); PS(sum[1]); ADD(5 * k, 80 - 5 * k, (9 * k + f) % 90); break; }
      case 5: CB(0, b); PS(sum[1]); ADD(11, 33, 90);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &aside, 0); ID3D11DeviceContext_Draw(ctx, 4, 0); draws++; ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); break;
      case 6: if (col % 2) { CB(0, fits); ADD(60, 30, 90); } else { CB(0, vertices); w[0] = w[1] = w[2] = 0; } PS(wide); break;
      case 8: {   // (the buffers in turn: at slot k the one k + col)
        ID3D11Buffer *turn[MOST - 1]; int k = (3 * col + f) % (MOST - 1);
        in_cb[k][1] = 1 + (i + 3 * f) % 9; rgb(t, in_cb[k][0], in_cb[k][1], in_cb[k][2]); if (k % 2) discard(cb[k], t, 16); else ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)cb[k], 0, 0, t, 0, 0);
        if (col % 3 == 0) { in_large[0] = 5 + col; in_large[1] = 20 - col; in_large[2] = 1 + f % 20; rgb(larges + 4 * (LARGE - 2), in_large[0], in_large[1], in_large[2]); discard(large, larges, sizeof larges); }
        for (int j = 0; j < MOST - 1; j++) { turn[j] = cb[(j + col) % (MOST - 1)]; ADD(in_cb[j][0], in_cb[j][1], in_cb[j][2]); }
        ADD(in_large[0], in_large[1], in_large[2]);
        ID3D11DeviceContext_VSSetShader(ctx, vs_more, 0, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 1, 5, turn); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 6, turn + 5); CB(6, large); PS(seven); break;
      }
      default: CB(0, 0); PS(sum[0]); break;
      }
      ID3D11DeviceContext_Draw(ctx, 4, 0); draws++; if (late && i % 8 == 7) late_copy(one, has);
    }
    check(IDXGISwapChain_Present(swap, 1, 0), "Present");
  }
  printf("offs: %d frames, %d draws, shaders with 0 to %d constant buffers\n", frames, draws, MOST);

  if (late) late_end("offs");

  // ---- the last frame, read back (waiting), every cell checked ----
  ID3D11Texture2D *copy; D3D11_MAPPED_SUBRESOURCE m;
  ID3D11Texture2D_GetDesc(bb, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &copy), "CreateTexture2D (staging)"); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  int right[2] = {0, 0}, said = 0;
  for (int i = 0; i < COLS * ROWS; i++) {
    const unsigned char *q = (const unsigned char *)m.pData + (i / COLS * CELL + CELL / 2) * m.RowPitch + 4 * (i % COLS * CELL + CELL / 2); int out = i / COLS == 6 && i % 2 == 0;
    if (q[0] == want[i][0] && q[1] == want[i][1] && q[2] == want[i][2]) right[out]++;
    else if (said++ < 6) printf("offs: gpu row %d, cell %d: %u,%u,%u, not %d,%d,%d\n", i / COLS, i % COLS, q[0], q[1], q[2], want[i][0], want[i][1], want[i][2]);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
  printf("offs: gpu cells: %d of %d right, %d of %d left out\n", right[0], COLS * ROWS - COLS / 2, right[1], COLS / 2);
  printf("offs: done\n"); fflush(stdout);
  return 0;
}
