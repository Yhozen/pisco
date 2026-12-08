// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/rtt: the swap chain from the device's own factory (IDXGIDevice -> adapter -> factory). Two
// half-transparent quads blended into a 128 x 128 texture (a render target and a shader resource), then that texture
// on a quad in the back buffer with point sampling (at t2 and s1), and a white band blended over it, cut by a scissor
// rectangle. Quads are triangle strips.
#include "common.h"

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("rtt");
  ID3D11Device *dev; ID3D11DeviceContext *ctx; D3D_FEATURE_LEVEL got;
  const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, want, 2, D3D11_SDK_VERSION, &dev, &got, &ctx), "D3D11CreateDevice");
  printf("rtt: feature level %x\n", (unsigned)got);
  IDXGIDevice *dxgi; check(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxgi), "QueryInterface (IDXGIDevice)");
  IDXGIAdapter *adapter; check(IDXGIDevice_GetAdapter(dxgi, &adapter), "GetAdapter");
  IDXGIFactory *factory; check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory, (void **)&factory), "GetParent (IDXGIFactory)");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  IDXGISwapChain *sc; check(IDXGIFactory_CreateSwapChain(factory, (IUnknown *)dev, &sd, &sc), "CreateSwapChain");
  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");

  D3D11_TEXTURE2D_DESC td = {128, 128, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
  ID3D11Texture2D *target; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &target), "CreateTexture2D (target)");
  ID3D11RenderTargetView *target_rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)target, 0, &target_rtv), "CreateRenderTargetView (target)");
  D3D11_SHADER_RESOURCE_VIEW_DESC svd = {DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_SRV_DIMENSION_TEXTURE2D}; svd.Texture2D.MipLevels = 1;
  ID3D11ShaderResourceView *target_srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)target, &svd, &target_srv), "CreateShaderResourceView");

  ID3D11VertexShader *cvs, *tvs; ID3D11PixelShader *cps, *tps; ID3D11InputLayout *cil, *til;
  check(ID3D11Device_CreateVertexShader(dev, rtt_color_vs, sizeof rtt_color_vs, 0, &cvs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, rtt_color_ps, sizeof rtt_color_ps, 0, &cps), "CreatePixelShader");
  check(ID3D11Device_CreateVertexShader(dev, rtt_tex_vs, sizeof rtt_tex_vs, 0, &tvs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, rtt_tex_ps, sizeof rtt_tex_ps, 0, &tps), "CreatePixelShader");
  const D3D11_INPUT_ELEMENT_DESC cel[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  const D3D11_INPUT_ELEMENT_DESC tel[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, cel, 2, rtt_color_vs, sizeof rtt_color_vs, &cil), "CreateInputLayout");
  check(ID3D11Device_CreateInputLayout(dev, tel, 2, rtt_tex_vs, sizeof rtt_tex_vs, &til), "CreateInputLayout");

  // strips: top-left, top-right, bottom-left, bottom-right
#define QUAD(x0, y0, x1, y1, r, g, b, a) x0, y1, r, g, b, a, x1, y1, r, g, b, a, x0, y0, r, g, b, a, x1, y0, r, g, b, a
  const float color[] = {QUAD(-0.6f, -0.6f, 0.3f, 0.3f, 1, 0, 0, 0.5f), QUAD(-0.3f, -0.3f, 0.6f, 0.6f, 0, 1, 0, 0.5f), QUAD(-1, -0.2f, 1, 0.2f, 1, 1, 1, 0.25f)};
  const float textured[] = {-0.8f, 0.8f, 0, 0, 0.8f, 0.8f, 1, 0, -0.8f, -0.8f, 0, 1, 0.8f, -0.8f, 1, 1};
  D3D11_BUFFER_DESC bd = {sizeof color, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {color, 0, 0};
  ID3D11Buffer *cvb, *tvb; check(ID3D11Device_CreateBuffer(dev, &bd, &init, &cvb), "CreateBuffer");
  bd.ByteWidth = sizeof textured; bd.Usage = D3D11_USAGE_IMMUTABLE; init.pSysMem = textured;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &tvb), "CreateBuffer");

  D3D11_BLEND_DESC bld = {0}; bld.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
    D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
  ID3D11BlendState *blend; check(ID3D11Device_CreateBlendState(dev, &bld, &blend), "CreateBlendState");
  D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, TRUE, FALSE, FALSE};
  ID3D11RasterizerState *scissored; check(ID3D11Device_CreateRasterizerState(dev, &rd, &scissored), "CreateRasterizerState");
  D3D11_SAMPLER_DESC smd = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0, 0, 0, 0}, 0, D3D11_FLOAT32_MAX};
  ID3D11SamplerState *point; check(ID3D11Device_CreateSamplerState(dev, &smd, &point), "CreateSamplerState");

  for (int f = 0; f < frames; f++) {
    pump();
    UINT cstride = 24, tstride = 16, offset = 0;
    ID3D11ShaderResourceView *none = 0;
    // into the texture
    const float dark[4] = {0, 0, 0.4f, 1};
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &target_rtv, 0);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, target_rtv, dark);
    D3D11_VIEWPORT vp = {0, 0, 128, 128, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, 0);
    ID3D11DeviceContext_OMSetBlendState(ctx, blend, 0, 0xFFFFFFFF);
    ID3D11DeviceContext_IASetInputLayout(ctx, cil);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &cvb, &cstride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(ctx, cvs, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, cps, 0, 0);
    ID3D11DeviceContext_Draw(ctx, 4, 0);
    ID3D11DeviceContext_Draw(ctx, 4, 4);
    // into the back buffer: the texture, without blending
    const float grey[4] = {0.5f, 0.5f, 0.5f, 1};
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, grey);
    D3D11_VIEWPORT vp2 = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp2);
    ID3D11DeviceContext_OMSetBlendState(ctx, 0, 0, 0xFFFFFFFF);
    ID3D11DeviceContext_IASetInputLayout(ctx, til);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &tvb, &tstride, &offset);
    ID3D11DeviceContext_VSSetShader(ctx, tvs, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, tps, 0, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 2, 1, &target_srv);
    ID3D11DeviceContext_PSSetSamplers(ctx, 1, 1, &point);
    ID3D11DeviceContext_Draw(ctx, 4, 0);
    // the band, blended, inside the scissor rectangle
    D3D11_RECT cut = {40, 0, 280, H};
    ID3D11DeviceContext_RSSetState(ctx, scissored);
    ID3D11DeviceContext_RSSetScissorRects(ctx, 1, &cut);
    ID3D11DeviceContext_OMSetBlendState(ctx, blend, 0, 0xFFFFFFFF);
    ID3D11DeviceContext_IASetInputLayout(ctx, cil);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &cvb, &cstride, &offset);
    ID3D11DeviceContext_VSSetShader(ctx, cvs, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, cps, 0, 0);
    ID3D11DeviceContext_Draw(ctx, 4, 8);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 2, 1, &none);
    if (save && f == frames - 1) { read_back(dev, ctx, back, "rtt", 1); read_back(dev, ctx, target, "rtt-target", 0); }
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("rtt: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
