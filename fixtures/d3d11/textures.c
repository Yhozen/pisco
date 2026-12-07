// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11/textures: textures beyond one level and one slice, and the context's state read back.
// - A 16 x 16 texture with all five levels: four quadrants written by UpdateSubresource with boxes, the levels below
//   made by GenerateMips; each level copied (CopySubresourceRegion) into a staging texture and two pixels printed.
// - A 32 x 32 array of three slices: slice 0 cleared through a render target view of that slice; slice 1 cleared,
//   then a quad drawn into it with a depth test against slice 1 of a depth array (slice 0 of which says "nearer");
//   slice 2 given a box by UpdateSubresource and a box of slice 1 by CopySubresourceRegion.
// - A cube map of six 8 x 8 faces of one colour each: face 3 cleared and face 4 drawn into through views of one slice.
// - A texture cleared by ClearUnorderedAccessViewFloat; a buffer by ClearUnorderedAccessViewUint, raw and typed views.
// - Each frame the state of the last draw is read back with the Get methods, ClearState is called, and the state is
//   set again from what was read before the draw. The back buffer shows the slices, the faces and the levels.
#include "common.h"

// a subresource's pixels: copied into a staging texture of its size and mapped
static void print_sub(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *tex, UINT sub, UINT w, UINT h, const char *label) {
  D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
  ID3D11Texture2D *st; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &st), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)st, 0, 0, 0, 0, tex, sub, 0);
  D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const unsigned char *p = m.pData, *q = p + (h - 1) * m.RowPitch + 4 * (w - 1);
  printf(" %s:%u,%u,%u,%u/%u,%u,%u,%u", label, p[0], p[1], p[2], p[3], q[0], q[1], q[2], q[3]);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0);
  ID3D11Texture2D_Release(st);
}

