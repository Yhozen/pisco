// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-layers/faces.c: depth alone into the layers of a texture, as a game draws the faces of a cube of shadows
// (docs/spec/shaders.md, "A layer of the target", Depth alone). Part of layers.c, which includes it: `layers.exe faces`.
//
// A host may draw all layers in one pass over a strip of them, once it has the pipelines for that and has seen two frames.
// So each case is drawn in 40 frames, all cases in each, and every depth of every layer is compared with the first
// frame's: the same texels drawn, and nearly the same depths. (That look is also what a host may wait for: a shader that reads them.) Each case but the second has a size of its
// own: a line of the host's log that names the size is this case's. FACES says which cases a host may draw so, and why not
// the others, in the words of the host's log ("": it says nothing).
//
// `layers.exe faces bench [<size> <draws> <triangles> <indirect> <loaded> <covered>]` (default 512 30 1000 1 0 2) prints the time on the
// GPU of so many draws of so many triangles a face into a cube, five cubes a frame: the median of 60 frames, eight times
// over. The triangles of one cube's draws cover each face so many times (covered). tests/run.sh does not run it.
// Run it with GPU=host and without SW_CLOCK (a virtual clock has no GPU's time). A strip and a pass a layer by turns, 80 frames
// (400 passes) each: INIT_SCRIPT='let n=0;Object.defineProperty(globalThis,"__layersInPasses",{get(){return Math.floor(n++/400)%2===1}})'
#include <dxgi1_2.h>
#include <math.h>
#include "faces.h"

typedef struct { float at[4], extra[4]; } Vertex;   // (extra: a row, by three; then two clip distances)
typedef struct { UINT layer; float x, y, z; } Move;
enum { D32, D16, D24S8, D32S8 };
static const struct { DXGI_FORMAT texture, depth, read; const char *name; } DEPTHS[] = {
  {DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_FLOAT, "D32"}, {DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_D16_UNORM, DXGI_FORMAT_R16_UNORM, "D16"},
  {DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_R24_UNORM_X8_TYPELESS, "D24S8"}, {DXGI_FORMAT_R32G8X24_TYPELESS, DXGI_FORMAT_D32_FLOAT_S8X24_UINT, DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS, "D32S8"}};
// how a case's triangles lie, how they are drawn, and what else there is to it
enum { RECTS, EDGES, HUGE_ONES, BEHIND, SLOPES, SLOPES_DOWN, PERSPECTIVE };
enum { INDIRECT, INDEXED16, INDEXED32, STRIP, DIRECT, ONE_DRAW };
enum { CUBE_ = 1, LOADED = 2, ONE_CLEARED = 4, FIRST_OTHER = 8, PLAIN_FIRST = 16, STENCILS = 32, REVERSED = 64, BIASED = 128, UNCLIPPED = 256, RANGES = 512, OUTSIDE = 1024, NUMBERED = 2048, PAIR = 4096,
  HALF_VIEW = 1 << 14, SMALL_SCISSOR = 1 << 15, STENCIL_ON = 1 << 16, TWO_CLEARS = 1 << 17, QUERY = 1 << 18, EQUAL_TEST = 1 << 19, COUNTS = 1 << 20, LATE = 1 << 21 };
