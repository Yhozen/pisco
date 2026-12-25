// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-copies/copies.c: copies between textures of two formats (CopySubresourceRegion and CopyResource;
// docs/spec/host.md). A Windows program of our own, with no shader and no game file.
//   - between a block-compressed format and one whose texel is as large as a block, both ways: a texel is a block
//   - between the formats of a typeless family
//   - to and from levels smaller than a block, a level whose blocks reach over its edge, a slice of an array, slices of a volume
//   - of a box that reaches outside of a texture, and of an empty one (in depth too)
//   - within one level of one texture
//   - of a depth buffer into floats, and of floats into a depth buffer
//   - many in a frame, one of 20 MiB, one of 20 MiB within one level, and depth buffers of 21 MiB, before and after 80 frames
// Each texture begins with bytes of its own, from a random number. The program makes each copy in its own memory too, then
// reads the whole texture back, every level and slice, and compares all blocks: the ones copied and the ones that must be as
// they were. Lines with " gpu " are of the texels: Node's null back end has none.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("copies: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static int asked;   // the copies asked for

typedef struct { const char *name; DXGI_FORMAT f; UINT block, bytes; } Format;   // block: a block's side; bytes: of a texel or block
#define F(name, block, bytes) {#name, DXGI_FORMAT_##name, block, bytes}
// a texture, and what it must hold: n slices of an array, or of a volume (dim 3)
typedef struct { ID3D11Resource *r; Format f; UINT dim, w, h, n, mips; BYTE *mem; } Tex;
static UINT least1(UINT v) { return v ? v : 1; }
static UINT cols(const Tex *t, UINT m) { return (least1(t->w >> m) + t->f.block - 1) / t->f.block; }
static UINT rows(const Tex *t, UINT m) { return (least1(t->h >> m) + t->f.block - 1) / t->f.block; }
static UINT deep(const Tex *t, UINT m) { return t->dim == 3 ? least1(t->n >> m) : 1; }
static UINT subs(const Tex *t) { return t->mips * (t->dim == 3 ? 1 : t->n); }
static size_t level_bytes(const Tex *t, UINT m) { return (size_t)cols(t, m) * rows(t, m) * deep(t, m) * t->f.bytes; }
static BYTE *part(const Tex *t, UINT sub) {
  size_t at = 0; for (UINT s = 0; s < sub; s++) at += level_bytes(t, s % t->mips);
  return t->mem + at;
}
static UINT seed = 1;
static UINT next(void) { seed = seed * 1664525u + 1013904223u; return seed >> 20; }   // (its low bits come again after a few KiB: every row of a large texture was the same)

static ID3D11Resource *create(const Tex *t, D3D11_USAGE usage, UINT bind, const D3D11_SUBRESOURCE_DATA *init) {
  ID3D11Resource *r; const UINT cpu = usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0;
  if (t->dim == 3) { D3D11_TEXTURE3D_DESC d = {t->w, t->h, t->n, t->mips, t->f.f, usage, bind, cpu, 0}; check(ID3D11Device_CreateTexture3D(dev, &d, init, (ID3D11Texture3D **)&r), "CreateTexture3D"); }
  else { D3D11_TEXTURE2D_DESC d = {t->w, t->h, t->mips, t->n, t->f.f, {1, 0}, usage, bind, cpu, 0}; check(ID3D11Device_CreateTexture2D(dev, &d, init, (ID3D11Texture2D **)&r), "CreateTexture2D"); }
  return r;
}
static Tex make_bound(Format f, UINT dim, UINT w, UINT h, UINT n, UINT mips, UINT bind) {
  Tex t = {0, f, dim, w, h, n, mips, 0}; D3D11_SUBRESOURCE_DATA init[16]; size_t all = 0;
  for (UINT s = 0; s < subs(&t); s++) all += level_bytes(&t, s % mips);
  t.mem = malloc(all);
  // (small numbers in each byte's upper half: no bits that are no number in a format of floats, no signed byte of -128)
  for (size_t i = 0; i < all; i++) t.mem[i] = (BYTE)(next() & 0x3f);
  for (UINT s = 0; s < subs(&t); s++) { const UINT m = s % mips; init[s].pSysMem = part(&t, s); init[s].SysMemPitch = cols(&t, m) * f.bytes; init[s].SysMemSlicePitch = init[s].SysMemPitch * rows(&t, m); }
  // (a depth buffer or a target is cleared before it is used, not given its first bytes)
  t.r = create(&t, D3D11_USAGE_DEFAULT, bind, bind & (D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_RENDER_TARGET) ? 0 : init); return t;
}
static Tex make(Format f, UINT dim, UINT w, UINT h, UINT n, UINT mips) { return make_bound(f, dim, w, h, n, mips, D3D11_BIND_SHADER_RESOURCE); }
static void drop(Tex *t) { ID3D11Resource_Release(t->r); free(t->mem); }

