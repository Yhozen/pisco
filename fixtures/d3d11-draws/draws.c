// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-draws/draws.c: the draws of a Direct3D 11 game of 2016 (its first level) that WebGPU refused as the
// back end first gave them, and their neighbours, as a 32-bit Windows program of our own. Its shaders are written
// here (../d3d11-many/sm4.h): no shader compiler, no game file. Each part draws into small targets of its own every
// frame; after the last frame they are read back and printed (the lines with " gpu ": Node's null back end draws
// nothing). expected.txt has what Direct3D 11 makes of them, and below is why.
//
// 1. Targets and depth. WebGPU draws a pipeline only in a pass with the same colour targets, and a target the
//    fragment shader has no output for must have a write mask of 0. Each case has a colour target cleared to K and a
//    depth buffer cleared to 1; it draws over the left half at depth 0.5, then a probe draws green over the whole
//    target at depth 0.6 with the default depth test (less). So the left half shows what the case wrote into the
//    colour target, and whether it wrote the depth (where it did, the probe fails); the right half is green.
//    - no pixel shader, an R11G11B10_FLOAT target bound (the game's: a depth pass over its scene's target): left K
//    - no pixel shader, an R8G8B8A8_UNORM target bound: left K
//    - no pixel shader and no target (a depth-only pass): left K
//    - a pixel shader with no output: left K
//    - a pixel shader that writes red, under a blend state whose write mask is 0: left K
//    - two targets, a pixel shader that writes the first only (red): the first left red, the second K. (A target the
//      shader has no output for keeps its texels: what the hardware does. Direct3D 11's specification leaves them
//      undefined)
//    - one target, a pixel shader that writes two (red, blue): left red (the second output goes nowhere)
//    - three targets of three formats (R8G8B8A8_UNORM, R32_FLOAT, R16G16_FLOAT), three outputs: each its own
//    - targets 0 and 2 bound and 1 empty, three outputs (red, yellow, blue): left red and blue
//    - target 0 empty, a depth buffer, a pixel shader that writes red: no colour, the depth only: left K
//    Five targets of R16G16B16A16_FLOAT (five_targets, once, before the frames), 40 bytes a pixel. A WebGPU device draws
//    into 32 bytes unless it is asked for more (maxColorAttachmentBytesPerSample). Target n gets (n, 1/2, n / 8, 1).
//    Clears of one half (half_clears, once, before the frames). ClearDepthStencilView clears the depth, the stencil or
//    both. A copy between the clear and the next draw makes the back end run the clear as a pass of its own, and that
//    pass must load the half that is not cleared. The left half gets depth 0.5 and stencil 1; the probe is at 0.6:
//    - the stencil alone, from 1 to 0, then the probe where the stencil is 0: the left half fails the depth test and
//      is left K, the right half is green
//    - the depth alone, to 1, then the probe where the stencil is 1: the left half is green, the right half K
//    A clear and then a read (cleared_then_read, once, before the frames). A texture is cleared and then sampled, with
//    no draw into it between, as a game does with a layer it has nothing to draw into: the draw reads the clear's
//    colour, not what the texture held before.
//    - 1, copied from (that clear is made), then 0.2, then sampled: 51
//    - 0.4 and sampled, through the same bindings: 102
//    - 0.6 between two draws into one target (their pass is open at the clear, and the second draw has the first one's
//      pipeline, bindings and groups): 102 on the left, 153 on the right
//    - a depth buffer cleared to 1 and sampled, then to 0.8 and sampled: 255, 204
// 2. Comparisons. WebGPU compares only against a texture of a depth format; Direct3D 11 also against R32_FLOAT and
//    R16_UNORM. A shadow map of 2 x 1 texels, 0.25 and 0.75, is compared with 0.5 (less-equal: a texel passes when
//    0.5 <= it), at v = 0.5 and:
//    - u = 0.25, point: the left texel fails, 0
//    - u = 0.75, point: the right texel passes, 1
//    - u = 0.5, linear (PCF): half of each, 0.5
//    - u = 0.375, linear: three quarters of the left texel and a quarter of the right, 0.25
//    - u = 0.5, linear, sample_c_lz (level 0): 0.5
//    - u = 0.75 sampled without comparison by another shader in the same frame: the texel itself, 0.75
//    From seven maps: an R32_FLOAT target and an R32_TYPELESS one drawn through R32_FLOAT views (the game's is a
//    1024 x 1024 R32_FLOAT target), an R32_FLOAT texture written by UpdateSubresource, an R16_UNORM target, and
//    three depth buffers drawn by a depth-only pass and read through float views: R24G8_TYPELESS
//    (R24_UNORM_X8_TYPELESS), R32_TYPELESS (R32_FLOAT) and R16_TYPELESS (R16_UNORM). Every frame but the last writes
//    the two texels the other way round, so a copy kept from an earlier frame gives other numbers.
//    The R16_UNORM target is read without comparison by `ld` (the texel at x = 1), not sampled: WebGPU cannot filter
//    its r16unorm (an R16_UNORM texture sampled through a filtering sampler is not drawn yet).
// 3. Blending. WebGPU blends into 32-bit float targets only with its feature float32-blendable; Direct3D 11 always.
//    R32_FLOAT, R16_FLOAT, R32G32_FLOAT and R32G32B32A32_FLOAT targets are cleared to (0.25, 0.5, 0.75, 1) and
//    (0.5, 0.25, 0.125, 0.5) is added (ONE + ONE): (0.75, 0.75, 0.875, 1.5), as many channels as the format has.
//    Blend factors (blend_factors, once, before the frames): green times the factor, of 0.2 and then of 0.6 in one pass that
//    a draw without blending began, and of the same 0.6 in the next pass: 51, 153, 153.
//    Constants one after another (constants_in_turn, once, before the frames): 4 times a constant buffer is made, a draw
//    writes its red, it is let go and four frames are shown. One with memory of its own (it may be clamped, so it is in no
//    slab) comes where the one before was, at the same address: 10, 20, 30, 40, each its own.
// 4. Another thread. Direct3D 11's objects may be let go on any thread; the immediate context's words are the drawing
//    thread's. While a second thread makes a buffer and lets go of it, over and over, 2,000 draws each add 1 to a
//    1 x 1 R16_FLOAT target (ONE + ONE: every sum to 2,048 is exact in 16 bits), each with another pipeline state
//    than the one before (two pixel shaders that write 1, in turn): 2000.0. (The runtime flushed the context from
//    the thread that let go: a draw being said then lost its pipeline state to the batch before, and was skipped)
// 5. Patches. A draw of a list of patches (topologies 33 to 64) is for a hull and a domain shader, which WebGPU does not
//    have. It is left out and counted; as triangles it would show the control points. Each target of part 3 gets the
//    same colour added twice more by such draws, of 1 and of 32 control points: its numbers stay.
// 6. R11G11B10_FLOAT, which WebGPU draws into with its feature rg11b10ufloat-renderable. An 8 x 8 texture with four
//    levels: the left half is drawn (1, 0.5, 0.25), the right (0.5, 0.25, 2), and part 3's colour is added (ONE + ONE):
//    (1.5, 0.75, 0.375) and (1, 0.5, 2.125). GenerateMips: level 1 has the same halves, level 3 (one texel) their
//    mean, (1.25, 0.625, 1.25). Another is resolved from a target of 4 samples, and a third, which has an unordered
//    access view only, is cleared through it. Every number is exact in the format.
// 7. Eleven buffers. A vertex shader reads 11 structured buffers, one more than Chrome's adapters let a stage have: the
//    one of 72-byte elements goes through a texture, a copy of its view. Its element e holds 100 + e in its third word
//    and e in its last; the view is elements 32 to 35 of 40. A target each:
//    - element 1 of the view: 133 and 33, and 10, the sum of the ten others' ones
//    - element 4, past the view's end (the buffer has one there): zeros
//    - element 2^31, whose byte offset is 0 in 32 bits: zeros
//    - element 1 after UpdateSubresource: 233 and 133, then once more
//    - element 1 after a copy on the GPU (CopySubresourceRegion): 333 and 233
//    - element 950 of a view of all 1,000, past its first 65,536 bytes: 1250 and 1150
//    So 4 copies a frame, one for each time the bytes changed and one of the other view.
//    - and with no pixel shader, a colour target and a depth buffer bound (a depth pass of meshes whose vertex shader
//      reads buffers): a case as in 1, the left half K, its depth written. The pipeline's fragment stage is then the
//      back end's own, with no binding; the vertex shader's buffers are asked of every stage
//    Then views of another buffer of the same elements, one a target (`rows`): the texture has rows of 65,536 bytes, and
//    the page copies whole ones straight from the buffer where the view begins at a multiple of 16 bytes.
//    - 72,000 bytes at byte 0: a row and a part of one
//    - 72,000 bytes at byte 2,304, a multiple of 16
//    - 72,000 bytes at byte 72, which is not
//    - 288 bytes at byte 2,304: less than a row
//    - 589,824 bytes at byte 0: 9 rows, nothing over
//    Each is read three times a frame: after UpdateSubresource, after another, after a copy on the GPU. Element e of the
//    buffer then holds 10000, 20000 or 30000 more than e in its third word, and a half more than that in its last. Read
//    are the view's first element, its 911th (its two words are in two rows; of the small view the second), its last and
//    the one after (zeros; the buffer has one there). So 15 copies a frame more.
// 8. Depth clipping (DepthClipEnable), which a sun's shadow map is drawn without. A red quad covers the left half of a
//    target cleared to K, at depth -0.5 (before the near plane) or 1.5 (past the far one), over a depth buffer cleared
//    to 1. Without clipping it is drawn, its depth clamped to 0 or 1. Before the near plane the probe of part 1 follows:
//    it fails on the left half, whose depth is 0 (red), and with clipping draws all of it (green). Past the far plane,
//    drawn with the depth test ALWAYS and no probe: red, and with clipping K.
// --frames N (default 4). `draws.exe bench [<elements> <copies>]` (default 152917 12) prints only the time on the GPU of
// a frame that so often writes an element of a buffer on the GPU and draws with a view of so many through a texture.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../d3d11-many/sm4.h"
#include "pull.h"   // (pull.asm: build.sh)