typedef struct { const char *name; int format; UINT layers, first, n, mip; int shape, draw, vs, ps, more; const char *why; UINT size; } Face;
enum { V_FACE, V_TWO, V_SEVEN, V_NONE, V_SCREEN }; enum { P_NONE, P_SPOTS, P_PAIRS, P_COLUMNS, P_DEEP, P_COLOUR, P_READ, P_ONE, P_COUNT, PIXELS };
#define FACE(more) D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, CUBE_ | (more), 0, 0
static const Face FACES[] = {
  {"a cube", FACE(0)}, {"a second cube of the size", D32, 6, 0, 6, 0, SLOPES, INDIRECT, V_FACE, P_NONE, CUBE_, 0, 40}, {"the layer by the instance's number", FACE(NUMBERED)}, {"through a geometry shader", FACE(PAIR)},
  {"slices 1 to 3 of 5", D32, 5, 1, 3, 0, RECTS, INDIRECT, V_FACE, P_NONE, 0, 0, 0}, {"the second level", D32, 6, 0, 6, 1, RECTS, INDIRECT, V_FACE, P_NONE, CUBE_, 0, 0},
  {"eight layers", D32, 8, 0, 8, 0, RECTS, INDIRECT, V_FACE, P_SPOTS, 0, 0, 0}, {"layers out of range", FACE(OUTSIDE)},
  {"over the depths of draws before", FACE(LOADED)}, {"one face alone cleared", FACE(LOADED | ONE_CLEARED)}, {"the first cleared to another depth", FACE(FIRST_OTHER)}, {"a draw without a layer first", FACE(PLAIN_FIRST)},
  {"D16", D16, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_SPOTS, CUBE_, 0, 0}, {"D16 loaded", D16, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, CUBE_ | LOADED, 0, 0},
  {"D24S8 beside a stencil", D24S8, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, STENCILS, 0, 0}, {"D24S8 loaded", D24S8, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, STENCILS | LOADED, 0, 0},
  {"D32S8 beside a stencil", D32S8, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, STENCILS, 0, 0},
  {"greater depths in front", FACE(REVERSED)}, {"a bias by the slope", D32, 6, 0, 6, 0, SLOPES, INDIRECT, V_FACE, P_NONE, CUBE_ | BIASED, 0, 0},
  {"behind the eye, unclipped", D32, 6, 0, 6, 0, BEHIND, INDIRECT, V_FACE, P_NONE, CUBE_ | UNCLIPPED, 0, 0}, {"two clip distances", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_TWO, P_SPOTS, CUBE_, 0, 0},
  {"pixels left out by their place", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_SPOTS, CUBE_, 0, 0}, {"by a derivative", D32, 6, 0, 6, 0, SLOPES, INDIRECT, V_FACE, P_PAIRS, CUBE_, 0, 0},
  {"by the layer", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_COLUMNS, CUBE_, 0, 0}, {"a depth of the pixel shader's", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_DEEP, CUBE_, 0, 0},
  {"16-bit indices", D32, 6, 0, 6, 0, RECTS, INDEXED16, V_FACE, P_NONE, CUBE_, 0, 0}, {"32-bit indices", D32, 6, 0, 6, 0, RECTS, INDEXED32, V_FACE, P_SPOTS, CUBE_, 0, 0},
  {"a triangle strip", D32, 6, 0, 6, 0, RECTS, STRIP, V_FACE, P_NONE, CUBE_, 0, 0}, {"many instances", D32, 6, 0, 6, 0, RECTS, DIRECT, V_FACE, P_NONE, CUBE_, 0, 0},
  {"a range of depths a draw", FACE(RANGES)}, {"across the edges of layers 0, 3 and 5", D32, 6, 0, 6, 0, EDGES, INDIRECT, V_FACE, P_NONE, CUBE_, 0, 0},
  {"far larger than the layer", D32, 6, 0, 6, 0, HUGE_ONES, INDIRECT, V_FACE, P_NONE, CUBE_, 0, 0},
  {"into half a viewport", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, CUBE_ | HALF_VIEW, "a viewport or scissor other than the whole layer", 0}, {"in a small scissor", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, CUBE_ | SMALL_SCISSOR, "a viewport or scissor other than the whole layer", 0},
  {"with a stencil test", D24S8, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, STENCILS | STENCIL_ON, "draws of more than depth are tested against it", 0}, {"seven clip distances", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_SEVEN, P_NONE, CUBE_, "a pipeline that cannot be drawn so", 0},
  {"two cleared to other depths", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, CUBE_ | TWO_CLEARS, "its layers are cleared to different depths", 0},
  {"of 2048 pixels", D32, 2, 0, 2, 0, RECTS, INDIRECT, V_FACE, P_NONE, 0, "a strip of them is too large", 2048}, {"one small draw", D32, 6, 0, 6, 0, RECTS, ONE_DRAW, V_FACE, P_NONE, CUBE_, "too little is drawn", 0},
  {"counted by a query", D32, 6, 0, 6, 0, RECTS, INDIRECT, V_FACE, P_NONE, CUBE_ | QUERY, "", 0}, {"tested for equal depth by colours", D32, 6, 0, 6, 0, SLOPES, INDIRECT, V_FACE, P_NONE, EQUAL_TEST, "draws of more than depth are tested against it", 0},
  {"counted by its pixel shader", D32, 6, 0, 6, 0, EDGES, INDIRECT, V_FACE, P_COUNT, CUBE_ | COUNTS, "", 0},
  {"steep from row to row", D32, 6, 0, 6, 0, SLOPES_DOWN, INDIRECT, V_FACE, P_NONE, CUBE_, 0, 0}, {"in perspective, cut at the eye", D32, 6, 0, 6, 0, PERSPECTIVE, INDIRECT, V_FACE, P_NONE, CUBE_, 0, 0},
  {"kept, and tested for equal depth later", D32, 6, 0, 6, 0, SLOPES_DOWN, INDIRECT, V_FACE, P_NONE, EQUAL_TEST | LATE, "no shader has read them", 0}};
enum { CASES = sizeof FACES / sizeof *FACES, FRAMES_OF_IT = 40, ACROSS = 84, SLICES_AT_MOST = 8, KEPT_FROM = 10, TESTED_FROM = 20 };   // (LATE: its depths are drawn in the frames before the one, tested against from the other on)

