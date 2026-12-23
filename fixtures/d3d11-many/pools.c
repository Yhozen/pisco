// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/pools.c: the buffers of a level, for the cost of sending them to the GPU (docs/ezengine.md,
// "Buffers kept on the GPU"). One program for 32-bit and 64-bit Windows, its two shaders written here (sm4.h).
// A frame of 320 x 240 is a grid of 64 x 48 cells of 5 x 5 pixels, 3,072 draws:
// - rows 0 to 43: a square each from a pool made once (IMMUTABLE): 65,536 squares, 4 MiB of vertices and 1.5 MiB of
//   32-bit indices, bound whole at offset 0 (DrawIndexed with the square's first index)
// - rows 44 and 45: a square each from a pool of 1,024 squares (DEFAULT, 64 KiB) of which one square is written again
//   each frame (UpdateSubresource with a box)
// - rows 46 and 47: a square each from a dynamic buffer of 256 KiB, written square by square (Map with NO_OVERWRITE
//   until it is full, then DISCARD), drawn with Draw; the last cell from a dynamic buffer of one square, mapped once
// Each draw has its own vertex shader constants (a dynamic buffer, Map with DISCARD: where the cell is and its
// colour) and pixel shader constants (a DEFAULT buffer, UpdateSubresource: what is added to the colour).
// Each frame a 4 x 4 target is cleared to a colour of the frame's and copied into one of two staging textures; the
// other one, copied the frame before, is mapped with D3D11_MAP_FLAG_DO_NOT_WAIT, as a game polls a measurement of
// its picture, and read when it is back. After the last frame the last copy is polled until it is back.
// --deferred: the squares are drawn on a deferred context, by a second thread, a command list a frame that the
// immediate context executes (the measurement and Present stay on the immediate one). The thread records frame f + 1
// while the immediate context executes frame f. The ring is mapped with DISCARD first in each list, as Direct3D 11
// asks of a deferred context. The picture is the same; the lines with " deferred:" are printed with it only.
// --frames N (default 12); --late (a check of the checker, SW_GPU_VERIFY): at frame 2 the buffer mapped once is
// written again with the pointer its Map gave, without a Map, which Direct3D 11 does not allow and the runtime
// cannot see. It waits for frame 1's measurement before that: the GPU must have the first write, or the new value is
// the first one it is sent, and there is nothing to find.
// The lines with " gpu " are what the GPU made (Node's null back end draws nothing).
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
#define POOL 65536          // squares in the static pool
#define SMALL 1024          // squares in the DEFAULT pool
#define RING (256 * 1024)   // bytes of the dynamic vertex buffer
#define SQUARE 64           // bytes of a square: 4 vertices of 16 bytes (x, y, a weight, unused)

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("pools: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the two shaders ----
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

// ---- the squares ----
// square k of a pool: its four corners in the unit cell, `inset` fifths in from its edges (a triangle strip's order)
static void square(float *v, int inset) {
  float a = inset / 5.0f, b = 1 - a; const float c[8] = {a, a, b, a, a, b, b, b};
  for (int i = 0; i < 4; i++) { v[4 * i] = c[2 * i]; v[4 * i + 1] = c[2 * i + 1]; v[4 * i + 2] = 1; v[4 * i + 3] = 0; }
}
static int pool_inset(int k) { return k % 7 == 3 ? 1 : 0; }
// a cell's colour: every channel a whole number of 255ths
static void cell_colour(int i, float c[4]) { c[0] = (i % COLS * 4) / 255.0f; c[1] = (i / COLS * 5) / 255.0f; c[2] = (40 + i * 13 % 160) / 255.0f; c[3] = 1; }

static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11DeviceContext *rc;   // what the squares are drawn on: the immediate context, or (--deferred) a deferred one
static int deferred, moved;       // --deferred; UpdateSubresource's data moved back by its box (no driver command lists)
static ID3D11Buffer *buffer(UINT bytes, UINT bind, D3D11_USAGE usage, const void *data) {
  D3D11_BUFFER_DESC d = {0}; d.ByteWidth = bytes; d.BindFlags = bind; d.Usage = usage; d.CPUAccessFlags = usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : 0;
  D3D11_SUBRESOURCE_DATA init = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, data ? &init : 0, &b), "CreateBuffer");
  return b;
}
static ID3D11Buffer *vs_cb, *ps_cb, *ring;
static UINT ring_at = RING / SQUARE;   // the next free square of the ring: full at first, so that the first Map discards
static int maps_discard, maps_no_overwrite;
// cell i's constants: where it goes (clip space), its colour; what its pixels add
static void cell(int i, const float add[4]) {
  D3D11_MAPPED_SUBRESOURCE m; float sx = 2.0f * CELL / W, sy = -2.0f * CELL / H, v[8];
  v[0] = sx; v[1] = sy; v[2] = -1 + (i % COLS) * sx; v[3] = 1 + (i / COLS) * sy; cell_colour(i, v + 4);
  check(ID3D11DeviceContext_Map(rc, (ID3D11Resource *)vs_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (constants)");
  memcpy(m.pData, v, sizeof v);
  ID3D11DeviceContext_Unmap(rc, (ID3D11Resource *)vs_cb, 0);
  ID3D11DeviceContext_UpdateSubresource(rc, (ID3D11Resource *)ps_cb, 0, 0, add, 0, 0);
}
// a square into the ring: its first vertex
static UINT ring_square(int inset) {
  D3D11_MAPPED_SUBRESOURCE m; float v[16];
  if (ring_at == RING / SQUARE) { ring_at = 0; maps_discard++; check(ID3D11DeviceContext_Map(rc, (ID3D11Resource *)ring, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map (DISCARD)"); }
  else { maps_no_overwrite++; check(ID3D11DeviceContext_Map(rc, (ID3D11Resource *)ring, 0, D3D11_MAP_WRITE_NO_OVERWRITE, 0, &m), "Map (NO_OVERWRITE)"); }
  square(v, inset); memcpy((char *)m.pData + SQUARE * ring_at, v, SQUARE);
  ID3D11DeviceContext_Unmap(rc, (ID3D11Resource *)ring, 0);
  return 4 * ring_at++;
}

// a measurement copied into a staging texture at frame g: mapped without waiting, once, or (until) until it is there
static int still, got, right;
static void read_probe(ID3D11Texture2D *t, int g, int until) {
  D3D11_MAPPED_SUBRESOURCE m; HRESULT hr;
  while ((hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)t, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m)) == DXGI_ERROR_WAS_STILL_DRAWING) { still++; if (!until) return; Sleep(0); }
  check(hr, "Map (staging, DO_NOT_WAIT)");
  const unsigned char *p = m.pData; got++;
  if (p[0] == (unsigned)(g * 3 % 256) && p[1] == 100 && p[2] == 7 && p[3] == 255 && p[m.RowPitch * 3 + 12] == p[0]) right++;
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)t, 0);
}

// ---- a frame's squares, drawn on rc ----
static ID3D11RenderTargetView *back; static ID3D11InputLayout *layout; static ID3D11RasterizerState *rs; static ID3D11VertexShader *vs; static ID3D11PixelShader *ps;
static ID3D11Buffer *pool_vb, *pool_ib, *small_vb, *once; static float *once_at; static int late;
static void squares(int f) {
  static const float black[4] = {0, 0, 0, 1};
  float tint[4] = {0, 0, (f % 5) * 8 / 255.0f, 0}, none[4] = {0, 0, 0, 0};
  D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; UINT stride = 16, zero = 0;
  if (deferred) ring_at = RING / SQUARE;   // (a list's first Map of the ring discards)
  ID3D11DeviceContext_OMSetRenderTargets(rc, 1, &back, 0); ID3D11DeviceContext_RSSetViewports(rc, 1, &vp);
  ID3D11DeviceContext_ClearRenderTargetView(rc, back, black);
  ID3D11DeviceContext_IASetInputLayout(rc, layout); ID3D11DeviceContext_RSSetState(rc, rs);
  ID3D11DeviceContext_VSSetShader(rc, vs, 0, 0); ID3D11DeviceContext_PSSetShader(rc, ps, 0, 0);
  ID3D11DeviceContext_VSSetConstantBuffers(rc, 0, 1, &vs_cb); ID3D11DeviceContext_PSSetConstantBuffers(rc, 0, 1, &ps_cb);
  // the static pool: square (i * 7919 + f) of it, by its indices
  ID3D11DeviceContext_IASetPrimitiveTopology(rc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_IASetVertexBuffers(rc, 0, 1, &pool_vb, &stride, &zero); ID3D11DeviceContext_IASetIndexBuffer(rc, pool_ib, DXGI_FORMAT_R32_UINT, 0);
  for (int i = 0; i < 44 * COLS; i++) { cell(i, i % 3 ? none : tint); ID3D11DeviceContext_DrawIndexed(rc, 6, 6u * ((unsigned)(i * 7919 + f) % POOL), 0); }
  // the DEFAULT pool: one square written again (an inset of the frame's), then a square of it each. On a deferred
  // context of a driver without command lists, Direct3D 11 reads the data moved by the box: moved back by as much
  float sq[16]; UINT k = (UINT)(f * 37 % SMALL); D3D11_BOX box = {k * SQUARE, 0, 0, k * SQUARE + SQUARE, 1, 1};
  square(sq, f % 2 ? 1 : 0); ID3D11DeviceContext_UpdateSubresource(rc, (ID3D11Resource *)small_vb, 0, &box, (const char *)sq - (moved ? box.left : 0), 0, 0);
  ID3D11DeviceContext_IASetPrimitiveTopology(rc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  ID3D11DeviceContext_IASetVertexBuffers(rc, 0, 1, &small_vb, &stride, &zero);
  for (int i = 44 * COLS; i < 46 * COLS; i++) { cell(i, none); ID3D11DeviceContext_Draw(rc, 4, i == 44 * COLS ? 4 * k : 4u * ((unsigned)(i * 31 + 5) % SMALL)); }
  // the dynamic buffer: a square each, written before it is drawn; the last cell's square mapped once
  ID3D11DeviceContext_IASetVertexBuffers(rc, 0, 1, &ring, &stride, &zero);
  for (int i = 46 * COLS; i < ROWS * COLS - 1; i++) { cell(i, tint); ID3D11DeviceContext_Draw(rc, 4, ring_square(i % 2)); }
  if (late && f == 2) once_at[2] = 0.5f;   // (--late: its first vertex's weight, with no Map)
  ID3D11DeviceContext_IASetVertexBuffers(rc, 0, 1, &once, &stride, &zero);
  cell(ROWS * COLS - 1, none); ID3D11DeviceContext_Draw(rc, 4, 0);
}
// --deferred: the thread that records, a frame at a time (asked: go; the list there: done), and what it saw
static HANDLE go, done; static int asked = -1; static ID3D11CommandList *list; static int kept_while, cleared_after, wrong_type;
static DWORD WINAPI recorder(void *arg) {
  (void)arg;
  for (;;) {
    WaitForSingleObject(go, INFINITE);
    if (asked < 0) return 0;
    if (ID3D11DeviceContext_GetType(rc) != D3D11_DEVICE_CONTEXT_DEFERRED) wrong_type++;
    squares(asked);
    ID3D11Buffer *b = 0; ID3D11DeviceContext_VSGetConstantBuffers(rc, 0, 1, &b); if (b == vs_cb) kept_while++; if (b) ID3D11Buffer_Release(b);
    check(ID3D11DeviceContext_FinishCommandList(rc, FALSE, &list), "FinishCommandList");
    b = 0; ID3D11DeviceContext_VSGetConstantBuffers(rc, 0, 1, &b); if (!b) cleared_after++; else ID3D11Buffer_Release(b);
    SetEvent(done);
  }
}

int main(int argc, char **argv) {
  int frames = 12;
  for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]); if (!strcmp(argv[i], "--late")) late = 1; if (!strcmp(argv[i], "--deferred")) deferred = 1; }
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11pools"; RegisterClassA(&wc);
  RECT wr = {0, 0, W, H}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11pools", "pools", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; IDXGISwapChain *swap;
  sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  ID3D11Texture2D *bb;
  check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");

  unsigned char code[2048]; unsigned size;
  size = make_vs(code); check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs), "CreateVertexShader");
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, elems, 2, code, size, &layout), "CreateInputLayout");
  size = make_ps(code); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps), "CreatePixelShader");

  // ---- the pools ----
  float *v = malloc((size_t)POOL * SQUARE); unsigned *ix = malloc((size_t)POOL * 6 * 4);
  for (int k = 0; k < POOL; k++) {
    square(v + 16 * k, pool_inset(k));
    static const unsigned strip[6] = {0, 1, 2, 2, 1, 3}; for (int j = 0; j < 6; j++) ix[6 * k + j] = 4u * (unsigned)k + strip[j];
  }
  pool_vb = buffer(POOL * SQUARE, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE, v); pool_ib = buffer(POOL * 6 * 4, D3D11_BIND_INDEX_BUFFER, D3D11_USAGE_IMMUTABLE, ix);
  for (int k = 0; k < SMALL; k++) square(v + 16 * k, 2);
  small_vb = buffer(SMALL * SQUARE, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_DEFAULT, v);
  free(v); free(ix);
  ring = buffer(RING, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_DYNAMIC, 0);
  vs_cb = buffer(32, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC, 0); ps_cb = buffer(16, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DEFAULT, 0);
  once = buffer(SQUARE, D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_DYNAMIC, 0); D3D11_MAPPED_SUBRESOURCE om;
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)once, 0, D3D11_MAP_WRITE_DISCARD, 0, &om), "Map (once)");
  once_at = om.pData; square(once_at, 1);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)once, 0);
  printf("pools: a pool of %d squares (%d KiB of vertices, %d KiB of indices) made once, one of %d written a square a frame, a dynamic buffer of %d KiB\n",
         POOL, POOL * SQUARE / 1024, POOL * 24 / 1024, SMALL, RING / 1024);

  // the measured target, its two staging copies
  D3D11_TEXTURE2D_DESC td = {0}; ID3D11Texture2D *probe, *staging[2]; ID3D11RenderTargetView *probe_rtv;
  td.Width = 4; td.Height = 4; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_RENDER_TARGET;
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &probe), "CreateTexture2D");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)probe, 0, &probe_rtv), "CreateRenderTargetView");
  td.BindFlags = 0; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  for (int k = 0; k < 2; k++) check(ID3D11Device_CreateTexture2D(dev, &td, 0, &staging[k]), "CreateTexture2D (staging)");
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
  check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");

  // ---- the frames ----
  rc = ctx; HANDLE thread = 0; int executed = 0, kept = 0, cleared = 0;
  if (deferred) {
    D3D11_FEATURE_DATA_THREADING th = {0}; check(ID3D11Device_CheckFeatureSupport(dev, D3D11_FEATURE_THREADING, &th, sizeof th), "CheckFeatureSupport");
    moved = !th.DriverCommandLists;
    check(ID3D11Device_CreateDeferredContext(dev, 0, &rc), "CreateDeferredContext");
    go = CreateEventA(0, FALSE, FALSE, 0); done = CreateEventA(0, FALSE, FALSE, 0); thread = CreateThread(0, 0, recorder, 0, 0, 0);
    asked = 0; SetEvent(go);
  }
  for (int f = 0; f < frames; f++) {
    pump();
    if (deferred) {   // frame f's list; the thread records the next one meanwhile. The immediate context's state kept on odd frames
      WaitForSingleObject(done, INFINITE); ID3D11CommandList *l = list;
      if (f + 1 < frames) { asked = f + 1; SetEvent(go); }
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0);
      ID3D11DeviceContext_ExecuteCommandList(ctx, l, f & 1); executed++;
      ID3D11RenderTargetView *after = 0; ID3D11DeviceContext_OMGetRenderTargets(ctx, 1, &after, 0);
      if (f & 1 ? after == back : !after) { if (f & 1) kept++; else cleared++; }
      if (after) ID3D11RenderTargetView_Release(after);
      ID3D11CommandList_Release(l);
    } else {
      if (late && f == 2) {   // (--late: frame 1's measurement: the GPU has the buffer mapped once by then)
        D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging[1], 0, D3D11_MAP_READ, 0, &m), "Map (--late)"); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging[1], 0);
      }
      squares(f);
    }
    // the measurement: this frame's into staging[f & 1]; the frame before's, in the other, asked for once without waiting
    float probe_colour[4] = {(f * 3 % 256) / 255.0f, 100 / 255.0f, 7 / 255.0f, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, probe_rtv, probe_colour);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging[f & 1], (ID3D11Resource *)probe);
    if (f) read_probe(staging[(f - 1) & 1], f - 1, 0);
    check(IDXGISwapChain_Present(swap, 1, 0), "Present");
  }
  if (deferred) {
    asked = -1; SetEvent(go); WaitForSingleObject(thread, INFINITE); CloseHandle(thread);
    ULONG left = ID3D11DeviceContext_Release(rc);
    printf("pools: deferred: %d lists recorded on a second thread (%s), executed: the immediate context's state kept %d of %d times asked, cleared %d of %d times; the deferred context's state there while it recorded %d times, cleared by FinishCommandList %d times; released (%lu left)\n",
           executed, wrong_type ? "not a deferred context" : "a deferred context", kept, executed / 2, cleared, executed - executed / 2, kept_while, cleared_after, (unsigned long)left);
    printf("pools: deferred: the driver %s command lists\n", moved ? "makes no" : "makes");
  }
  read_probe(staging[(frames - 1) & 1], frames - 1, 1);   // the last frame's, asked for until it is there
  printf("pools: %d frames of %d draws (%d from the pool, %d from the DEFAULT one, %d from the dynamic buffer: mapped %d times with DISCARD and %d with NO_OVERWRITE)\n",
         frames, ROWS * COLS, 44 * COLS, 2 * COLS, 2 * COLS - 1, maps_discard, maps_no_overwrite);
  printf("pools: mapped without waiting: %s; the last frame's measurement read\n", still ? "DXGI_ERROR_WAS_STILL_DRAWING while the copy was not back" : "never DXGI_ERROR_WAS_STILL_DRAWING");
  printf("pools: gpu measurements: %s\n", right == got ? "all right" : "not all right");
  printf("pools: %d of %d measurements there when first asked for\n", got - 1, frames - 1);   // (timing: not compared)

  // ---- the last frame, read back (waiting) ----
  ID3D11Texture2D *copy; D3D11_TEXTURE2D_DESC bd; D3D11_MAPPED_SUBRESOURCE m;
  ID3D11Texture2D_GetDesc(bb, &bd); bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &bd, 0, &copy), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const unsigned char *p = m.pData; unsigned hash = 2166136261u;
  for (unsigned y = 0; y < bd.Height; y++) for (unsigned x = 0; x < 4 * bd.Width; x++) hash = (hash ^ p[y * m.RowPitch + x]) * 16777619u;
  printf("pools: gpu frame %ux%u checksum %08x\n", bd.Width, bd.Height, hash);
  static const short cells[] = {0, 1, 3, 64, 2815, 2816, 2817, 2944, 2945, 3071};
  for (unsigned c = 0; c < sizeof cells / sizeof *cells; c++) {
    int i = cells[c]; const unsigned char *q = p + (unsigned)(i / COLS * CELL + 2) * m.RowPitch + 4 * (i % COLS * CELL + 2), *e = p + (unsigned)(i / COLS * CELL) * m.RowPitch + 4 * (i % COLS * CELL);
    printf("pools: gpu cell %d: %u,%u,%u,%u corner %u,%u,%u,%u\n", i, q[0], q[1], q[2], q[3], e[0], e[1], e[2], e[3]);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
  printf("pools: done\n");
  fflush(stdout);
  return 0;
}
