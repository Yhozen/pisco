// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/msaa: a render target and a depth buffer of 4 samples, three triangles crossing at different depths,
// resolved into the back buffer by ResolveSubresource. On the first frame, queries: an event, two timestamps inside a
// timestamp-disjoint query, and two occlusion queries, one around a triangle in front and one around a triangle
// behind the others (it passes no sample). GetData is called until it answers.
// Lines with "gpu" in them are what the GPU counted (the null back end of Node counts nothing).
#include "common.h"

typedef struct { float x, y, z, r, g, b, a; } Vertex;

static void wait_data(ID3D11DeviceContext *ctx, ID3D11Asynchronous *q, void *data, UINT size) {
  HRESULT hr; while ((hr = ID3D11DeviceContext_GetData(ctx, q, data, size, 0)) == S_FALSE) Sleep(0);
  check(hr, "GetData");
}

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("msaa");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  ID3D11Device *dev; ID3D11DeviceContext *ctx; IDXGISwapChain *sc; D3D_FEATURE_LEVEL got;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &got, &ctx), "D3D11CreateDeviceAndSwapChain");
  printf("msaa: feature level %x\n", (unsigned)got);
  UINT levels = 0; check(ID3D11Device_CheckMultisampleQualityLevels(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 4, &levels), "CheckMultisampleQualityLevels");
  printf("msaa: 4 samples of R8G8B8A8_UNORM: %s\n", levels ? "supported" : "not supported");
  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");

  D3D11_TEXTURE2D_DESC td = {W, H, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {4, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
  ID3D11Texture2D *ms; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &ms), "CreateTexture2D (4 samples)");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)ms, 0, &rtv), "CreateRenderTargetView");
  td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
  ID3D11Texture2D *msd; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &msd), "CreateTexture2D (depth, 4 samples)");
  ID3D11DepthStencilView *dsv; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)msd, 0, &dsv), "CreateDepthStencilView");
  ID3D11Texture2D_GetDesc(ms, &td);
  printf("msaa: the target has %u samples\n", td.SampleDesc.Count);

  ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11InputLayout *il;
  check(ID3D11Device_CreateVertexShader(dev, msaa_vs, sizeof msaa_vs, 0, &vs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, rtt_color_ps, sizeof rtt_color_ps, 0, &ps), "CreatePixelShader");
  const D3D11_INPUT_ELEMENT_DESC el[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, el, 2, msaa_vs, sizeof msaa_vs, &il), "CreateInputLayout");
  const Vertex v[] = {
    {-0.8f, -0.7f, 0.5f, 0.9f, 0.1f, 0.1f, 1}, {0.0f, 0.8f, 0.5f, 0.9f, 0.1f, 0.1f, 1}, {0.8f, -0.6f, 0.5f, 0.9f, 0.1f, 0.1f, 1},     // red
    {-0.6f, 0.5f, 0.3f, 0.1f, 0.8f, 0.2f, 1}, {0.7f, 0.3f, 0.3f, 0.1f, 0.8f, 0.2f, 1}, {-0.2f, -0.8f, 0.3f, 0.1f, 0.8f, 0.2f, 1},     // green, in front
    {0.2f, 0.9f, 0.7f, 0.2f, 0.3f, 0.9f, 1}, {0.95f, 0.1f, 0.7f, 0.2f, 0.3f, 0.9f, 1}, {0.1f, -0.2f, 0.7f, 0.2f, 0.3f, 0.9f, 1},      // blue, behind
    {-0.1f, -0.2f, 0.9f, 1, 1, 1, 1}, {0.0f, 0.1f, 0.9f, 1, 1, 1, 1}, {0.1f, -0.2f, 0.9f, 1, 1, 1, 1},                                // white, hidden
  };
  D3D11_BUFFER_DESC bd = {sizeof v, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {v, 0, 0};
  ID3D11Buffer *vb; check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer");
  D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, TRUE, FALSE};
  ID3D11RasterizerState *rs; check(ID3D11Device_CreateRasterizerState(dev, &rd, &rs), "CreateRasterizerState");

  D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0};
  ID3D11Query *event, *disjoint, *t0, *t1, *front, *hidden;
  check(ID3D11Device_CreateQuery(dev, &qd, &event), "CreateQuery (event)");
  qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT; check(ID3D11Device_CreateQuery(dev, &qd, &disjoint), "CreateQuery (disjoint)");
  qd.Query = D3D11_QUERY_TIMESTAMP; check(ID3D11Device_CreateQuery(dev, &qd, &t0), "CreateQuery (timestamp)");
  check(ID3D11Device_CreateQuery(dev, &qd, &t1), "CreateQuery (timestamp)");
  qd.Query = D3D11_QUERY_OCCLUSION; check(ID3D11Device_CreateQuery(dev, &qd, &front), "CreateQuery (occlusion)");
  check(ID3D11Device_CreateQuery(dev, &qd, &hidden), "CreateQuery (occlusion)");

  for (int f = 0; f < frames; f++) {
    pump();
    int ask = f == 0;
    if (ask) { ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)disjoint); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t0); }
    const float bg[4] = {0.1f, 0.1f, 0.2f, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, bg);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv);
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, rs);
    UINT stride = sizeof(Vertex), offset = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, il);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    if (ask) ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)front);
    ID3D11DeviceContext_Draw(ctx, 3, 3);
    if (ask) ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)front);
    ID3D11DeviceContext_Draw(ctx, 3, 6);
    if (ask) ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)hidden);
    ID3D11DeviceContext_Draw(ctx, 3, 9);
    if (ask) ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)hidden);
    ID3D11DeviceContext_ResolveSubresource(ctx, (ID3D11Resource *)back, 0, (ID3D11Resource *)ms, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    if (ask) {
      ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t1); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)disjoint);
      ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)event);
      BOOL done = 0; UINT64 a = 0, b = 0, drawn = 0, behind = 1; D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {0, 1};
      wait_data(ctx, (ID3D11Asynchronous *)event, &done, sizeof done);
      wait_data(ctx, (ID3D11Asynchronous *)disjoint, &dj, sizeof dj);
      wait_data(ctx, (ID3D11Asynchronous *)t0, &a, sizeof a);
      wait_data(ctx, (ID3D11Asynchronous *)t1, &b, sizeof b);
      printf("msaa: event %s; timestamps: frequency %s, %s, %s\n", done ? "done" : "not done", dj.Frequency ? "given" : "zero", dj.Disjoint ? "disjoint" : "not disjoint", b >= a ? "in order" : "out of order");
      wait_data(ctx, (ID3D11Asynchronous *)front, &drawn, sizeof drawn);
      wait_data(ctx, (ID3D11Asynchronous *)hidden, &behind, sizeof behind);
      printf("msaa: gpu occlusion: the triangle in front %s, the one behind %s\n", drawn ? "passes samples" : "passes none", behind ? "passes samples" : "passes none");
    }
    if (save && f == frames - 1) read_back(dev, ctx, back, "msaa", 1);
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("msaa: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