enum { OP_LD = 45, OP_SAMPLE_C = 70, OP_SAMPLE_C_LZ = 71 };
#define MODE_COMPARISON (1u << 11)   // dcl_sampler's mode
#define W 64
#define H 64
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("draws: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
// 4.'s other thread: buffers made and let go of until `stop`
static volatile LONG stop, let_go;
static DWORD WINAPI letting_go(LPVOID unused) {
  (void)unused;
  D3D11_BUFFER_DESC d = {0}; d.ByteWidth = 256; d.BindFlags = D3D11_BIND_VERTEX_BUFFER; d.Usage = D3D11_USAGE_DEFAULT;
  while (!stop) { ID3D11Buffer *b = 0; if (SUCCEEDED(ID3D11Device_CreateBuffer(dev, &d, 0, &b))) { ID3D11Buffer_Release(b); InterlockedIncrement(&let_go); } }
  return 0;
}

// ---- the shaders ----
static const Sig vs_in[] = {{"POSITION", 0, 0, 0, 7, 7}, {"TEXCOORD", 0, 0, 1, 3, 3}};
static const Sig vs_out[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"TEXCOORD", 0, 0, 1, 3, 3}};
static const Sig ps_in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"TEXCOORD", 0, 0, 1, 3, 0}};
static const Sig ps_out[] = {{"SV_Target", 0, 0, 0, 15, 15}, {"SV_Target", 1, 0, 1, 15, 15}, {"SV_Target", 2, 0, 2, 15, 15}, {"SV_Target", 3, 0, 3, 15, 15}, {"SV_Target", 4, 0, 4, 15, 15}};
static unsigned char vs_code[2048];
static unsigned vs_size;
// the vertex's position (x, y, depth), its texture coordinate
static ID3D11VertexShader *make_vs(void) {
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_input(&s, 0, 7); sm4_dcl_input(&s, 1, 3);
  sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 3);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 7); sm4_src(&s, T_IN, 0, SWZ(0, 1, 2, 2));
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 8); sm4_imm4(&s, 0, 0, 0, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 1, 3); sm4_src(&s, T_IN, 1, XYXX);
  sm4_op(&s, OP_RET); sm4_end(&s);
  vs_size = dxbc_build(vs_code, vs_in, 2, vs_out, 2, &s);
  ID3D11VertexShader *v; check(ID3D11Device_CreateVertexShader(dev, vs_code, vs_size, 0, &v), "CreateVertexShader");
  return v;
}
static int pixel_shaders;
static ID3D11PixelShader *pixel_shader(const Sm4 *s, unsigned outputs) {
  static unsigned char code[4096]; unsigned n = dxbc_build(code, ps_in, 2, ps_out, outputs, s);
  ID3D11PixelShader *p; check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &p), "CreatePixelShader");
  pixel_shaders++;
  return p;
}
// n outputs (0 to 5), each a colour
static ID3D11PixelShader *ps_colours(unsigned n, const float (*c)[4]) {
  Sm4 s; sm4_begin(&s, 0);
  for (unsigned i = 0; i < n; i++) sm4_dcl_output(&s, i, 15);
  for (unsigned i = 0; i < n; i++) { sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, i, 15); sm4_imm4(&s, c[i][0], c[i][1], c[i][2], c[i][3]); }
  sm4_op(&s, OP_RET); sm4_end(&s);
  return pixel_shader(&s, n);
}
static ID3D11PixelShader *ps_colour(float r, float g, float b, float a) { const float c[1][4] = {{r, g, b, a}}; return ps_colours(1, c); }
// t0 through s0 at (u, 0.5): compared with 0.5 (op: sample_c or sample_c_lz, s0 a comparison sampler), or sampled
// (op: sample); the result in all four channels
static ID3D11PixelShader *ps_sample(unsigned op, float u) {
  Sm4 s; sm4_begin(&s, 0);
  sm4_op(&s, DCL_SAMPLER | (op == OP_SAMPLE ? 0 : MODE_COMPARISON)); sm4_reg(&s, T_SAMPLER, 0);
  sm4_dcl_texture2d(&s, 0); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, op); sm4_dst(&s, T_TEMP, 0, 1); sm4_imm4(&s, u, 0.5f, 0, 0); sm4_src(&s, T_TEXTURE, 0, SWZ(0, 0, 0, 0)); sm4_reg(&s, T_SAMPLER, 0);
  if (op != OP_SAMPLE) sm4_imm1(&s, 0.5f);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_RET); sm4_end(&s);
  return pixel_shader(&s, 1);
}
// t0's texel (1, 0) of level 0 (ld), in all four channels
static ID3D11PixelShader *ps_load(void) {
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_texture2d(&s, 0); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_LD); sm4_dst(&s, T_TEMP, 0, 1); sm4_word(&s, 0x00004002u); sm4_word(&s, 1); sm4_word(&s, 0); sm4_word(&s, 0); sm4_word(&s, 0); sm4_src(&s, T_TEXTURE, 0, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, SWZ(0, 0, 0, 0));
  sm4_op(&s, OP_RET); sm4_end(&s);
  return pixel_shader(&s, 1);
}

// ---- what is drawn with ----
// quads as strips of four vertices: (x, y, depth, u, v)
enum { Q_CASE, Q_PROBE, Q_RIGHT_HI, Q_RIGHT_LO, Q_ALL, Q_NEAR, Q_FAR, QUADS };
static float quads[QUADS][4][5];
static void quad(int q, float x0, float x1, float z) {
  const float c[4][2] = {{x0, 1}, {x1, 1}, {x0, -1}, {x1, -1}};
  for (int i = 0; i < 4; i++) { quads[q][i][0] = c[i][0]; quads[q][i][1] = c[i][1]; quads[q][i][2] = z; quads[q][i][3] = (c[i][0] + 1) / 2; quads[q][i][4] = (1 - c[i][1]) / 2; }
}
static void draw(int q) { ID3D11DeviceContext_Draw(ctx, 4, 4 * q); }
static void viewport_at(float x, float y, float w, float h) { D3D11_VIEWPORT v = {x, y, w, h, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v); }
static ID3D11Texture2D *texture(UINT w, UINT h, DXGI_FORMAT format, UINT bind) {
  D3D11_TEXTURE2D_DESC d = {0}; d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = format; d.SampleDesc.Count = 1; d.BindFlags = bind;
  ID3D11Texture2D *t; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &t), "CreateTexture2D");
  return t;
}
static ID3D11RenderTargetView *rtv_of(ID3D11Texture2D *t, DXGI_FORMAT f) {
  D3D11_RENDER_TARGET_VIEW_DESC d = {0}; d.Format = f; d.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
  ID3D11RenderTargetView *v; check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, &d, &v), "CreateRenderTargetView");
  return v;
}
static ID3D11DepthStencilView *dsv_of(ID3D11Texture2D *t, DXGI_FORMAT f) {
  D3D11_DEPTH_STENCIL_VIEW_DESC d = {0}; d.Format = f; d.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
  ID3D11DepthStencilView *v; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)t, &d, &v), "CreateDepthStencilView");
  return v;
}
static ID3D11ShaderResourceView *srv_of(ID3D11Texture2D *t, DXGI_FORMAT f) {
  D3D11_SHADER_RESOURCE_VIEW_DESC d = {0}; d.Format = f; d.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; d.Texture2D.MipLevels = 1;
  ID3D11ShaderResourceView *v; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &d, &v), "CreateShaderResourceView");
  return v;
}
static ID3D11SamplerState *sampler(D3D11_FILTER filter) {
  D3D11_SAMPLER_DESC d = {0}; d.Filter = filter; d.AddressU = d.AddressV = d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; d.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; d.MaxLOD = D3D11_FLOAT32_MAX;
  ID3D11SamplerState *s; check(ID3D11Device_CreateSamplerState(dev, &d, &s), "CreateSamplerState");
  return s;
}
// texel (x, y) of a texture's level, `bytes` long; of its first level
static void read_level(ID3D11Texture2D *t, UINT level, UINT x, UINT y, void *out, UINT bytes) {
  D3D11_TEXTURE2D_DESC d; ID3D11Texture2D *s; D3D11_MAPPED_SUBRESOURCE m;
  ID3D11Texture2D_GetDesc(t, &d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
  check(ID3D11Device_CreateTexture2D(dev, &d, 0, &s), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)s, (ID3D11Resource *)t);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s, level, D3D11_MAP_READ, 0, &m), "Map (staging)");
  memcpy(out, (const unsigned char *)m.pData + y * m.RowPitch + x * bytes, bytes);
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s, level); ID3D11Texture2D_Release(s);
}
static void read_texel(ID3D11Texture2D *t, UINT x, UINT y, void *out, UINT bytes) { read_level(t, 0, x, y, out, bytes); }
static float half(unsigned short h) {
  unsigned e = h >> 10 & 31, m = h & 1023; float v = e ? (float)(1024 + m) / 1024 * (float)(1 << e) / 32768 : (float)m / 1024 / 16384;
  return h & 0x8000 ? -v : v;
}
// a float of `mb` mantissa bits and 5 exponent bits, no sign (R11G11B10_FLOAT's channels)
static float small_float(unsigned bits, unsigned mb) {
  unsigned e = bits >> mb & 31, m = bits & ((1u << mb) - 1);
  return e ? (1 + (float)m / (float)(1u << mb)) * (float)(1 << e) / 32768 : (float)m / (float)(1u << mb) / 16384;
}

