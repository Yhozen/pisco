// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-times/times.c: a Direct3D 11 program of our own that measures the graphics card with timestamp
// queries, as an engine's benchmark does, for 32-bit and 64-bit Windows. Its shaders are written here
// (../d3d11-many/sm4.h). Its work is a triangle over a 1024 x 1024 target with a long pixel shader, blended, so that no
// GPU can leave out one that another covers.
// Lines that begin with "times: " are the same on any machine, whoever's time a timestamp is. "measured: " are numbers of
// milliseconds for tests/gfx/d3d11-times.sh: the median of 5 rounds of one part of the work, of two parts, and the
// largest span with nothing in it; then the wait of 100 ms the program makes between two frames, and the work after it.
// --cost <frames> <timestamps>: that many frames of 20 passes of 50 small draws, with so many timestamps a frame, each read
// two frames later: how long a frame took.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../d3d11-many/sm4.h"

#define SIDE 1024
#define ROUNDS 5
#define MOST 256

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("times: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }

static const Sig vs_in[] = {{"POSITION", 0, 0, 0, 3, 3}};
static const Sig vs_out[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"TEXCOORD", 0, 0, 1, 15, 15}};
static const Sig ps_in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"TEXCOORD", 0, 0, 1, 15, 15}};
static const Sig ps_out[] = {{"SV_Target", 0, 0, 0, 15, 15}};
static unsigned make_vs(unsigned char *out) {
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 15);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_IN, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_imm4(&s, 0, 0, 0.5f, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 1, 15); sm4_src(&s, T_IN, 0, XYXX);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, vs_in, 1, vs_out, 2, &s);
}
// `length` times the square root of each component times the next one, and a half (nothing a compiler can leave out), then
// a thousandth of it
static unsigned make_ps(unsigned char *out, int length) {
  enum { OP_SQRT = 75 };
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_input_ps(&s, 1, 15); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 1, XYZW);
  for (int i = 0; i < length; i++) {
    sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_src(&s, T_TEMP, 0, SWZ(1, 2, 3, 0)); sm4_imm4(&s, 0.5f, 0.25f, 0.5f, 0.75f);
    sm4_op(&s, OP_SQRT); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW);
  }
  sm4_op(&s, OP_MUL); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_imm4(&s, 0.001f, 0.001f, 0.001f, 0.001f);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, ps_in, 2, ps_out, 1, &s);
}

static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static IDXGISwapChain *swap;
static ID3D11RenderTargetView *back, *view[2]; static ID3D11PixelShader *heavy, *small; static ID3D11Buffer *vb;
static ID3D11VertexShader *vs; static ID3D11InputLayout *layout; static ID3D11RasterizerState *rs; static ID3D11BlendState *add;
static void state(ID3D11RenderTargetView *rt, ID3D11PixelShader *ps, float side) {
  UINT stride = 8, zero = 0; D3D11_VIEWPORT vp = {0, 0, side, side, 0, 1};
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt, 0); ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
  ID3D11DeviceContext_OMSetBlendState(ctx, add, 0, 0xFFFFFFFF);
  ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero);
  ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
}
static void draw(int n) { for (int i = 0; i < n; i++) ID3D11DeviceContext_Draw(ctx, 3, 0); }
static void work(int n) { state(view[0], heavy, SIDE); draw(n); }
static ID3D11Query *make(D3D11_QUERY type) { D3D11_QUERY_DESC d = {type, 0}; ID3D11Query *q; check(ID3D11Device_CreateQuery(dev, &d, &q), "CreateQuery"); return q; }
static void end(ID3D11Query *q) { ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q); }
static UINT64 wait_time(ID3D11Query *q, UINT flags) { UINT64 v = 0; HRESULT hr; while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, &v, 8, flags)) == S_FALSE) Sleep(0); check(hr, "GetData"); return v; }
static void present(void) { check(IDXGISwapChain_Present(swap, 0, 0), "Present"); }
static int by_size(const void *a, const void *b) { double d = *(const double *)a - *(const double *)b; return d < 0 ? -1 : d > 0; }
static double median(double *v, int n) { qsort(v, n, sizeof *v, by_size); return v[n / 2]; }

