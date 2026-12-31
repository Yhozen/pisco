// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-queries/reads.c: a Direct3D 11 program of our own that reads buffers back in the ways a game may, for
// 32-bit and 64-bit Windows: the copy into a staging buffer mapped at once, frames later, copied into twice, written by
// the CPU or let go before its bytes are there, with and without D3D11_MAP_FLAG_DO_NOT_WAIT. Map must give the bytes of
// the last copy or write before it, each time. Lines with " gpu " need a GPU (a compute shader writes the bytes);
// lines with " order " say what was not waited for: they hold when the answers take their time (SW_GPU_COUNTS=40).
// --leave: the program ends with bytes still due. --frames: its 60 frames only (a test loses the device meanwhile).
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../d3d11-many/sm4.h"

#define N 64                  // words of a buffer
#define BYTES (4 * N)
#define STILL ((HRESULT)0x887A000A)   // DXGI_ERROR_WAS_STILL_DRAWING

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("reads: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static IDXGISwapChain *swap;

static ID3D11Buffer *buffer(D3D11_USAGE usage, UINT bind, UINT cpu, UINT misc, const void *init) {
  D3D11_BUFFER_DESC d = {BYTES, usage, bind, cpu, misc, 0}; D3D11_SUBRESOURCE_DATA i = {init, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, init ? &i : 0, &b), "CreateBuffer"); return b;
}
static ID3D11Buffer *staging(const void *init) { return buffer(D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE, 0, init); }
static ID3D11Buffer *plain(const void *init) { return buffer(D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, init); }
static const unsigned *words(unsigned v) { static unsigned w[N]; for (unsigned i = 0; i < N; i++) w[i] = v * 1000 + i; return w; }
static void set(ID3D11Buffer *b, unsigned v) { ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)b, 0, 0, words(v), 0, 0); }
static void copy(ID3D11Buffer *to, ID3D11Buffer *from) { ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)to, (ID3D11Resource *)from); }
static void copy_part(ID3D11Buffer *to, ID3D11Buffer *from, UINT first, UINT end) {   // (words)
  D3D11_BOX box = {4 * first, 0, 0, 4 * end, 1, 1}; ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)to, 0, 4 * first, 0, 0, (ID3D11Resource *)from, 0, &box);
}
static void flush(void) { ID3D11DeviceContext_Flush(ctx); }
static void present(void) { check(IDXGISwapChain_Present(swap, 0, 0), "Present"); }
static HRESULT map(ID3D11Buffer *b, D3D11_MAP type, UINT flags, unsigned **p) {
  D3D11_MAPPED_SUBRESOURCE m = {0}; HRESULT hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, type, flags, &m); *p = m.pData; return hr;
}
static void unmap(ID3D11Buffer *b) { ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
static int is(const unsigned *p, unsigned v, unsigned first, unsigned end) { int r = 1; for (unsigned i = first; i < end; i++) r &= p[i] == v * 1000 + i; return r; }
static int gone;   // (Maps that said the device is lost: --frames in tests/gfx/d3d11-queries.sh)
static int holds(ID3D11Buffer *b, unsigned v) {
  unsigned *p; HRESULT hr = map(b, D3D11_MAP_READ, 0, &p); if (hr == (HRESULT)0x887A0005) { gone++; return 0; }
  check(hr, "Map"); int r = is(p, v, 0, N); unmap(b); return r;
}
// asked without waiting until it is there: its bytes are right then
static int polled(ID3D11Buffer *b, unsigned v) {
  unsigned *p; HRESULT hr; while ((hr = map(b, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &p)) == STILL) Sleep(0);
  if (hr == (HRESULT)0x887A0005) { gone++; return 0; }
  check(hr, "Map (DO_NOT_WAIT)"); int r = is(p, v, 0, N); unmap(b); return r;
}
static int there(ID3D11Buffer *b) { unsigned *p; HRESULT hr = map(b, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &p); if (hr == STILL) return 0; check(hr, "Map (DO_NOT_WAIT)"); unmap(b); return 1; }

// a compute shader: word i of the raw buffer u0 is i * 3 + 7
enum { T_UAV = 30, OP_IMAD = 35, OP_ISHL = 41, DCL_GLOBAL = 106, DCL_GROUP = 155, DCL_UAV_RAW = 157, OP_STORE_RAW = 166 };
static ID3D11ComputeShader *thirds(void) {
  static unsigned char code[2048]; Sm4 s; ID3D11ComputeShader *cs; memset(&s, 0, sizeof s);
  sm4_begin(&s, 0); s.w[0] = 0x00050050; sm4_op(&s, DCL_GLOBAL | 1 << 11);
  sm4_op(&s, DCL_UAV_RAW); sm4_reg(&s, T_UAV, 0);
  sm4_op(&s, DCL_INPUT); sm4_word(&s, 0x00020012); sm4_dcl_temps(&s, 1);
  sm4_op(&s, DCL_GROUP); sm4_word(&s, N); sm4_word(&s, 1); sm4_word(&s, 1);
  sm4_op(&s, OP_IMAD); sm4_dst(&s, T_TEMP, 0, 1); sm4_word(&s, 0x00020006); sm4_word(&s, 0x4001); sm4_word(&s, 3); sm4_word(&s, 0x4001); sm4_word(&s, 7);
  sm4_op(&s, OP_ISHL); sm4_dst(&s, T_TEMP, 0, 2); sm4_word(&s, 0x00020006); sm4_word(&s, 0x4001); sm4_word(&s, 2);
  sm4_op(&s, OP_STORE_RAW); sm4_dst(&s, T_UAV, 0, 1); sm4_one(&s, T_TEMP, 0, 1); sm4_one(&s, T_TEMP, 0, 0);
  sm4_op(&s, OP_RET); sm4_end(&s);
  unsigned n = dxbc_build(code, 0, 0, 0, 0, &s);
  check(ID3D11Device_CreateComputeShader(dev, code, n, 0, &cs), "CreateComputeShader"); return cs;
}

#define MANY 40
int main(int argc, char **argv) {
  int leave = argc > 1 && !strcmp(argv[1], "--leave"), frames_only = argc > 1 && !strcmp(argv[1], "--frames"), right = 0, a, b, c;
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11reads"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "d3d11reads", "reads", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; sd.BufferDesc.Width = sd.BufferDesc.Height = 64; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  ID3D11Buffer *src = plain(words(1)), *other = plain(words(2)), *to = staging(0), *to2 = staging(0), *ring[3]; unsigned *p;
  for (int i = 0; i < 3; i++) ring[i] = staging(0);
  if (frames_only) goto frames;

  ID3D11Buffer *given = staging(words(5)); a = holds(given, 5);
  check(map(to2, D3D11_MAP_READ, 0, &p), "Map"); b = 1; for (int i = 0; i < N; i++) b &= !p[i]; unmap(to2);
  printf("reads: never copied into, mapped with its initial data: %d, without: zeros %d, without waiting: %d\n", a, b, there(given));

  copy(to, src); printf("reads: copied and mapped at once: %d\n", holds(to, 1));

  copy(to, other); copy(to, src); a = holds(to, 1);
  copy(to, src); flush(); copy(to, other); b = holds(to, 2);
  copy_part(to, src, 0, N / 2); flush(); copy_part(to, src, N / 2, N); flush(); copy_part(to, other, N / 4, N / 2);
  check(map(to, D3D11_MAP_READ, 0, &p), "Map"); c = is(p, 1, 0, N / 4) && is(p, 2, N / 4, N / 2) && is(p, 1, N / 2, N); unmap(to);
  printf("reads: copied into twice in a batch, then mapped: %d; in two batches: %d; three parts in three batches: %d\n", a, b, c);

  // without waiting: never there while its batch is not sent; its bytes are right when it is; asked again it is there
  for (int i = 0; i < 20; i++) { set(src, 10 + i); copy(to, src); right += !there(to) && polled(to, 10 + i) && there(to); }
  printf("reads: 20 times without waiting: not there before it is sent, right when it is there, there from then on: %d\n", right);

  // the CPU's writes after a copy, before the copy's bytes are there: they are newer
  set(src, 1); copy(to, src); flush(); check(map(to, D3D11_MAP_WRITE, 0, &p), "Map (write)"); for (int i = 0; i < N / 2; i++) p[i] = 3000 + i; unmap(to);
  check(map(to, D3D11_MAP_READ, 0, &p), "Map"); a = is(p, 3, 0, N / 2) && is(p, 1, N / 2, N); unmap(to);
  copy(to, src); flush(); set(to, 4); b = holds(to, 4); int own = holds(to, 1); Sleep(60); b |= holds(to, 4); own &= holds(to, 1);   // (which writes nothing to a staging buffer: Windows does so)
  copy(to, src); flush(); check(map(to, D3D11_MAP_READ_WRITE, 0, &p), "Map (read and write)"); c = is(p, 1, 0, N); p[0] = 3000; unmap(to); copy_part(to, other, N / 2, N);
  check(map(to, D3D11_MAP_READ, 0, &p), "Map"); c = c && is(p, 3, 0, 1) && is(p, 1, 1, N / 2) && is(p, 2, N / 2, N); unmap(to);
  printf("reads: written by the CPU after a copy: by Map: %d, by UpdateSubresource: %d (the copy's bytes stay: %d), by Map and then another copy: %d\n", a, b, own, c);

  // a buffer whose bytes are still due is what the next copy reads
  copy(to, src); flush(); copy(to2, to); a = holds(to2, 1);
  ID3D11Buffer *between = plain(0); copy(to, other); flush(); copy(between, to); flush(); copy(to2, between); b = holds(to2, 2);
  printf("reads: copied on while its bytes are due: %d, through a buffer of the GPU's: %d\n", a, b);

  // more due at once than the back end lets wait, the newest mapped first: the older ones are there then
  static ID3D11Buffer *many[MANY]; int late = 0; right = 0;
  for (int i = 0; i < MANY; i++) many[i] = staging(0);
  for (int round = 0; round < 3; round++) {
    for (int i = 0; i < MANY; i++) { set(src, 100 + i + round); copy(many[i], src); flush(); }
    for (int i = MANY - 1; i >= 0; i--) { if (i < MANY - 1) late += !there(many[i]); right += holds(many[i], 100 + i + round); }
  }
  printf("reads: %d in batches of their own, 3 times: %d of %d right; %d not there when a later one was\n", MANY, right, 3 * MANY, late);

  // what a Map does not wait for: work sent after the copy it asks for
  a = b = 0;
  for (int i = 0; i < 6; i++) {
    set(src, 7); copy(to, src); flush(); a += holds(to, 7); copy(to2, other); flush(); a += there(to); b += !there(to2); a += holds(to, 7); b += !there(to2); a += holds(to2, 2);
  }
  printf("reads: a buffer whose bytes are there, mapped with a later copy due: %d of 24 right\n", a);
  printf("reads: order: that later copy was not waited for: %d of 12\n", b);

  // let go before the bytes are there: the memory is the program's again two presents later, and nothing is written there then
  static unsigned char *block[4000]; int changed = 0;
  for (int round = 0; round < 10; round++) {
    for (int i = 0; i < 20; i++) { ID3D11Buffer *gone = staging(0); copy(gone, src); if (i % 4 == 3) flush(); ID3D11Buffer_Release(gone); }
    for (int i = 0; i < 3; i++) present();
    for (int i = 400 * round; i < 400 * round + 400; i++) { block[i] = malloc(256); memset(block[i], 0xA5, 256); }
  }
  Sleep(60); copy(to, src); a = holds(to, 7);
  for (int i = 0; i < 4000; i++) for (int k = 0; k < 256; k++) if (block[i][k] != 0xA5) { changed++; break; }
  printf("reads: 200 let go before their bytes were there: %d of 4000 blocks of memory taken since changed; the next one: %d\n", changed, a);

  ID3D11Buffer *raw = buffer(D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0);
  D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {0}; ID3D11UnorderedAccessView *u, *none = 0; ud.Format = DXGI_FORMAT_R32_TYPELESS; ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = N; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)raw, &ud, &u), "CreateUnorderedAccessView");
  ID3D11DeviceContext_CSSetShader(ctx, thirds(), 0, 0); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &u, 0); ID3D11DeviceContext_Dispatch(ctx, 1, 1, 1); ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &none, 0);
  copy(to, raw); check(map(to, D3D11_MAP_READ, 0, &p), "Map"); a = 0; for (unsigned i = 0; i < N; i++) a += p[i] == i * 3 + 7; unmap(to);
  printf("reads: gpu written by a compute shader, then copied: %d of %d words right\n", a, N);

  // frames as a game draws them: a frame's copy mapped two frames later
frames:
  right = 0; for (unsigned f = 0; f < 60; f++) { if (f > 1) right += holds(ring[f % 3], 500 + f - 2); set(src, 500 + f); copy(ring[(f + 2) % 3], src); present(); }
  printf("reads: 60 frames, each copy mapped two frames later: %d of 58 right\n", right);
  right = 0; for (unsigned f = 0; f < 60; f++) { if (f > 1) right += polled(ring[f % 3], 700 + f - 2); set(src, 700 + f); copy(ring[(f + 2) % 3], src); present(); }
  printf("reads: 60 frames, without waiting: %d of 58 right\n", right);
  if (gone) printf("reads: the device is lost, said %d Maps\n", gone);
  if (leave) for (int i = 0; i < 6; i++) { copy(i & 1 ? to : to2, src); flush(); }
  printf("reads: done%s\n", leave ? ", 6 copies due" : "");
  fflush(stdout);
  return 0;
}