// an R11G11B10_FLOAT texel as text
static const char *r11(ID3D11Texture2D *t, UINT level, UINT x, UINT y) {
  static char text[4][40]; static int n; char *s = text[n++ & 3]; unsigned u; read_level(t, level, x, y, &u, 4);
  snprintf(s, 40, "%.3f %.3f %.3f", small_float(u & 2047, 6), small_float(u >> 11 & 2047, 6), small_float(u >> 22, 5)); return s;
}

// ---- 1. targets and depth ----
typedef struct { const char *what; ID3D11Texture2D *t[3]; ID3D11RenderTargetView *rtv[3]; UINT n; int with_rtv[3]; ID3D11PixelShader *ps; ID3D11BlendState *blend; } Case;
static ID3D11PixelShader *green;
static ID3D11DepthStencilView *depth4;
static void draw_case(const Case *c, const float k[4]) {
  ID3D11RenderTargetView *rtvs[3] = {0};
  for (UINT i = 0; i < 3; i++) if (c->rtv[i]) ID3D11DeviceContext_ClearRenderTargetView(ctx, c->rtv[i], k);
  ID3D11DeviceContext_ClearDepthStencilView(ctx, depth4, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
  for (UINT i = 0; i < c->n; i++) rtvs[i] = c->with_rtv[i] ? c->rtv[i] : 0;
  ID3D11DeviceContext_OMSetRenderTargets(ctx, c->n, c->n ? rtvs : 0, depth4);
  if (c->blend) ID3D11DeviceContext_OMSetBlendState(ctx, c->blend, 0, 0xFFFFFFFFu);
  ID3D11DeviceContext_PSSetShader(ctx, c->ps, 0, 0); draw(Q_CASE);
  ID3D11DeviceContext_OMSetBlendState(ctx, 0, 0, 0xFFFFFFFFu);
  // the probe, into the first target
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &c->rtv[0], depth4);
  ID3D11DeviceContext_PSSetShader(ctx, green, 0, 0); draw(Q_PROBE);
}

