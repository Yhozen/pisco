// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-runtime/runtime: three shaders of ezEngine's release (its shader cache, DXBC of shader model 5.0),
// for a test of shaders the back end translates at run time (tests/gfx/runtime-shaders.sh puts their bytes into
// shaders.h; nothing of the release is kept in the repository). A vertex shader without inputs that makes a
// triangle over the viewport from SV_VertexID, with its texture coordinates at TEXCOORD0 (register 1); a pixel
// shader that writes that register as its colour (a gradient), and one that samples t0 with s0 there (a copy).
// Each frame: the back buffer cleared, the gradient in the left half, an 8 x 8 checkerboard copied with point
// sampling into the right half.
#include "../d3d11/common.h"

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("runtime");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  ID3D11Device *dev; ID3D11DeviceContext *ctx; IDXGISwapChain *sc; D3D_FEATURE_LEVEL got;
  const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, &want, 1, D3D11_SDK_VERSION, &sd, &sc, &dev, &got, &ctx), "D3D11CreateDeviceAndSwapChain");
  printf("runtime: feature level %x\n", (unsigned)got);
  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");

  ID3D11VertexShader *vs; ID3D11PixelShader *gradient, *copy;
  check(ID3D11Device_CreateVertexShader(dev, ez_vs, sizeof ez_vs, 0, &vs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, ez_gradient_ps, sizeof ez_gradient_ps, 0, &gradient), "CreatePixelShader (gradient)");
  check(ID3D11Device_CreatePixelShader(dev, ez_copy_ps, sizeof ez_copy_ps, 0, &copy), "CreatePixelShader (copy)");

  unsigned texels[64];
  for (int i = 0; i < 64; i++) texels[i] = ((i >> 3) + i) & 1 ? 0xFF20C0F0u : 0xFF402010u;
  D3D11_TEXTURE2D_DESC td = {8, 8, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {texels, 32, 0};
  ID3D11Texture2D *tex; check(ID3D11Device_CreateTexture2D(dev, &td, &init, &tex), "CreateTexture2D");
  ID3D11ShaderResourceView *srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, 0, &srv), "CreateShaderResourceView");
  D3D11_SAMPLER_DESC smd = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0, 0, 0, 0}, 0, D3D11_FLOAT32_MAX};
  ID3D11SamplerState *smp; check(ID3D11Device_CreateSamplerState(dev, &smd, &smp), "CreateSamplerState");

  for (int f = 0; f < frames; f++) {
    pump();
    const float clear[4] = {0.1f, 0.2f, 0.3f, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0);
    ID3D11DeviceContext_IASetInputLayout(ctx, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
    D3D11_VIEWPORT left = {8, 8, W / 2 - 16, H - 16, 0, 1}, right = {W / 2 + 8, 8, W / 2 - 16, H - 16, 0, 1};
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &left);
    ID3D11DeviceContext_PSSetShader(ctx, gradient, 0, 0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &right);
    ID3D11DeviceContext_PSSetShader(ctx, copy, 0, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &smp);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    if (save && f == frames - 1) read_back(dev, ctx, back, "runtime", 0);
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("runtime: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