// the copy in this program's memory: whole blocks, those inside of both
static void mirror(Tex *d, UINT dsub, UINT x, UINT y, UINT z, const Tex *s, UINT ssub, const D3D11_BOX *b) {
  const UINT dm = dsub % d->mips, sm = ssub % s->mips, sb = s->f.block, db = d->f.block, n = s->f.bytes;
  const D3D11_BOX all = {0, 0, 0, cols(s, sm) * sb, rows(s, sm) * sb, deep(s, sm)}; if (!b) b = &all;
  BYTE *copy = malloc(level_bytes(s, sm)), *to = part(d, dsub); memcpy(copy, part(s, ssub), level_bytes(s, sm));
  for (UINT k = b->front; k < b->back; k++) for (UINT j = b->top / sb; j < (b->bottom + sb - 1) / sb; j++) for (UINT i = b->left / sb; i < (b->right + sb - 1) / sb; i++) {
    const UINT tx = x / db + i - b->left / sb, ty = y / db + j - b->top / sb, tz = z + k - b->front;
    if (i < cols(s, sm) && j < rows(s, sm) && k < deep(s, sm) && tx < cols(d, dm) && ty < rows(d, dm) && tz < deep(d, dm))
      memcpy(to + (((size_t)tz * rows(d, dm) + ty) * cols(d, dm) + tx) * n, copy + (((size_t)k * rows(s, sm) + j) * cols(s, sm) + i) * n, n);
  }
  free(copy);
}
static void region(Tex *d, UINT dsub, UINT x, UINT y, UINT z, const Tex *s, UINT ssub, const D3D11_BOX *b) {
  ID3D11DeviceContext_CopySubresourceRegion(ctx, d->r, dsub, x, y, z, s->r, ssub, b); mirror(d, dsub, x, y, z, s, ssub, b); asked++;
}
static void whole(Tex *d, const Tex *s) {
  ID3D11DeviceContext_CopyResource(ctx, d->r, s->r); for (UINT k = 0; k < subs(s); k++) mirror(d, k, 0, 0, 0, s, k, 0); asked++;
}
// all of a texture read back: how many of its blocks are not what they must be. Each slice comes through a texture of one
// level that the CPU may read. One of blocks is read as texels as large: a copy of the same kind, which pairs() checks by
// itself with textures that only the CPU wrote
static const Format RGBA32U = F(R32G32B32A32_UINT, 1, 16), RG32U = F(R32G32_UINT, 1, 8), BC3 = F(BC3_UNORM, 4, 16), BC1 = F(BC1_UNORM, 4, 8), BC7 = F(BC7_UNORM, 4, 16);
static UINT wrong(const Tex *t, UINT *of) {
  UINT bad = 0; *of = 0;
  for (UINT s = 0; s < subs(t); s++) {
    const UINT m = s % t->mips, n = t->f.bytes; const BYTE *want = part(t, s); D3D11_MAPPED_SUBRESOURCE at;
    Tex b = {0, t->f.block == 1 ? t->f : n == 16 ? RGBA32U : RG32U, 2, cols(t, m), rows(t, m), 1, 1, 0}; b.r = create(&b, D3D11_USAGE_STAGING, 0, 0);
    for (UINT k = 0; k < deep(t, m); k++) {
      const D3D11_BOX slice = {0, 0, k, b.w * t->f.block, b.h * t->f.block, k + 1};
      ID3D11DeviceContext_CopySubresourceRegion(ctx, b.r, 0, 0, 0, 0, t->r, s, t->dim == 3 ? &slice : 0);
      check(ID3D11DeviceContext_Map(ctx, b.r, 0, D3D11_MAP_READ, 0, &at), "Map");
      for (UINT j = 0; j < b.h; j++) for (UINT i = 0; i < b.w; i++, want += n, ++*of) bad += memcmp((BYTE *)at.pData + j * at.RowPitch + i * n, want, n) != 0;
      ID3D11DeviceContext_Unmap(ctx, b.r, 0);
    }
    ID3D11Resource_Release(b.r);
  }
  return bad;
}
static void told(const char *what, const Tex *t) { UINT of, bad = wrong(t, &of); printf("copies: gpu %s: %u of %u right\n", what, of - bad, of); }