// ---- clears of one half ----
// (all of it is here: two passes over a 4 x 4 target, once, before the frames; the pixel shader is `green`)
static ID3D11DepthStencilState *stencil_state(D3D11_COMPARISON_FUNC func, D3D11_STENCIL_OP pass) {
  D3D11_DEPTH_STENCIL_DESC d = {0}; d.DepthEnable = d.StencilEnable = TRUE; d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; d.DepthFunc = D3D11_COMPARISON_LESS; d.StencilReadMask = d.StencilWriteMask = 255;
  d.FrontFace.StencilFunc = func; d.FrontFace.StencilPassOp = pass; d.FrontFace.StencilFailOp = d.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP; d.BackFace = d.FrontFace;
  ID3D11DepthStencilState *s; check(ID3D11Device_CreateDepthStencilState(dev, &d, &s), "CreateDepthStencilState (stencil)");
  return s;
}
static void half_clears(void) {
  static const float k[4] = {0.2f, 0.4f, 0.6f, 1};
  static const char *const what[2] = {"the stencil alone", "the depth alone"};
  ID3D11Texture2D *t = texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET), *ds = texture(4, 4, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL);
  ID3D11RenderTargetView *rtv = rtv_of(t, DXGI_FORMAT_R8G8B8A8_UNORM); ID3D11DepthStencilView *dsv = dsv_of(ds, DXGI_FORMAT_D24_UNORM_S8_UINT);
  ID3D11DepthStencilState *put = stencil_state(D3D11_COMPARISON_ALWAYS, D3D11_STENCIL_OP_REPLACE), *equal = stencil_state(D3D11_COMPARISON_EQUAL, D3D11_STENCIL_OP_KEEP);
  viewport_at(0, 0, 4, 4);
  for (int c = 0; c < 2; c++) {
    unsigned char b[2][4], other[4];
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, k);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, c ? 0 : 1);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, put, 1); ID3D11DeviceContext_PSSetShader(ctx, 0, 0, 0); draw(Q_CASE);   // (the left half: depth 0.5, stencil 1)
    ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, c ? D3D11_CLEAR_DEPTH : D3D11_CLEAR_STENCIL, 1, 0);
    read_texel(t, 0, 0, other, 4);   // (a copy: the clear is made before it, not by the pass of the next draw)
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, equal, c ? 1 : 0); ID3D11DeviceContext_PSSetShader(ctx, green, 0, 0); draw(Q_PROBE);
    for (int side = 0; side < 2; side++) read_texel(t, side ? 3 : 0, 1, b[side], 4);
    printf("draws: gpu cleared: %s: %u %u %u %u, %u %u %u %u\n", what[c], b[0][0], b[0][1], b[0][2], b[0][3], b[1][0], b[1][1], b[1][2], b[1][3]);
  }
  ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);
}
static void blend_factors(void) {
  static const float black[4] = {0, 0, 0, 1}, f[2][4] = {{0.2f, 0.2f, 0.2f, 0.2f}, {0.6f, 0.6f, 0.6f, 0.6f}}; unsigned char b[2][2][4];
  D3D11_BLEND_DESC d = {0}; d.RenderTarget[0].BlendEnable = TRUE; d.RenderTarget[0].SrcBlend = d.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_BLEND_FACTOR; d.RenderTarget[0].DestBlend = d.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
  d.RenderTarget[0].BlendOp = d.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; d.RenderTarget[0].RenderTargetWriteMask = 15; ID3D11BlendState *factor; check(ID3D11Device_CreateBlendState(dev, &d, &factor), "CreateBlendState (a factor)");
  ID3D11Texture2D *t[2]; ID3D11RenderTargetView *rtv[2]; for (int i = 0; i < 2; i++) { t[i] = texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET); rtv[i] = rtv_of(t[i], DXGI_FORMAT_R8G8B8A8_UNORM); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[i], black); }
  viewport_at(0, 0, 4, 4); ID3D11DeviceContext_PSSetShader(ctx, green, 0, 0);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv[0], 0); ID3D11DeviceContext_OMSetBlendState(ctx, 0, 0, ~0u); draw(Q_RIGHT_LO);   // (a draw that blends with nothing begins the pass)
  ID3D11DeviceContext_OMSetBlendState(ctx, factor, f[0], ~0u); draw(Q_CASE); ID3D11DeviceContext_OMSetBlendState(ctx, factor, f[1], ~0u); draw(Q_RIGHT_LO);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv[1], 0); draw(Q_CASE);   // (another pass, the factor as it was)
  ID3D11DeviceContext_OMSetBlendState(ctx, 0, 0, ~0u);
  for (int i = 0; i < 2; i++) for (int side = 0; side < 2; side++) read_texel(t[i], side ? 3 : 0, 1, b[i][side], 4);
  printf("draws: gpu blend factors: 0.2 and 0.6 in one pass: %u, %u; 0.6 in the next: %u, %u\n", b[0][0][1], b[0][1][1], b[1][0][1], b[1][1][1]);
}
// b0's first four floats
static ID3D11PixelShader *ps_constant(void) {
  Sm4 s; sm4_begin(&s, 0); sm4_dcl_cb(&s, 0, 1); sm4_dcl_output(&s, 0, 15);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_cb(&s, 0, 0, XYZW); sm4_op(&s, OP_RET); sm4_end(&s);
  return pixel_shader(&s, 1);
}
static void constants_in_turn(ID3D11PixelShader *ps, IDXGISwapChain1 *swap) {
  enum { TURNS = 4 }; unsigned char b[TURNS][4]; ID3D11Buffer *none = 0;
  ID3D11Texture2D *t = texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET); ID3D11RenderTargetView *rtv = rtv_of(t, DXGI_FORMAT_R8G8B8A8_UNORM);
  for (int i = 0; i < TURNS; i++) {
    float c[4] = {(float)(10 * (i + 1)) / 255, 0, 0, 1}; D3D11_SUBRESOURCE_DATA from = {c, 0, 0}; ID3D11Buffer *cb;
    D3D11_BUFFER_DESC d = {16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0, D3D11_RESOURCE_MISC_RESOURCE_CLAMP, 0}; check(ID3D11Device_CreateBuffer(dev, &d, &from, &cb), "CreateBuffer (constants in turn)");
    viewport_at(0, 0, 4, 4); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb); draw(Q_ALL);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &none); ID3D11Buffer_Release(cb);
    for (int f = 0; f < 4; f++) { read_texel(t, 0, 1, b[i], 4); check(IDXGISwapChain1_Present(swap, 1, 0), "Present"); }   // (its memory is free once the GPU has shown two more)
  }
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0);
  printf("draws: gpu constants in turn:"); for (int i = 0; i < TURNS; i++) printf(" %u", b[i][0]); printf("\n");
}
static void five_targets(ID3D11PixelShader *ps) {
  ID3D11Texture2D *t[5]; ID3D11RenderTargetView *rtv[5]; static const float none[4] = {0};
  for (int i = 0; i < 5; i++) { t[i] = texture(4, 4, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET); rtv[i] = rtv_of(t[i], DXGI_FORMAT_R16G16B16A16_FLOAT); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv[i], none); }
  viewport_at(0, 0, 4, 4); ID3D11DeviceContext_OMSetRenderTargets(ctx, 5, rtv, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); draw(Q_ALL);
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0);
  printf("draws: gpu five targets of R16G16B16A16_FLOAT:");
  for (int i = 0; i < 5; i++) { unsigned short h[4]; read_texel(t[i], 1, 1, h, 8); printf("%s %.3f %.3f %.3f %.3f", i ? "," : "", half(h[0]), half(h[1]), half(h[2]), half(h[3])); }
  printf("\n");
}
static void cleared_then_read(ID3D11PixelShader *load) {
  static const float v[4] = {1, 0.2f, 0.4f, 0.6f}, none[4] = {0}; unsigned char b[2][4]; float c[4];
  ID3D11Texture2D *layer = texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE), *t = texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET), *ds = texture(4, 4, DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
  ID3D11RenderTargetView *layer_rtv = rtv_of(layer, DXGI_FORMAT_R8G8B8A8_UNORM), *rtv = rtv_of(t, DXGI_FORMAT_R8G8B8A8_UNORM); ID3D11DepthStencilView *dsv = dsv_of(ds, DXGI_FORMAT_D32_FLOAT);
  ID3D11ShaderResourceView *srv = srv_of(layer, DXGI_FORMAT_R8G8B8A8_UNORM), *depth_srv = srv_of(ds, DXGI_FORMAT_R32_FLOAT), *null = 0;
#define CLEAR_LAYER(x) (c[0] = c[1] = c[2] = c[3] = (x), ID3D11DeviceContext_ClearRenderTargetView(ctx, layer_rtv, c))
  viewport_at(0, 0, 4, 4); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, none);
  ID3D11DeviceContext_PSSetShader(ctx, load, 0, 0); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv);
  CLEAR_LAYER(v[0]); read_texel(layer, 0, 0, b[0], 4);
  for (int k = 1; k < 3; k++) { CLEAR_LAYER(v[k]); draw(Q_ALL); read_texel(t, 0, 1, b[k - 1], 4); }
  printf("draws: gpu cleared, then read: %u, %u", b[0][0], b[1][0]);
  draw(Q_CASE); CLEAR_LAYER(v[3]); draw(Q_RIGHT_HI); read_texel(t, 0, 1, b[0], 4); read_texel(t, 3, 1, b[1], 4);
  printf("; inside a pass: %u, %u", b[0][0], b[1][0]);
  ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &depth_srv);
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0); draw(Q_ALL); read_texel(t, 0, 1, b[0], 4);
  ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 0.8f, 0); draw(Q_ALL); read_texel(t, 0, 1, b[1], 4);
  printf("; a depth buffer: %u, %u\n", b[0][0], b[1][0]);
  ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &null);
#undef CLEAR_LAYER
}

// 7.'s vertex shader with element e of the view bound, into the target's texel x
static ID3D11Buffer *pull_cb;
static void pull(UINT x, UINT e) {
  const UINT at[4] = {e, 0, 0, 0}; ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)pull_cb, 0, 0, at, 0, 0);
  viewport_at((float)x, 0, 1, 1); draw(Q_ALL);
}
enum { WORDS = 18 };
static ID3D11Buffer *elements_of(UINT n, const void *data) {
  D3D11_BUFFER_DESC b = {4 * WORDS * n, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 * WORDS}; D3D11_SUBRESOURCE_DATA from = {data, 0, 0};
  ID3D11Buffer *made; check(ID3D11Device_CreateBuffer(dev, &b, data ? &from : 0, &made), "CreateBuffer (72-byte elements)"); return made;
}
static ID3D11ShaderResourceView *view_of(ID3D11Buffer *b, UINT first, UINT n) {
  D3D11_SHADER_RESOURCE_VIEW_DESC d = {0}; d.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; d.Buffer.FirstElement = first; d.Buffer.NumElements = n;
  ID3D11ShaderResourceView *v; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)b, &d, &v), "CreateShaderResourceView (72-byte elements)"); return v;
}
static int by_size(const void *a, const void *b) { const double d = *(const double *)a - *(const double *)b; return (d > 0) - (d < 0); }
// (7.'s shaders and its ten other buffers are bound. What the page copies for the draws is between their passes, so
// between the two timestamps: the first pass is before the first of them)
static void bench(UINT n, UINT copies) {
  enum { FRAMES = 60 }; static double ms[FRAMES]; static const float grey[4] = {0.5f, 0.5f, 0.5f, 0.5f}, one[WORDS];
  ID3D11Buffer *all = elements_of(n, 0), *element = elements_of(1, one); ID3D11ShaderResourceView *v = view_of(all, 0, n);
  ID3D11Texture2D *t = texture(64, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET); ID3D11RenderTargetView *rtv = rtv_of(t, DXGI_FORMAT_R32G32B32A32_FLOAT);
  const D3D11_QUERY_DESC td = {D3D11_QUERY_TIMESTAMP, 0}, dd = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}; ID3D11Query *t0, *t1, *dis;
  check(ID3D11Device_CreateQuery(dev, &td, &t0), "CreateQuery"); check(ID3D11Device_CreateQuery(dev, &td, &t1), "CreateQuery"); check(ID3D11Device_CreateQuery(dev, &dd, &dis), "CreateQuery");
  ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &v); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0);
  for (int r = 0; r < 2 * FRAMES; r++) {   // (the first half: until the host has its pipeline)
    ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)dis); ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, grey); pull(0, 0); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t0);
    for (UINT k = 0; k < copies; k++) { ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)all, 0, 4 * WORDS * k, 0, 0, (ID3D11Resource *)element, 0, 0); pull(k % 64, k); }
    ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t1); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)dis);
    UINT64 a = 0, b = 0; D3D11_QUERY_DATA_TIMESTAMP_DISJOINT j = {1, 0};
    while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)dis, &j, sizeof j, 0) == S_FALSE) Sleep(1);
    while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)t0, &a, sizeof a, 0) == S_FALSE) Sleep(1);
    while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)t1, &b, sizeof b, 0) == S_FALSE) Sleep(1);
    ms[r % FRAMES] = (double)(b - a) * 1000 / (double)j.Frequency;
  }
  qsort(ms, FRAMES, sizeof *ms, by_size);
  printf("draws: bench: %u times a frame an element written and a view of %u bytes read through a texture: %.2f ms a frame on the GPU (the median of %d; %.2f to %.2f)\n", copies, 4 * WORDS * n, ms[FRAMES / 2], FRAMES, ms[0], ms[FRAMES - 1]);
}

