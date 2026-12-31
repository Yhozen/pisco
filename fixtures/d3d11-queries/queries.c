// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-queries/queries.c: a Direct3D 11 program of our own that asks for the answers of queries in the ways a
// game may, for 32-bit and 64-bit Windows: while later work is drawn, across batches, begun again or let go before the
// answer, with and without D3D11_ASYNC_GETDATA_DONOTFLUSH, beside events, timestamps, a read back and a ResizeBuffers.
// Its shaders are written here (../d3d11-many/sm4.h). Each draw covers one pixel, so an occlusion query counts its draws,
// on any GPU; Node's null back end counts them so too (SW_GPU_COUNTS). The line with " gpu " is a pixel read back.
// The line with " order " says what was there before what: it holds when the answers take their time (SW_GPU_COUNTS=40).
// --leave: the program ends with answers still due. --frames: its 60 frames only (a test loses the device meanwhile);
// --frames <n> <draws>: n of them, with that many draws more in each, and how long they took (a measurement).
// --polls: asks as programs do that must not be put to sleep for it (polls(), below).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../d3d11-many/sm4.h"

#define W 64
#define H 64

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("queries: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }

static const Sig vs_in[] = {{"POSITION", 0, 0, 0, 3, 3}};
static const Sig vs_out[] = {{"SV_Position", 0, 1, 0, 15, 15}};
static const Sig ps_in[] = {{"SV_Position", 0, 1, 0, 15, 0}};
static const Sig ps_out[] = {{"SV_Target", 0, 0, 0, 15, 15}};
static unsigned make_vs(unsigned char *out) {
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_position(&s, 0);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_IN, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_imm4(&s, 0, 0, 0.5f, 1);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, vs_in, 1, vs_out, 1, &s);
}
static unsigned make_ps(unsigned char *out) {
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_output(&s, 0, 15);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_imm4(&s, 1, 128 / 255.0f, 64 / 255.0f, 1);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, ps_in, 1, ps_out, 1, &s);
}

static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static IDXGISwapChain *swap; static ID3D11Texture2D *bb; static ID3D11RenderTargetView *back;
static ID3D11VertexShader *vs; static ID3D11PixelShader *ps; static ID3D11InputLayout *layout; static ID3D11Buffer *vb; static ID3D11RasterizerState *rs;
static void targets(void) {
  check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");
}
static void state(void) {
  UINT stride = 8, zero = 0;
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); ID3D11DeviceContext_RSSetState(ctx, rs);
  ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero);
  ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
}
// n draws, each of one pixel (a viewport of 1 x 1)
static void draw(int n) {
  for (int i = 0; i < n; i++) {
    D3D11_VIEWPORT vp = {(float)(i % W), (float)(i / W % H), 1, 1, 0, 1};
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_Draw(ctx, 3, 0);
  }
}
static ID3D11Query *make(D3D11_QUERY type) { D3D11_QUERY_DESC d = {type, 0}; ID3D11Query *q; check(ID3D11Device_CreateQuery(dev, &d, &q), "CreateQuery"); return q; }
static void begin(ID3D11Query *q) { ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)q); }
static void end(ID3D11Query *q) { ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)q); }
static void counted(ID3D11Query *q, int n) { begin(q); draw(n); end(q); }
static HRESULT ask(ID3D11Query *q, void *v, UINT n, UINT flags) { memset(v, 0xEE, n); return ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)q, v, n, flags); }
static unsigned asks;   // (wait_count's)
static UINT64 wait_count(ID3D11Query *q) { UINT64 v; HRESULT hr; while (asks++, (hr = ask(q, &v, 8, 0)) == S_FALSE) Sleep(0); check(hr, "GetData"); return v; }
static void flush(void) { ID3D11DeviceContext_Flush(ctx); }
// buffers of 24 bytes the program reads: copied into, there without waiting (D3D11_MAP_FLAG_DO_NOT_WAIT), their bytes
static void copy_buffer(ID3D11Buffer *to, ID3D11Buffer *from) { ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)to, (ID3D11Resource *)from); }
// (1: there, with the bytes wanted; -1: there, with others; 0: not yet)
static int is_there(ID3D11Buffer *b, const float *want) {
  D3D11_MAPPED_SUBRESOURCE m; HRESULT hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
  if (hr == (HRESULT)0x887A000A) return 0;   // (DXGI_ERROR_WAS_STILL_DRAWING)
  check(hr, "Map (DO_NOT_WAIT)"); int r = memcmp(m.pData, want, 24) ? -1 : 1; ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); return r;
}
// a buffer the program writes: written without waiting, if the GPU is past its last use (0: it is not)
static int write_now(ID3D11Buffer *b, const float *bytes) {
  D3D11_MAPPED_SUBRESOURCE m; HRESULT hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
  if (hr == (HRESULT)0x887A000A) return 0;
  check(hr, "Map (WRITE, DO_NOT_WAIT)"); memcpy(m.pData, bytes, 24); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); return 1;
}
static int holds(ID3D11Buffer *b, const float *want) {
  D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_READ, 0, &m), "Map");
  int r = !memcmp(m.pData, want, 24); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); return r;
}
static void present(void) { check(IDXGISwapChain_Present(swap, 0, 0), "Present"); state(); }

