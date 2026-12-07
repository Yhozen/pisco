// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/indirect: draws whose arguments are in a buffer (D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS), as
// ezEngine's renderer draws. Every frame a compute shader, itself dispatched by DispatchIndirect, writes the arguments
// of two draws into that buffer through a raw unordered access view; the third draw's are the buffer's initial data:
//   row 1: DrawInstancedIndirect at 0, a triangle strip: 4 vertices from vertex 4, instances 2 to 5 (the compute's)
//   row 2: DrawIndexedInstancedIndirect at 16: 6 indices from index 6, base vertex 8, instances 1 to 3 (initial data)
//   row 3: DrawIndexedInstancedIndirect at 36: 6 indices from index 0, base vertex 12, instances 0 to 4 (the compute's)
// A square's row comes from its vertex id, its place and colour from an instance buffer: a wrong first vertex, base
// vertex, first instance or count moves, recolours or drops squares. The pixel shader multiplies by a texel of level
// 2 of an 8 x 8 BC1 texture (2 x 2, less than a block) and of level 1 of a 6 x 6 R8 texture, both from initial data:
// a level not written leaves the squares black. On the first frame the buffer is read back and its 14 words printed.
// The instances reach their buffer, which the program cannot map, as an engine's do: copied on the GPU from a staging
// buffer whose second half is wrong (off the screen), then that half written by UpdateSubresource. Every frame draws
// from it: a copy that does not last, or an update that does not take, drops squares.
#include "common.h"