static ID3D11VertexShader *f_vs[5]; static ID3D11PixelShader *f_ps[PIXELS]; static ID3D11InputLayout *f_layout; static ID3D11Buffer *f_cb, *f_read_cb; static ID3D11Texture2D *f_target, *f_back; static ID3D11RenderTargetView *f_rtv; static IDXGISwapChain1 *f_swap;
static void f_present(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m); check(IDXGISwapChain1_Present(f_swap, 0, 0), "Present"); }
static void f_start(void) {
  WNDCLASSA wc = {0}; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11faces"; RegisterClassA(&wc); IDXGIFactory2 *factory;
  HWND w = CreateWindowExA(0, "d3d11faces", "faces", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, 0, 0, wc.hInstance, 0); check(CreateDXGIFactory1(&IID_IDXGIFactory2, (void **)&factory), "CreateDXGIFactory1");
  DXGI_SWAP_CHAIN_DESC1 sd = {0}; sd.Width = sd.Height = 64; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1;
  check(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)dev, w, &sd, 0, 0, &f_swap), "CreateSwapChainForHwnd");
  static const struct { const unsigned char *code; SIZE_T size; } v[5] = {{vs_face_code, sizeof vs_face_code}, {vs_two_code, sizeof vs_two_code}, {vs_seven_code, sizeof vs_seven_code}, {vs_none_code, sizeof vs_none_code}, {vs_screen_code, sizeof vs_screen_code}},
    p[PIXELS] = {{0, 0}, {ps_spots_code, sizeof ps_spots_code}, {ps_pairs_code, sizeof ps_pairs_code}, {ps_columns_code, sizeof ps_columns_code}, {ps_deep_code, sizeof ps_deep_code}, {ps_colour_code, sizeof ps_colour_code}, {ps_read_code, sizeof ps_read_code}, {ps_one_code, sizeof ps_one_code}, {ps_count_code, sizeof ps_count_code}};
  for (int k = 0; k < 5; k++) check(ID3D11Device_CreateVertexShader(dev, v[k].code, v[k].size, 0, &f_vs[k]), "CreateVertexShader");
  for (int k = 1; k < PIXELS; k++) check(ID3D11Device_CreatePixelShader(dev, p[k].code, p[k].size, 0, &f_ps[k]), "CreatePixelShader");
  static const D3D11_INPUT_ELEMENT_DESC e[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"EXTRA", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
    {"LAYER", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1}, {"MOVE", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 4, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
  check(ID3D11Device_CreateInputLayout(dev, e, 4, vs_face_code, sizeof vs_face_code, &f_layout), "CreateInputLayout");
  static const float ones[4] = {1, 1, 1, 1}; f_cb = buffer(D3D11_BIND_CONSTANT_BUFFER, ones, sizeof ones); f_read_cb = buffer(D3D11_BIND_CONSTANT_BUFFER, ones, sizeof ones);
  D3D11_TEXTURE2D_DESC td = {ACROSS, ACROSS * SLICES_AT_MOST, 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &f_target), "CreateTexture2D");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)f_target, 0, &f_rtv), "CreateRenderTargetView");
  td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &f_back), "CreateTexture2D");
}

