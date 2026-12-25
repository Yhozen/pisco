// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/record.c: a frame with the counts of a game's, for what recording it costs the page (web/gpu/backend.js):
// 2,353 indexed draws in 830 passes and 12 flushes, into 24 targets of three formats with 4 depth buffers; each draw with two
// constant buffers written before it (Map with DISCARD), two that stay, 2 to 6 textures and two vertex buffers. No test runs it.
//   --frames N   (default 60)
//   --still N    so many more vertex buffers made at the start, as a level has them
//   --churn N    so many vertex buffers of 16 KiB made and released in each frame, between its draws
// At the end a sum of each target's bytes is printed: the same for the same frame on the same GPU.
// Measured in headless Chrome with TRACE (tools/run-chrome.mjs): the page thread's samples that are not idle, a frame.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "sm4.h"
#define W 640
#define H 360
#define N_VS 8
#define N_PS 48
#define N_TEX 64
#define N_RT 24
#define N_CB 1200
#define DRAWS 2304
#define PASSES 830
static void check(HRESULT hr, const char *what) { if (FAILED(hr)) { printf("record: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); } }
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { if (m == WM_DESTROY) { PostQuitMessage(0); return 0; } return DefWindowProcA(w, m, wp, lp); }
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static unsigned make_vs(unsigned char *out, int k) {
  static const Sig in[] = {{"POSITION", 0, 0, 0, 3, 3}, {"TEXCOORD", 0, 0, 1, 3, 3}}, o[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"TEXCOORD", 0, 0, 1, 3, 3}};
  Sm4 s; sm4_begin(&s, 1); sm4_dcl_cb(&s, 0, 8); sm4_dcl_cb(&s, 1, 4); sm4_dcl_input(&s, 0, 3); sm4_dcl_input(&s, 1, 3); sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 3); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 3); sm4_src(&s, T_IN, 0, XYXX); sm4_cb(&s, 0, 0, XYXX); sm4_cb(&s, 0, 0, SWZ(2, 3, 2, 2));
  sm4_op(&s, OP_ADD); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_TEMP, 0, XYXX); sm4_cb(&s, 1, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_cb(&s, 0, 1, SWZ(0, 0, 0, 1));
  sm4_op(&s, OP_MUL); sm4_dst(&s, T_OUT, 1, 3); sm4_src(&s, T_IN, 1, XYXX); sm4_imm4(&s, 1 + k * 0.125f, 1, 0, 0);
  sm4_op(&s, OP_RET); sm4_end(&s); return dxbc_build(out, in, 2, o, 2, &s);
}
static unsigned make_ps(unsigned char *out, int k) {
  static const Sig in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"TEXCOORD", 0, 0, 1, 3, 3}}, o[] = {{"SV_Target", 0, 0, 0, 15, 15}};
  int n = 2 + k % 5; Sm4 s; sm4_begin(&s, 0); sm4_dcl_cb(&s, 0, 4); sm4_dcl_cb(&s, 1, 4);
  for (int i = 0; i < 2; i++) sm4_dcl_sampler(&s, i); for (int i = 0; i < n; i++) sm4_dcl_texture2d(&s, i);
  sm4_dcl_input_ps(&s, 1, 3); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 2);
  sm4_op(&s, OP_ADD); sm4_dst(&s, T_TEMP, 0, 15); sm4_cb(&s, 0, 0, XYZW); sm4_cb(&s, 1, 0, XYZW);
  for (int i = 0; i < n; i++) { sm4_op(&s, OP_SAMPLE); sm4_dst(&s, T_TEMP, 1, 15); sm4_src(&s, T_IN, 1, XYXX); sm4_src(&s, T_TEXTURE, i, XYZW); sm4_reg(&s, T_SAMPLER, i & 1);
    sm4_op(&s, OP_MAD); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_TEMP, 1, XYZW); sm4_imm4(&s, 0.1f + k * 0.001f, 0.1f, 0.1f, 0); sm4_src(&s, T_TEMP, 0, XYZW); }
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_op(&s, OP_RET); sm4_end(&s); return dxbc_build(out, in, 2, o, 1, &s);
}
static ID3D11Buffer *buffer(UINT n, UINT bind, int dyn, const void *data) {
  D3D11_BUFFER_DESC d = {n, dyn ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT, bind, dyn ? D3D11_CPU_ACCESS_WRITE : 0, 0, 0}; D3D11_SUBRESOURCE_DATA s = {data, 0, 0}; ID3D11Buffer *b;
  check(ID3D11Device_CreateBuffer(dev, &d, data ? &s : 0, &b), "CreateBuffer"); return b;
}
static ID3D11Texture2D *texture(UINT w, UINT h, DXGI_FORMAT f, UINT bind, const void *px) {
  D3D11_TEXTURE2D_DESC d = {0}; d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = f; d.SampleDesc.Count = 1; d.BindFlags = bind; D3D11_SUBRESOURCE_DATA s = {px, 4 * w, 0}; ID3D11Texture2D *t;
  check(ID3D11Device_CreateTexture2D(dev, &d, px ? &s : 0, &t), "CreateTexture2D"); return t;
}
static void put(ID3D11Buffer *b, const float *v, UINT n) { D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map"); memcpy(m.pData, v, n); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); }
int main(int argc, char **argv) {
  int frames = 60, churn = 0, still = 0; for (int i = 1; i + 1 < argc; i++) { if (!strcmp(argv[i], "--frames")) frames = atoi(argv[i + 1]); if (!strcmp(argv[i], "--churn")) churn = atoi(argv[i + 1]); if (!strcmp(argv[i], "--still")) still = atoi(argv[i + 1]); }
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11record"; RegisterClassA(&wc);
  RECT wr = {0, 0, W, H}; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11record", "record", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, wr.right - wr.left, wr.bottom - wr.top, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; IDXGISwapChain *swap; sd.BufferDesc.Width = W; sd.BufferDesc.Height = H; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  ID3D11Texture2D *bb; ID3D11RenderTargetView *back, *rt[N_RT]; ID3D11ShaderResourceView *srv[N_TEX], *rts[N_RT]; ID3D11DepthStencilView *ds[4];
  check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&bb), "GetBuffer"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)bb, 0, &back), "CreateRenderTargetView");
  static const DXGI_FORMAT fm[3] = {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R10G10B10A2_UNORM};
  for (int i = 0; i < N_RT; i++) { ID3D11Texture2D *t = texture(128, 128, fm[i % 3], D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &rt[i]), "rtv"); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, 0, &rts[i]), "srv"); }
  for (int i = 0; i < 4; i++) { ID3D11Texture2D *t = texture(128, 128, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL, 0); check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, 0, &ds[i]), "dsv"); }
  static unsigned px[64]; for (int i = 0; i < N_TEX; i++) { for (int j = 0; j < 64; j++) px[j] = 0xFF000000u | (unsigned)(i * 7919 + j * 104729); ID3D11Texture2D *t = texture(8, 8, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, px); check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, 0, &srv[i]), "srv"); }
  static unsigned char code[4096]; unsigned size; ID3D11VertexShader *vs[N_VS]; ID3D11PixelShader *ps[N_PS]; ID3D11InputLayout *layout;
  for (int k = 0; k < N_VS; k++) { size = make_vs(code, k); check(ID3D11Device_CreateVertexShader(dev, code, size, 0, &vs[k]), "vs"); }
  static const D3D11_INPUT_ELEMENT_DESC el[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, el, 2, code, size, &layout), "CreateInputLayout");
  for (int k = 0; k < N_PS; k++) { size = make_ps(code, k); check(ID3D11Device_CreatePixelShader(dev, code, size, 0, &ps[k]), "ps"); }
  static const float corners[8] = {0, 0, 1, 0, 0, 1, 1, 1}; static const unsigned short six[6] = {0, 1, 2, 2, 1, 3}; ID3D11Buffer *vb[8][2], *ib[8], *cb[N_CB], *fixed_vs[16], *fixed_ps[16]; float v[64] = {0};
  for (int i = 0; i < 8; i++) { vb[i][0] = buffer(32, D3D11_BIND_VERTEX_BUFFER, 0, corners); vb[i][1] = buffer(32, D3D11_BIND_VERTEX_BUFFER, 0, corners); ib[i] = buffer(12, D3D11_BIND_INDEX_BUFFER, 0, six); }
  for (int i = 0; i < N_CB; i++) cb[i] = buffer(i & 1 ? 64 : 256, D3D11_BIND_CONSTANT_BUFFER, 1, 0);
  for (int i = 0; i < 16; i++) { v[0] = i / 255.0f; fixed_vs[i] = buffer(64, D3D11_BIND_CONSTANT_BUFFER, 0, v); fixed_ps[i] = buffer(64, D3D11_BIND_CONSTANT_BUFFER, 0, v); }
  ID3D11SamplerState *smp[2]; for (int i = 0; i < 2; i++) { D3D11_SAMPLER_DESC d = {0}; d.Filter = i ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_MIP_POINT; d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; d.MaxLOD = 100; check(ID3D11Device_CreateSamplerState(dev, &d, &smp[i]), "sampler"); }
  ID3D11RasterizerState *rs; D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "rs");
  ID3D11DepthStencilState *dss; D3D11_DEPTH_STENCIL_DESC dd = {0}; dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL; check(ID3D11Device_CreateDepthStencilState(dev, &dd, &dss), "dss");
  static float some[4096]; for (int i = 0; i < still; i++) buffer(16384, D3D11_BIND_VERTEX_BUFFER, 0, some);
  static ID3D11Buffer *made[4096]; int made_at = 0;
  for (int f = 0; f < frames; f++) {
    pump(); int c = f * 97 % N_CB & ~1, draw = 0; unsigned rnd = 1234567; float black[4] = {0, 0, 0, 1};
    for (int i = 0; i < 4; i++) ID3D11DeviceContext_ClearDepthStencilView(ctx, ds[i], D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ID3D11DeviceContext_RSSetState(ctx, rs); ID3D11DeviceContext_PSSetSamplers(ctx, 0, 2, smp);
    for (int p = 0; p < PASSES; p++) {
      int last = p == PASSES - 1, t = p % N_RT, n = last ? 1 : p % 3 == 0 ? 6 : p % 3 == 1 ? 1 : 1 + (p % 6 == 2); if (last) n = 1; UINT side = last ? 0 : 128;
      ID3D11ShaderResourceView *none[8] = {0}; ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 8, none);
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, last ? &back : &rt[t], last ? 0 : ds[t & 3]); ID3D11DeviceContext_OMSetDepthStencilState(ctx, last ? 0 : dss, 0);
      if (p < N_RT || last) ID3D11DeviceContext_ClearRenderTargetView(ctx, last ? back : rt[t], black);
      D3D11_VIEWPORT vp = {0, 0, side ? 128.0f : W, side ? 128.0f : H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
      for (int d = 0; d < n; d++, draw++) {
        if (churn && draw % (DRAWS / churn) == 0) { if (made[made_at]) ID3D11Buffer_Release(made[made_at]); made[made_at] = buffer(16384, D3D11_BIND_VERTEX_BUFFER, 0, some); made_at = (made_at + 1) % 256; }
        rnd = rnd * 1103515245u + 12345u; int k = rnd >> 16 & 0x7FFF, m = k % N_PS, g = k >> 3 & 7; ID3D11ShaderResourceView *views[6];
        for (int i = 0; i < 6; i++) views[i] = srv[(k + i * 5) % N_TEX]; if (d == 0) views[0] = rts[(t + 1) % N_RT];
        ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 6, views); ID3D11DeviceContext_VSSetShader(ctx, vs[m % N_VS], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, ps[m], 0, 0);
        UINT st[2] = {8, 8}, of[2] = {0, 0}; ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 2, vb[g], st, of); ID3D11DeviceContext_IASetIndexBuffer(ctx, ib[g], DXGI_FORMAT_R16_UINT, 0);
        v[0] = v[1] = 0.25f; v[2] = -1 + (k & 7) * 0.25f; v[3] = -1 + (k >> 3 & 7) * 0.25f; v[4] = (k % 100) / 100.0f; v[7] = 1; v[5] = (float)f;
        ID3D11Buffer *a = cb[c], *b = cb[c + 1]; put(a, v, 256); float q[16] = {(k & 31) / 255.0f, 0.1f, (f & 15) / 255.0f, 0}; put(b, q, 64); c = (c + 2) % N_CB;
        ID3D11Buffer *vc[2] = {a, fixed_vs[k & 15]}, *pc[2] = {b, fixed_ps[k >> 4 & 15]}; ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 2, vc); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 2, pc);
        ID3D11DeviceContext_DrawIndexed(ctx, 6, 0, 0);
      }
      if (p % 64 == 63) ID3D11DeviceContext_Flush(ctx);
    }
    if (!f) printf("record: %d draws and %d passes a frame\n", draw, PASSES);
    check(IDXGISwapChain_Present(swap, 0, 0), "Present");
  }
  // the last frame's targets read back: a sum of each
  for (int i = 0; i <= N_RT; i++) {
    ID3D11Resource *r = 0; ID3D11Texture2D *s; D3D11_TEXTURE2D_DESC d; if (i == N_RT) r = (ID3D11Resource *)bb; else ID3D11RenderTargetView_GetResource(rt[i], &r);
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)r, &d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &s), "staging");
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s, r); D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &m), "Map (read)");
    unsigned h = 2166136261u, bytes = d.Width * (d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4); for (UINT y = 0; y < d.Height; y++) for (UINT x = 0; x < bytes; x++) h = (h ^ ((unsigned char *)m.pData)[y * m.RowPitch + x]) * 16777619u;
    printf("record: gpu target %d %08x\n", i, h); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s, 0);
  }
  printf("record: done\n"); fflush(stdout); return 0;
}