typedef struct { float x, y, u, v, w; } TexVertex;
typedef struct { float x, y, r, g, b, a; } ColorVertex;
// a quad in pixels of the 320 x 240 back buffer, as a strip: top-left, top-right, bottom-left, bottom-right
static void quad(TexVertex *o, float x0, float y0, float x1, float y1, float w) {
  float l = x0 / 160 - 1, r = x1 / 160 - 1, t = 1 - y0 / 120, b = 1 - y1 / 120;
  o[0] = (TexVertex){l, t, 0, 0, w}; o[1] = (TexVertex){r, t, 1, 0, w}; o[2] = (TexVertex){l, b, 0, 1, w}; o[3] = (TexVertex){r, b, 1, 1, w};
}

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = save_arg(argc, argv);
  HWND hwnd = make_window("textures");
  DXGI_SWAP_CHAIN_DESC sd = swap_desc(hwnd);
  ID3D11Device *dev; ID3D11DeviceContext *ctx; IDXGISwapChain *sc; D3D_FEATURE_LEVEL got;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &got, &ctx), "D3D11CreateDeviceAndSwapChain");
  printf("textures: feature level %x\n", (unsigned)got);
  ID3D11Texture2D *back; check(IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  ID3D11RenderTargetView *rtv; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");

  ID3D11VertexShader *tvs, *cvs; ID3D11PixelShader *aps, *cps, *lps, *colps; ID3D11InputLayout *til, *cil;
  check(ID3D11Device_CreateVertexShader(dev, tex_vs, sizeof tex_vs, 0, &tvs), "CreateVertexShader");
  check(ID3D11Device_CreateVertexShader(dev, rtt_color_vs, sizeof rtt_color_vs, 0, &cvs), "CreateVertexShader");
  check(ID3D11Device_CreatePixelShader(dev, tex_array_ps, sizeof tex_array_ps, 0, &aps), "CreatePixelShader");
  check(ID3D11Device_CreatePixelShader(dev, tex_cube_ps, sizeof tex_cube_ps, 0, &cps), "CreatePixelShader");
  check(ID3D11Device_CreatePixelShader(dev, tex_level_ps, sizeof tex_level_ps, 0, &lps), "CreatePixelShader");
  check(ID3D11Device_CreatePixelShader(dev, rtt_color_ps, sizeof rtt_color_ps, 0, &colps), "CreatePixelShader");
  const D3D11_INPUT_ELEMENT_DESC tel[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  const D3D11_INPUT_ELEMENT_DESC cel[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, tel, 2, tex_vs, sizeof tex_vs, &til), "CreateInputLayout");
  check(ID3D11Device_CreateInputLayout(dev, cel, 2, rtt_color_vs, sizeof rtt_color_vs, &cil), "CreateInputLayout");
  D3D11_SAMPLER_DESC smd = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0, 0, 0, 0}, 0, D3D11_FLOAT32_MAX};
  ID3D11SamplerState *point; check(ID3D11Device_CreateSamplerState(dev, &smd, &point), "CreateSamplerState");

  // ---- levels: four quadrants by boxes, the rest by GenerateMips ----
  D3D11_TEXTURE2D_DESC td = {16, 16, 0, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS};
  ID3D11Texture2D *mipped; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &mipped), "CreateTexture2D (levels)");
  ID3D11Texture2D_GetDesc(mipped, &td);
  ID3D11ShaderResourceView *mipped_srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)mipped, 0, &mipped_srv), "CreateShaderResourceView (levels)");
  const unsigned quadrant[4] = {0xFF0000C8u, 0xFF006400u, 0xFF280000u, 0xFF143C64u}; // RGBA bytes 200,0,0 / 0,100,0 / 0,0,40 / 100,60,20
  for (int q = 0; q < 4; q++) {
    unsigned px[64]; for (int i = 0; i < 64; i++) px[i] = quadrant[q];
    D3D11_BOX box = {(q & 1) * 8, (q >> 1) * 8, 0, (q & 1) * 8 + 8, (q >> 1) * 8 + 8, 1};
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)mipped, 0, &box, px, 32, 0);
  }
  ID3D11DeviceContext_GenerateMips(ctx, mipped_srv);
  printf("textures: %u levels", td.MipLevels);
  for (UINT m = 0; m < td.MipLevels; m++) { char l[8]; snprintf(l, sizeof l, "%u", m); print_sub(dev, ctx, (ID3D11Resource *)mipped, m, 16 >> m, 16 >> m, l); }
  printf("\n");

  // ---- a texture array, and a depth array beside it ----
  unsigned black[32 * 32]; for (int i = 0; i < 32 * 32; i++) black[i] = 0xFF000000u;
  D3D11_SUBRESOURCE_DATA ainit[3] = {{black, 128, 0}, {black, 128, 0}, {black, 128, 0}};
  D3D11_TEXTURE2D_DESC ad = {32, 32, 1, 3, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, 0};
  ID3D11Texture2D *arr; check(ID3D11Device_CreateTexture2D(dev, &ad, ainit, &arr), "CreateTexture2D (array)");
  ID3D11ShaderResourceView *arr_srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)arr, 0, &arr_srv), "CreateShaderResourceView (array)");
  ID3D11RenderTargetView *slice_rtv[3];
  for (UINT s = 0; s < 3; s++) {
    D3D11_RENDER_TARGET_VIEW_DESC rd = {DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_RTV_DIMENSION_TEXTURE2DARRAY}; rd.Texture2DArray.FirstArraySlice = s; rd.Texture2DArray.ArraySize = 1;
    check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)arr, &rd, &slice_rtv[s]), "CreateRenderTargetView (slice)");
  }
  D3D11_TEXTURE2D_DESC dd = {32, 32, 1, 2, DXGI_FORMAT_D32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0};
  ID3D11Texture2D *darr; check(ID3D11Device_CreateTexture2D(dev, &dd, 0, &darr), "CreateTexture2D (depth array)");
  ID3D11DepthStencilView *slice_dsv[2];
  for (UINT s = 0; s < 2; s++) {
    D3D11_DEPTH_STENCIL_VIEW_DESC dvd = {DXGI_FORMAT_D32_FLOAT, D3D11_DSV_DIMENSION_TEXTURE2DARRAY, 0}; dvd.Texture2DArray.FirstArraySlice = s; dvd.Texture2DArray.ArraySize = 1;
    check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)darr, &dvd, &slice_dsv[s]), "CreateDepthStencilView (slice)");
  }
  // ---- a cube map ----
  unsigned faces[6][64]; const unsigned face_colour[6] = {0xFF2020E0u, 0xFF20E020u, 0xFFE02020u, 0xFF20E0E0u, 0xFFE020E0u, 0xFFE0E020u};
  D3D11_SUBRESOURCE_DATA cinit[6];
  for (int f = 0; f < 6; f++) { for (int i = 0; i < 64; i++) faces[f][i] = face_colour[f]; cinit[f] = (D3D11_SUBRESOURCE_DATA){faces[f], 32, 0}; }
  D3D11_TEXTURE2D_DESC cd = {8, 8, 1, 6, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, D3D11_RESOURCE_MISC_TEXTURECUBE};
  ID3D11Texture2D *cube; check(ID3D11Device_CreateTexture2D(dev, &cd, cinit, &cube), "CreateTexture2D (cube)");
  ID3D11ShaderResourceView *cube_srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)cube, 0, &cube_srv), "CreateShaderResourceView (cube)");
  ID3D11RenderTargetView *face_rtv[2];
  for (UINT s = 0; s < 2; s++) {
    D3D11_RENDER_TARGET_VIEW_DESC rd = {DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_RTV_DIMENSION_TEXTURE2DARRAY}; rd.Texture2DArray.FirstArraySlice = 3 + s; rd.Texture2DArray.ArraySize = 1;
    check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)cube, &rd, &face_rtv[s]), "CreateRenderTargetView (face)");
  }
  // ---- unordered access views cleared ----
  D3D11_TEXTURE2D_DESC ud = {32, 32, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, 0, 0};
  ID3D11Texture2D *utex; check(ID3D11Device_CreateTexture2D(dev, &ud, 0, &utex), "CreateTexture2D (unordered)");
  ID3D11UnorderedAccessView *utex_uav; check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)utex, 0, &utex_uav), "CreateUnorderedAccessView (texture)");
  ID3D11ShaderResourceView *utex_srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)utex, 0, &utex_srv), "CreateShaderResourceView (unordered)");
  const float ufill[4] = {0.25f, 0.5f, 0.75f, 1};
  ID3D11DeviceContext_ClearUnorderedAccessViewFloat(ctx, utex_uav, ufill);
  printf("textures: cleared view"); print_sub(dev, ctx, (ID3D11Resource *)utex, 0, 32, 32, "0"); printf("\n");
  D3D11_BUFFER_DESC ubd = {256, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0};
  ID3D11Buffer *ubuf, *ustage; check(ID3D11Device_CreateBuffer(dev, &ubd, 0, &ubuf), "CreateBuffer (unordered)");
  ubd = (D3D11_BUFFER_DESC){256, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
  check(ID3D11Device_CreateBuffer(dev, &ubd, 0, &ustage), "CreateBuffer (staging)");
  D3D11_UNORDERED_ACCESS_VIEW_DESC raw = {DXGI_FORMAT_R32_TYPELESS, D3D11_UAV_DIMENSION_BUFFER}; raw.Buffer.FirstElement = 0; raw.Buffer.NumElements = 64; raw.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
  D3D11_UNORDERED_ACCESS_VIEW_DESC typed = {DXGI_FORMAT_R32G32B32A32_UINT, D3D11_UAV_DIMENSION_BUFFER}; typed.Buffer.FirstElement = 2; typed.Buffer.NumElements = 3;
  D3D11_UNORDERED_ACCESS_VIEW_DESC one = {DXGI_FORMAT_R32_UINT, D3D11_UAV_DIMENSION_BUFFER}; one.Buffer.FirstElement = 40; one.Buffer.NumElements = 20;
  ID3D11UnorderedAccessView *raw_uav, *typed_uav, *one_uav;
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)ubuf, &raw, &raw_uav), "CreateUnorderedAccessView (raw)");
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)ubuf, &typed, &typed_uav), "CreateUnorderedAccessView (typed)");
  check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)ubuf, &one, &one_uav), "CreateUnorderedAccessView (R32)");
  const UINT nine[4] = {9, 9, 9, 9}, four[4] = {1, 2, 3, 4}, seven[4] = {7, 0, 0, 0};
  ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, raw_uav, nine);
  ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, typed_uav, four);
  ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, one_uav, seven);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)ustage, (ID3D11Resource *)ubuf);
  D3D11_MAPPED_SUBRESOURCE um; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)ustage, 0, D3D11_MAP_READ, 0, &um), "Map (staging buffer)");
  printf("textures: cleared buffer"); for (int i = 0; i < 64; i++) printf(" %u", ((const unsigned *)um.pData)[i]); printf("\n");
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)ustage, 0);

  // ---- the quads ----
  TexVertex tv[4 * 14]; int n = 0;
  for (int s = 0; s < 3; s++) quad(tv + 4 * n++, 20 + 100 * s, 16, 100 + 100 * s, 96, (float)s);        // slices
  for (int f = 0; f < 6; f++) quad(tv + 4 * n++, 14 + 50 * f, 112, 54 + 50 * f, 152, (float)f);         // faces
  for (int m = 0; m < 4; m++) quad(tv + 4 * n++, 14 + 50 * m, 176, 54 + 50 * m, 216, (float)m);         // levels 0 to 3
  quad(tv + 4 * n++, 264, 176, 304, 216, 0);                                                              // the cleared view
  D3D11_BUFFER_DESC bd = {sizeof tv, D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
  D3D11_SUBRESOURCE_DATA init = {tv, 0, 0};
  ID3D11Buffer *tvb; check(ID3D11Device_CreateBuffer(dev, &bd, &init, &tvb), "CreateBuffer");
#define QUAD(x0, y0, x1, y1, r, g, b, a) {x0, y1, r, g, b, a}, {x1, y1, r, g, b, a}, {x0, y0, r, g, b, a}, {x1, y0, r, g, b, a}
  const ColorVertex cv[] = {QUAD(-0.5f, -0.5f, 0.5f, 0.5f, 0.1f, 0.9f, 0.2f, 1), QUAD(-1, 0, 0, 1, 0.9f, 0.1f, 0.1f, 1)};
  bd.ByteWidth = sizeof cv; init.pSysMem = cv;
  ID3D11Buffer *cvb; check(ID3D11Device_CreateBuffer(dev, &bd, &init, &cvb), "CreateBuffer");
  bd = (D3D11_BUFFER_DESC){16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
  ID3D11Buffer *cb; check(ID3D11Device_CreateBuffer(dev, &bd, 0, &cb), "CreateBuffer (constants)");
  const unsigned short idx[4] = {0, 1, 2, 3}; bd = (D3D11_BUFFER_DESC){sizeof idx, D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0}; init.pSysMem = idx;
  ID3D11Buffer *ib; check(ID3D11Device_CreateBuffer(dev, &bd, &init, &ib), "CreateBuffer (indices)");
  D3D11_DEPTH_STENCIL_DESC dsd = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS, FALSE, 0xFF, 0xFF,
    {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS}, {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS}};
  ID3D11DepthStencilState *less; check(ID3D11Device_CreateDepthStencilState(dev, &dsd, &less), "CreateDepthStencilState");
  D3D11_RASTERIZER_DESC rsd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
  ID3D11RasterizerState *nocull; check(ID3D11Device_CreateRasterizerState(dev, &rsd, &nocull), "CreateRasterizerState");
  D3D11_BLEND_DESC bld = {0}; bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  ID3D11BlendState *opaque; check(ID3D11Device_CreateBlendState(dev, &bld, &opaque), "CreateBlendState");

  for (int f = 0; f < frames; f++) {
    pump();
    UINT cstride = 24, tstride = 20, offset = 0;
    ID3D11ShaderResourceView *none[3] = {0, 0, 0};
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 3, none);
    // the slices: 0 cleared; 1 cleared, a quad through the depth test of the depth array's slice 1; 2 by boxes
    const float red[4] = {0.8f, 0.2f, 0.2f, 1}, dark[4] = {0.1f, 0.1f, 0.1f, 1}, white[4] = {1, 1, 1, 1};
    ID3D11DeviceContext_ClearRenderTargetView(ctx, slice_rtv[0], red);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, slice_rtv[1], dark);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, slice_dsv[0], D3D11_CLEAR_DEPTH, 0, 0);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, slice_dsv[1], D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &slice_rtv[1], slice_dsv[1]);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, less, 0);
    D3D11_VIEWPORT vp = {0, 0, 32, 32, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_IASetInputLayout(ctx, cil);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &cvb, &cstride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(ctx, cvs, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, colps, 0, 0);
    ID3D11DeviceContext_Draw(ctx, 4, 0);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);
    unsigned yellow[16 * 32]; for (int i = 0; i < 16 * 32; i++) yellow[i] = 0xFF00E6E6u;
    D3D11_BOX left = {0, 0, 0, 16, 32, 1}, mid = {8, 0, 0, 24, 32, 1};
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)arr, 2, &left, yellow, 64, 0);
    ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)arr, 2, 16, 0, 0, (ID3D11Resource *)arr, 1, &mid);
    // the faces: 3 cleared white, a red quad in 4's top-left quarter
    ID3D11DeviceContext_ClearRenderTargetView(ctx, face_rtv[0], white);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &face_rtv[1], 0);
    D3D11_VIEWPORT fvp = {0, 0, 8, 8, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &fvp);
    ID3D11DeviceContext_Draw(ctx, 4, 4);

    // into the back buffer
    const float grey[4] = {0.3f, 0.3f, 0.35f, 1};
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, grey);
    D3D11_VIEWPORT bvp = {0, 0, W, H, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &bvp);
    ID3D11DeviceContext_IASetInputLayout(ctx, til);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &tvb, &tstride, &offset);
    ID3D11DeviceContext_VSSetShader(ctx, tvs, 0, 0);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &point);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &arr_srv);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 1, 1, &cube_srv);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 2, 1, &mipped_srv);
    ID3D11DeviceContext_PSSetShader(ctx, aps, 0, 0);
    for (int i = 0; i < 3; i++) ID3D11DeviceContext_Draw(ctx, 4, 4 * i);
    ID3D11DeviceContext_PSSetShader(ctx, cps, 0, 0);
    for (int i = 3; i < 9; i++) ID3D11DeviceContext_Draw(ctx, 4, 4 * i);
    ID3D11DeviceContext_PSSetShader(ctx, lps, 0, 0);
    for (int i = 9; i < 13; i++) ID3D11DeviceContext_Draw(ctx, 4, 4 * i);

    // the state, read back, cleared and set again; then the last quad
    ID3D11DeviceContext_PSSetShaderResources(ctx, 2, 1, &utex_srv);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
    const float factor[4] = {0.5f, 0.25f, 1, 1};
    ID3D11DeviceContext_OMSetBlendState(ctx, opaque, factor, 0xFFFFFF0Fu);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, less, 3);
    ID3D11DeviceContext_RSSetState(ctx, nocull);
    D3D11_RECT cut = {0, 0, W, H}; ID3D11DeviceContext_RSSetScissorRects(ctx, 1, &cut);
    ID3D11InputLayout *s_il; ID3D11Buffer *s_vb, *s_ib, *s_cb; UINT s_stride, s_offset, s_iboff; DXGI_FORMAT s_ibf; D3D11_PRIMITIVE_TOPOLOGY s_topo;
    ID3D11VertexShader *s_vs; ID3D11PixelShader *s_ps; ID3D11ShaderResourceView *s_srv; ID3D11SamplerState *s_smp;
    ID3D11RenderTargetView *s_rtv[2]; ID3D11DepthStencilView *s_dsv; ID3D11BlendState *s_blend; float s_factor[4]; UINT s_mask, s_ref, s_nvp = 4, s_nsc = 0;
    ID3D11DepthStencilState *s_depth; ID3D11RasterizerState *s_rast; D3D11_VIEWPORT s_vp[4]; D3D11_RECT s_sc[1];
    ID3D11DeviceContext_IAGetInputLayout(ctx, &s_il);
    ID3D11DeviceContext_IAGetVertexBuffers(ctx, 0, 1, &s_vb, &s_stride, &s_offset);
    ID3D11DeviceContext_IAGetIndexBuffer(ctx, &s_ib, &s_ibf, &s_iboff);
    ID3D11DeviceContext_IAGetPrimitiveTopology(ctx, &s_topo);
    ID3D11DeviceContext_VSGetShader(ctx, &s_vs, 0, 0);
    ID3D11DeviceContext_PSGetShader(ctx, &s_ps, 0, 0);
    ID3D11DeviceContext_VSGetConstantBuffers(ctx, 0, 1, &s_cb);
    ID3D11DeviceContext_PSGetShaderResources(ctx, 2, 1, &s_srv);
    ID3D11DeviceContext_PSGetSamplers(ctx, 0, 1, &s_smp);
    ID3D11DeviceContext_OMGetRenderTargets(ctx, 2, s_rtv, &s_dsv);
    ID3D11DeviceContext_OMGetBlendState(ctx, &s_blend, s_factor, &s_mask);
    ID3D11DeviceContext_OMGetDepthStencilState(ctx, &s_depth, &s_ref);
    ID3D11DeviceContext_RSGetState(ctx, &s_rast);
    ID3D11DeviceContext_RSGetViewports(ctx, &s_nvp, s_vp);
    ID3D11DeviceContext_RSGetScissorRects(ctx, &s_nsc, 0);
    int same = 0, all = 15;
    same += s_il == til; same += s_vb == tvb && s_stride == 20 && s_offset == 0; same += s_ib == ib && s_ibf == DXGI_FORMAT_R16_UINT && s_iboff == 0;
    same += s_topo == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP; same += s_vs == tvs; same += s_ps == lps; same += s_cb == cb; same += s_srv == utex_srv; same += s_smp == point;
    same += s_rtv[0] == rtv && s_rtv[1] == 0 && s_dsv == 0; same += s_blend == opaque && !memcmp(s_factor, factor, 16) && s_mask == 0xFFFFFF0Fu;
    same += s_depth == less && s_ref == 3; same += s_rast == nocull; same += s_vp[0].Width == W && s_vp[0].Height == H && s_vp[1].Width == 0; same += s_nsc == 1;
    if (f == 0) printf("textures: state read back: %d of %d\n", same, all);
    ID3D11DeviceContext_ClearState(ctx);
    ID3D11DeviceContext_IASetInputLayout(ctx, s_il); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &s_vb, &s_stride, &s_offset);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, s_ib, s_ibf, s_iboff); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, s_topo);
    ID3D11DeviceContext_VSSetShader(ctx, s_vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, s_ps, 0, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &s_cb);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 2, 1, &s_srv); ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &s_smp);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, s_rtv, s_dsv); ID3D11DeviceContext_OMSetBlendState(ctx, s_blend, s_factor, s_mask);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, s_depth, s_ref); ID3D11DeviceContext_RSSetState(ctx, s_rast); ID3D11DeviceContext_RSSetViewports(ctx, s_nvp, s_vp);
    ID3D11InputLayout_Release(s_il); ID3D11Buffer_Release(s_vb); ID3D11Buffer_Release(s_ib); ID3D11Buffer_Release(s_cb); ID3D11VertexShader_Release(s_vs); ID3D11PixelShader_Release(s_ps);
    ID3D11ShaderResourceView_Release(s_srv); ID3D11SamplerState_Release(s_smp); ID3D11RenderTargetView_Release(s_rtv[0]); ID3D11BlendState_Release(s_blend);
    ID3D11DepthStencilState_Release(s_depth); ID3D11RasterizerState_Release(s_rast);
    ID3D11DeviceContext_DrawIndexed(ctx, 4, 0, 52);
    if (save && f == frames - 1) read_back(dev, ctx, back, "textures", 1);
    check(IDXGISwapChain_Present(sc, 1, 0), "Present");
  }
  printf("textures: %d frames\n", frames);
  fflush(stdout);
  ExitProcess(0);
}