// what a case has of its own
typedef struct {
  ID3D11Texture2D *t; ID3D11DepthStencilView *all, *each[SLICES_AT_MOST]; ID3D11ShaderResourceView *read; ID3D11Texture2D *colour; ID3D11RenderTargetView *colours;
  ID3D11Buffer *vb, *moves, *ib, *args; ID3D11DepthStencilState *tests, *equal; ID3D11RasterizerState *raster; ID3D11Query *q; ID3D11Buffer *count, *count_back; ID3D11UnorderedAccessView *counted;
  UINT size, w, h, vertices, instances, draws, drawn, other, counts; UINT64 seen; float *was;
} Made;
static ID3D11DepthStencilState *tests(D3D11_COMPARISON_FUNC func, int write, int stencil) {
  D3D11_DEPTH_STENCIL_DESC d; memset(&d, 0, sizeof d); d.DepthEnable = func != 0; d.DepthWriteMask = write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO; d.DepthFunc = func ? func : D3D11_COMPARISON_ALWAYS;
  d.StencilEnable = stencil != 0; d.StencilReadMask = d.StencilWriteMask = 255; d.FrontFace = (D3D11_DEPTH_STENCILOP_DESC){D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, stencil == 2 ? D3D11_STENCIL_OP_REPLACE : D3D11_STENCIL_OP_KEEP, stencil == 2 ? D3D11_COMPARISON_ALWAYS : D3D11_COMPARISON_EQUAL}; d.BackFace = d.FrontFace;
  ID3D11DepthStencilState *s; check(ID3D11Device_CreateDepthStencilState(dev, &d, &s), "CreateDepthStencilState"); return s;
}
// two triangles over the pixels x0 to x1, y0 to y1, at the depths of their left and right edges. As a strip: joined to the one before
static UINT rect(Vertex *v, UINT n, UINT w, UINT h, float x0, float y0, float x1, float y1, float z0, float z1, int strip) {
  static const int list[6] = {0, 1, 2, 1, 3, 2}, joined[6] = {0, 0, 1, 2, 3, 3};
  for (int k = 0; k < 6; k++) {
    const int c = strip ? joined[k] : list[k], right = c & 1; const float px = right ? x1 : x0, py = c & 2 ? y1 : y0;
    v[n++] = (Vertex){{2 * px / (float)w - 1, 1 - 2 * py / (float)h, right ? z1 : z0, 1}, {px / 3, py / 3, px - 9, py - 5}};
  }
  return n;
}
static Made made(const Face *f, UINT size) {
  Made m; memset(&m, 0, sizeof m); m.size = size; m.w = m.h = size; const UINT mips = f->mip + 1, W0 = size << f->mip;
  const D3D11_TEXTURE2D_DESC td = {W0, W0, mips, f->layers, DEPTHS[f->format].texture, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0, f->more & CUBE_ ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0};
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &m.t), "CreateTexture2D");
  D3D11_DEPTH_STENCIL_VIEW_DESC vd; memset(&vd, 0, sizeof vd); vd.Format = DEPTHS[f->format].depth; vd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY; vd.Texture2DArray.MipSlice = f->mip; vd.Texture2DArray.FirstArraySlice = f->first; vd.Texture2DArray.ArraySize = f->n;
  check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)m.t, &vd, &m.all), "CreateDepthStencilView");
  for (UINT k = 0; k < f->layers; k++) { vd.Texture2DArray.FirstArraySlice = k; vd.Texture2DArray.ArraySize = 1; check(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)m.t, &vd, &m.each[k]), "CreateDepthStencilView"); }
  D3D11_SHADER_RESOURCE_VIEW_DESC sd; memset(&sd, 0, sizeof sd); sd.Format = DEPTHS[f->format].read; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY; sd.Texture2DArray.MipLevels = mips; sd.Texture2DArray.ArraySize = f->layers; ID3D11Resource *read = (ID3D11Resource *)m.t;
  if (f->more & EQUAL_TEST) {   // (the colours are what is read)
    const D3D11_TEXTURE2D_DESC cd = {size, size, 1, f->layers, DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0}; check(ID3D11Device_CreateTexture2D(dev, &cd, 0, &m.colour), "CreateTexture2D");
    check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)m.colour, 0, &m.colours), "CreateRenderTargetView"); read = (ID3D11Resource *)m.colour; sd.Format = DXGI_FORMAT_R32_FLOAT;
  }
  check(ID3D11Device_CreateShaderResourceView(dev, read, &sd, &m.read), "CreateShaderResourceView");
  // the triangles of each instance, and the instances
  static Vertex v[600]; UINT n = 0; const float s = (float)size;
  if (f->shape == RECTS) { n = rect(v, n, m.w, m.h, 2, 3, s - 9, s / 2, 0.3f, 0.3f, f->draw == STRIP); n = rect(v, n, m.w, m.h, 5, 12, s / 2, s - 11, 0.6f, 0.6f, f->draw == STRIP); }
  else if (f->shape == SLOPES) { n = rect(v, n, m.w, m.h, 2, 3, s - 9, s - 11, 0.2f, 0.7f, 0); n = rect(v, n, m.w, m.h, 5, 12, s - 13, s / 2, 0.6f, 0.1f, 0); }
  else if (f->shape == EDGES) { n = rect(v, n, m.w, m.h, 3, -s, 9, 2 * s, 0.3f, 0.3f, 0); n = rect(v, n, m.w, m.h, 12, -5, s - 12, 6, 0.4f, 0.5f, 0); n = rect(v, n, m.w, m.h, 14, s - 6, s - 14, s + 5, 0.4f, 0.5f, 0); }
  else if (f->shape == HUGE_ONES) for (UINT k = 0; k < 100; k++) {   // (thin ones through the layer, their corners a hundred times its size away)
    static UINT seed = 7; float c[3]; for (int j = 0; j < 3; j++) { seed = seed * 1103515245 + 12345; c[j] = (float)(seed >> 16 & 1023) / 512 - 1; }
    const float dx = 100 * cosf(3.1416f * c[2]), dy = 100 * sinf(3.1416f * c[2]), z = 0.2f + 0.007f * (float)k; const float at[3][2] = {{c[0] - dx, c[1] - dy}, {c[0] + dx, c[1] + dy}, {c[0] + dx - dy / 500, c[1] + dy + dx / 500}};
    for (int j = 0; j < 3; j++) v[n++] = (Vertex){{at[j][0], at[j][1], z, 1}, {0, 0, 1, 1}};
  }
  else if (f->shape == SLOPES_DOWN) for (UINT k = 0; k < 24; k++) {   // (0.8 of depth in 20 rows, their corners anywhere in a pixel)
    static UINT seed = 5; seed = seed * 1103515245 + 12345; const float x = 2 + 2.5f * (float)k, y = 3 + (float)(seed >> 16 & 32767) / 32768 * (s - 26); const UINT from = n;
    n = rect(v, n, m.w, m.h, x, y, x + 2, y + 20, 0.9f, 0.9f, 0); for (UINT j = from; j < n; j++) if (v[j].at[1] > 1 - 2 * (y + 10) / s) v[j].at[2] = 0.1f;
  }
  else if (f->shape == PERSPECTIVE) {   // (some corners are behind the eye; a near plane at 0.1, a far one at 4)
    static UINT seed = 99; float c[3];
    for (UINT k = 0; k < 60; k++) for (int j = -1; j < 3; j++) {
      float a[3]; for (int i = 0; i < 3; i++) { seed = seed * 1103515245 + 12345; a[i] = (float)(seed >> 16 & 32767) / 32767; }
      if (j < 0) { c[0] = a[0] * 6 - 3; c[1] = a[1] * 6 - 3; c[2] = a[2] * 5 - 1.5f; continue; }
      const float w = c[2] + 4 * a[2] - 2; v[n++] = (Vertex){{c[0] + 4 * a[0] - 2, c[1] + 4 * a[1] - 2, (w - 0.1f) * (4 / 3.9f), w}, {0, 0, 1, 1}};
    }
  }
  else {   // (one corner is behind the eye: only what is before it is seen)
    static const float at[2][3][4] = {{{-0.9f, 0.8f, 0.5f, 1}, {0.7f, 0.9f, 0.5f, 1}, {0.13f, 0.43f, -0.5f, -0.6f}}, {{-0.5f, -0.9f, 0.5f, 1}, {0.5f, -0.7f, 1.4f, 1}, {0.2f, -0.2f, -0.3f, 1}}};
    for (int t = 0; t < 2; t++) for (int k = 0; k < 3; k++) { memcpy(v[n].at, at[t][k], sizeof v[n].at); v[n].extra[2] = v[n].extra[3] = 1; n++; }
  }
  m.vertices = n; m.instances = f->shape == EDGES ? 3 : f->more & OUTSIDE ? f->n + 2 : f->draw == DIRECT ? 18000 : f->n; Move *mv = calloc(m.instances, sizeof *mv);
  for (UINT k = 0; k < m.instances; k++) {
    const UINT layer = f->shape == EDGES ? (UINT[]){0, 3, 5}[k] : f->more & OUTSIDE && k >= f->n ? (k == f->n ? 9 : (UINT)-1) : k % f->n;
    mv[k] = (Move){layer, f->shape == RECTS || f->shape == SLOPES ? 2 * (float)(k % 6) / (float)m.w : 0, 0, f->shape == BEHIND ? 0 : (f->more & REVERSED ? 0.01f : -0.01f) * (float)(k % 6)};
  }
  m.vb = buffer(D3D11_BIND_VERTEX_BUFFER, v, n * sizeof *v); m.moves = buffer(D3D11_BIND_VERTEX_BUFFER, mv, m.instances * sizeof *mv); free(mv);
  static UINT i32[600]; static unsigned short i16[600]; for (UINT k = 0; k < n; k++) { i32[k] = n - 1 - k; i16[k] = (unsigned short)(n - 1 - k); }   // (the last first: turned round)
  m.ib = f->draw == INDEXED16 ? buffer(D3D11_BIND_INDEX_BUFFER, i16, 2 * n) : buffer(D3D11_BIND_INDEX_BUFFER, i32, 4 * n);
  const UINT args[5] = {f->more & (NUMBERED | PAIR) ? 6 : n, m.instances, 0, 0, 0}; const D3D11_BUFFER_DESC ad = {sizeof args, D3D11_USAGE_DEFAULT, 0, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0}; const D3D11_SUBRESOURCE_DATA as = {args, 0, 0};
  check(ID3D11Device_CreateBuffer(dev, &ad, &as, &m.args), "CreateBuffer");
  m.draws = f->draw >= DIRECT ? 1 : 4;   // (an indirect draw is of nobody knows how many)
  m.tests = tests(f->more & COUNTS ? D3D11_COMPARISON_ALWAYS : f->more & REVERSED ? D3D11_COMPARISON_GREATER_EQUAL : D3D11_COMPARISON_LESS_EQUAL, 1, f->more & STENCIL_ON ? 1 : 0); m.equal = tests(D3D11_COMPARISON_EQUAL, 0, 0);
  const D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, f->more & BIASED ? 1000 : 0, f->more & BIASED ? 0.02f : 0, f->more & BIASED ? 1.5f : 0, !(f->more & UNCLIPPED), f->more & SMALL_SCISSOR ? TRUE : FALSE, FALSE, FALSE}; check(ID3D11Device_CreateRasterizerState(dev, &rd, &m.raster), "CreateRasterizerState");
  const D3D11_QUERY_DESC qd = {D3D11_QUERY_OCCLUSION, 0}; check(ID3D11Device_CreateQuery(dev, &qd, &m.q), "CreateQuery");
  if (f->more & COUNTS) {
    const D3D11_BUFFER_DESC bd = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0}, sd2 = {16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0}; D3D11_UNORDERED_ACCESS_VIEW_DESC ud; memset(&ud, 0, sizeof ud);
    ud.Format = DXGI_FORMAT_R32_TYPELESS; ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = 4; ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
    check(ID3D11Device_CreateBuffer(dev, &bd, 0, &m.count), "CreateBuffer"); check(ID3D11Device_CreateBuffer(dev, &sd2, 0, &m.count_back), "CreateBuffer"); check(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)m.count, &ud, &m.counted), "CreateUnorderedAccessView");
  }
  m.was = calloc(ACROSS * ACROSS * SLICES_AT_MOST, sizeof(float)); return m;
}
static void f_begin(const Made *m, ID3D11DepthStencilView *v, ID3D11RenderTargetView *colours) {
  const D3D11_VIEWPORT vp = {0, 0, (float)m->w, (float)m->h, 0, 1}; const UINT strides[2] = {sizeof(Vertex), sizeof(Move)}, offsets[2] = {0, 0}; ID3D11Buffer *b[2] = {m->vb, m->moves};
  ID3D11DeviceContext_ClearState(ctx); ID3D11DeviceContext_OMSetRenderTargets(ctx, colours ? 1 : 0, colours ? &colours : 0, v); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_RSSetState(ctx, m->raster);
  ID3D11DeviceContext_IASetInputLayout(ctx, f_layout); ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 2, b, strides, offsets); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &f_cb); ID3D11DeviceContext_OMSetDepthStencilState(ctx, m->tests, 3);
}
static void f_draws(const Face *f, const Made *m, UINT draws, ID3D11GeometryShader *passes) {
  const int indexed = f->draw == INDEXED16 || f->draw == INDEXED32;
  if (f->draw == STRIP) ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
  if (indexed) ID3D11DeviceContext_IASetIndexBuffer(ctx, m->ib, f->draw == INDEXED16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT, 0);
  if (f->more & (NUMBERED | PAIR)) { ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb); constants(0, 1, 0.3f, 0.05f, 0, m->w, 9); }
  ID3D11DeviceContext_VSSetShader(ctx, f->more & NUMBERED ? vs : f->more & PAIR ? vs_gs : f_vs[f->vs], 0, 0); if (f->more & PAIR) ID3D11DeviceContext_GSSetShader(ctx, passes, 0, 0);
  for (UINT k = 0; k < draws; k++) {
    if (f->more & RANGES) { const D3D11_VIEWPORT vp = {0, 0, (float)m->w, (float)m->h, k % 2 ? 0.0f : 0.5f, k % 2 ? 0.45f : 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); }
    if (f->draw >= DIRECT) ID3D11DeviceContext_DrawInstanced(ctx, m->vertices, m->instances, 0, 0);
    else if (indexed) ID3D11DeviceContext_DrawIndexedInstancedIndirect(ctx, m->args, 0); else ID3D11DeviceContext_DrawInstancedIndirect(ctx, m->args, 0);
  }
}
static void f_clear(ID3D11DepthStencilView *v, float depth) { ID3D11DeviceContext_ClearDepthStencilView(ctx, v, D3D11_CLEAR_DEPTH, depth, 0); }
static void f_colours(const Face *f, const Made *m, ID3D11GeometryShader *passes) {   // (where the depths are the same)
  ID3D11DeviceContext_ClearRenderTargetView(ctx, m->colours, nothing); f_begin(m, m->all, m->colours); ID3D11DeviceContext_OMSetDepthStencilState(ctx, m->equal, 0); ID3D11DeviceContext_PSSetShader(ctx, f_ps[P_COLOUR], 0, 0); f_draws(f, m, 1, passes);
}
static void f_draw(const Face *f, Made *m, UINT round, ID3D11GeometryShader *passes) {
  if (f->more & LATE && round >= KEPT_FROM) { if (round >= TESTED_FROM) f_colours(f, m, passes); return; }
  const float far_ = f->more & REVERSED ? 0 : 1;
  if (!round && f->more & STENCILS) {   // (a stencil in a part of each layer, with no depth: once, it must stay)
    static ID3D11DepthStencilState *marks; if (!marks) marks = tests(0, 0, 2);
    for (UINT k = 0; k < f->layers; k++) { const D3D11_VIEWPORT vp = {(float)k, 4, 20, 17, 0, 1}; ID3D11DeviceContext_ClearDepthStencilView(ctx, m->each[k], D3D11_CLEAR_STENCIL, 1, 7); f_begin(m, m->each[k], 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_OMSetDepthStencilState(ctx, marks, 3); ID3D11DeviceContext_VSSetShader(ctx, f_vs[V_SCREEN], 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 0); }
  }
  if (f->more & LOADED) for (UINT k = 0; k < f->n; k++) {   // (a rectangle in each layer, each in a pass of its own)
    f_clear(m->each[f->first + k], far_); const D3D11_VIEWPORT vp = {6 + (float)k, 8, 25, 30, 0.1f * (float)k, 0.1f * (float)k + 0.3f}; f_begin(m, m->each[f->first + k], 0); ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); ID3D11DeviceContext_VSSetShader(ctx, f_vs[V_SCREEN], 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 0);
  } else for (UINT k = 0; k < f->layers; k++) f_clear(m->each[k], f->more & FIRST_OTHER && !k ? 0.45f : f->more & TWO_CLEARS && k > 3 ? 0.45f : far_);
  if (f->more & ONE_CLEARED) f_clear(m->each[2], 0.55f);
  f_begin(m, m->all, 0); if (f->ps) ID3D11DeviceContext_PSSetShader(ctx, f_ps[f->ps], 0, 0);
  if (f->more & HALF_VIEW) { const D3D11_VIEWPORT vp = {0, 0, (float)(m->w / 2), (float)m->h, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp); }
  if (f->more & SMALL_SCISSOR) { const D3D11_RECT r = {5, 6, 21, 30}; ID3D11DeviceContext_RSSetScissorRects(ctx, 1, &r); }
  if (f->more & PLAIN_FIRST) { ID3D11DeviceContext_VSSetShader(ctx, f_vs[V_NONE], 0, 0); ID3D11DeviceContext_DrawInstanced(ctx, m->vertices, 1, 0, 5); }
  if (f->more & QUERY) ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)m->q);
  if (f->more & COUNTS) { static const UINT zeros[4]; ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, m->counted, zeros); ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(ctx, 0, 0, m->all, 1, 1, &m->counted, 0); }
  f_draws(f, m, m->draws, passes);
  if (f->more & COUNTS) {
    D3D11_MAPPED_SUBRESOURCE at; ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)m->count_back, (ID3D11Resource *)m->count); check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)m->count_back, 0, D3D11_MAP_READ, 0, &at), "Map"); const UINT64 seen = *(const UINT *)at.pData;
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)m->count_back, 0); if (!round) m->seen = seen; else m->counts += seen != m->seen;
  }
  if (f->more & QUERY) {
    UINT64 seen = 0; HRESULT hr; ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)m->q); while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)m->q, &seen, sizeof seen, 0)) == S_FALSE) Sleep(1);
    check(hr, "GetData"); if (!round) m->seen = seen; else m->counts += seen != m->seen;
  }
  if (f->more & EQUAL_TEST && !(f->more & LATE)) f_colours(f, m, passes);
}
// the layers' depths, through a shader, and how they differ from the first round's
static void f_look(const Face *f, Made *m, UINT round) {
  if (f->more & LATE) { if (round < TESTED_FROM) return; round -= TESTED_FROM; }
  const float same = f->shape == SLOPES_DOWN ? 0.04f / 128 : f->format == D16 ? 2e-5f : 1e-5f;   // (1/128 of a row's step: a GPU puts a corner at the nearest 1/256 of a pixel, which may be another over a strip)
  const UINT w = m->w < ACROSS ? m->w : ACROSS, h = m->h < ACROSS ? m->h : ACROSS; const float none = f->more & EQUAL_TEST ? -1 : f->more & REVERSED ? 0 : 1;
  ID3D11DeviceContext_ClearState(ctx); ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &f_rtv, 0); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11DeviceContext_VSSetShader(ctx, f_vs[V_SCREEN], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, f_ps[P_READ], 0, 0); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &m->read); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &f_read_cb);
  for (UINT k = 0; k < f->layers; k++) {
    const D3D11_VIEWPORT vp = {0, (float)(k * ACROSS), (float)w, (float)h, 0, 1}; const UINT c[4] = {k, f->mip, k * ACROSS, 0}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)f_read_cb, 0, 0, c, 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 0);
  }
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)f_back, (ID3D11Resource *)f_target); D3D11_MAPPED_SUBRESOURCE at; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)f_back, 0, D3D11_MAP_READ, 0, &at), "Map");
  for (UINT k = 0; k < f->layers; k++) for (UINT y = 0; y < h; y++) for (UINT x = 0; x < w; x++) {
    const float a = ((const float *)((const char *)at.pData + (size_t)(k * ACROSS + y) * at.RowPitch))[x]; float *was = m->was + (k * ACROSS + y) * ACROSS + x;
    if (!round) { *was = a; m->drawn += a != none; } else m->other += (a == none) != (*was == none) || fabsf(a - *was) > same;
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)f_back, 0);
}
// the texels of a layer whose stencil is 3
static UINT stencilled(const Made *m, UINT layer) {
  D3D11_TEXTURE2D_DESC td = {m->w, m->h, 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0}; ID3D11Texture2D *t, *b; ID3D11RenderTargetView *v; UINT n = 0; static ID3D11DepthStencilState *is; if (!is) is = tests(0, 0, 1);
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &t), "CreateTexture2D"); check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, 0, &v), "CreateRenderTargetView"); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &b), "CreateTexture2D");
  ID3D11DeviceContext_ClearRenderTargetView(ctx, v, nothing); f_begin(m, m->each[layer], v); ID3D11DeviceContext_OMSetDepthStencilState(ctx, is, 3); ID3D11DeviceContext_VSSetShader(ctx, f_vs[V_SCREEN], 0, 0); ID3D11DeviceContext_PSSetShader(ctx, f_ps[P_ONE], 0, 0); ID3D11DeviceContext_Draw(ctx, 3, 0);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)b, (ID3D11Resource *)t); D3D11_MAPPED_SUBRESOURCE at; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_READ, 0, &at), "Map");
  for (UINT y = 0; y < m->h; y++) for (UINT x = 0; x < m->w; x++) n += ((const float *)((const char *)at.pData + (size_t)y * at.RowPitch))[x] == 1;
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0); return n;
}
static void f_bench(UINT size, UINT draws, UINT triangles, int indirect, int loaded, double covered) {
  enum { BLOCKS = 8, WARM = 20, EACH = 60, CUBES = 5 }; static double ms[EACH]; const Face f = {"bench", D32, 6, 0, 6, 0, RECTS, indirect ? INDIRECT : DIRECT, V_FACE, P_NONE, CUBE_, 0, size}; Made m = made(&f, size);
  // (a mesh of small triangles, a square in the layer)
  const UINT side = (UINT)ceil(sqrt(triangles / 2.0)), n = 6 * side * side; Vertex *v = calloc(n, sizeof *v); UINT at = 0; const float step = (float)fmin(size, size * sqrt(covered / draws)) / (float)side;
  for (UINT y = 0; y < side; y++) for (UINT x = 0; x < side; x++) at = rect(v, at, size, size, (float)x * step, (float)y * step, (float)(x + 1) * step, (float)(y + 1) * step, 0.5f, 0.5f, 0);
  m.vb = buffer(D3D11_BIND_VERTEX_BUFFER, v, n * sizeof *v); m.vertices = n; m.instances = 6; m.draws = draws; const UINT args[5] = {n, 6, 0, 0, 0}; ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)m.args, 0, 0, args, 0, 0);
  const D3D11_QUERY_DESC td = {D3D11_QUERY_TIMESTAMP, 0}, dd = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}; ID3D11Query *t0, *t1, *dis; check(ID3D11Device_CreateQuery(dev, &td, &t0), "CreateQuery"); check(ID3D11Device_CreateQuery(dev, &td, &t1), "CreateQuery"); check(ID3D11Device_CreateQuery(dev, &dd, &dis), "CreateQuery");
  for (int b = 0; b < BLOCKS; b++) {
    for (int r = -WARM; r < EACH; r++) {
      ID3D11DeviceContext_Begin(ctx, (ID3D11Asynchronous *)dis); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t0);
      for (int c = 0; c < CUBES; c++) {   // (a pass of its own each: the target changes)
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, 0, 0); if (!loaded || (r == -WARM && !b && !c)) for (UINT k = 0; k < 6; k++) f_clear(m.each[k], 1);
        f_begin(&m, m.all, 0); f_draws(&f, &m, m.draws, 0); ID3D11DeviceContext_Flush(ctx);
      }
      ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)t1); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)dis); if (r == -WARM && !b) f_look(&f, &m, 0); f_present();   // (read once by a shader: a host may wait for that)
      UINT64 x = 0, y = 0; D3D11_QUERY_DATA_TIMESTAMP_DISJOINT j = {1, 0};
      while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)dis, &j, sizeof j, 0) == S_FALSE) Sleep(1);
      while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)t0, &x, sizeof x, 0) == S_FALSE) Sleep(1);
      while (ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)t1, &y, sizeof y, 0) == S_FALSE) Sleep(1);
      if (r >= 0) ms[r] = (double)(y - x) * 1000 / (double)j.Frequency;
    }
    qsort(ms, EACH, sizeof *ms, by_size);
    printf("layers: faces bench: block %d: five times %u %sdraws of %u triangles into each of 6 faces of %ux%u%s: %.2f ms a frame on the GPU (the median of %d)\n", b + 1, draws, indirect ? "indirect " : "", n / 3, size, size, loaded ? ", loaded" : "", ms[EACH / 2], EACH); fflush(stdout);
  }
}
static int faces(int argc, char **argv, ID3D11GeometryShader *passes) {
  static Made m[CASES]; f_start();
  if (argc > 2 && !strcmp(argv[2], "bench")) { UINT a[6] = {512, 30, 1000, 1, 0, 2}; for (int k = 0; k < 6 && k + 3 < argc; k++) a[k] = (UINT)atoi(argv[k + 3]); f_bench(a[0], a[1], a[2], (int)a[3], (int)a[4], a[5]); return 0; }
  for (UINT k = 0; k < CASES; k++) m[k] = made(&FACES[k], FACES[k].size ? FACES[k].size : 40 + k);
  for (UINT r = 0; r < FRAMES_OF_IT; r++) { for (UINT k = 0; k < CASES; k++) { f_draw(&FACES[k], &m[k], r, passes); f_look(&FACES[k], &m[k], r); } f_present(); }
  for (UINT k = 0; k < CASES; k++) {
    const Face *f = &FACES[k]; printf("layers: %s, %s: depth alone into %u layers of %ux%u: %s%s\n", f->name, DEPTHS[f->format].name, f->n, m[k].w, m[k].h, !f->why ? "one pass over a strip" : *f->why ? "a pass a layer: " : "a pass a layer, and nothing said", f->why ? f->why : "");
    if (f->shape == BEHIND) printf("layers: gpu %s: %s drawn, %u otherwise than the first in %d frames\n", f->name, m[k].drawn > 2000 ? "texels" : "TOO FEW", m[k].other, FRAMES_OF_IT - 1);   // (GPUs differ in a texel or two of a cut triangle)
    else if (f->shape == HUGE_ONES || f->shape == PERSPECTIVE) printf("layers: gpu %s: %s drawn, %s otherwise than the first in %d frames\n", f->name, m[k].drawn > 20000 ? "texels" : "TOO FEW", m[k].other <= m[k].drawn / 100 * (FRAMES_OF_IT - 1) ? "at most one in a hundred" : "TOO MANY", FRAMES_OF_IT - 1);   // (... and so do a cut one's own edges, by where it is cut)
    else printf("layers: gpu %s: %u texels drawn, %u otherwise than the first in %d frames\n", f->name, m[k].drawn, m[k].other, FRAMES_OF_IT - 1 - (f->more & LATE ? TESTED_FROM : 0));
    if (f->more & (QUERY | COUNTS)) printf("layers: gpu %s: samples that passed: %s, %u counts otherwise\n", f->name, m[k].seen ? "some" : "NONE", m[k].counts);
    if (f->more & STENCILS) { char out[80]; int at = 0; for (UINT l = 0; l < f->layers; l++) at += sprintf(out + at, " %u", stencilled(&m[k], l)); printf("layers: gpu %s: the stencil of each layer:%s\n", f->name, out); }
  }
  printf("layers: done\n"); return 0;
}