// Asks that are no loop that only asks: the runtime puts none of them to sleep (SW_D3D11_STATS=1 says how often it
// slept). One query used 300 times, asked once before its answer and once after a Map has waited for it; 300 queries of
// one batch, asked once each; one ended 300 times on end, asked once each time; one asked until it is there, with 10 us of work
// between two asks.
static void now_and_then(ID3D11Query *q, LONGLONG gap) {
  UINT64 v; HRESULT hr; LARGE_INTEGER a, b;
  while ((hr = ask(q, &v, 8, 0)) == S_FALSE) { QueryPerformanceCounter(&a); do QueryPerformanceCounter(&b); while (b.QuadPart - a.QuadPart < gap); }
  check(hr, "GetData (now and then)");
}
static void polls(void) {
  static ID3D11Query *each[300]; ID3D11Query *q = make(D3D11_QUERY_OCCLUSION); ID3D11Buffer *copy; D3D11_MAPPED_SUBRESOURCE m; UINT64 v; LARGE_INTEGER hz;
  int once = 0, there = 0, apart = 0, anew = 0; QueryPerformanceFrequency(&hz); LONGLONG gap = hz.QuadPart / 100000;
  D3D11_BUFFER_DESC sb = {0}; sb.ByteWidth = 24; sb.Usage = D3D11_USAGE_STAGING; sb.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateBuffer(dev, &sb, 0, &copy), "CreateBuffer");
  for (int i = 0; i < 300; i++) {
    counted(q, 1); copy_buffer(copy, vb); flush(); once += ask(q, &v, 8, 0) == S_FALSE;
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m), "Map"); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
    there += ask(q, &v, 8, 0) == S_OK && v == 1;
  }
  for (int i = 0; i < 300; i++) { each[i] = make(D3D11_QUERY_OCCLUSION); counted(each[i], 1); }
  flush(); for (int i = 0; i < 300; i++) apart += ask(each[i], &v, 8, 0) == S_FALSE;
  now_and_then(each[299], gap);
  for (int i = 0; i < 300; i++) { counted(q, 1); flush(); anew += ask(q, &v, 8, 0) == S_FALSE; }
  now_and_then(q, gap);
  for (int i = 0; i < 10; i++) { counted(q, 1); flush(); now_and_then(q, gap); }
  printf("queries: polls: 300 answers there after a Map: %d; asked before the answer: %d, %d and %d\n", there, once, apart, anew);
}