// each pair both ways: a box to a place, then all of it
static void pair(Format a, Format b) {
  char what[96]; const D3D11_BOX box = {1 * a.block, 2 * a.block, 0, 6 * a.block, 5 * a.block, 1};
  Tex s = make(a, 2, 8 * a.block, 8 * a.block, 1, 1), part_of = make(b, 2, 12 * b.block, 8 * b.block, 1, 1), all = make(b, 2, 8 * b.block, 8 * b.block, 1, 1); UINT of[2], bad[2];
  region(&part_of, 0, 3 * b.block, 1 * b.block, 0, &s, 0, &box); whole(&all, &s); bad[0] = wrong(&part_of, of); bad[1] = wrong(&all, of + 1);
  snprintf(what, sizeof what, "%s to %s", a.name, b.name); printf("copies: gpu %s: a box, %u of %u right; all, %u of %u right\n", what, of[0] - bad[0], of[0], of[1] - bad[1], of[1]);
  drop(&s); drop(&part_of); drop(&all);
}
static void pairs(void) {
  static const struct { Format a, b; } sizes[] = {
    {F(R32G32B32A32_UINT, 1, 16), F(BC3_UNORM, 4, 16)}, {F(R32G32B32A32_SINT, 1, 16), F(BC2_UNORM_SRGB, 4, 16)}, {F(R32G32B32A32_FLOAT, 1, 16), F(BC5_SNORM, 4, 16)},
    {F(R32G32B32A32_UINT, 1, 16), F(BC6H_UF16, 4, 16)}, {F(R32G32B32A32_TYPELESS, 1, 16), F(BC7_TYPELESS, 4, 16)},
    {F(R16G16B16A16_UINT, 1, 8), F(BC1_UNORM, 4, 8)}, {F(R16G16B16A16_FLOAT, 1, 8), F(BC4_UNORM, 4, 8)}, {F(R16G16B16A16_SINT, 1, 8), F(BC1_UNORM_SRGB, 4, 8)}, {F(R32G32_UINT, 1, 8), F(BC4_SNORM, 4, 8)}, {F(R32G32_FLOAT, 1, 8), F(BC1_TYPELESS, 4, 8)},
  }, families[] = {
    {F(R8G8B8A8_UNORM, 1, 4), F(R8G8B8A8_UINT, 1, 4)}, {F(R8G8B8A8_UNORM_SRGB, 1, 4), F(R8G8B8A8_SINT, 1, 4)}, {F(R8G8B8A8_TYPELESS, 1, 4), F(R8G8B8A8_SNORM, 1, 4)}, {F(R32_FLOAT, 1, 4), F(R32_UINT, 1, 4)}, {F(R32_TYPELESS, 1, 4), F(R32_SINT, 1, 4)},
    {F(R10G10B10A2_UNORM, 1, 4), F(R10G10B10A2_UINT, 1, 4)}, {F(R16G16_FLOAT, 1, 4), F(R16G16_UINT, 1, 4)}, {F(R16_FLOAT, 1, 2), F(R16_SINT, 1, 2)}, {F(R8G8_UNORM, 1, 2), F(R8G8_UINT, 1, 2)}, {F(R8_UNORM, 1, 1), F(R8_UINT, 1, 1)},
    {F(R16G16B16A16_FLOAT, 1, 8), F(R16G16B16A16_UINT, 1, 8)}, {F(R32G32B32A32_FLOAT, 1, 16), F(R32G32B32A32_UINT, 1, 16)}, {F(BC3_UNORM, 4, 16), F(BC3_UNORM_SRGB, 4, 16)}, {F(BC5_UNORM, 4, 16), F(BC5_SNORM, 4, 16)},
  };
  for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) { pair(sizes[i].a, sizes[i].b); pair(sizes[i].b, sizes[i].a); }
  for (unsigned i = 0; i < sizeof families / sizeof families[0]; i++) { pair(families[i].a, families[i].b); pair(families[i].b, families[i].a); }
}