typedef struct { float place[4], col[4]; } Instance;

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("indirect");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  ID3D11Device *dev; ID3D11DeviceContext *ctx; IDXGISwapChain *sc; D3D_FEATURE_LEVEL got;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &got, &ctx), "D3D11CreateDeviceAndSwapChain");
  printf("indirect: feature level %x\n", (unsigned)got);
  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");

  // the arguments: 14 words, those of the draw at 16 given here, the others written by the compute shader
  const UINT init_args[16] = {0, 0, 0, 0, 6, 3, 6, 8, 1};
  D3D11_BUFFER_DESC bd = {sizeof init_args, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0};
  D3D11_SUBRESOURCE_DATA init = {init_args, 0, 0};
  ID3D11Buffer *args; check(ID3D11Device_CreateBuffer(dev, &bd, &init, &args), "CreateBuffer (arguments)");
  D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {DXGI_FORMAT_R32_TYPELESS, D3D11_UAV_DIMENSION_BUFFER}; ud.Buffer.FirstElement = 0; ud.Buffer.NumElements = 16; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
  ID3D11UnorderedAccessView *uav; check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)args, &ud, &uav), "CreateUnorderedAccessView");
  // the dispatch's group counts, in a buffer of their own (a buffer the dispatch writes cannot be its arguments)
  const UINT groups[4] = {1, 1, 1, 0};
  D3D11_BUFFER_DESC gd = {sizeof groups, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0};
  D3D11_SUBRESOURCE_DATA ginit = {groups, 0, 0};
  ID3D11Buffer *gbuf; check(ID3D11Device_CreateBuffer(dev, &gd, &ginit, &gbuf), "CreateBuffer (group counts)");
  D3D11_BUFFER_DESC sbd = {sizeof init_args, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
  ID3D11Buffer *staging; check(ID3D11Device_CreateBuffer(dev, &sbd, 0, &staging), "CreateBuffer (staging)");

  Instance inst[8];
  for (int i = 0; i < 8; i++) {
    inst[i].place[0] = -0.95f + 0.24f * i; inst[i].place[1] = inst[i].place[2] = 0; inst[i].place[3] = 1;
    inst[i].col[0] = (i & 1) ? 0.9f : 0.2f; inst[i].col[1] = (i & 2) ? 0.8f : 0.3f; inst[i].col[2] = (i & 4) ? 0.9f : 0.1f; inst[i].col[3] = 1;
  }
  D3D11_BUFFER_DESC ib_d = {sizeof inst, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
  ID3D11Buffer *ibuf; check(ID3D11Device_CreateBuffer(dev, &ib_d, 0, &ibuf), "CreateBuffer (instances)");
  Instance wrong[8]; memcpy(wrong, inst, sizeof inst); for (int i = 4; i < 8; i++) wrong[i].place[0] = 5;
  D3D11_BUFFER_DESC tb_d = {sizeof inst, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_WRITE, 0, 0};
  D3D11_SUBRESOURCE_DATA winit = {wrong, 0, 0};
  ID3D11Buffer *temp; check(ID3D11Device_CreateBuffer(dev, &tb_d, &winit, &temp), "CreateBuffer (the instances' staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)ibuf, (ID3D11Resource *)temp);
  D3D11_BOX half = {sizeof inst / 2, 0, 0, sizeof inst, 1, 1};
  ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)ibuf, 0, &half, inst + 4, 0, 0);
  const unsigned short idx[12] = {0, 1, 2, 2, 1, 3, 0, 1, 2, 2, 1, 3};
  D3D11_BUFFER_DESC xd = {sizeof idx, D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA xinit = {idx, 0, 0};
  ID3D11Buffer *index; check(ID3D11Device_CreateBuffer(dev, &xd, &xinit, &index), "CreateBuffer (indices)");

  // BC1, 8 x 8, 4 levels (2 x 2 blocks, then one block each): white on level 2 (colours 0xFFFF, indices 0), black elsewhere
  unsigned char black[32] = {0}, white[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA bcd[4] = {{black, 16, 0}, {black, 8, 0}, {white, 8, 0}, {black, 8, 0}};
  D3D11_TEXTURE2D_DESC td = {8, 8, 4, 1, DXGI_FORMAT_BC1_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
  ID3D11Texture2D *bc; check(ID3D11Device_CreateTexture2D(dev, &td, bcd, &bc), "CreateTexture2D (BC1)");
  // R8, 6 x 6, 3 levels: 255 on level 1 (3 x 3), 0 elsewhere
  unsigned char r0[36] = {0}, r1[9], r2[1] = {0}; memset(r1, 255, sizeof r1);
  D3D11_SUBRESOURCE_DATA rd8[3] = {{r0, 6, 0}, {r1, 3, 0}, {r2, 1, 0}};
  D3D11_TEXTURE2D_DESC td8 = {6, 6, 3, 1, DXGI_FORMAT_R8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
  ID3D11Texture2D *r8; check(ID3D11Device_CreateTexture2D(dev, &td8, rd8, &r8), "CreateTexture2D (R8)");
  ID3D11ShaderResourceView *srv[2];
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)bc, 0, &srv[0]), "CreateShaderResourceView (BC1)");
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)r8, 0, &srv[1]), "CreateShaderResourceView (R8)");

  ID3D11VertexShader *vs; ID3D11PixelShader *ps; ID3D11ComputeShader *cs; ID3D11InputLayout *il;
  check(ID3D11Device_CreateVertexShader(dev, indirect_vs, sizeof indirect_vs, 0, &vs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, indirect_ps, sizeof indirect_ps, 0, &ps), "CreatePixelShader");
  check(ID3D11Device_CreateComputeShader(dev, indirect_cs, sizeof indirect_cs, 0, &cs), "CreateComputeShader");
  const D3D11_INPUT_ELEMENT_DESC el[] = {{"PLACE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
  check(ID3D11Device_CreateInputLayout(dev, el, 2, indirect_vs, sizeof indirect_vs, &il), "CreateInputLayout");
  D3D11_RASTERIZER_DESC rsd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
  ID3D11RasterizerState *rs; check(ID3D11Device_CreateRasterizerState(dev, &rsd, &rs), "CreateRasterizerState");

  for (int f = 0; f < frames; f++) {
    pump();
    // the arguments of rows 1 and 3, written on the GPU
    ID3D11DeviceContext_CSSetShader(ctx, cs, 0, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &uav, 0);
    ID3D11DeviceContext_DispatchIndirect(ctx, gbuf, 0);
    ID3D11UnorderedAccessView *none = 0; ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &none, 0);

    const float bg[4] = {0.1f, 0.1f, 0.15f, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, bg);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0);
    D3D11_VIEWPORT vp = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, rs);
    UINT stride = sizeof(Instance), offset = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, il);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &ibuf, &stride, &offset);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, index, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, srv);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_DrawInstancedIndirect(ctx, args, 0);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_DrawIndexedInstancedIndirect(ctx, args, 16);
    ID3D11DeviceContext_DrawIndexedInstancedIndirect(ctx, args, 36);
    if (f == 0) {
      ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)args);
      D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
      const UINT *w = m.pData;
      printf("indirect: args"); for (int i = 0; i < 14; i++) printf(" %d:%u", i, w[i]); printf("\n");
      ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
    }
    if (save && f == frames - 1) read_back(dev, ctx, back, "indirect", 1);
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("indirect: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