#define MANY 40
int main(int argc, char **argv) {
  int leave = argc > 1 && !strcmp(argv[1], "--leave"), frames_only = argc > 1 && !strcmp(argv[1], "--frames");
  int frames = frames_only && argc > 3 ? atoi(argv[2]) : 60, more = frames_only && argc > 3 ? atoi(argv[3]) : 20; LARGE_INTEGER from, to, hz;
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11queries"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "d3d11queries", "queries", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  targets();
  static unsigned char code[4096]; unsigned size = make_vs(code);
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs), "CreateVertexShader"); check(ID3D11Device_CreateInputLayout(dev, elems, 1, code, size, &layout), "CreateInputLayout");
  size = make_ps(code); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps), "CreatePixelShader");
  static const float all[6] = {-1, -1, -1, 3, 3, -1};   // (one triangle over the whole viewport)
  D3D11_BUFFER_DESC bd = {0}; bd.ByteWidth = sizeof all; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; D3D11_SUBRESOURCE_DATA init = {all, 0, 0};
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer");
  D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");
  state();

  ID3D11Query *q = make(D3D11_QUERY_OCCLUSION), *other = make(D3D11_QUERY_OCCLUSION), *event = make(D3D11_QUERY_EVENT), *time = make(D3D11_QUERY_TIMESTAMP), *disjoint = make(D3D11_QUERY_TIMESTAMP_DISJOINT);
  UINT64 v, t[2]; HRESULT hr; int right = 0, late = 0; static ID3D11Query *over[8];
  if (argc > 1 && !strcmp(argv[1], "--polls")) { polls(); printf("queries: done\n"); fflush(stdout); return 0; }
  if (frames_only) { for (int i = 0; i < 2; i++) over[i] = make(D3D11_QUERY_OCCLUSION); goto frames; }

  begin(q); draw(2); flush(); draw(3); flush(); flush(); draw(1); end(q);
  printf("queries: over three batches, 2, 3 and 1 draws: %llu\n", wait_count(q));
  counted(q, 1); flush(); counted(q, 4);
  printf("queries: 1 draw, sent, then begun again before its answer with 4: %llu\n", wait_count(q));
  counted(q, 1); counted(other, 2); counted(q, 5);
  v = wait_count(q); printf("queries: 1 draw, then begun again in the same batch with 5: %llu; another between them: %llu\n", v, wait_count(other));

  // a batch long enough for the page to send it to the GPU in parts, as it does where the targets change
  ID3D11Texture2D *tex2; ID3D11RenderTargetView *rt2; D3D11_TEXTURE2D_DESC desc2 = {0}; desc2.Width = W; desc2.Height = H; desc2.MipLevels = desc2.ArraySize = 1; desc2.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc2.SampleDesc.Count = 1; desc2.BindFlags = D3D11_BIND_RENDER_TARGET;
  check(ID3D11Device_CreateTexture2D(dev, &desc2, 0, &tex2), "CreateTexture2D"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)tex2, 0, &rt2), "CreateRenderTargetView");
  begin(q); draw(350); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt2, 0); counted(other, 400); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); draw(320); end(q);
  v = wait_count(q); printf("queries: 350, 400 and 320 draws in one batch, the target changed between: %llu; the second ones: %llu\n", v, wait_count(other));

  // more answers due at once than the back end lets wait, the newest asked for first: the older ones are there then
  static ID3D11Query *many[MANY];
  for (int i = 0; i < MANY; i++) many[i] = make(D3D11_QUERY_OCCLUSION);
  for (int round = 0; round < 3; round++) {
    for (int i = 0; i < MANY; i++) { counted(many[i], 1 + (i * 7 + round) % 11); flush(); }
    for (int i = MANY - 1; i >= 0; i--) {
      if (i == MANY - 1) v = wait_count(many[i]); else if ((hr = ask(many[i], &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH)) != S_OK) { late++; v = wait_count(many[i]); }
      right += v == (UINT64)(1 + (i * 7 + round) % 11);
    }
  }
  printf("queries: %d in batches of their own, 3 times: %d of %d right; %d not answered when a later one was\n", MANY, right, 3 * MANY, late);

  // an event, a timestamp and a disjoint one that ended after an occlusion query are not answered before it
  int early = 0, wrong = 0, back_in_time = 0; t[0] = 0;
  for (int i = 0; i < 30; i++) {
    ID3D11Query *after = i % 3 == 0 ? event : i % 3 == 1 ? time : disjoint; D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; UINT n = i % 3 == 0 ? sizeof(BOOL) : i % 3 == 1 ? 8 : sizeof dj;
    if (after == disjoint) begin(disjoint);
    counted(q, 3 + i); end(after); flush();
    if (i % 2) draw(5);
    while ((hr = ask(after, &dj, n, D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE) Sleep(0);
    check(hr, "GetData (event, timestamp, disjoint)");
    if (after == event) wrong += *(BOOL *)&dj != TRUE; else if (after == disjoint) wrong += !dj.Frequency || dj.Disjoint; else { memcpy(&t[1], &dj, 8); back_in_time += t[1] < t[0]; t[0] = t[1]; }
    early += ask(q, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK; wrong += wait_count(q) != (UINT64)(3 + i);
  }
  printf("queries: 30 events, timestamps and disjoint ones ended after an occlusion query: %d answered before it, %d wrong, %d timestamps behind the one before\n", early, wrong, back_in_time);

  // D3D11_ASYNC_GETDATA_DONOTFLUSH: never answered while its batch is not sent; without it asking sends the batch
  int answered = 0; counted(q, 6); for (int i = 0; i < 1000000; i++) answered += ask(q, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_FALSE;
  flush(); while (ask(q, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE) Sleep(0);
  printf("queries: not sent, asked a million times with DONOTFLUSH: answered %d times; once sent: %llu", answered, v);
  counted(q, 7); printf("; asked without it: %llu\n", wait_count(q));

  // a loop that asks for an answer until it is there, and one that asks for two in turn: the runtime puts the thread to
  // sleep between the asks, else there are over a million of them in the 40 ms and more an answer takes in Node (some 2,600 with the sleep)
  unsigned most = 0, turns = 0; int a = 0, b2 = 0;
  for (int i = 0; i < 6; i++) { counted(q, 1); flush(); asks = 0; wait_count(q); if (asks > most) most = asks; }
  printf("queries: 6 waits for one answer: %s\n", most <= 20000 ? "20000 asks each at most" : "more than 20000 asks");
  counted(q, 1); counted(other, 2); flush();
  while (!a || !b2) { if (!a) a = ask(q, &v, 8, 0) == S_OK; if (!b2) b2 = ask(other, &v, 8, 0) == S_OK; turns++; Sleep(0); }
  printf("queries: two answers asked for in turn: %s\n", turns <= 20000 ? "20000 turns at most" : "more than 20000 turns");

  D3D11_QUERY_DESC pd = {D3D11_QUERY_OCCLUSION_PREDICATE, 0}; ID3D11Predicate *seen, *unseen; BOOL b[2];
  check(ID3D11Device_CreatePredicate(dev, &pd, &seen), "CreatePredicate"); check(ID3D11Device_CreatePredicate(dev, &pd, &unseen), "CreatePredicate");
  counted((ID3D11Query *)seen, 3); counted((ID3D11Query *)unseen, 0); flush(); draw(4); flush();
  while (ask((ID3D11Query *)seen, &b[0], 4, 0) == S_FALSE) Sleep(0);
  while (ask((ID3D11Query *)unseen, &b[1], 4, 0) == S_FALSE) Sleep(0);
  printf("queries: a predicate around 3 draws: %d, around none: %d\n", b[0], b[1]);

  // a read back in the batch of a query, with the answer of a batch before it still due
  ID3D11Texture2D *staging; D3D11_TEXTURE2D_DESC td; D3D11_MAPPED_SUBRESOURCE m; UINT64 before;
  ID3D11Texture2D_GetDesc(bb, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &staging), "CreateTexture2D");
  counted(other, 9); flush(); counted(q, 8); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)bb);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map");
  unsigned char px[4]; memcpy(px, m.pData, 4); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
  int there = (ask(q, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) + (ask(other, &before, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK);
  printf("queries: a texture mapped to be read in the batch of a query: %d of 2 answers there after it, %llu and %llu\n", there, before, v);
  printf("queries: gpu the pixel read back: %u,%u,%u,%u\n", px[0], px[1], px[2], px[3]);
  // a buffer copied to one the program reads, before a batch as long as one the page sends in parts: the page
  // sends the copy on its own first, waits for nothing, and sends the rest in parts
  ID3D11Buffer *copy; D3D11_BUFFER_DESC sb = {0}; sb.ByteWidth = sizeof all; sb.Usage = D3D11_USAGE_STAGING; sb.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateBuffer(dev, &sb, 0, &copy), "CreateBuffer"); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)vb);
  begin(q); draw(250); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt2, 0); draw(260); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); draw(20); end(q);
  v = wait_count(q); check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &m), "Map");
  printf("queries: a buffer copied to be read, then 250, 260 and 20 draws in its batch: %llu; the copy %s\n", v, memcmp(m.pData, all, sizeof all) ? "differs" : "is the same");
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);

  // A batch sent in parts: what its first part asks, a count and a copy, is there with that part's answers, while the
  // last part's are still due (a game asks for the counts of a frame's start at the start of its next frame). A Map
  // that waits for the first part's copy returns with that part. A buffer copied into in the first part and again in
  // the last has the last copy's bytes, and not before they are there. An event ended in the first part is done with
  // the whole batch, not with its part: a buffer used before it is then written without waiting.
  // (The draw between the first two copies: the page sends the work up to a copy on its own, and the second copy,
  // too close to the first for that, is then in a part of 351 draws.)
  static const float others[6] = {9, 8, 7, 6, 5, 4}; D3D11_SUBRESOURCE_DATA init2 = {others, 0, 0}; ID3D11Buffer *vb2, *vb3, *copy2, *twice, *up;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init2, &vb2), "CreateBuffer"); check(ID3D11Device_CreateBuffer(dev, &bd, 0, &vb3), "CreateBuffer");
  check(ID3D11Device_CreateBuffer(dev, &sb, 0, &copy2), "CreateBuffer"); check(ID3D11Device_CreateBuffer(dev, &sb, 0, &twice), "CreateBuffer");
  D3D11_BUFFER_DESC ub = sb; ub.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; check(ID3D11Device_CreateBuffer(dev, &ub, &init, &up), "CreateBuffer");
  ID3D11Query *first = make(D3D11_QUERY_OCCLUSION), *last = make(D3D11_QUERY_OCCLUSION), *fence = make(D3D11_QUERY_EVENT); int ahead = 0; right = 0;
  for (int i = 0; i < 3; i++) {
    const float *at_first = i % 2 ? all : others, *at_last = i % 2 ? all : others; BOOL done = 0;
    counted(first, 2 + i); copy_buffer(vb3, up); end(fence); copy_buffer(copy, i % 2 ? vb : vb2); draw(1); copy_buffer(twice, vb);
    draw(350); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt2, 0); draw(400); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); draw(320);
    counted(last, 5 + i); copy_buffer(copy2, i % 2 ? vb : vb2); copy_buffer(twice, vb2); flush();
    right += holds(copy, at_first); ahead += ask(last, &t[0], 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE;   // (the Map waited for its part only)
    while ((hr = ask(first, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE) Sleep(0);
    check(hr, "GetData (the first part's)");
    ahead += ask(fence, &done, sizeof done, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE; ahead += ask(last, &t[0], 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_FALSE;
    int c = is_there(copy, at_first), c2 = is_there(copy2, at_last), tw = is_there(twice, others);
    ahead += c > 0; ahead += !c2; ahead += !tw; right += c >= 0 && c2 >= 0 && tw >= 0;   // (what is there has the bytes it should)
    while ((hr = ask(fence, &done, sizeof done, 0)) == S_FALSE) Sleep(0);
    check(hr, "GetData (the event's)"); right += done == 1 && write_now(up, at_first);
    right += v == (UINT64)(2 + i); right += wait_count(last) == (UINT64)(5 + i); right += holds(copy, at_first); right += holds(copy2, at_last); right += holds(twice, others);
  }
  // (an event in a first part that asks for nothing back: that part's answers are there at once, the event is not
  // done while the back end still reads the batch, and the buffer used before it is written without waiting after it)
  { BOOL done = 0; copy_buffer(vb3, up); end(fence);
    draw(350); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rt2, 0); draw(400); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back, 0); draw(320); flush();
    while ((hr = ask(fence, &done, sizeof done, D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE) Sleep(0);
    check(hr, "GetData (the event's)"); right += done == 1 && write_now(up, all); }
  printf("queries: a count, a copy and an event in the first part of a batch sent in parts, a count and copies in its last, 3 times, and an event alone: %d of 25 right\n", right);
  printf("queries: order: the first part's were there before the last part's, the event not before them: %d of 18\n", ahead);

  // A texture mapped to be read when the back end is past its copy, with the answers of a query in its batch and of one
  // in the batch before still due: they are there after the Map, one that asks without waiting until it is given the
  // texture and one that waits. (A buffer the program writes, used in a batch after the copy, can be written once the
  // back end has read that batch: the Map that waits comes after that, on any machine. The first Map without waiting
  // has the texture's copies read back as they are made.)
  right = 0;
  for (int i = 0; i < 4; i++) {
    UINT flags = i % 2 ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT;
    counted(other, 9 + i); flush(); counted(q, 4 + i); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)bb);
    if (i % 2) { copy_buffer(vb3, up); flush(); while (!write_now(up, all)) Sleep(0); }
    while ((hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, flags, &m)) == (HRESULT)0x887A000A) Sleep(0);
    check(hr, "Map (a texture)"); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
    right += ask(q, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && v == (UINT64)(4 + i); right += ask(other, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && v == (UINT64)(9 + i);
  }
  printf("queries: a texture mapped when the back end is past its copy, twice without waiting and twice waiting: %d of 8 answers there after it\n", right);
  // A layer of a texture mapped to be written, with the read back of a copy into it still due: the read back is done
  // first (a query before the copy is answered), and does not land on what the program writes.
  ID3D11Texture2D *layers, *mapped; D3D11_TEXTURE2D_DESC ld = desc2; static unsigned char texels[4 * W * H]; memset(texels, 0x11, sizeof texels);
  D3D11_SUBRESOURCE_DATA li[2] = {{texels, 4 * W, 0}, {texels, 4 * W, 0}}; ld.ArraySize = 2; check(ID3D11Device_CreateTexture2D(dev, &ld, li, &layers), "CreateTexture2D");
  ld.Usage = D3D11_USAGE_STAGING; ld.BindFlags = 0; ld.CPUAccessFlags = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE; check(ID3D11Device_CreateTexture2D(dev, &ld, 0, &mapped), "CreateTexture2D");
  while ((hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)mapped, 1, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m)) == (HRESULT)0x887A000A) Sleep(0);
  check(hr, "Map (two layers)"); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)mapped, 1);
  int kept = 0; right = 0;
  for (int i = 0; i < 4; i++) {
    counted(other, 3 + i); flush(); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)mapped, (ID3D11Resource *)layers);
    while ((hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)mapped, 1, D3D11_MAP_WRITE, i % 2 ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &m)) == (HRESULT)0x887A000A) Sleep(0);
    check(hr, "Map (WRITE, a layer)"); right += ask(other, &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && v == (UINT64)(3 + i);
    for (int y = 0; y < H; y++) memset((char *)m.pData + y * m.RowPitch, 0x70 + i, 4 * W);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)mapped, 1);
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)mapped, 1, D3D11_MAP_READ, 0, &m), "Map (a layer)");
    int same = 1; for (int y = 0; y < H; y++) for (int k = 0; k < 4 * W; k++) same &= ((unsigned char *)m.pData)[y * m.RowPitch + k] == 0x70 + i;
    kept += same; ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)mapped, 1);
  }
  printf("queries: a layer of a texture mapped to be written after a copy into it, twice without waiting and twice waiting: %d of 4 answers there after it\n", right);
  printf("queries: gpu the layer has the bytes written: %d of 4\n", kept);
  // UpdateSubresource writes nothing to a staging texture, whole or in part, read before and after it, waiting or not (Windows does so)
  kept = right = 0;
  for (int i = 0; i < 4; i++) {
    D3D11_BOX part = {8, 8, 0, 16, 16, 1}; memset(texels, 0x60 + i, sizeof texels); unsigned char was, is;
    check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)mapped, 0, D3D11_MAP_READ, 0, &m), "Map (before)"); was = ((unsigned char *)m.pData)[8 * m.RowPitch + 4 * 8]; ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)mapped, 0);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)mapped, 0, i % 2 ? &part : 0, texels, 4 * W, 0);
    while ((hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)mapped, 0, D3D11_MAP_READ, i < 2 ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &m)) == (HRESULT)0x887A000A) Sleep(0);
    check(hr, "Map (updated)"); is = ((unsigned char *)m.pData)[8 * m.RowPitch + 4 * 8]; ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)mapped, 0);
    right += is == 0x60 + i; kept += is == was;
  }
  printf("queries: gpu a staging texture given bytes with UpdateSubresource has them: %d of 4, and its own still: %d of 4\n", right, kept);

  // let go before the answer: their memory is the program's again two presents later, and no count is written there then
  for (int i = 0; i < MANY; i++) ID3D11Query_Release(many[i]);
  static ID3D11Query *gone[200]; static unsigned char *block[4000]; int changed = 0;
  for (int i = 0; i < 200; i++) gone[i] = make(D3D11_QUERY_OCCLUSION);
  for (int round = 0; round < 10; round++) {
    for (int i = 20 * round; i < 20 * round + 20; i++) { counted(gone[i], 1 + i % 5); if (i % 4 == 3) flush(); ID3D11Query_Release(gone[i]); }
    for (int i = 0; i < 3; i++) present();
    for (int i = 400 * round; i < 400 * round + 400; i++) { block[i] = malloc(256); memset(block[i], 0xA5, 256); }
  }
  Sleep(60); counted(q, 2); v = wait_count(q);
  for (int i = 0; i < 4000; i++) for (int k = 0; k < 256; k++) if (block[i][k] != 0xA5) { changed++; break; }
  printf("queries: 200 let go before their answers: %d of 4000 blocks of memory taken since changed; the next query: %llu\n", changed, v);

  // queries made anew each frame, as Unreal Engine makes its own, beside ones let go in the same batch with their
  // answers due: an answer asked for again and again is not there yet, or is the query's own, never the other's
  right = 0; int strays = 0;
  for (int f = 0; f < 40; f++) {
    ID3D11Query *fresh[6];
    for (int i = 0; i < 6; i++) {
      ID3D11Query *old = make(D3D11_QUERY_OCCLUSION); counted(old, 20 + i); if (i % 3 == 2) flush(); ID3D11Query_Release(old);
      fresh[i] = make(D3D11_QUERY_OCCLUSION); counted(fresh[i], 1 + (f + i) % 7);
    }
    flush();
    for (int i = 5; i >= 0; i--) { while ((hr = ask(fresh[i], &v, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE) Sleep(0); check(hr, "GetData (a new query)"); if (v == (UINT64)(1 + (f + i) % 7)) right++; else strays++; }
    for (int i = 0; i < 6; i++) ID3D11Query_Release(fresh[i]);
    present();
  }
  printf("queries: 6 made anew in each of 40 frames, each after one let go in its batch: %d of 240 right, %d with another's answer\n", right, strays);

  // the swap chain's buffers made anew while answers are due
  right = 0;
  for (int i = 0; i < 8; i++) { over[i] = make(D3D11_QUERY_OCCLUSION); counted(over[i], i + 1); flush(); }
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); ID3D11RenderTargetView_Release(back); ID3D11Texture2D_Release(bb);
  check(IDXGISwapChain_ResizeBuffers(swap, 1, 2 * W, H, DXGI_FORMAT_R8G8B8A8_UNORM, 0), "ResizeBuffers"); targets(); state();
  counted(q, 3); for (int i = 0; i < 8; i++) right += wait_count(over[i]) == (UINT64)(i + 1);
  printf("queries: ResizeBuffers with 8 answers due: %d of 8 right; the next query: %llu\n", right, wait_count(q));

  // frames as a game draws them: a frame's answer asked for two frames later
frames:
  QueryPerformanceFrequency(&hz); QueryPerformanceCounter(&from);
  right = 0; for (int f = 0; f < frames; f++) { if (f > 1) right += wait_count(over[f % 2]) == (UINT64)(1 + (f - 2) % 9); counted(over[f % 2], 1 + f % 9); draw(more); present(); }
  QueryPerformanceCounter(&to);
  printf("queries: %d frames, each answer asked for two frames later: %d of %d right\n", frames, right, frames - 2);
  if (frames != 60) printf("queries: time %.0f ms, %.1f frames a second\n", 1000.0 * (to.QuadPart - from.QuadPart) / hz.QuadPart, (double)frames * hz.QuadPart / (to.QuadPart - from.QuadPart));
  if (leave) for (int i = 0; i < 6; i++) { counted(over[i], 2); flush(); }
  printf("queries: done%s\n", leave ? ", 6 answers due" : "");
  fflush(stdout);
  return 0;
}