// a page of tiles as a game's cache of textures has it: tiles of 66 x 66 blocks, each from a corner of one small texture that
// is written again before the next, `n` in one frame
static void tiles(UINT n, UINT side) {
  char what[96]; Tex s = make(RGBA32U, 2, 132, 132, 1, 1), d = make(BC3, 2, side * 264, side * 264, 1, 1), t[4];
  for (int k = 0; k < 4; k++) t[k] = make(RGBA32U, 2, 66, 66, 1, 1);
  for (UINT i = 0; i < n; i++) {
    const UINT cx = 66 * (i & 1), cy = 66 * (i >> 1 & 1); const D3D11_BOX box = {cx, cy, 0, cx + 66, cy + 66, 1};
    region(&s, 0, cx, cy, 0, &t[(i * 7 + i / 5) % 4], 0, 0); region(&d, 0, 264 * (i * 5 % side), 264 * (i / side % side), 0, &s, 0, &box);
  }
  snprintf(what, sizeof what, "%u tiles of 66 x 66 blocks in a frame", n); told(what, &d);
  drop(&s); drop(&d); for (int k = 0; k < 4; k++) drop(&t[k]);
}
static void levels(void) {
  // (levels of 16, 8, 4, 2 and 1 texels; of 4, 2 and 1. A block is the least any of the first has)
  Tex b = make(BC3, 2, 16, 16, 1, 5), u = make(RGBA32U, 2, 4, 4, 1, 3), v = make(RGBA32U, 2, 8, 8, 1, 4);
  for (UINT m = 0; m < 3; m++) region(&b, m, 0, 0, 0, &u, m, 0);
  region(&b, 3, 0, 0, 0, &v, 3, 0); { const D3D11_BOX one = {2, 1, 0, 3, 2, 1}; region(&b, 4, 0, 0, 0, &v, 1, &one); }
  told("levels of 16 to 1 texels, of blocks", &b);
  region(&v, 0, 5, 6, 0, &b, 4, 0); region(&v, 1, 3, 0, 0, &b, 3, 0); region(&v, 2, 1, 1, 0, &b, 2, 0); told("levels smaller than a block, read as a texel", &v);
  drop(&b); drop(&u); drop(&v);
  // (levels of 20 x 12, 10 x 6 and 5 x 3 texels: 5 x 3, 3 x 2 and 2 x 1 blocks; a box may end at the level's edge, inside of a block)
  b = make(BC7, 2, 20, 12, 1, 3); u = make(RGBA32U, 2, 6, 4, 1, 1);
  { const D3D11_BOX box = {2, 1, 0, 4, 3, 1}, end = {4, 0, 0, 10, 6, 1}, corner = {8, 4, 0, 10, 6, 1};
    region(&b, 1, 4, 0, 0, &u, 0, &box); region(&b, 2, 0, 0, 0, &u, 0, &(D3D11_BOX){0, 0, 0, 2, 1, 1}); told("a level whose blocks reach over its edge", &b);
    region(&u, 0, 0, 0, 0, &b, 1, &end); region(&u, 0, 5, 3, 0, &b, 1, &corner); told("a box that ends at such a level's edge", &u); }
  drop(&b); drop(&u);
}
static void slices(void) {
  Tex a = make(RGBA32U, 2, 8, 8, 3, 2), b = make(BC7, 2, 32, 32, 4, 2);
  region(&b, 2 * 2 + 1, 0, 0, 0, &a, 1 * 2 + 1, 0); { const D3D11_BOX box = {1, 2, 0, 5, 8, 1}; region(&b, 3 * 2, 8, 4, 0, &a, 2 * 2, &box); } told("slices of an array", &b);
  drop(&b); b = make(BC7, 2, 32, 32, 3, 2); whole(&b, &a); told("an array, all of it", &b);
  drop(&a); drop(&b);
  a = make(RG32U, 3, 8, 8, 6, 2); b = make(BC1, 3, 32, 32, 8, 2);
  { const D3D11_BOX box = {1, 1, 1, 7, 5, 5}; region(&b, 0, 4, 12, 3, &a, 0, &box); region(&b, 1, 0, 0, 1, &a, 1, 0); } told("slices of a volume", &b);
  { const D3D11_BOX box = {4, 8, 2, 20, 28, 7}; region(&a, 0, 2, 1, 1, &b, 0, &box); } told("slices of a volume of blocks", &a);
  drop(&a); drop(&b);
}
static void outside(void) {
  // (Direct3D 11 leaves open what a box outside of a texture gives. The copies around it must be made)
  Tex a = make(RGBA32U, 2, 8, 8, 1, 1), b = make(BC3, 2, 32, 32, 1, 1), c = make(BC3, 2, 32, 32, 1, 1);
  const D3D11_BOX past = {6, 6, 0, 12, 9, 1}, empty = {3, 3, 0, 3, 5, 1}, turned = {5, 5, 0, 2, 7, 1}, two = {0, 0, 0, 2, 2, 1}, blocks = {24, 0, 0, 40, 4, 1};
  region(&b, 0, 0, 0, 0, &a, 0, &two); region(&b, 0, 8, 8, 0, &a, 0, &past); region(&b, 0, 28, 28, 0, &a, 0, &two); region(&b, 0, 64, 0, 0, &a, 0, &two);
  region(&b, 0, 4, 20, 0, &a, 0, &empty); region(&b, 0, 4, 20, 0, &a, 0, &turned); region(&b, 0, 0, 16, 0, &a, 0, &two); region(&b, 0, 20, 12, 0, &c, 0, &blocks);
  told("boxes that reach outside, and empty ones", &b);
  // (empty in depth: a texture that is not a volume is 0 to 1 there)
  { const D3D11_BOX flat = {0, 0, 0, 4, 4, 0}, flat1 = {0, 0, 1, 4, 4, 1}, back = {0, 0, 1, 4, 4, 0}; Tex e = make(RGBA32U, 2, 8, 8, 1, 1), v = make(RGBA32U, 3, 8, 8, 4, 1);
    const D3D11_BOX *of[3] = {&flat, &flat1, &back};
    for (int k = 0; k < 3; k++) { region(&b, 0, 0, 16, 0, &a, 0, of[k]); region(&e, 0, 2, 2, 0, &a, 0, of[k]); region(&v, 0, 1, 1, 1, &v, 0, of[k]); region(&e, 0, 4, 0, 0, &v, 0, of[k]); }
    told("boxes empty in depth, into blocks", &b); told("boxes empty in depth, into the same format", &e); told("boxes empty in depth, of a volume", &v); drop(&e); drop(&v); }
  drop(&a); drop(&b); drop(&c);
}
static void within(void) {
  Tex a = make(BC1, 2, 32, 32, 1, 1), v = make(RG32U, 3, 8, 8, 4, 1); const D3D11_BOX box = {0, 0, 0, 16, 12, 1}, over = {4, 4, 0, 24, 24, 1}, up = {0, 0, 0, 4, 4, 2};
  region(&a, 0, 16, 16, 0, &a, 0, &box); told("within one level", &a);
  region(&a, 0, 8, 8, 0, &a, 0, &over); told("within one level, onto a part of itself", &a);
  region(&v, 0, 3, 3, 2, &v, 0, &up); told("within a volume", &v); drop(&a); drop(&v);
}
// a depth buffer cleared, copied into floats; floats copied into a depth buffer, and out of it
static void depths(void) {
  static const Format D32 = F(R32_TYPELESS, 1, 4), R32F = F(R32_FLOAT, 1, 4), R32U = F(R32_UINT, 1, 4), D16 = F(D16_UNORM, 1, 2), R16U = F(R16_UINT, 1, 2);
  Tex z = make_bound(D32, 2, 16, 16, 2, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_DEPTH_STENCIL), f = make(R32F, 2, 16, 16, 2, 1), g = make(R32F, 2, 16, 16, 2, 1), u = make(R32U, 2, 16, 16, 2, 1);
  D3D11_DEPTH_STENCIL_VIEW_DESC d; ID3D11DepthStencilView *v; memset(&d, 0, sizeof d); d.Format = DXGI_FORMAT_D32_FLOAT; d.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY; d.Texture2DArray.ArraySize = 1;
  for (UINT k = 0; k < 2; k++) {
    const float depth = k ? 0.625f : 0.1f; d.Texture2DArray.FirstArraySlice = k; check(ID3D11Device_CreateDepthStencilView(dev, z.r, &d, &v), "CreateDepthStencilView");
    ID3D11DeviceContext_ClearDepthStencilView(ctx, v, D3D11_CLEAR_DEPTH, depth, 0); ID3D11DepthStencilView_Release(v);
    for (UINT i = 0; i < 256; i++) memcpy(part(&z, k) + 4 * i, &depth, 4);
  }
  region(&f, 1, 0, 0, 0, &z, 0, 0); told("a layer of depths into floats", &f); whole(&u, &z); told("depths into integers", &u);
  for (UINT i = 0; i < 512; i++) { const float x = (float)i / 512; memcpy(g.mem + 4 * i, &x, 4); }
  for (UINT k = 0; k < 2; k++) ID3D11DeviceContext_UpdateSubresource(ctx, g.r, k, 0, part(&g, k), 64, 0);
  region(&z, 1, 0, 0, 0, &g, 0, 0); whole(&f, &z); told("floats into a layer of depths", &f);
  whole(&u, &g); whole(&z, &u); whole(&f, &z); told("integers into depths", &f);
  drop(&z); drop(&f); drop(&g); drop(&u);
  z = make_bound(D16, 2, 16, 8, 1, 1, D3D11_BIND_DEPTH_STENCIL); u = make(R16U, 2, 16, 8, 1, 1); f = make(R16U, 2, 16, 8, 1, 1);
  check(ID3D11Device_CreateDepthStencilView(dev, z.r, 0, &v), "CreateDepthStencilView"); ID3D11DeviceContext_ClearDepthStencilView(ctx, v, D3D11_CLEAR_DEPTH, 1, 0); ID3D11DepthStencilView_Release(v); memset(z.mem, 0xff, 256);
  whole(&u, &z); told("depths of 16 bits into integers", &u); whole(&z, &f); whole(&u, &z); told("integers into depths of 16 bits, and back", &u);
  drop(&z); drop(&u); drop(&f);
}
// floats outside of 0 to 1 into a depth buffer: Direct3D 11 keeps their bits. A host that can write depths only by drawing has
// the nearest of 0 and 1 (docs/spec/host.md), which is what this asks for
static void clamped(void) {
  static const Format D32 = F(R32_TYPELESS, 1, 4), R32F = F(R32_FLOAT, 1, 4); float x[256]; UINT of, bad;
  Tex z = make_bound(D32, 2, 16, 16, 1, 1, D3D11_BIND_DEPTH_STENCIL), f = make(R32F, 2, 16, 16, 1, 1), g = make(R32F, 2, 16, 16, 1, 1);
  for (int i = 0; i < 256; i++) x[i] = (float)(i - 64) / 64;
  memcpy(g.mem, x, sizeof x); ID3D11DeviceContext_UpdateSubresource(ctx, g.r, 0, 0, g.mem, 64, 0);
  whole(&z, &g); whole(&f, &z);
  for (int i = 0; i < 256; i++) x[i] = x[i] < 0 ? 0 : x[i] > 1 ? 1 : x[i];
  memcpy(f.mem, x, sizeof x); bad = wrong(&f, &of); printf("copies: gpu floats of -1 to 3 into depths: %u of %u as 0 to 1\n", of - bad, of);
  drop(&z); drop(&f); drop(&g);
}
// depth buffers of 21 MiB, two slices, cleared and copied over and over: what the copies go through is made once
static void large_depths(const char *what, UINT times) {
  enum { SIDE = 2304 }; static const Format D32 = F(R32_TYPELESS, 1, 4), R32F = F(R32_FLOAT, 1, 4); ID3D11DepthStencilView *v[2];
  Tex z = make_bound(D32, 2, SIDE, SIDE, 2, 1, D3D11_BIND_DEPTH_STENCIL), f = make(R32F, 2, SIDE, SIDE, 2, 1);
  D3D11_DEPTH_STENCIL_VIEW_DESC d; memset(&d, 0, sizeof d); d.Format = DXGI_FORMAT_D32_FLOAT; d.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY; d.Texture2DArray.ArraySize = 1;
  for (UINT k = 0; k < 2; k++) { d.Texture2DArray.FirstArraySlice = k; check(ID3D11Device_CreateDepthStencilView(dev, z.r, &d, &v[k]), "CreateDepthStencilView"); }
  for (UINT i = 0; i < times; i++) {
    const float depth = (float)(i + 1) / 16; const UINT k = i & 1; float *to = (float *)part(&z, k);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, v[k], D3D11_CLEAR_DEPTH, depth, 0); for (UINT j = 0; j < SIDE * SIDE; j++) to[j] = depth;
    region(&f, k, 0, 0, 0, &z, k, 0);
  }
  told(what, &f); for (UINT k = 0; k < 2; k++) ID3D11DepthStencilView_Release(v[k]);
  drop(&z); drop(&f);
}
// n frames shown, with no copy in them
static void frames(UINT n) {
  WNDCLASSA wc = {0}; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11copies"; RegisterClassA(&wc);
  HWND w = CreateWindowExA(0, "d3d11copies", "copies", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, 0, 0, wc.hInstance, 0); IDXGIFactory2 *factory; IDXGISwapChain1 *swap;
  check(CreateDXGIFactory1(&IID_IDXGIFactory2, (void **)&factory), "CreateDXGIFactory1");
  DXGI_SWAP_CHAIN_DESC1 sd = {0}; sd.Width = sd.Height = 64; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1;
  check(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)dev, w, &sd, 0, 0, &swap), "CreateSwapChainForHwnd");
  while (n--) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m); check(IDXGISwapChain1_Present(swap, 0, 0), "Present"); }
}
// a target of signed bytes: a host may make it in a format of floats, and then has not its bits
static void drawn(void) {
  static const Format S8 = F(R8G8B8A8_SNORM, 1, 4), U8 = F(R8G8B8A8_UINT, 1, 4); static const float colour[4] = {1, -1, 0, 1}; static const BYTE texel[4] = {127, 129, 0, 127};
  Tex t = make_bound(S8, 2, 8, 8, 1, 1, D3D11_BIND_RENDER_TARGET), u = make(U8, 2, 8, 8, 1, 1), after = make(RGBA32U, 2, 8, 8, 1, 1), b = make(BC3, 2, 32, 32, 1, 1); ID3D11RenderTargetView *v;
  check(ID3D11Device_CreateRenderTargetView(dev, t.r, 0, &v), "CreateRenderTargetView"); ID3D11DeviceContext_ClearRenderTargetView(ctx, v, colour); ID3D11RenderTargetView_Release(v);
  for (UINT i = 0; i < 64; i++) memcpy(t.mem + 4 * i, texel, 4);
  whole(&u, &t); whole(&b, &after); told("a target of signed bytes into integers", &u); told("the copy after it", &b); drop(&t); drop(&u); drop(&after); drop(&b);
  // (the same for one of 16-bit normalized numbers: made in floats it has the format of the texture it is copied into, not its bits)
  { static const Format U16 = F(R16G16B16A16_UNORM, 1, 8), F16 = F(R16G16B16A16_FLOAT, 1, 8); static const WORD bits[4] = {0x4000, 0x2000, 0, 0x1000};
    static const float numbers[4] = {0x4000 / 65535.0f, 0x2000 / 65535.0f, 0, 0x1000 / 65535.0f}; Tex n = make_bound(U16, 2, 8, 8, 1, 1, D3D11_BIND_RENDER_TARGET), f = make(F16, 2, 8, 8, 1, 1);
    check(ID3D11Device_CreateRenderTargetView(dev, n.r, 0, &v), "CreateRenderTargetView"); ID3D11DeviceContext_ClearRenderTargetView(ctx, v, numbers); ID3D11RenderTargetView_Release(v);
    for (UINT i = 0; i < 64; i++) memcpy(n.mem + 8 * i, bits, 8);
    whole(&f, &n); told("a target of 16-bit normalized numbers into floats", &f); drop(&n); drop(&f); }
}

int main(void) {
  static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
  setvbuf(stdout, 0, _IONBF, 0);
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, &level, 1, D3D11_SDK_VERSION, &dev, 0, &ctx), "D3D11CreateDevice");
  pairs(); levels(); slices(); outside(); within(); depths(); clamped(); drawn(); large_depths("depths of 21 MiB, 8 times", 8);
  tiles(9, 3); tiles(256, 8);
  { Tex a = make(RGBA32U, 2, 2048, 640, 1, 1), b = make(BC3, 2, 8192, 2560, 1, 1); whole(&b, &a); told("20 MiB at once", &b);
    { const D3D11_BOX all_but_a_row = {0, 0, 0, 8192, 2556, 1}; region(&b, 0, 0, 4, 0, &b, 0, &all_but_a_row); told("20 MiB within one level, a row down", &b); } drop(&a); drop(&b); }
  frames(80); large_depths("depths of 21 MiB after 80 frames", 2);
  printf("copies: %d asked for\ncopies: done\n", asked);
  return 0;
}