int main(int argc, char **argv) {
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11times"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "d3d11times", "times", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; sd.BufferDesc.Width = 64; sd.BufferDesc.Height = 64; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  ID3D11Texture2D *t; check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&t), "GetBuffer"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &back), "CreateRenderTargetView");
  D3D11_TEXTURE2D_DESC td = {0}; td.Width = td.Height = SIDE; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_RENDER_TARGET;
  for (int i = 0; i < 2; i++) { check(ID3D11Device_CreateTexture2D(dev, &td, 0, &t), "CreateTexture2D"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &view[i]), "CreateRenderTargetView"); }
  static unsigned char code[4096]; unsigned size = make_vs(code);
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs), "CreateVertexShader"); check(ID3D11Device_CreateInputLayout(dev, elems, 1, code, size, &layout), "CreateInputLayout");
  size = make_ps(code, 24); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &heavy), "CreatePixelShader");
  size = make_ps(code, 1); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &small), "CreatePixelShader");
  static const float all[6] = {-1, -1, -1, 3, 3, -1};
  D3D11_BUFFER_DESC bd = {0}; bd.ByteWidth = sizeof all; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; D3D11_SUBRESOURCE_DATA init = {all, 0, 0};
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer");
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");
  D3D11_BLEND_DESC ad = {0}; ad.RenderTarget[0].BlendEnable = TRUE; ad.RenderTarget[0].SrcBlend = ad.RenderTarget[0].DestBlend = ad.RenderTarget[0].SrcBlendAlpha = ad.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
  ad.RenderTarget[0].BlendOp = ad.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; ad.RenderTarget[0].RenderTargetWriteMask = 15; check(ID3D11Device_CreateBlendState(dev, &ad, &add), "CreateBlendState");

  if (argc > 3 && !strcmp(argv[1], "--cost")) {
    int frames = atoi(argv[2]), each = atoi(argv[3]), whole = 0; static ID3D11Query *q[2][64]; LARGE_INTEGER from = {0}, to, hz; UINT64 v[64];
    if (each > 64) each = 64;
    for (int i = 0; i < 2 * each; i++) q[i & 1][i / 2] = make(D3D11_QUERY_TIMESTAMP);
    for (int f = -60; f < frames; f++) {
      if (!f) QueryPerformanceCounter(&from);
      if (f > -59) { for (int i = 0; i < each; i++) v[i] = wait_time(q[f & 1][i], 0); whole += each > 1 && v[each - 1] > v[0]; }
      if (each) end(q[f & 1][0]);
      for (int p = 0; p < 20; p++) { state(view[p & 1], small, 64); draw(50); if (p < each - 2) end(q[f & 1][1 + p]); }
      if (each > 1) end(q[f & 1][each - 1]);
      state(back, small, 64); draw(1); present();
    }
    QueryPerformanceCounter(&to); QueryPerformanceFrequency(&hz);
    printf("times: %d frames of 20 passes, %d timestamps a frame: %.3f ms a frame; %d whose last was after its first\n", frames, each, 1000.0 * (to.QuadPart - from.QuadPart) / hz.QuadPart / frames, whole);
    fflush(stdout); return 0;
  }

  // the frequency, asked for once at the start, as Unreal Engine does
  ID3D11Query *disjoint = make(D3D11_QUERY_TIMESTAMP_DISJOINT), *q[6]; D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; HRESULT hr;
  for (int i = 0; i < 6; i++) q[i] = make(D3D11_QUERY_TIMESTAMP);
  ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)disjoint); end(disjoint);
  while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)disjoint, &dj, sizeof dj, 0)) == S_FALSE) Sleep(0);
  check(hr, "GetData (disjoint)");
  printf("times: a timestamp is %u bytes, %llu a second, disjoint %d\n", (unsigned)ID3D11Query_GetDataSize(q[0]), (unsigned long long)dj.Frequency, dj.Disjoint);
  double ms = 1000.0 / dj.Frequency; UINT64 v[6], last = 0; int behind = 0;

  // with nothing drawn yet, and twice before it is asked for
  end(q[0]); last = wait_time(q[0], 0); end(q[0]); end(q[0]); v[0] = wait_time(q[0], 0); behind += v[0] < last; last = v[0];
  printf("times: with nothing drawn yet: %s; ended twice, then read: %s\n", last ? "a time" : "0", behind ? "before it" : "not before it");

  // one part of the work: as many triangles as take 15 ms, MOST where a timestamp does not measure them
  int n = 1; work(1); end(q[0]); wait_time(q[0], 0);   // (its pipeline is made)
  for (;; n *= 2) { end(q[0]); work(n); end(q[1]); v[0] = wait_time(q[0], 0); v[1] = wait_time(q[1], 0); behind += v[1] < v[0]; if (n >= MOST || (v[1] - v[0]) * ms >= 15) break; }
  double one[ROUNDS], two[ROUNDS], after[ROUNDS], none = 0, idle = 1e9;
  for (int r = 0; r < ROUNDS; r++) {
    end(q[0]); work(n); end(q[1]); work(2 * n); end(q[2]); end(q[3]);
    for (int i = 0; i < 4; i++) { v[i] = wait_time(q[i], 0); if (i) behind += v[i] < v[i - 1]; }
    one[r] = (v[1] - v[0]) * ms; two[r] = (v[2] - v[1]) * ms; if ((v[3] - v[2]) * ms > none) none = (v[3] - v[2]) * ms;
    present(); Sleep(100);
    end(q[4]); work(n); end(q[5]); v[4] = wait_time(q[4], 0); v[5] = wait_time(q[5], 0); behind += v[4] < v[3] || v[5] < v[4];
    if ((v[4] - v[3]) * ms < idle) idle = (v[4] - v[3]) * ms; after[r] = (v[5] - v[4]) * ms;
  }
  last = v[5];
  printf("measured: %d triangles %.2f twice as many %.2f nothing %.2f a wait %.2f the work after it %.2f\n", n, median(one, ROUNDS), median(two, ROUNDS), none, idle, median(after, ROUNDS));

  // several hundred on their way: 40 frames of 20 each, all read after the last, without a flush
  static ID3D11Query *many[800]; int equal = 0; UINT64 t0, first = 0;
  for (int i = 0; i < 800; i++) many[i] = make(D3D11_QUERY_TIMESTAMP);
  for (int i = 0; i < 800; i++) { if (i % 20 == 0) present(); state(view[i & 1], small, 64); draw(1 + i % 3); end(many[i]); if (i % 7 == 3) ID3D11DeviceContext_Flush(ctx); }
  present();
  for (int i = 0; i < 800; i++) { t0 = wait_time(many[i], D3D11_ASYNC_GETDATA_DONOTFLUSH); if (!i) first = t0; behind += t0 < last; equal += t0 == 0; last = t0; }
  printf("times: 800 in 40 frames, read after them: %d of them 0; the last %s the first\n", equal, last > first ? "after" : "not after");

  // let go before the answer, and one whose batch is not sent
  for (int i = 0; i < 800; i++) { if (i < 100) { state(view[0], small, 64); draw(1); end(many[i]); } ID3D11Query_Release(many[i]); }
  for (int i = 0; i < 3; i++) present();
  int answered = 0; state(view[0], small, 64); draw(1); end(q[0]);
  for (int i = 0; i < 1000; i++) answered += ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q[0], &v[0], 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_FALSE;
  v[0] = wait_time(q[0], 0); behind += v[0] < last; last = v[0];
  printf("times: 100 let go before their answers; one not sent, asked 1,000 times with DONOTFLUSH: answered %d times\n", answered);

  // 80 frames without one, then one more
  for (int i = 0; i < 80; i++) { state(back, small, 64); draw(1); present(); }
  end(q[0]); work(1); end(q[1]); v[0] = wait_time(q[0], 0); v[1] = wait_time(q[1], 0); behind += v[0] < last || v[1] < v[0];
  printf("times: %d behind the one before\n", behind);
  printf("times: done\n"); fflush(stdout);
  return 0;
}