int main(int argc, char **argv) {
  int frames = 4;
  for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]);

  // ---- the device ----
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11draws";
  RegisterClassA(&wc);
  RECT r = {0, 0, W, H}; AdjustWindowRect(&r, WS_POPUP, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11draws", "draws", WS_POPUP | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
  D3D_FEATURE_LEVEL level = 0;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  IDXGIDevice *xdev; IDXGIAdapter *adapter; IDXGIFactory2 *factory; IDXGISwapChain1 *swap;
  check(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&xdev), "QueryInterface (IDXGIDevice)");
  check(IDXGIDevice_GetAdapter(xdev, &adapter), "GetAdapter");
  check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory), "GetParent (IDXGIFactory2)");
  DXGI_SWAP_CHAIN_DESC1 sd = {0}; sd.Width = W; sd.Height = H; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1;
  check(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)dev, hwnd, &sd, 0, 0, &swap), "CreateSwapChainForHwnd");
  ID3D11Texture2D *back; ID3D11RenderTargetView *back_rtv;
  check(IDXGISwapChain1_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &back_rtv), "CreateRenderTargetView (the back buffer)");
  if (argc > 1 && !strcmp(argv[1], "--leave")) {   // two frames, and the process ends at once: both are shown where there is a GPU, and it ends where there is none
    static const float red[4] = {1, 0, 0, 1}; for (int i = 0; i < 2; i++) { ID3D11DeviceContext_ClearRenderTargetView(ctx, back_rtv, red); check(IDXGISwapChain1_Present(swap, 0, 0), "Present"); }
    printf("draws: left after 2 frames\n"); fflush(stdout); ExitProcess(0);
  }

  // ---- what every part draws with ----
  ID3D11VertexShader *vs = make_vs(); ID3D11InputLayout *layout;
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, elems, 2, vs_code, vs_size, &layout), "CreateInputLayout");
  quad(Q_CASE, -1, 0, 0.5f); quad(Q_PROBE, -1, 1, 0.6f); quad(Q_RIGHT_HI, 0, 1, 0.75f); quad(Q_RIGHT_LO, 0, 1, 0.25f); quad(Q_ALL, -1, 1, 0); quad(Q_NEAR, -1, 0, -0.5f); quad(Q_FAR, -1, 0, 1.5f);
  D3D11_BUFFER_DESC bd = {0}; bd.ByteWidth = sizeof quads; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.Usage = D3D11_USAGE_IMMUTABLE;
  D3D11_SUBRESOURCE_DATA init = {quads, 0, 0}; ID3D11Buffer *vb;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer");
  green = ps_colour(0, 1, 0, 1);

  // ---- 1. targets and depth: 4 x 4 targets ----
  const DXGI_FORMAT RGBA8 = DXGI_FORMAT_R8G8B8A8_UNORM;
  ID3D11Texture2D *ds = texture(4, 4, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL); depth4 = dsv_of(ds, DXGI_FORMAT_D24_UNORM_S8_UINT);
  D3D11_BLEND_DESC bdesc = {0}; bdesc.RenderTarget[0].RenderTargetWriteMask = 0; ID3D11BlendState *mask0;
  check(ID3D11Device_CreateBlendState(dev, &bdesc, &mask0), "CreateBlendState (write mask 0)");
  static const float k[4] = {0.2f, 0.4f, 0.6f, 1}, k11[4] = {0.25f, 0.5f, 0.75f, 1};
  static const float two[2][4] = {{1, 0, 0, 1}, {0, 0, 1, 1}}, three[3][4] = {{1, 0, 0, 1}, {0.75f, 0.5f, 0.25f, 1}, {0.5f, 0.25f, 0.125f, 1}}, rgb[3][4] = {{1, 0, 0, 1}, {1, 1, 0, 1}, {0, 0, 1, 1}};
  ID3D11PixelShader *ps_red = ps_colour(1, 0, 0, 1), *ps_none = ps_colours(0, 0), *ps_two = ps_colours(2, two), *ps_three = ps_colours(3, three), *ps_rgb = ps_colours(3, rgb);
  float five[5][4]; for (int i = 0; i < 5; i++) { five[i][0] = (float)i; five[i][1] = 0.5f; five[i][2] = (float)i / 8; five[i][3] = 1; }
  ID3D11PixelShader *ps_five = ps_colours(5, five);
  enum { C_NO_PS_R11, C_NO_PS, C_DEPTH_ONLY, C_NO_OUTPUT, C_MASK0, C_FEWER, C_MORE, C_MIXED, C_GAP, C_EMPTY0, CASES };
  Case cases[CASES] = {
    [C_NO_PS_R11] = {"no pixel shader, an R11G11B10_FLOAT target bound", .n = 1, .with_rtv = {1}},
    [C_NO_PS] = {"no pixel shader, an R8G8B8A8_UNORM target bound", .n = 1, .with_rtv = {1}},
    [C_DEPTH_ONLY] = {"no pixel shader and no target", .n = 0},
    [C_NO_OUTPUT] = {"a pixel shader with no output", .n = 1, .with_rtv = {1}, .ps = ps_none},
    [C_MASK0] = {"a pixel shader that writes red, write mask 0", .n = 1, .with_rtv = {1}, .ps = ps_red, .blend = mask0},
    [C_FEWER] = {"two targets, a pixel shader that writes the first", .n = 2, .with_rtv = {1, 1}, .ps = ps_red},
    [C_MORE] = {"one target, a pixel shader that writes two", .n = 1, .with_rtv = {1}, .ps = ps_two},
    [C_MIXED] = {"three targets of three formats", .n = 3, .with_rtv = {1, 1, 1}, .ps = ps_three},
    [C_GAP] = {"targets 0 and 2, 1 empty", .n = 3, .with_rtv = {1, 0, 1}, .ps = ps_rgb},
    [C_EMPTY0] = {"target 0 empty, a pixel shader that writes red", .n = 1, .with_rtv = {0}, .ps = ps_red},
  };
  for (int c = 0; c < CASES; c++) {
    UINT n = c == C_FEWER ? 2 : c == C_MIXED || c == C_GAP ? 3 : 1;
    for (UINT i = 0; i < n; i++) {
      DXGI_FORMAT f = c == C_NO_PS_R11 ? DXGI_FORMAT_R11G11B10_FLOAT : c == C_MIXED && i == 1 ? DXGI_FORMAT_R32_FLOAT : c == C_MIXED && i == 2 ? DXGI_FORMAT_R16G16_FLOAT : RGBA8;
      cases[c].t[i] = texture(4, 4, f, D3D11_BIND_RENDER_TARGET); cases[c].rtv[i] = rtv_of(cases[c].t[i], f);
    }
  }

  // ---- 2. comparisons: six maps of 2 x 1 ----
  enum { M_R32F, M_R32_TYPELESS, M_R16, M_R32F_WRITTEN, M_D24, M_D32, M_D16, MAPS };   // (the first three drawn into)
  static const char *const map_name[MAPS] = {"R32_FLOAT target", "R32_TYPELESS target", "R16_UNORM target", "R32_FLOAT written", "R24G8_TYPELESS depth", "R32_TYPELESS depth", "R16_TYPELESS depth"};
  ID3D11Texture2D *maps[MAPS]; ID3D11ShaderResourceView *map_srv[MAPS]; ID3D11RenderTargetView *map_rtv[3]; ID3D11DepthStencilView *map_dsv[3];
  maps[M_R32F] = texture(2, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
  maps[M_R32_TYPELESS] = texture(2, 1, DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
  maps[M_R16] = texture(2, 1, DXGI_FORMAT_R16_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
  maps[M_R32F_WRITTEN] = texture(2, 1, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_SHADER_RESOURCE);
  maps[M_D24] = texture(2, 1, DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
  maps[M_D32] = texture(2, 1, DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
  maps[M_D16] = texture(2, 1, DXGI_FORMAT_R16_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE);
  static const DXGI_FORMAT srv_format[MAPS] = {DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R24_UNORM_X8_TYPELESS, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16_UNORM};
  static const DXGI_FORMAT dsv_format[3] = {DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_D16_UNORM};
  for (int m = 0; m < MAPS; m++) map_srv[m] = srv_of(maps[m], srv_format[m]);
  for (int m = 0; m < 3; m++) map_rtv[m] = rtv_of(maps[m], m == M_R16 ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R32_FLOAT);
  for (int m = 0; m < 3; m++) map_dsv[m] = dsv_of(maps[M_D24 + m], dsv_format[m]);
  D3D11_DEPTH_STENCIL_DESC dd = {0}; dd.DepthEnable = TRUE; dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; dd.DepthFunc = D3D11_COMPARISON_ALWAYS; ID3D11DepthStencilState *always;
  check(ID3D11Device_CreateDepthStencilState(dev, &dd, &always), "CreateDepthStencilState (always)");
  ID3D11PixelShader *ps_lo = ps_colour(0.25f, 0.25f, 0.25f, 0.25f), *ps_hi = ps_colour(0.75f, 0.75f, 0.75f, 0.75f);
  ID3D11SamplerState *cmp_point = sampler(D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT), *cmp_linear = sampler(D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT), *point = sampler(D3D11_FILTER_MIN_MAG_MIP_POINT);
  enum { QUERIES = 6 };
  static const struct { unsigned op; float u; int linear; float want; } query[QUERIES] = {
    {OP_SAMPLE_C, 0.25f, 0, 0}, {OP_SAMPLE_C, 0.75f, 0, 1}, {OP_SAMPLE_C, 0.5f, 1, 0.5f}, {OP_SAMPLE_C, 0.375f, 1, 0.25f}, {OP_SAMPLE_C_LZ, 0.5f, 1, 0.5f}, {OP_SAMPLE, 0.75f, 0, 0.75f}};
  ID3D11PixelShader *query_ps[QUERIES], *load_ps = ps_load(); ID3D11PixelShader *constant_ps = ps_constant();
  for (int q = 0; q < QUERIES; q++) query_ps[q] = ps_sample(query[q].op, query[q].u);
  // the answers: a query a texel, a map a row
  ID3D11Texture2D *answers = texture(QUERIES, MAPS, DXGI_FORMAT_R32_FLOAT, D3D11_BIND_RENDER_TARGET); ID3D11RenderTargetView *answers_rtv = rtv_of(answers, DXGI_FORMAT_R32_FLOAT);

  // ---- 3. blending: 4 x 4 targets ----
  enum { BLENDS = 4 };
  static const DXGI_FORMAT blend_format[BLENDS] = {DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT};
  static const char *const blend_name[BLENDS] = {"R32_FLOAT", "R16_FLOAT", "R32G32_FLOAT", "R32G32B32A32_FLOAT"};
  static const unsigned blend_channels[BLENDS] = {1, 1, 2, 4};
  ID3D11Texture2D *blended[BLENDS]; ID3D11RenderTargetView *blended_rtv[BLENDS];
  for (int b = 0; b < BLENDS; b++) { blended[b] = texture(4, 4, blend_format[b], D3D11_BIND_RENDER_TARGET); blended_rtv[b] = rtv_of(blended[b], blend_format[b]); }
  D3D11_BLEND_DESC add = {0}; add.RenderTarget[0].BlendEnable = TRUE; add.RenderTarget[0].SrcBlend = add.RenderTarget[0].DestBlend = D3D11_BLEND_ONE; add.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
  add.RenderTarget[0].SrcBlendAlpha = add.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE; add.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; add.RenderTarget[0].RenderTargetWriteMask = 15;
  ID3D11BlendState *adding; check(ID3D11Device_CreateBlendState(dev, &add, &adding), "CreateBlendState (add)");
  ID3D11PixelShader *ps_added = ps_colour(0.5f, 0.25f, 0.125f, 0.5f);

  // ---- 4. another thread: a 1 x 1 target ----
  // R11G11B10_FLOAT, 8 x 8 with four levels: drawn into, blended into and its levels made; one resolved into; one
  // that only an unordered access view writes
  ID3D11Texture2D *r11_levels, *r11_samples, *r11_one = texture(4, 4, DXGI_FORMAT_R11G11B10_FLOAT, D3D11_BIND_RENDER_TARGET), *r11_uav = texture(4, 4, DXGI_FORMAT_R11G11B10_FLOAT, D3D11_BIND_UNORDERED_ACCESS); ID3D11ShaderResourceView *r11_srv; ID3D11RenderTargetView *samples_rtv; ID3D11UnorderedAccessView *uav;
  { D3D11_TEXTURE2D_DESC d = {8, 8, 4, 1, DXGI_FORMAT_R11G11B10_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_GENERATE_MIPS};
    check(ID3D11Device_CreateTexture2D(dev, &d, 0, &r11_levels), "CreateTexture2D");
    check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)r11_levels, 0, &r11_srv), "CreateShaderResourceView");
    d.Width = d.Height = 4; d.MipLevels = 1; d.SampleDesc.Count = 4; d.BindFlags = D3D11_BIND_RENDER_TARGET; d.MiscFlags = 0;
    check(ID3D11Device_CreateTexture2D(dev, &d, 0, &r11_samples), "CreateTexture2D");
    check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)r11_samples, 0, &samples_rtv), "CreateRenderTargetView");
    check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)r11_uav, 0, &uav), "CreateUnorderedAccessView"); }
  ID3D11RenderTargetView *levels_rtv = rtv_of(r11_levels, DXGI_FORMAT_R11G11B10_FLOAT); ID3D11PixelShader *sides[2] = {ps_colour(1, 0.5f, 0.25f, 1), ps_colour(0.5f, 0.25f, 2, 1)};
  enum { THREAD_DRAWS = 2000 };
  ID3D11Texture2D *summed = texture(1, 1, DXGI_FORMAT_R16_FLOAT, D3D11_BIND_RENDER_TARGET); ID3D11RenderTargetView *summed_rtv = rtv_of(summed, DXGI_FORMAT_R16_FLOAT);
  ID3D11PixelShader *ones[2] = {ps_colour(1, 1, 1, 1), ps_colour(1, 1, 1, 1)};
  // ---- 6. eleven buffers: 1 x 1 targets ----
  enum { PULLS = 7, ELEMENTS = 1000 };
  static const char *const pull_name[PULLS] = {"element 1", "past the view's end", "an offset past 32 bits", "written by the CPU", "drawn once more", "written by the GPU", "past 65,536 bytes"};
  static const UINT pull_at[PULLS] = {1, 4, 0x80000000u, 1, 1, 1, 950};
  static float hair[3][ELEMENTS][WORDS];
  for (int v = 0; v < 3; v++) for (int e = 0; e < ELEMENTS; e++) for (int w = 0; w < WORDS; w++) hair[v][e][w] = w == 2 ? 100.0f * (v + 1) + e : w == 17 ? 100.0f * v + e : 7;
  ID3D11VertexShader *pull_vs; check(ID3D11Device_CreateVertexShader(dev, pull_vs_code, sizeof pull_vs_code, 0, &pull_vs), "CreateVertexShader (pull)");
  ID3D11PixelShader *pull_ps; check(ID3D11Device_CreatePixelShader(dev, pull_ps_code, sizeof pull_ps_code, 0, &pull_ps), "CreatePixelShader (pull)");
  ID3D11Buffer *hair_buf, *hair_from, *ones_buf; ID3D11ShaderResourceView *hair_srv, *hair_all, *ones_srv;
  { static const float one = 1; D3D11_BUFFER_DESC b = {sizeof hair[0], D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 * WORDS}; D3D11_SUBRESOURCE_DATA from = {hair[2], 0, 0};
    check(ID3D11Device_CreateBuffer(dev, &b, 0, &hair_buf), "CreateBuffer (72-byte elements)"); check(ID3D11Device_CreateBuffer(dev, &b, &from, &hair_from), "CreateBuffer (72-byte elements)");
    b.ByteWidth = b.StructureByteStride = 4; from.pSysMem = &one; check(ID3D11Device_CreateBuffer(dev, &b, &from, &ones_buf), "CreateBuffer (a one)");
    D3D11_BUFFER_DESC c = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0}; check(ID3D11Device_CreateBuffer(dev, &c, 0, &pull_cb), "CreateBuffer (constants)");
    D3D11_SHADER_RESOURCE_VIEW_DESC d = {0}; d.ViewDimension = D3D11_SRV_DIMENSION_BUFFER; d.Buffer.FirstElement = 32; d.Buffer.NumElements = 4;
    check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)hair_buf, &d, &hair_srv), "CreateShaderResourceView (4 elements)");
    d.Buffer.FirstElement = 0; d.Buffer.NumElements = ELEMENTS; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)hair_buf, &d, &hair_all), "CreateShaderResourceView (all)");
    d.Buffer.NumElements = 1; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)ones_buf, &d, &ones_srv), "CreateShaderResourceView (a one)"); }
  ID3D11Texture2D *bare = texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET); ID3D11RenderTargetView *bare_rtv = rtv_of(bare, DXGI_FORMAT_R8G8B8A8_UNORM);   // (drawn into with no pixel shader)
  ID3D11Texture2D *pulled[PULLS]; ID3D11RenderTargetView *pulled_rtv[PULLS];
  for (int p = 0; p < PULLS; p++) { pulled[p] = texture(1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET); pulled_rtv[p] = rtv_of(pulled[p], DXGI_FORMAT_R32G32B32A32_FLOAT); }
  // ... and views of whole rows and parts of them: targets of a texel for each of 4 elements after each of 3 writes
  enum { ROWS = 5, READS = 4, WRITES = 3, MORE = 8200 };
  static const struct { UINT first, n, at[READS]; } rows[ROWS] = {{0, 1000, {0, 910, 999, 1000}}, {32, 1000, {0, 910, 999, 1000}}, {1, 1000, {0, 910, 999, 1000}}, {32, 4, {0, 1, 3, 4}}, {0, 8192, {0, 910, 8191, 8192}}};
  static float many[WRITES][MORE][WORDS];
  for (int v = 0; v < WRITES; v++) for (int e = 0; e < MORE; e++) for (int w = 0; w < WORDS; w++) many[v][e][w] = w == 2 ? 10000.0f * (v + 1) + e : w == 17 ? 10000.0f * (v + 1) + e + 0.5f : 7;
  ID3D11Buffer *rows_buf = elements_of(MORE, 0), *rows_from = elements_of(MORE, many[2]);
  ID3D11ShaderResourceView *rows_srv[ROWS]; ID3D11Texture2D *rows_read[ROWS]; ID3D11RenderTargetView *rows_rtv[ROWS];
  for (int i = 0; i < ROWS; i++) { rows_srv[i] = view_of(rows_buf, rows[i].first, rows[i].n); rows_read[i] = texture(READS * WRITES, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET); rows_rtv[i] = rtv_of(rows_read[i], DXGI_FORMAT_R32G32B32A32_FLOAT); }

  // ---- depth clipping: 4 x 4 targets, clipping off or on, before the near plane or past the far one ----
  static const char *const plane_name[4] = {"before the near plane, clipping off", "before the near plane, clipping on", "past the far plane, clipping off", "past the far plane, clipping on"};
  ID3D11Texture2D *plane[4]; ID3D11RenderTargetView *plane_rtv[4]; ID3D11RasterizerState *clipping[2];
  for (int i = 0; i < 4; i++) { plane[i] = texture(4, 4, RGBA8, D3D11_BIND_RENDER_TARGET); plane_rtv[i] = rtv_of(plane[i], RGBA8); }
  for (int i = 0; i < 2; i++) {
    D3D11_RASTERIZER_DESC rd = {0}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = i;
    check(ID3D11Device_CreateRasterizerState(dev, &rd, &clipping[i]), "CreateRasterizerState");
  }
  printf("draws: %d pixel shaders made; targets of R11G11B10_FLOAT, R32_FLOAT, R16_FLOAT, R16G16_FLOAT, R32G32_FLOAT, R32G32B32A32_FLOAT, R16_UNORM; depth buffers of R24G8_TYPELESS, R32_TYPELESS, R16_TYPELESS\n", pixel_shaders);
  fflush(stdout);

  // ---- the frames ----
  static const float black[4] = {0, 0, 0, 1}; UINT stride = 20, zero = 0; ID3D11ShaderResourceView *no_srv = 0;
  ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero); ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
  if (argc > 1 && !strcmp(argv[1], "bench")) {
    ID3D11DeviceContext_VSSetShader(ctx, pull_vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, pull_ps, 0, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &pull_cb);
    for (UINT t = 1; t <= 10; t++) ID3D11DeviceContext_VSSetShaderResources(ctx, t, 1, &ones_srv);
    bench(argc > 2 ? (UINT)atoi(argv[2]) : 152917, argc > 3 ? (UINT)atoi(argv[3]) : 12); fflush(stdout); return 0;
  }
  half_clears(); blend_factors(); constants_in_turn(constant_ps, swap); cleared_then_read(load_ps); five_targets(ps_five);
  for (int f = 0; f < frames; f++) {
    pump();
    int last = f + 1 == frames;   // (the frames before write the maps' two texels the other way round)
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero); ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
    // 1.
    viewport_at(0, 0, 4, 4);
    for (int c = 0; c < CASES; c++) draw_case(&cases[c], c == C_NO_PS_R11 ? k11 : k);
    // 2. the maps, then the queries
    viewport_at(0, 0, 2, 1);
    for (int m = M_R32F; m <= M_R16; m++) {
      static const float lo[4] = {0.25f, 0.25f, 0.25f, 0.25f}, hi[4] = {0.75f, 0.75f, 0.75f, 0.75f};
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &map_rtv[m], 0);
      ID3D11DeviceContext_ClearRenderTargetView(ctx, map_rtv[m], last ? lo : hi);
      ID3D11DeviceContext_PSSetShader(ctx, last ? ps_hi : ps_lo, 0, 0); draw(Q_RIGHT_HI);
    }
    { const float texels[2] = {last ? 0.25f : 0.75f, last ? 0.75f : 0.25f};
      ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)maps[M_R32F_WRITTEN], 0, 0, texels, 8, 0); }
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, always, 0); ID3D11DeviceContext_PSSetShader(ctx, 0, 0, 0);
    for (int m = 0; m < 3; m++) {
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, map_dsv[m]);
      ID3D11DeviceContext_ClearDepthStencilView(ctx, map_dsv[m], D3D11_CLEAR_DEPTH, last ? 0.25f : 0.75f, 0);
      draw(last ? Q_RIGHT_HI : Q_RIGHT_LO);
    }
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &answers_rtv, 0);
    for (int m = 0; m < MAPS; m++) {
      ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &map_srv[m]);
      for (int q = 0; q < QUERIES; q++) {
        viewport_at((float)q, (float)m, 1, 1);
        ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, query[q].op == OP_SAMPLE ? &point : query[q].linear ? &cmp_linear : &cmp_point);
        ID3D11DeviceContext_PSSetShader(ctx, m == M_R16 && query[q].op == OP_SAMPLE ? load_ps : query_ps[q], 0, 0); draw(Q_ALL);
      }
    }
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &no_srv);
    // 3.
    viewport_at(0, 0, 4, 4);
    ID3D11DeviceContext_OMSetBlendState(ctx, adding, 0, 0xFFFFFFFFu); ID3D11DeviceContext_PSSetShader(ctx, ps_added, 0, 0);
    for (int b = 0; b < BLENDS; b++) {
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &blended_rtv[b], 0);
      ID3D11DeviceContext_ClearRenderTargetView(ctx, blended_rtv[b], k11); draw(Q_ALL);
      // 5. (once more, as patches of 1 and of 32 control points)
      ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST); draw(Q_ALL);
      ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_32_CONTROL_POINT_PATCHLIST); draw(Q_ALL);
      ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    }
    // 4.
    viewport_at(0, 0, 1, 1);
    { static const float none[4] = {0, 0, 0, 0};
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &summed_rtv, 0); ID3D11DeviceContext_ClearRenderTargetView(ctx, summed_rtv, none);
      stop = 0; HANDLE t = CreateThread(0, 0, letting_go, 0, 0, 0); if (!t) check(E_FAIL, "CreateThread");
      while (!let_go) Sleep(0);   // (its first buffer let go of: it runs)
      for (int i = 0; i < THREAD_DRAWS; i++) { ID3D11DeviceContext_PSSetShader(ctx, ones[i & 1], 0, 0); draw(Q_ALL); }
      stop = 1; WaitForSingleObject(t, INFINITE); CloseHandle(t); let_go = 0; }
    ID3D11DeviceContext_OMSetBlendState(ctx, 0, 0, 0xFFFFFFFFu);
    // 6. two halves drawn, ps_added's colour added to both, the levels made; a resolve; a clear
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &levels_rtv, 0); ID3D11DeviceContext_ClearRenderTargetView(ctx, levels_rtv, black);
    for (int i = 0; i < 2; i++) { viewport_at(4.0f * (float)i, 0, 4, 8); ID3D11DeviceContext_PSSetShader(ctx, sides[i], 0, 0); draw(Q_ALL); }
    viewport_at(0, 0, 8, 8); ID3D11DeviceContext_OMSetBlendState(ctx, adding, 0, 0xFFFFFFFFu); ID3D11DeviceContext_PSSetShader(ctx, ps_added, 0, 0); draw(Q_ALL);
    ID3D11DeviceContext_OMSetBlendState(ctx, 0, 0, 0xFFFFFFFFu); ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); ID3D11DeviceContext_GenerateMips(ctx, r11_srv);
    { static const float one[4] = {1, 0.5f, 0.25f, 1}, other[4] = {0.75f, 1.5f, 3, 0};
      ID3D11DeviceContext_ClearRenderTargetView(ctx, samples_rtv, one); ID3D11DeviceContext_ResolveSubresource(ctx, (ID3D11Resource *)r11_one, 0, (ID3D11Resource *)r11_samples, 0, DXGI_FORMAT_R11G11B10_FLOAT);
      ID3D11DeviceContext_ClearUnorderedAccessViewFloat(ctx, uav, other); }
    // 7.
    viewport_at(0, 0, 1, 1);
    ID3D11DeviceContext_VSSetShader(ctx, pull_vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, pull_ps, 0, 0); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &pull_cb);
    for (UINT t = 1; t <= 10; t++) ID3D11DeviceContext_VSSetShaderResources(ctx, t, 1, &ones_srv);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)hair_buf, 0, 0, hair[0], 0, 0);
    for (int p = 0; p < PULLS; p++) {
      static const float grey[4] = {0.5f, 0.5f, 0.5f, 0.5f}; const UINT at[4] = {pull_at[p], 0, 0, 0};
      if (p == 3) ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)hair_buf, 0, 0, hair[1], 0, 0);
      if (p == 5) ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)hair_buf, 0, 0, 0, 0, (ID3D11Resource *)hair_from, 0, 0);
      ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)pull_cb, 0, 0, at, 0, 0);
      ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, p == 6 ? &hair_all : &hair_srv);
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &pulled_rtv[p], 0); ID3D11DeviceContext_ClearRenderTargetView(ctx, pulled_rtv[p], grey); draw(Q_ALL);
    }
    for (int i = 0; i < ROWS; i++) ID3D11DeviceContext_ClearRenderTargetView(ctx, rows_rtv[i], k);
    for (UINT v = 0; v < WRITES; v++) {
      if (v < 2) ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)rows_buf, 0, 0, many[v], 0, 0);
      else ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)rows_buf, 0, 0, 0, 0, (ID3D11Resource *)rows_from, 0, 0);
      for (int i = 0; i < ROWS; i++) {
        ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &rows_srv[i]); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rows_rtv[i], 0);
        for (UINT e = 0; e < READS; e++) pull(READS * v + e, rows[i].at[e]);
      }
    }
    // ... and the same vertex shader, its buffers bound, with no pixel shader and a target bound (a game's depth pass
    // of meshes whose vertices are read from buffers): the left half's depth is written, the target left as cleared
    viewport_at(0, 0, 4, 4); ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &hair_srv);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, bare_rtv, k); ID3D11DeviceContext_ClearDepthStencilView(ctx, depth4, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &bare_rtv, depth4); ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0);
    ID3D11DeviceContext_PSSetShader(ctx, 0, 0, 0); draw(Q_CASE);
    for (UINT t = 0; t <= 10; t++) ID3D11DeviceContext_VSSetShaderResources(ctx, t, 1, &no_srv);
    // (the probe, behind it: green where no depth was written)
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, green, 0, 0); draw(Q_PROBE);
    // 8. depth clipping (part 7 left its own vertex shader)
    viewport_at(0, 0, 4, 4); ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
    for (int i = 0; i < 4; i++) {
      ID3D11DeviceContext_ClearRenderTargetView(ctx, plane_rtv[i], k); ID3D11DeviceContext_ClearDepthStencilView(ctx, depth4, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
      ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &plane_rtv[i], depth4); ID3D11DeviceContext_RSSetState(ctx, clipping[i & 1]);
      ID3D11DeviceContext_OMSetDepthStencilState(ctx, i < 2 ? 0 : always, 0); ID3D11DeviceContext_PSSetShader(ctx, ps_red, 0, 0); draw(i < 2 ? Q_NEAR : Q_FAR);
      ID3D11DeviceContext_OMSetDepthStencilState(ctx, 0, 0); ID3D11DeviceContext_RSSetState(ctx, 0);
      if (i < 2) { ID3D11DeviceContext_PSSetShader(ctx, green, 0, 0); draw(Q_PROBE); }
    }
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back_rtv, 0); ID3D11DeviceContext_ClearRenderTargetView(ctx, back_rtv, black);
    if (!last) check(IDXGISwapChain1_Present(swap, 1, 0), "Present");
  }

  // ---- the last frame read back ----
  for (int c = 0; c < CASES; c++) {
    const Case *x = &cases[c]; char line[400]; int o = snprintf(line, sizeof line, "draws: gpu targets: %s:", x->what);
    UINT n = c == C_FEWER ? 2 : c == C_MIXED || c == C_GAP ? 3 : 1;
    for (UINT i = 0; i < n; i++) {
      if (c == C_GAP && i == 1) continue;
      for (int side = 0; side < 2; side++) {
        unsigned char b[4]; float v[4] = {0}; UINT px = side ? 3 : 0;
        if (c == C_MIXED && i == 1) { read_texel(x->t[i], px, 1, v, 4); o += snprintf(line + o, sizeof line - o, " %.3f", v[0]); }
        else if (c == C_MIXED && i == 2) { unsigned short h[2]; read_texel(x->t[i], px, 1, h, 4); o += snprintf(line + o, sizeof line - o, " %.3f %.3f", half(h[0]), half(h[1])); }
        else if (c == C_NO_PS_R11) { unsigned u; read_texel(x->t[i], px, 1, &u, 4); o += snprintf(line + o, sizeof line - o, " %.3f %.3f %.3f", small_float(u & 2047, 6), small_float(u >> 11 & 2047, 6), small_float(u >> 22, 5)); }
        else { read_texel(x->t[i], px, 1, b, 4); o += snprintf(line + o, sizeof line - o, " %u %u %u %u", b[0], b[1], b[2], b[3]); }
        o += snprintf(line + o, sizeof line - o, side ? (i + 1 < n ? ";" : "") : ",");
      }
    }
    printf("%s\n", line);
  }
  for (int m = 0; m < MAPS; m++) {
    char line[300]; int o = snprintf(line, sizeof line, "draws: gpu compared: %s:", map_name[m]);
    for (int q = 0; q < QUERIES; q++) { float v; read_texel(answers, q, m, &v, 4); o += snprintf(line + o, sizeof line - o, " %.3f", v); }
    printf("%s\n", line);
  }
  for (int b = 0; b < BLENDS; b++) {
    float v[4] = {0}; unsigned short h = 0;
    if (b == 1) { read_texel(blended[b], 1, 1, &h, 2); v[0] = half(h); } else read_texel(blended[b], 1, 1, v, 4 * blend_channels[b]);
    printf("draws: gpu blended: %s:", blend_name[b]);
    for (unsigned i = 0; i < blend_channels[b]; i++) printf(" %.3f", v[i]);
    printf("\n");
  }
  printf("draws: gpu R11G11B10_FLOAT: drawn and blended: %s, %s\n", r11(r11_levels, 0, 1, 6), r11(r11_levels, 0, 6, 1));
  printf("draws: gpu R11G11B10_FLOAT: its levels: 1: %s, %s; 3: %s\n", r11(r11_levels, 1, 1, 3), r11(r11_levels, 1, 2, 0), r11(r11_levels, 3, 0, 0));
  printf("draws: gpu R11G11B10_FLOAT: resolved from 4 samples: %s\n", r11(r11_one, 0, 2, 2));
  printf("draws: gpu R11G11B10_FLOAT: cleared through an unordered access view: %s\n", r11(r11_uav, 0, 3, 1));
  { unsigned short h = 0; read_texel(summed, 0, 0, &h, 2); printf("draws: gpu %d draws while another thread lets go of buffers: %.1f\n", THREAD_DRAWS, half(h)); }
  for (int p = 0; p < PULLS; p++) { float v[4]; read_texel(pulled[p], 0, 0, v, 16); printf("draws: gpu eleven buffers: %s: %.1f %.1f %.1f %.1f\n", pull_name[p], v[0], v[1], v[2], v[3]); }
  for (int i = 0; i < ROWS; i++) {
    printf("draws: gpu a view of %u bytes at byte %u:", 4 * WORDS * rows[i].n, 4 * WORDS * rows[i].first);
    for (UINT x = 0; x < READS * WRITES; x++) { float v[4]; read_texel(rows_read[i], x, 0, v, 16); printf("%s %.1f %.1f", x == 0 ? "" : x % READS ? "," : ";", v[0], v[1]); }
    printf("\n");
  }
  { unsigned char b[2][4]; for (int side = 0; side < 2; side++) read_texel(bare, side ? 3 : 0, 1, b[side], 4);
    printf("draws: gpu eleven buffers: no pixel shader, a target bound: %u %u %u %u, %u %u %u %u\n", b[0][0], b[0][1], b[0][2], b[0][3], b[1][0], b[1][1], b[1][2], b[1][3]); }
  for (int i = 0; i < 4; i++) {
    unsigned char b[2][4]; for (int side = 0; side < 2; side++) read_texel(plane[i], side ? 3 : 0, 1, b[side], 4);
    printf("draws: gpu a quad %s: %u %u %u %u, %u %u %u %u\n", plane_name[i], b[0][0], b[0][1], b[0][2], b[0][3], b[1][0], b[1][1], b[1][2], b[1][3]);
  }
  // a draw with no target: nothing to see, and the page's log names its shaders
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); ID3D11DeviceContext_PSSetShader(ctx, green, 0, 0); draw(Q_PROBE);
  check(IDXGISwapChain1_Present(swap, 1, 0), "Present");
  printf("draws: %d frames\n", frames);
  fflush(stdout);
  return 0;
}
