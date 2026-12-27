// SPDX-License-Identifier: GPL-2.0-or-later
// Direct3D 9 on the GPU ring. The device of d3d9*.c keeps every object and state; this file turns what an app
// asks to see (Clear, DrawPrimitive, DrawIndexedPrimitive, Present) into the explicit records of rt/d3d12_cmd.h,
// which say what WebGPU should do: shaders as WGSL text (written by d3d9_ffp.c from the fixed-function state),
// pipelines, samplers, buffer and texture bytes, passes, draws. Nothing of Direct3D 12 is involved. The same
// records go to the null back end in Node, which checks them and draws nothing.
//
// At each draw the device's state becomes: a vertex key and a fragment key (-> two shaders), a pipeline (the
// shaders, the vertex layout from the declaration, raster / depth / blend state, the target's formats), a
// uniform block (matrices, lights, material, fog, ...), the texture and sampler of stage 0, the vertex and index
// buffers. Buffers and textures are created on the GPU when first used and written when their `dirty` counters
// have moved (a buffer: the bytes its locks named, in the way the locks' flags allow; for a lock of all of a
// large buffer, only the bytes that differ from what the GPU holds). A pass begins when the
// target changes and at every Clear.
//
// ---- Direct3D 9's conventions where they differ from WebGPU's: each is handled once, here or in d3d9_ffp.c ----
//  D3DCOLOR        0xAARRGGBB, in memory B G R A. A8R8G8B8 / X8R8G8B8 textures and targets are WebGPU's
//                  bgra8unorm as they are (X8: the fragment key says alpha reads 1). Colours in render states and
//                  Clear are unpacked by color_rgba(). Vertex colours are swizzled in the vertex shader.
//  Pixel centres   Direct3D 9: whole numbers; WebGPU: halves. uniforms(): `half_pixel` moves every transformed
//                  position by (+0.5, +0.5) pixel, and XYZRHW positions are mapped by `screen_scale / _offset`
//                  with the same half pixel in it. The viewport and scissor rectangles are then the same numbers.
//  Clip space      the same in both (x, y in -w..w, y up; z in 0..w), so projection matrices pass unchanged and
//                  the viewport's MinZ / MaxZ are WebGPU's depth range. An XYZRHW vertex's z is the depth itself.
//  Matrices        row vectors (v x World x View x Projection), stored row by row: uploaded as they are, which
//                  WGSL reads as the transposes, so the shader multiplies from the left (d3d9_ffp.h).
//  Winding         D3DCULL_CCW (the default) culls counter-clockwise triangles: the front face is the clockwise
//                  one. pipeline(): front face clockwise always; CCW culls the back, CW culls the front.
//  Depth bias      D3DRS_DEPTHBIAS is a float in depth units, WebGPU's an integer count of the smallest depth
//                  step: times 2^24, for the 24-bit depth buffers apps ask for (pipeline()).
//  Triangle fans   WebGPU has none: fan_indices() draws them as indexed lists (0, i + 1, i + 2).
//  Points          one pixel in WebGPU: a point list is drawn as instanced four-vertex strips (d3d9_ffp.c sizes them).
//  Alpha test      not in WebGPU: the fragment shader discards.
//  A texture that is also the target: undefined in Direct3D 9, an error in WebGPU. The draw is left out.
#include <math.h>
#include "d3d9.h"
#include "d3d9_ffp.h"
#include "d3d9_sm.h"
#include "gpu_ring.h"
#include "vfs.h"

enum { RS_ZENABLE = 7, RS_FILLMODE = 8, RS_SHADEMODE = 9, RS_ZWRITEENABLE = 14, RS_ALPHATESTENABLE = 15, RS_SRCBLEND = 19, RS_DESTBLEND = 20, RS_CULLMODE = 22, RS_ZFUNC = 23,
  RS_ALPHAREF = 24, RS_ALPHAFUNC = 25, RS_ALPHABLENDENABLE = 27, RS_FOGENABLE = 28, RS_SPECULARENABLE = 29, RS_FOGCOLOR = 34, RS_FOGTABLEMODE = 35, RS_FOGSTART = 36, RS_FOGEND = 37,
  RS_FOGDENSITY = 38, RS_RANGEFOGENABLE = 48, RS_STENCILENABLE = 52, RS_STENCILFAIL = 53, RS_STENCILREF = 57, RS_STENCILMASK = 58, RS_STENCILWRITEMASK = 59, RS_TWOSIDEDSTENCILMODE = 185, RS_CCW_STENCILFAIL = 186, RS_TEXTUREFACTOR = 60, RS_LIGHTING = 137, RS_AMBIENT = 139, RS_FOGVERTEXMODE = 140, RS_COLORVERTEX = 141,
  RS_LOCALVIEWER = 142, RS_NORMALIZENORMALS = 143, RS_DIFFUSEMATERIALSOURCE = 145, RS_SPECULARMATERIALSOURCE = 146, RS_AMBIENTMATERIALSOURCE = 147, RS_EMISSIVEMATERIALSOURCE = 148,
  RS_VERTEXBLEND = 151, RS_CLIPPLANEENABLE = 152, RS_POINTSIZE = 154, RS_POINTSIZE_MIN = 155, RS_POINTSPRITEENABLE = 156, RS_POINTSCALEENABLE = 157, RS_POINTSCALE_A = 158,
  RS_POINTSCALE_B = 159, RS_POINTSCALE_C = 160, RS_POINTSIZE_MAX = 166, RS_INDEXEDVERTEXBLENDENABLE = 167, RS_COLORWRITEENABLE = 168, RS_BLENDOP = 171, RS_SCISSORTESTENABLE = 174,
  RS_SLOPESCALEDEPTHBIAS = 175, RS_DEPTHBIAS = 195, RS_SEPARATEALPHABLENDENABLE = 206, RS_SRCBLENDALPHA = 207, RS_DESTBLENDALPHA = 208, RS_BLENDOPALPHA = 209 };
enum { TSS_COLOROP = 1, TSS_COLORARG1, TSS_COLORARG2, TSS_ALPHAOP, TSS_ALPHAARG1, TSS_ALPHAARG2, TSS_TEXCOORDINDEX = 11, TSS_TEXTURETRANSFORMFLAGS = 24, TSS_COLORARG0 = 26, TSS_ALPHAARG0 = 27, TSS_RESULTARG = 28 };
enum { SAMP_ADDRESSU = 1, SAMP_ADDRESSV, SAMP_ADDRESSW, SAMP_BORDERCOLOR, SAMP_MAGFILTER, SAMP_MINFILTER, SAMP_MIPFILTER, SAMP_MIPMAPLODBIAS, SAMP_MAXMIPLEVEL, SAMP_MAXANISOTROPY };
enum { PT_POINTLIST = 1, PT_LINELIST, PT_LINESTRIP, PT_TRIANGLELIST, PT_TRIANGLESTRIP, PT_TRIANGLEFAN };
enum { TS_VIEW = 2, TS_PROJECTION = 3, TS_TEXTURE0 = 16, TS_WORLD = 256 };
enum { DXGI_R32G32B32A32_FLOAT = 2, DXGI_R32G32B32_FLOAT = 6, DXGI_R32G32_FLOAT = 16, DXGI_R8G8B8A8_UNORM = 28, DXGI_D32_FLOAT = 40, DXGI_R32_FLOAT = 41, DXGI_D24_UNORM_S8_UINT = 45,
       DXGI_D16_UNORM = 55, DXGI_B8G8R8A8_UNORM = 87, DXGI_B8G8R8X8_UNORM = 88,
       DXGI_R16G16B16A16_FLOAT = 10, DXGI_R16G16_FLOAT = 34, DXGI_R16_FLOAT = 54 };

// What is not handled is said once (and stops a strict run), then the draw goes on without it or is left out
#define UNSURE_ONCE(...) do { static int told_; if (!told_++) com_unsure(__VA_ARGS__); } while (0)
static float f32_of(u32 bits) { float f; memcpy(&f, &bits, 4); return f; }
static u32 bits_of(float f) { u32 v; memcpy(&v, &f, 4); return v; }
// D3DCOLOR 0xAARRGGBB -> r g b a
static void color_rgba(u32 c, float out[4]) { out[0] = (float)((c >> 16) & 255) / 255.0f; out[1] = (float)((c >> 8) & 255) / 255.0f; out[2] = (float)(c & 255) / 255.0f; out[3] = (float)(c >> 24) / 255.0f; }

static u32 next_id = 1;
static struct { u64 draws, skipped, passes, readbacks, buffer_writes, buffer_bytes, buffer_bytes_kept, texture_writes, texture_bytes, uniform_bytes; u32 buffers, textures; } stat;
static void rec(u32 op, const u32 *w, u32 n) { u8 *p = rt_gpu_rec_begin(op, 4 * n); memcpy(p, w, 4 * n); rt_gpu_rec_end_quiet(); }

// ---- resources ----
// D3DFORMAT -> the DXGI number the ring names formats by; 0: not a format this front end draws with
static u32 dxgi_of(u32 format) {
  switch (format) {
  case FMT_A8R8G8B8: return DXGI_B8G8R8A8_UNORM;
  case FMT_X8R8G8B8: return DXGI_B8G8R8X8_UNORM;
  case 111: return DXGI_R16_FLOAT;                                     // R16F
  case 112: return DXGI_R16G16_FLOAT;                                  // G16R16F
  case 113: return DXGI_R16G16B16A16_FLOAT;                            // A16B16G16R16F
  case 114: return DXGI_R32_FLOAT;                                     // R32F (Tag's paint maps: docs/tag.md)
  case 115: return DXGI_R32G32_FLOAT;                                  // G32R32F
  case 116: return DXGI_R32G32B32A32_FLOAT;                            // A32B32G32R32F
  case 75: case 77: case 79: case 83: return DXGI_D24_UNORM_S8_UINT;   // D24S8, D24X8, D24X4S4, D24FS8
  case 70: case 73: case 80: return DXGI_D16_UNORM;                    // D16_LOCKABLE, D15S1, D16
  case 71: case 82: return DXGI_D32_FLOAT;                             // D32, D32F_LOCKABLE
  default: return 0;
  }
}
// A texture's format on the GPU: the ones above, the block formats as they are (DXT2 and DXT4 are DXT3 and DXT5 whose
// colours the app multiplied by alpha itself: sampled the same), and the small formats, which WebGPU does not have,
// widened to A8R8G8B8 as they are sent (small_format). 0: not a format this front end draws with
enum { DXGI_BC1_UNORM = 71, DXGI_BC2_UNORM = 74, DXGI_BC3_UNORM = 77 };
#define DXT(n) ((u32)'D' | (u32)'X' << 8 | (u32)'T' << 16 | (u32)('0' + (n)) << 24)
static int small_format(u32 format) {
  switch (format) { case 20: case 23: case 24: case 25: case 26: case 28: case 30: case 32: case 33: case 50: case 51: case 52: return 1; default: return 0; }
}
static u32 texture_format(u32 format) {
  if (format == DXT(1)) return DXGI_BC1_UNORM;
  if (format == DXT(2) || format == DXT(3)) return DXGI_BC2_UNORM;
  if (format == DXT(4) || format == DXT(5)) return DXGI_BC3_UNORM;
  return small_format(format) ? DXGI_B8G8R8A8_UNORM : dxgi_of(format);
}
// One row of a small format as A8R8G8B8 (0xAARRGGBB). A channel of n bits is widened by repeating its high bits, which
// is v * 255 / (2^n - 1) rounded; a format without alpha reads as 1, one with only alpha as black
static void widen_row(u32 format, const u8 *src, u32 *out, u32 width) {
  #define X4(v) (((v) & 15) * 17u)
  #define X5(v) (((v) & 31) << 3 | ((v) & 31) >> 2)
  #define X6(v) (((v) & 63) << 2 | ((v) & 63) >> 4)
  #define ARGB(a, r, g, b) ((u32)(a) << 24 | (u32)(r) << 16 | (u32)(g) << 8 | (u32)(b))
  for (u32 x = 0; x < width; x++) {
    u32 v;
    switch (format) {
    case 20: out[x] = ARGB(255, src[3 * x + 2], src[3 * x + 1], src[3 * x]); break;                                              // R8G8B8
    case 23: v = ((const u16 *)src)[x]; out[x] = ARGB(255, X5(v >> 11), X6(v >> 5), X5(v)); break;                               // R5G6B5
    case 24: v = ((const u16 *)src)[x]; out[x] = ARGB(255, X5(v >> 10), X5(v >> 5), X5(v)); break;                               // X1R5G5B5
    case 25: v = ((const u16 *)src)[x]; out[x] = ARGB(v >> 15 ? 255 : 0, X5(v >> 10), X5(v >> 5), X5(v)); break;                 // A1R5G5B5
    case 26: v = ((const u16 *)src)[x]; out[x] = ARGB(X4(v >> 12), X4(v >> 8), X4(v >> 4), X4(v)); break;                        // A4R4G4B4
    case 28: out[x] = (u32)src[x] << 24; break;                                                                                  // A8
    case 30: v = ((const u16 *)src)[x]; out[x] = ARGB(255, X4(v >> 8), X4(v >> 4), X4(v)); break;                                // X4R4G4B4
    case 32: case 33: out[x] = ARGB(format == 33 ? 255 : src[4 * x + 3], src[4 * x], src[4 * x + 1], src[4 * x + 2]); break;     // A8B8G8R8, X8B8G8R8
    case 50: out[x] = ARGB(255, src[x], src[x], src[x]); break;                                                                  // L8
    case 51: out[x] = ARGB(src[2 * x + 1], src[2 * x], src[2 * x], src[2 * x]); break;                                           // A8L8
    default: out[x] = ARGB(X4(src[x] >> 4), X4(src[x]), X4(src[x]), X4(src[x])); break;                                          // A4L4 (52)
    }
  }
}
// GPU_R_RESOURCE: dimension 0 a buffer, 2 a 2D texture, 3 a volume; flags 1 a render target, 2 a depth buffer.
// A target is GPU_RESOURCE_SCALABLE: nothing here reads one by its pixels (positions move by half a pixel of the
// app's size, uniforms(); textures are read through normalized coordinates), so the host may draw it larger
static u32 resource(u32 dim, u32 format, u32 width, u32 height, u32 depth, u32 mips, u32 flags) {
  if (flags & 3) flags |= GPU_RESOURCE_SCALABLE;
  u32 w[14] = {next_id++, dim, format, width, 0, height, depth, mips, 1, flags, 1, 0, 0, 0};
  rec(GPU_R_RESOURCE, w, 14);
  return w[0];
}
static void destroy(u32 id) { if (id) rec(GPU_R_DESTROY, &id, 1); }
// Bytes for a buffer, in pieces the ring takes; `bytes` are rounded up to words (the buffer on the GPU is)
static void write_buffer(u32 id, u32 offset, const u8 *src, u32 bytes, u32 mode) {
  for (u32 at = 0; at < bytes;) {
    u32 n = bytes - at; if (n > (4u << 20)) n = 4u << 20;
    u32 padded = (n + 3) & ~3u;
    u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_BUFFER, 16 + padded); u32 *w = (u32 *)p;
    w[0] = id; w[1] = offset + at; w[2] = padded; w[3] = at ? GPU_WRITE_APPEND : mode;
    memcpy(p + 16, src + at, n); rt_gpu_rec_end_quiet();
    stat.buffer_writes++; stat.buffer_bytes += padded;
    at += n;
  }
}
// (`layer`: the first array layer written, a cube map's face; or the first slice of a volume)
static void write_texture_at(u32 id, u32 mip, u32 layer, u32 width, u32 height, u32 depth, const u8 *src, u32 pitch) {
  u32 rows = (4u << 20) / (pitch ? pitch : 1); if (!rows) rows = 1;
  for (u32 z = 0; z < depth; z++) for (u32 y = 0; y < height; y += rows) {
    u32 n = height - y < rows ? height - y : rows;
    u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + n * pitch); u32 *w = (u32 *)p;
    w[0] = id; w[1] = mip; w[2] = 0; w[3] = y; w[4] = layer + z; w[5] = width; w[6] = n; w[7] = 1; w[8] = pitch;
    memcpy(p + 36, src + (size_t)z * height * pitch + (size_t)y * pitch, (size_t)n * pitch); rt_gpu_rec_end_quiet();
    stat.texture_writes++; stat.texture_bytes += n * pitch;
  }
}
// A level of a texture as the app keeps it, in its own format: a block format goes in whole rows of blocks (a level
// smaller than a block is one block), a small one is widened first
static void write_level(u32 id, u32 mip, u32 layer, u32 format, u32 width, u32 height, u32 depth, const u8 *src, u32 pitch) {
  u32 gpu = texture_format(format);
  if (gpu == DXGI_BC1_UNORM || gpu == DXGI_BC2_UNORM || gpu == DXGI_BC3_UNORM) {
    u32 blocks = (height + 3) / 4, most = (4u << 20) / pitch; if (!most) most = 1;
    for (u32 z = 0; z < depth; z++) for (u32 y = 0; y < blocks; y += most) {
      u32 n = blocks - y < most ? blocks - y : most;
      u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + n * pitch); u32 *w = (u32 *)p;
      w[0] = id; w[1] = mip; w[2] = 0; w[3] = 4 * y; w[4] = layer + z; w[5] = (width + 3) & ~3u; w[6] = 4 * n; w[7] = 1; w[8] = pitch;
      memcpy(p + 36, src + ((size_t)z * blocks + y) * pitch, (size_t)n * pitch); rt_gpu_rec_end_quiet();
      stat.texture_writes++; stat.texture_bytes += n * pitch;
    }
  } else if (small_format(format)) {
    u32 *wide = malloc((size_t)4 * width * height * depth);
    for (u32 y = 0; y < height * depth; y++) widen_row(format, src + (size_t)y * pitch, wide + (size_t)y * width, width);
    write_texture_at(id, mip, layer, width, height, depth, (const u8 *)wide, 4 * width); free(wide);
  } else write_texture_at(id, mip, layer, width, height, depth, src, pitch);
}
static void write_texture(u32 id, u32 mip, u32 width, u32 height, u32 depth, const u8 *src, u32 pitch) { write_texture_at(id, mip, 0, width, height, depth, src, pitch); }

// A lock for writing: which bytes may change, and what the lock promised about the ones draws have read.
// DISCARD lets the back end hand out new storage, so it is honoured only where nothing outside the lock can be
// missed: a dynamic buffer, or a lock of the whole buffer.
void d3d9_gpu_buffer_locked(Buffer9 *b, u32 offset, u32 size, u32 flags) {
  u32 end = size ? offset + size : b->size, mode = GPU_WRITE_ORDERED;
  if ((flags & LOCK_DISCARD) && ((b->usage & USAGE_DYNAMIC) || (!offset && end == b->size))) mode = GPU_WRITE_DISCARD;
  else if (flags & LOCK_NOOVERWRITE) mode = GPU_WRITE_APPEND;
  if (mode == GPU_WRITE_DISCARD || !b->gpu_pending) { b->gpu_mode = (u8)mode; b->gpu_lo = offset; b->gpu_hi = end; }
  else {
    if (mode == GPU_WRITE_ORDERED && b->gpu_mode == GPU_WRITE_APPEND) b->gpu_mode = GPU_WRITE_ORDERED;
    if (offset < b->gpu_lo) b->gpu_lo = offset; if (end > b->gpu_hi) b->gpu_hi = end;
  }
  b->gpu_pending = 1;
}
// The bytes between *lo and *hi that differ from the GPU's copy, narrowed to whole words (none: *hi == *lo).
static void changed(const u8 *now, const u8 *sent, u32 size, u32 *lo, u32 *hi) {
  u32 l = *lo, h = *hi; u64 x, y;
  while (l + 8 <= h) { memcpy(&x, now + l, 8); memcpy(&y, sent + l, 8); if (x != y) break; l += 8; }
  while (l < h && now[l] == sent[l]) l++;
  while (h >= l + 8) { memcpy(&x, now + h - 8, 8); memcpy(&y, sent + h - 8, 8); if (x != y) break; h -= 8; }
  while (h > l && now[h - 1] == sent[h - 1]) h--;
  if (h == l) { *lo = *hi = l & ~3u; return; }
  *lo = l & ~3u; *hi = (h + 3) & ~3u; if (*hi > size) *hi = size;
}
enum { COPY_MIN = 16u << 10 };   // smaller buffers are sent whole: comparing would cost about what it saves
static u32 buffer(Buffer9 *b) {
  if (!b->gpu_id) { b->gpu_id = resource(0, 0, b->size, 1, 1, 1, 0); stat.buffers++; }
  if (b->dirty != b->gpu_dirty) {   // its bytes changed: the locked range, or all of it if nothing said which
    u32 lo = b->gpu_pending ? b->gpu_lo & ~3u : 0, hi = b->gpu_pending ? (b->gpu_hi + 3) & ~3u : b->size;   // whole words, of the buffer's own bytes
    if (hi > b->size || hi < lo) hi = b->size;
    u32 mode = b->gpu_pending ? b->gpu_mode : GPU_WRITE_ORDERED;
    // A lock of the whole buffer that keeps its bytes (NOOVERWRITE, or no flag) says nothing of which ones the app
    // wrote: Tag locks a 384 KiB vertex buffer whole a dozen times a frame to append a few vertices. From the second
    // such lock on, the buffer keeps a copy of what the GPU holds and only the bytes that differ are sent. A DISCARD
    // leaves the GPU's other bytes undefined, so the copy is dropped.
    if (mode == GPU_WRITE_DISCARD) { free(b->gpu_copy); b->gpu_copy = 0; }
    else if (!lo && hi == b->size && b->size >= COPY_MIN) {
      if (b->gpu_copy) { changed(b->bits, b->gpu_copy, b->size, &lo, &hi); stat.buffer_bytes_kept += b->size - (hi - lo); }
      else b->gpu_copy = malloc(b->size);   // filled below, with all of it
    }
    if (hi > lo) write_buffer(b->gpu_id, lo, b->bits + lo, hi - lo, mode);
    if (b->gpu_copy && hi > lo) memcpy(b->gpu_copy + lo, b->bits + lo, hi - lo);
    b->gpu_dirty = b->dirty; b->gpu_pending = 0;
  }
  return b->gpu_id;
}
// A texture with all its levels; the ones whose bytes changed are sent again. 0: a format not drawn with.
static u32 texture(Texture9 *t) {
  u32 format = texture_format(t->format), cube = t->o.kind == K_CUBETEXTURE;
  if (!format) return 0;   // a format without a number on the ring
  if (t->usage & (USAGE_RENDERTARGET | USAGE_DEPTHSTENCIL)) { if (format != dxgi_of(t->format)) return 0; }   // drawn into: only as it is
  else if (d3d9_format(t->format)->block && ((t->width | t->height) & 3)) { UNSURE_ONCE("Direct3D 9: a %ux%u texture of 4x4 blocks is not drawn with", t->width, t->height); return 0; }   // WebGPU wants whole blocks, as Direct3D 9 does
  if (!t->gpu_id) {
    t->gpu_id = resource(t->o.kind == K_VOLUMETEXTURE ? 3 : 2, format, t->width, t->height, cube ? 6 : t->depth, t->levels, (t->usage & USAGE_RENDERTARGET) ? 1 : (t->usage & USAGE_DEPTHSTENCIL) ? 2 : 0);
    stat.textures++;
  }
  // a render target's pixels are the GPU's, but a level the app wrote since (UpdateTexture) is sent as any other
  for (u32 i = 0; i < t->levels; i++) {
    if (cube) for (u32 f = 0; f < 6; f++) { Surface9 *s = t->surfaces[f * t->levels + i]; if (s->dirty != s->gpu_dirty) { write_level(t->gpu_id, i, f, t->format, s->desc.width, s->desc.height, 1, s->bits, s->pitch); s->gpu_dirty = s->dirty; } }
    else if (t->o.kind == K_TEXTURE) { Surface9 *s = t->surfaces[i]; if (s->dirty != s->gpu_dirty) { write_level(t->gpu_id, i, 0, t->format, s->desc.width, s->desc.height, 1, s->bits, s->pitch); s->gpu_dirty = s->dirty; } }
    else { Volume9 *v = t->volumes[i]; if (v->dirty != v->gpu_dirty) { write_level(t->gpu_id, i, 0, t->format, v->desc.width, v->desc.height, v->desc.depth, v->bits, v->row_pitch); v->gpu_dirty = v->dirty; } }
  }
  return t->gpu_id;
}
// what a shader reads from a sampler with no texture: black, with an alpha of 1 (Windows' drivers, and Wine)
static u32 no_texture(u32 kind) {
  static u32 ids[3]; static const u8 black[4] = {0, 0, 0, 255}; u32 k = kind == GPU_BIND_TEXTURE_CUBE ? 1 : kind == GPU_BIND_TEXTURE_3D ? 2 : 0;
  if (!ids[k]) {
    ids[k] = resource(k == 2 ? 3 : 2, texture_format(FMT_A8R8G8B8), 1, 1, k == 1 ? 6 : 1, 1, 0); stat.textures++;
    for (u32 f = 0; f < (k == 1 ? 6u : 1u); f++) write_level(ids[k], 0, f, FMT_A8R8G8B8, 1, 1, 1, black, 4);
  }
  return ids[k];
}
static u32 bind_kind(const Texture9 *t) { return t->o.kind == K_CUBETEXTURE ? GPU_BIND_TEXTURE_CUBE : t->o.kind == K_VOLUMETEXTURE ? GPU_BIND_TEXTURE_3D : GPU_BIND_TEXTURE_2D; }
// A surface drawn into: a texture's level, or a texture of its own (the back buffer, a depth buffer)
static u32 target(Surface9 *s, u32 *mip) {
  *mip = 0;
  if (s->o.container) { *mip = s->level; return texture((Texture9 *)s->o.container); }
  if (!s->gpu_id) {
    u32 format = dxgi_of(s->desc.format);
    if (!format) return 0;
    s->gpu_id = resource(2, format, s->desc.width, s->desc.height, 1, 1, (s->desc.usage & USAGE_DEPTHSTENCIL) ? 2 : 1);
    stat.textures++;
  }
  // bytes the app put there itself (UpdateSurface, ColorFill, a lockable back buffer): sent before it is drawn on
  if (s->dirty != s->gpu_dirty && !(s->desc.usage & USAGE_DEPTHSTENCIL)) { write_texture(s->gpu_id, 0, s->desc.width, s->desc.height, 1, s->bits, s->pitch); s->gpu_dirty = s->dirty; }
  return s->gpu_id;
}
// a depth buffer's clear asked with a larger target, which no pass can hold both of: done when the buffer is next in one
static struct { const Surface9 *ds; u32 flags, stencil; float z; } late;
void d3d9_gpu_release(Object9 *o) {
  switch (o->kind) {
  case K_SURFACE: if (late.ds == (Surface9 *)o) late.ds = 0; destroy(((Surface9 *)o)->gpu_id); destroy(((Surface9 *)o)->part_id); break;
  case K_TEXTURE: case K_VOLUMETEXTURE: case K_CUBETEXTURE: destroy(((Texture9 *)o)->gpu_id); break;
  case K_VERTEXBUFFER: case K_INDEXBUFFER: destroy(((Buffer9 *)o)->gpu_id); free(((Buffer9 *)o)->gpu_copy); ((Buffer9 *)o)->gpu_copy = 0; break;
  default: break;
  }
}

// GetRenderTargetData: the level (and face) the surface is of, read back into `dst` once everything drawn before has
// run. The back end writes the rows (bytes a row: `pitch`); without pixels (Node's null back end) it leaves them.
int d3d9_gpu_read(Surface9 *s, u8 *dst, u32 pitch) {
  u32 id = 0, layer = 0;
  if (s->o.container) {
    Texture9 *t = (Texture9 *)s->o.container;
    if (t->o.kind == K_VOLUMETEXTURE || !t->gpu_id) return 0;
    if (t->o.kind == K_CUBETEXTURE) for (u32 f = 0; f < 6; f++) if (t->surfaces[f * t->levels + s->level] == s) layer = f;
    id = t->gpu_id;
  } else id = s->gpu_id;
  if (!id || !dxgi_of(s->desc.format)) return 0;
  u32 w[8] = {id, s->o.container ? s->level : 0, layer, s->desc.width, s->desc.height, pitch, (u32)(uptr)dst, 0};
  rec(GPU_R_READ_TEXTURE, w, 8); rt_gpu_drain(); stat.readbacks++;
  return 1;
}
static void end_pass(void);
// A rectangle of a target's bytes the app changed (a locked DirectDraw surface), sent in order with what was drawn.
// The bytes outside it are not what the GPU has: `dirty` stays as it is, or the next draw would send them all
void d3d9_gpu_write(Surface9 *s, const Rect9 *r) {
  u32 mip, id = target(s, &mip), bpp = d3d9_format(s->desc.format)->bytes, w = (u32)(r->right - r->left), pitch = w * bpp, most = (4u << 20) / pitch;
  if (!id) return;
  for (u32 y = (u32)r->top; y < (u32)r->bottom;) {
    u32 n = (u32)r->bottom - y < most ? (u32)r->bottom - y : most;
    u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + n * pitch); u32 *k = (u32 *)p;
    k[0] = id; k[1] = mip; k[2] = (u32)r->left; k[3] = y; k[4] = 0; k[5] = w; k[6] = n; k[7] = 1; k[8] = pitch;
    for (u32 i = 0; i < n; i++) memcpy(p + 36 + i * pitch, s->bits + (size_t)(y + i) * s->pitch + (size_t)r->left * bpp, pitch);
    rt_gpu_rec_end_quiet(); stat.texture_writes++; stat.texture_bytes += n * pitch; y += n;
  }
  end_pass();
}

// ---- passes ----
static struct { int open, stale, small; u32 color, mip, depth, color_format, depth_format, width, height; Surface9 *part; } pass;
static struct { int sent; Viewport9 vp; Rect9 scissor; } view;
static void end_pass(void) { pass.open = 0; view.sent = 0; }   // the next draw begins its own pass, and says its viewport again
// The pass draws go to: the device's target and depth buffer. With `flags` (D3DCLEAR_*) it starts with a clear.
// Direct3D 9 lets a depth buffer be larger than the target (its top left corner is used); WebGPU wants the two of
// one size, so such a pair draws with a target-sized depth texture of the buffer's own. That is the same as long as
// what is drawn there starts from a depth clear, or does not test depth: `pass.stale` marks a pass whose depth
// contents are not the buffer's (see the draw), in either direction.
static void small_depth(const Surface9 *ds, const Surface9 *t) {
  static int told; if (!told++) rt_log("Direct3D 9: a %ux%u depth buffer with a larger %ux%u target: drawn without depth", ds->desc.width, ds->desc.height, t->desc.width, t->desc.height);
}
static int warm_tried; static void warm_read(void);   // the record of pipelines, below
static int set_pass(Device9 *d, u32 flags, u32 color, float z, u32 stencil) {
  if (!warm_tried) warm_read();
  Surface9 *t = d->targets[0], *ds = d->depth; u32 mip = 0, dmip = 0;
  u32 cid = t ? target(t, &mip) : 0, did = 0; int part = 0, small = 0;
  if (!cid) { UNSURE_ONCE("Direct3D 9: a render target of format %u is not drawn into", t ? t->desc.format : 0); return 0; }
  if (ds) {
    if (ds->desc.width < t->desc.width || ds->desc.height < t->desc.height) small = 1;
    else if (ds->desc.width != t->desc.width || ds->desc.height != t->desc.height) {
      u32 format = dxgi_of(ds->desc.format);
      if (format && (!ds->part_id || ds->part_w != t->desc.width || ds->part_h != t->desc.height)) {
        destroy(ds->part_id); ds->part_w = t->desc.width; ds->part_h = t->desc.height;
        ds->part_id = resource(2, format, ds->part_w, ds->part_h, 1, 1, 2); stat.textures++;
      }
      did = format ? ds->part_id : 0; part = 1;
    } else did = target(ds, &dmip);
  }
  // (Direct3D wants a depth buffer no smaller than the target and says nothing of a draw that uses one that is: it is drawn
  // without depth, and said once. Super Meat Boy times its first frames so)
  pass.small = small;
  if (small && (flags & 6)) {
    if (late.ds && late.ds != ds) UNSURE_ONCE("Direct3D 9: two depth buffers smaller than their targets are cleared before either is drawn with: the first is not cleared");
    if (late.ds != ds) late.flags = 0;
    late.ds = ds; late.flags |= flags & 6; if (flags & 2) late.z = z; if (flags & 4) late.stencil = stencil;
  } else if (did && late.ds == ds) {
    if (late.flags & ~flags & 2) z = late.z; if (late.flags & ~flags & 4) stencil = late.stencil;
    flags |= late.flags; late.ds = 0;
    if (part) UNSURE_ONCE("Direct3D 9: a depth buffer cleared with a larger target is next drawn with a smaller one: only that corner is cleared");
  }
  if (!flags && pass.open && pass.color == cid && pass.mip == mip && pass.depth == did) return 1;
  float c[4]; color_rgba(color, c);
  u32 w[10] = {cid, mip, did, ((flags & 1) ? GPU_PASS_CLEAR_COLOR : 0) | ((flags & 2) && did ? GPU_PASS_CLEAR_DEPTH : 0) | ((flags & 4) && did ? GPU_PASS_CLEAR_STENCIL : 0),
               bits_of(c[0]), bits_of(c[1]), bits_of(c[2]), bits_of(c[3]), bits_of(z), stencil};
  rec(GPU_R_PASS, w, 10);
  if (did && (flags & 2)) { ds->part_written = (u8)part; pass.stale = 0; }   // a clear of the part changes the buffer's corner too
  else pass.stale = did && (part || ds->part_written);
  pass.part = did && part ? ds : 0;
  pass.open = 1; pass.color = cid; pass.mip = mip; pass.depth = did; pass.width = t->desc.width; pass.height = t->desc.height;
  pass.color_format = dxgi_of(t->desc.format); pass.depth_format = did ? dxgi_of(ds->desc.format) : 0;
  stat.passes++;
  return 1;
}
static void set_view(const State9 *s) {
  Rect9 sc = s->rs[RS_SCISSORTESTENABLE] ? s->scissor : (Rect9){0, 0, (s32)pass.width, (s32)pass.height};
  if (view.sent && !memcmp(&view.vp, &s->viewport, sizeof view.vp) && !memcmp(&view.scissor, &sc, sizeof sc)) return;
  view.sent = 1; view.vp = s->viewport; view.scissor = sc;
  const Viewport9 *v = &s->viewport;
  u32 w[10] = {bits_of((float)v->x), bits_of((float)v->y), bits_of((float)v->width), bits_of((float)v->height), bits_of(v->min_z), bits_of(v->max_z),
               (u32)(sc.left < 0 ? 0 : sc.left), (u32)(sc.top < 0 ? 0 : sc.top), (u32)(sc.right > sc.left ? sc.right - sc.left : 0), (u32)(sc.bottom > sc.top ? sc.bottom - sc.top : 0)};
  rec(GPU_R_VIEWPORT, w, 10);
}
// Clear clears the viewport (the scissor rectangle too, when that test is on): a pass that starts by clearing does
// the whole target, which is the same thing as long as the viewport is all of it.
void d3d9_gpu_clear(Device9 *d, u32 flags, u32 color, float z, u32 stencil) {
  const State9 *s = &d->state; const Surface9 *t = d->targets[0];
  if (t && (s->viewport.x || s->viewport.y || s->viewport.width != t->desc.width || s->viewport.height != t->desc.height || s->rs[RS_SCISSORTESTENABLE]))
    UNSURE_ONCE("Direct3D 9: Clear of a part of the target (viewport %u,%u %ux%u of %ux%u) clears all of it", s->viewport.x, s->viewport.y, s->viewport.width, s->viewport.height, t->desc.width, t->desc.height);
  set_pass(d, flags & 7, color, z, stencil);
}

// ---- shaders, samplers, pipelines: made once for each key ----
// A table's first entries are the runtime's own data; only a longer table is one of malloc's blocks. Those lie among a
// 32-bit app's, so an entry of another size moved the app's (Tag's recorded trace: docs/speed.md#the-speed-gate)
enum { FIRST = 64 };
static void *table_room(void *table, const void *first, u32 count, u32 *cap, size_t size) {   // for one entry more
  if (count < *cap) return table;
  *cap *= 2;
  if (table != first) return realloc(table, *cap * size);
  void *longer = malloc(*cap * size); memcpy(longer, first, count * size); return longer;
}
#define TABLE(type, name, count) static type name##_first[FIRST], *name = name##_first; static u32 count, name##_cap = FIRST
#define TABLE_ADD(name, count, ...) (name = table_room(name, name##_first, count, &name##_cap, sizeof *name), name[count++] = (__VA_ARGS__))
typedef struct { FfpVertexKey key; u32 id; } VertexShader;
typedef struct { FfpFragmentKey key; u32 id; } FragmentShader;
TABLE(VertexShader, vertex_shaders, vertex_shader_count); TABLE(FragmentShader, fragment_shaders, fragment_shader_count);
static u32 shader_record(const char *text, size_t len) {
  u8 *p = rt_gpu_rec_begin(GPU_R_SHADER, 8 + (u32)len); u32 *w = (u32 *)p;
  w[0] = next_id++; w[1] = (u32)len; memcpy(p + 8, text, len); rt_gpu_rec_end_quiet();
  return w[0];
}
static char shader_text[16384];
// 0: the generator does not cover the key (said once for each such key)
static u32 vertex_shader(const FfpVertexKey *k) {
  for (u32 i = 0; i < vertex_shader_count; i++) if (!memcmp(&vertex_shaders[i].key, k, sizeof *k)) return vertex_shaders[i].id;
  char hex[2 * sizeof *k + 1], what[256]; ffp_key_hex(k, sizeof *k, hex); ffp_vertex_describe(k, what, sizeof what);
  size_t len = ffp_vertex_wgsl(k, shader_text, sizeof shader_text);
  u32 id = len ? shader_record(shader_text, len) : 0;
  if (!len) com_unsure("Direct3D 9: no fixed-function vertex shader for %s (%s): %s", hex, what, shader_text);
  else if (d3d9_stats) rt_log("Direct3D 9 shader vs %s: %s", hex, what);
  TABLE_ADD(vertex_shaders, vertex_shader_count, (VertexShader){*k, id});
  return id;
}
static u32 fragment_shader(const FfpFragmentKey *k) {
  for (u32 i = 0; i < fragment_shader_count; i++) if (!memcmp(&fragment_shaders[i].key, k, sizeof *k)) return fragment_shaders[i].id;
  char hex[2 * sizeof *k + 1], what[256]; ffp_key_hex(k, sizeof *k, hex); ffp_fragment_describe(k, what, sizeof what);
  size_t len = ffp_fragment_wgsl(k, shader_text, sizeof shader_text);
  u32 id = len ? shader_record(shader_text, len) : 0;
  if (!len) com_unsure("Direct3D 9: no fixed-function fragment shader for %s (%s): %s", hex, what, shader_text);
  else if (d3d9_stats) rt_log("Direct3D 9 shader fs %s: %s", hex, what);
  TABLE_ADD(fragment_shaders, fragment_shader_count, (FragmentShader){*k, id});
  return id;
}

// A sampler: D3DSAMP_* of stage 0. Direct3D's address modes 1 to 3 are the ring's; border and mirror-once clamp.
typedef struct { u8 u, v, w, mag, min, mip, aniso, no_mips; u32 id; } Sampler;
TABLE(Sampler, samplers, sampler_count);
static u32 sampler(const u32 *st) {
  Sampler k = {0};
  k.u = (u8)(st[SAMP_ADDRESSU] >= 1 && st[SAMP_ADDRESSU] <= 2 ? st[SAMP_ADDRESSU] : 3); k.v = (u8)(st[SAMP_ADDRESSV] >= 1 && st[SAMP_ADDRESSV] <= 2 ? st[SAMP_ADDRESSV] : 3);
  k.w = (u8)(st[SAMP_ADDRESSW] >= 1 && st[SAMP_ADDRESSW] <= 2 ? st[SAMP_ADDRESSW] : 3);
  // D3DTEXF_*: 1 point, 2 linear, 3 anisotropic (and the old flat-cubic and Gaussian ones: linear). No mip filter: only the first level.
  k.mag = st[SAMP_MAGFILTER] >= 2; k.min = st[SAMP_MINFILTER] >= 2; k.mip = st[SAMP_MIPFILTER] >= 2; k.no_mips = st[SAMP_MIPFILTER] == 0;
  k.aniso = 1;
  if (st[SAMP_MINFILTER] == 3 || st[SAMP_MAGFILTER] == 3) { k.aniso = (u8)(st[SAMP_MAXANISOTROPY] > 16 ? 16 : st[SAMP_MAXANISOTROPY] < 1 ? 1 : st[SAMP_MAXANISOTROPY]); if (k.aniso > 1) k.mag = k.min = k.mip = 1; }   // WebGPU: anisotropy only with every filter linear
  for (u32 i = 0; i < sampler_count; i++) if (!memcmp(&samplers[i], &k, 8)) return samplers[i].id;
  k.id = next_id++;
  u32 w[9] = {k.id, k.u, k.v, k.w, k.mag, k.min, k.mip, k.aniso, bits_of(k.no_mips ? 0.0f : 32.0f)};
  rec(GPU_R_SAMPLER, w, 9);
  TABLE_ADD(samplers, sampler_count, k);
  return k.id;
}

enum { MAX_VB = 4, MAX_ATTR = 16, MAX_SAMPLERS = 16 };
typedef struct {
  u32 vs, fs, color_format, depth_format; s32 depth_bias; u32 slope;
  u8 topology, cull, write_mask, blend, src, dst, op, src_a, dst_a, op_a, depth_compare, depth_write, buffers, attributes, step, strip32;   // strip32: a strip drawn with 32-bit indices (GPU_PIPELINE_STRIP32)
  u16 uniform_bytes, sampler_mask;        // sampler N: a texture at binding 1 + 2N (of kind kinds[N]) and its sampler at 2 + 2N
  u16 stride[MAX_VB];
  u8 kinds[MAX_SAMPLERS];
  struct { u8 location, buffer, format, pad; u16 offset; } attr[MAX_ATTR];
  u16 stencil[2]; u8 stencil_read, stencil_write, stencil_on, pad1;   // the faces as GPU_R_PIPELINE packs them
} PipelineKey;   // no hidden padding: a key is hashed and compared as its bytes
_Static_assert(sizeof(PipelineKey) % 4 == 0 && sizeof(PipelineKey) == 24 + 16 + 4 + 2 * MAX_VB + MAX_SAMPLERS + 6 * MAX_ATTR + 8, "PipelineKey has no hidden padding");
static u32 binding_count(const PipelineKey *k) { return 1 + 2 * (u32)__builtin_popcount(k->sampler_mask); }
typedef struct { PipelineKey key; u32 hash, id, drawn; } Pipeline;   // drawn: a draw asked for it (not the record alone, below)
TABLE(Pipeline, pipelines, pipeline_count);
static u32 pipeline(const PipelineKey *k, u32 drawn) {
  u32 h = 2166136261u; for (size_t i = 0; i < sizeof *k / 4; i++) h = (h ^ ((const u32 *)k)[i]) * 16777619u;
  for (u32 i = 0; i < pipeline_count; i++) if (pipelines[i].hash == h && !memcmp(&pipelines[i].key, k, sizeof *k)) { pipelines[i].drawn |= drawn; return pipelines[i].id; }
  u32 w[GPU_PIPELINE_WORDS + 3 * (1 + 2 * MAX_SAMPLERS) + 2 * MAX_VB + 4 * MAX_ATTR + 3], n = GPU_PIPELINE_WORDS, id = next_id++;
  u32 head[GPU_PIPELINE_WORDS] = {id, k->vs, k->fs, k->topology | (k->strip32 ? GPU_PIPELINE_STRIP32 : 0), k->cull, 1 /* the front face is the clockwise one */, k->color_format, k->write_mask, k->blend, k->src, k->dst, k->op, k->src_a, k->dst_a, k->op_a,
    k->depth_format, k->depth_compare, k->depth_write, (u32)k->depth_bias, k->slope, binding_count(k), k->buffers, k->attributes, k->stencil_on};
  memcpy(w, head, sizeof head);
  w[n++] = 0; w[n++] = GPU_BIND_UNIFORM; w[n++] = k->uniform_bytes;
  for (u32 i = 0; i < MAX_SAMPLERS; i++) if (k->sampler_mask & (1u << i)) { w[n++] = 1 + 2 * i; w[n++] = k->kinds[i]; w[n++] = 0; w[n++] = 2 + 2 * i; w[n++] = GPU_BIND_SAMPLER; w[n++] = 0; }
  for (u32 i = 0; i < k->buffers; i++) { w[n++] = k->stride[i]; w[n++] = k->step; }
  for (u32 i = 0; i < k->attributes; i++) { w[n++] = k->attr[i].location; w[n++] = k->attr[i].buffer; w[n++] = k->attr[i].offset; w[n++] = k->attr[i].format; }
  if (k->stencil_on) { w[n++] = k->stencil[0]; w[n++] = k->stencil[1]; w[n++] = k->stencil_read | (u32)k->stencil_write << 8; }
  rec(GPU_R_PIPELINE, w, n);
  TABLE_ADD(pipelines, pipeline_count, (Pipeline){*k, h, id, drawn});
  if (d3d9_stats && k->stencil_on) rt_log("Direct3D 9 pipeline %u: stencil 0x%x front, 0x%x back (comparison, pass, depth fail, fail), read 0x%x, write 0x%x", pipeline_count, k->stencil[0], k->stencil[1], k->stencil_read, k->stencil_write);
  if (d3d9_stats) rt_log("Direct3D 9 pipeline %u: vs %u fs %u, topology %u, cull %u, blend %u (%u, %u, op %u), depth %u (compare %u, write %u, bias %d), %u attributes", pipeline_count, k->vs, k->fs, k->topology, k->cull,
                         k->blend, k->src, k->dst, k->op, k->depth_format, k->depth_compare, k->depth_write, k->depth_bias, k->attributes);
  return id;
}

// ---- triangle fans as indexed lists: fan triangle i is (i + 1, i + 2, 0), its first vertex the one flat shading reads ----
static u32 fan_buffer, fan_triangles;
static u32 fan_indices(u32 triangles) {
  if (triangles > 32766) return 0;   // 16-bit indices
  if (triangles <= fan_triangles) return fan_buffer;
  u32 n = fan_triangles ? fan_triangles : 1024; while (n < triangles) n *= 2;
  if (n > 32766) n = 32766;
  u16 *ix = malloc(6 * n);
  for (u32 i = 0; i < n; i++) { ix[3 * i] = (u16)(i + 1); ix[3 * i + 1] = (u16)(i + 2); ix[3 * i + 2] = 0; }
  destroy(fan_buffer); fan_buffer = resource(0, 0, 6 * n, 1, 1, 1, 0); fan_triangles = n;
  write_buffer(fan_buffer, 0, (const u8 *)ix, 6 * n, GPU_WRITE_ORDERED); free(ix);
  return fan_buffer;
}
// An indexed fan: its list, written out for this draw after the last one's (on a multiple of 4), and at the start again
// when it no longer fits, as d3d9_up_buffer does it. *at: the list's first index in the buffer
static u32 scratch_buffer, scratch_size, scratch_end;
static u32 indexed_fan(const Buffer9 *ib, u32 first, u32 triangles, u32 *format32, u32 *at) {
  u32 wide = ib->format == FMT_INDEX32, bytes = 3 * triangles * (wide ? 4 : 2);
  if ((first + triangles + 2) * (wide ? 4 : 2) > ib->size) return 0;
  u8 *list = malloc(bytes);
  for (u32 i = 0; i < triangles; i++) for (u32 k = 0; k < 3; k++) {
    u32 from = first + (k < 2 ? i + k + 1 : 0);
    if (wide) ((u32 *)list)[3 * i + k] = ((const u32 *)ib->bits)[from]; else ((u16 *)list)[3 * i + k] = ((const u16 *)ib->bits)[from];
  }
  if (bytes > scratch_size) { destroy(scratch_buffer); scratch_size = bytes < 65536 ? 65536 : 2 * bytes; scratch_buffer = resource(0, 0, scratch_size, 1, 1, 1, 0); scratch_end = 0; }
  u32 from = (scratch_end + 3) & ~3u, fits = from && from + bytes <= scratch_size;   // (the page makes a new GPU buffer for a DISCARD)
  if (!fits) from = 0;
  write_buffer(scratch_buffer, from, list, bytes, fits ? GPU_WRITE_APPEND : GPU_WRITE_DISCARD); free(list);
  scratch_end = from + bytes; *at = from / (wide ? 4 : 2); *format32 = wide;
  return scratch_buffer;
}

// ---- the uniform block ----
static void mat_mul(float *r, const float *a, const float *b) {   // r = a x b, Direct3D's order
  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { float v = 0; for (int k = 0; k < 4; k++) v += a[4 * i + k] * b[4 * k + j]; r[4 * i + j] = v; }
}
// The matrix normals go through: the inverse transpose of m's 3x3 part (rows a, b, c: the cross products over the determinant)
static void normal_matrix(float *r, const float *m) {
  const float *a = m, *b = m + 4, *c = m + 8;
  float x[9] = {b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0],
                c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0],
                a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
  float det = a[0] * x[0] + a[1] * x[1] + a[2] * x[2], inv = det != 0.0f ? 1.0f / det : 0.0f;
  memset(r, 0, 64);
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[4 * i + j] = x[3 * i + j] * inv;
  r[15] = 1.0f;
}
static void uniforms(const Device9 *d, const FfpVertexKey *vk, FfpUniforms *u) {
  const State9 *s = &d->state; const Viewport9 *vp = &s->viewport;
  float w = vp->width ? (float)vp->width : 1.0f, h = vp->height ? (float)vp->height : 1.0f;
  // Pixel centres (see the top of the file). A transformed position moves by half a pixel: +1/w, -1/h in clip
  // space after the divide. A screen-space position (x, y) is the pixel centre (x + 0.5, y + 0.5) of WebGPU.
  u->half_pixel[0] = 1.0f / w; u->half_pixel[1] = -1.0f / h;
  if (vk->pretransformed) {
    float range = vp->max_z - vp->min_z, sz = range != 0.0f ? 1.0f / range : 1.0f;
    u->screen_scale[0] = 2.0f / w; u->screen_scale[1] = -2.0f / h; u->screen_scale[2] = sz;
    u->screen_offset[0] = (1.0f - 2.0f * (float)vp->x) / w - 1.0f; u->screen_offset[1] = 1.0f + (2.0f * (float)vp->y - 1.0f) / h; u->screen_offset[2] = -vp->min_z * sz;
  } else {
    const float *view = s->transforms[TS_VIEW].m;
    for (unsigned i = 0; i < vk->matrices; i++) {
      mat_mul(u->world_view[i], s->transforms[TS_WORLD + i].m, view);
      if (vk->normal) normal_matrix(u->normal[i], u->world_view[i]);
    }
    memcpy(u->projection, s->transforms[TS_PROJECTION].m, 64);
    if (vk->lighting) {
      memcpy(u->material_diffuse, &s->material.diffuse, 16); memcpy(u->material_ambient, &s->material.ambient, 16);
      memcpy(u->material_specular, &s->material.specular, 16); memcpy(u->material_emissive, &s->material.emissive, 16);
      color_rgba(s->rs[RS_AMBIENT], u->ambient); u->misc[1] = s->material.power;
      unsigned n = 0;
      for (u32 i = 0; i < s->light_count && n < vk->lights; i++) {
        if (!s->lights[i].set || !s->lights[i].enabled) continue;
        const Light9 *l = &s->lights[i].light; FfpLight *o = &u->lights[n++];
        memcpy(o->diffuse, &l->diffuse, 16); memcpy(o->specular, &l->specular, 16); memcpy(o->ambient, &l->ambient, 16);
        for (int j = 0; j < 3; j++) o->position[j] = l->position[0] * view[j] + l->position[1] * view[4 + j] + l->position[2] * view[8 + j] + view[12 + j];
        o->position[3] = (float)l->type;
        float dir[3], len = 0;
        for (int j = 0; j < 3; j++) { dir[j] = l->direction[0] * view[j] + l->direction[1] * view[4 + j] + l->direction[2] * view[8 + j]; len += dir[j] * dir[j]; }
        len = len > 0 ? 1.0f / sqrtf(len) : 0.0f;
        for (int j = 0; j < 3; j++) o->direction[j] = dir[j] * len;
        o->direction[3] = l->range;
        o->attenuation[0] = l->attenuation[0]; o->attenuation[1] = l->attenuation[1]; o->attenuation[2] = l->attenuation[2]; o->attenuation[3] = l->falloff;
        o->spot[0] = cosf(l->theta * 0.5f); o->spot[1] = cosf(l->phi * 0.5f);
      }
    }
    if (vk->tex_transform) memcpy(u->tex_matrix, s->transforms[TS_TEXTURE0].m, 64);
  }
  if (s->rs[RS_FOGENABLE]) {
    float start = f32_of(s->rs[RS_FOGSTART]), end = f32_of(s->rs[RS_FOGEND]);
    color_rgba(s->rs[RS_FOGCOLOR], u->fog_color);
    // (start and end the same: all in the fog for the vertex's fog. For table fog, which wins over it (pixel_fog) and
    // reads the same scale: in the fog from that depth on and clear before it, as Wine's tests found Windows drivers,
    // so a scale that is large, and finite: infinity times the 0 at that depth is no number)
    u32 table = s->rs[RS_FOGTABLEMODE];
    u->fog[0] = start; u->fog[1] = end; u->fog[2] = end != start ? 1.0f / (end - start) : table >= 1 && table <= 3 ? 1e30f : 0.0f; u->fog[3] = f32_of(s->rs[RS_FOGDENSITY]);
  }
  if (vk->point) {
    u->point[0] = f32_of(s->rs[RS_POINTSIZE]); u->point[1] = f32_of(s->rs[RS_POINTSIZE_MIN]); u->point[2] = f32_of(s->rs[RS_POINTSIZE_MAX]); u->point[3] = h;
    if (u->point[2] > 8192.0f) u->point[2] = 8192.0f;   // what the device says it can do (MaxPointSize)
    if (u->point[1] > u->point[2]) u->point[1] = u->point[2];
    u->point_scale[0] = f32_of(s->rs[RS_POINTSCALE_A]); u->point_scale[1] = f32_of(s->rs[RS_POINTSCALE_B]); u->point_scale[2] = f32_of(s->rs[RS_POINTSCALE_C]);
  }
  u->misc[0] = (float)(s->rs[RS_ALPHAREF] & 255);
  color_rgba(s->rs[RS_TEXTUREFACTOR], u->factor);
  if (ffp_vertex_more_matrices(vk)) for (u32 i = 1; i < FFP_STAGES; i++) memcpy((u8 *)u + FFP_UNIFORM_BYTES(vk->lighting ? vk->lights : 0) + 64 * (i - 1), s->transforms[TS_TEXTURE0 + i].m, 64);
}

// ---- a draw ----
enum { DECL_FLOAT1 = 0, DECL_FLOAT2, DECL_FLOAT3, DECL_FLOAT4, DECL_D3DCOLOR };
enum { USE_POSITION = 0, USE_BLENDWEIGHT, USE_BLENDINDICES, USE_NORMAL, USE_PSIZE, USE_TEXCOORD, USE_POSITIONT = 9, USE_COLOR = 10 };
static const u8 float_format[4] = {DXGI_R32_FLOAT, DXGI_R32G32_FLOAT, DXGI_R32G32B32_FLOAT, DXGI_R32G32B32A32_FLOAT};
static void skip(const char *why) { stat.skipped++; (void)why; }
// ---- a draw, once its shaders, vertex layout and uniform block are known: the pass, the pipeline's own state, the
// textures and samplers it reads, its buffers, then the record (whose uniform block `fill` writes) ----
typedef struct { Texture9 *tex; const u32 *samp; } Bound;   // (tex 0: none is set, no_texture())
typedef void (*FillUniforms)(const Device9 *d, const void *ctx, u8 *block);
static void ffp_fill(const Device9 *d, const void *ctx, u8 *block) { uniforms(d, (const FfpVertexKey *)ctx, (FfpUniforms *)block); }
static void draw_with(Device9 *d, PipelineKey *pkp, const u8 *streams, const Bound *bound, u32 type, s32 base, u32 first, u32 primitives, int indexed, FillUniforms fill, const void *ctx) {
  PipelineKey pk = *pkp; const State9 *s = &d->state;
  if (!set_pass(d, 0, 0, 0, 0)) { skip("no target"); return; }
  set_view(s);
  u32 bind_ids[2 * MAX_SAMPLERS], nbind = 0;
  for (u32 i = 0; i < MAX_SAMPLERS; i++) if (pk.sampler_mask & (1u << i)) {
    u32 t = bound[i].tex ? texture(bound[i].tex) : no_texture(pk.kinds[i]);
    if (!t) { UNSURE_ONCE("Direct3D 9: a texture of format %u is not drawn with", bound[i].tex->format); skip("texture format"); return; }
    if (t == pass.color || t == pass.depth) { UNSURE_ONCE("Direct3D 9: a draw samples the texture it draws into: left out"); skip("feedback"); return; }
    bind_ids[nbind++] = t; bind_ids[nbind++] = sampler(bound[i].samp);
  }
  pk.color_format = pass.color_format; pk.depth_format = pass.depth_format;
  pk.write_mask = (u8)(s->rs[RS_COLORWRITEENABLE] & 15);
  if (s->rs[RS_ALPHABLENDENABLE]) {
    u32 src = s->rs[RS_SRCBLEND], dst = s->rs[RS_DESTBLEND];
    if (src == 12) { src = 5; dst = 6; } else if (src == 13) { src = 6; dst = 5; }   // D3DBLEND_BOTHSRCALPHA, BOTHINVSRCALPHA
    if (src < 1 || src > 11 || dst < 1 || dst > 11 || s->rs[RS_BLENDOP] < 1 || s->rs[RS_BLENDOP] > 5) UNSURE_ONCE("Direct3D 9: blending with factors %u, %u (operation %u) is drawn without blending", src, dst, s->rs[RS_BLENDOP]);
    else {
      pk.blend = 1; pk.src = pk.src_a = (u8)src; pk.dst = pk.dst_a = (u8)dst; pk.op = pk.op_a = (u8)s->rs[RS_BLENDOP];
      if (s->rs[RS_SEPARATEALPHABLENDENABLE] && s->rs[RS_SRCBLENDALPHA] >= 1 && s->rs[RS_SRCBLENDALPHA] <= 11 && s->rs[RS_DESTBLENDALPHA] >= 1 && s->rs[RS_DESTBLENDALPHA] <= 11) {
        pk.src_a = (u8)s->rs[RS_SRCBLENDALPHA]; pk.dst_a = (u8)s->rs[RS_DESTBLENDALPHA]; pk.op_a = (u8)(s->rs[RS_BLENDOPALPHA] >= 1 && s->rs[RS_BLENDOPALPHA] <= 5 ? s->rs[RS_BLENDOPALPHA] : 1);
      }
    }
  }
  // What blending leaves as it was is not written: 0 x the source + 1 x the target (or 1 x the target - 0 x the source),
  // as San Andreas draws its shadow volumes, whose draws are for the stencil buffer alone. The picture is the same, and
  // neither a blend nor a read of the target is asked of the GPU
  if (pk.blend) {
    if (pk.src == 1 && pk.dst == 2 && (pk.op == 1 || pk.op == 3)) pk.write_mask &= 8;
    if (pk.src_a == 1 && pk.dst_a == 2 && (pk.op_a == 1 || pk.op_a == 3)) pk.write_mask &= 7;
  }
  if (!pk.write_mask) pk.blend = pk.src = pk.dst = pk.op = pk.src_a = pk.dst_a = pk.op_a = 0;
  if (pass.small && ((s->rs[RS_ZENABLE] && (s->rs[RS_ZFUNC] != 8 || s->rs[RS_ZWRITEENABLE])) || s->rs[RS_STENCILENABLE])) small_depth(d->depth, d->targets[0]);
  if (pk.depth_format) {
    int z = s->rs[RS_ZENABLE] != 0;   // D3DZB_USEW (2) is drawn as a z buffer
    pk.depth_compare = (u8)(z && s->rs[RS_ZFUNC] >= 1 && s->rs[RS_ZFUNC] <= 8 ? s->rs[RS_ZFUNC] : 8); pk.depth_write = z && s->rs[RS_ZWRITEENABLE];
    if (pass.stale && (pk.depth_compare != 8 || pk.depth_write)) UNSURE_ONCE("Direct3D 9: a draw tests depth that a depth buffer shared between targets of two sizes holds only in part");
    if (pass.part && pk.depth_write) pass.part->part_written = 1;
    if (type >= PT_TRIANGLELIST || type == PT_POINTLIST) {   // WebGPU biases triangles only
      float bias = f32_of(s->rs[RS_DEPTHBIAS]) * 16777216.0f;   // depth units -> steps of a 24-bit depth buffer
      pk.depth_bias = (s32)(bias < 0 ? bias - 0.5f : bias + 0.5f); pk.slope = s->rs[RS_SLOPESCALEDEPTHBIAS];
    }
  }
  // The stencil test, where the app's depth buffer has stencil bits (D24S8, D24X4S4, D24FS8; without, it always
  // passes). Direct3D's operations and comparisons are the record's numbers. Two-sided: the CCW states are the back face's.
  u32 stencil_ref = 0;
  if (s->rs[RS_STENCILENABLE] && pk.depth_format && d->depth && (d->depth->desc.format == 75 || d->depth->desc.format == 79 || d->depth->desc.format == 83)) {
    for (u32 face = 0; face < 2; face++) {
      const u32 *st = &s->rs[face && s->rs[RS_TWOSIDEDSTENCILMODE] ? RS_CCW_STENCILFAIL : RS_STENCILFAIL];   // fail, depth fail, pass, comparison
      for (u32 i = 0; i < 4; i++) pk.stencil[face] |= (u16)((st[i] >= 1 && st[i] <= 8 ? st[i] : i == 3 ? 8 : 1) << (4 * i));
    }
    pk.stencil_on = 1; pk.stencil_read = (u8)s->rs[RS_STENCILMASK]; pk.stencil_write = (u8)s->rs[RS_STENCILWRITEMASK]; stencil_ref = s->rs[RS_STENCILREF] & 255;
  }
  if (s->rs[RS_CLIPPLANEENABLE]) UNSURE_ONCE("Direct3D 9: user clip planes are on (0x%x): drawn without them", s->rs[RS_CLIPPLANEENABLE]);
  if (s->rs[RS_FILLMODE] != 3) UNSURE_ONCE("Direct3D 9: fill mode %u is drawn solid", s->rs[RS_FILLMODE]);
  static const u8 topology[7] = {0, 5 /* points: a strip of four vertices for each */, 2, 3, 4, 5, 4 /* fans: indexed lists */};
  pk.topology = topology[type];
  // (a line strip or a triangle strip drawn with a 32-bit index buffer: the pipeline is made for that width. A fan is a list)
  pk.strip32 = indexed && (type == PT_LINESTRIP || type == PT_TRIANGLESTRIP) && s->indices && s->indices->format == FMT_INDEX32;
  pk.cull = (u8)(type < PT_TRIANGLELIST ? 0 : s->rs[RS_CULLMODE] == 2 ? 1 : s->rs[RS_CULLMODE] == 3 ? 2 : 0);
  pk.step = type == PT_POINTLIST;
  u32 vb[2 * MAX_VB];
  for (u32 i = 0; i < pk.buffers; i++) {
    Buffer9 *b = s->streams[streams[i]].buffer;
    if (!b) { skip("no vertex buffer"); return; }
    pk.stride[i] = (u16)s->streams[streams[i]].stride;
    vb[2 * i] = buffer(b); vb[2 * i + 1] = s->streams[streams[i]].offset;
  }
  u32 id = pipeline(&pk, 1);

  // ---- the draw: Direct3D's primitive as WebGPU's ----
  u32 w[GPU_DRAW_WORDS + 2 * MAX_VB + 1 + 2 * MAX_SAMPLERS] = {id, 0, 0, 1, first, (u32)base, 0, 0, 0, pk.buffers, binding_count(&pk), pk.uniform_bytes}, n = GPU_DRAW_WORDS;
  u32 count = type == PT_POINTLIST ? primitives : type == PT_LINELIST ? 2 * primitives : type == PT_LINESTRIP ? primitives + 1 : type == PT_TRIANGLELIST ? 3 * primitives : primitives + 2;
  if (type == PT_POINTLIST) {
    if (indexed) { UNSURE_ONCE("Direct3D 9: an indexed point list is not drawn"); skip("indexed points"); return; }
    w[2] = 4; w[3] = primitives; w[4] = 0; w[6] = first;   // an instance for each point
  } else if (type == PT_TRIANGLEFAN && !indexed) {
    u32 fan = fan_indices(primitives);
    if (!fan) { UNSURE_ONCE("Direct3D 9: a fan of %u triangles is not drawn", primitives); skip("fan"); return; }
    w[1] = GPU_DRAW_INDEXED; w[2] = 3 * primitives; w[4] = 0; w[5] = first; w[7] = fan;   // the fan's first vertex is every index's base
  } else if (indexed) {
    Buffer9 *ib = s->indices; u32 wide = ib->format == FMT_INDEX32;
    if (type == PT_TRIANGLEFAN) {
      u32 at = 0, list = indexed_fan(ib, first, primitives, &wide, &at);
      if (!list) { skip("fan indices"); return; }
      w[2] = 3 * primitives; w[4] = at; w[7] = list;
    } else { w[2] = count; w[7] = buffer(ib); }
    w[1] = GPU_DRAW_INDEXED | (wide ? GPU_DRAW_INDEX32 : 0);
  } else w[2] = count;
  w[1] |= stencil_ref << GPU_DRAW_STENCIL_REF_SHIFT;
  for (u32 i = 0; i < pk.buffers; i++) { w[n++] = vb[2 * i]; w[n++] = vb[2 * i + 1]; }
  w[n++] = 0; for (u32 i = 0; i < nbind; i++) w[n++] = bind_ids[i];
  u8 *p = rt_gpu_rec_begin(GPU_R_DRAW, 4 * n + pk.uniform_bytes);
  memcpy(p, w, 4 * n);
  fill(d, ctx, p + 4 * n);   // the record's room is zeroed: what the shaders do not use stays 0
  rt_gpu_rec_end_quiet();
  stat.uniform_bytes += pk.uniform_bytes;
}


// ---- the shaders an app made: d3d9_sm.c's WGSL, made once for each bytecode and link key ----
typedef struct { u64 hash; u32 count; SmLinkKey link; u32 id; SmInfo info; } SmShader;
TABLE(SmShader, sm_shaders, sm_count);
static u64 shader_hash(Shader9 *sh) {
  if (!sh->hash) { u64 h = 0xcbf29ce484222325ull; const u8 *b = (const u8 *)sh->tokens; for (u32 i = 0; i < 4 * sh->count; i++) { h ^= b[i]; h *= 0x100000001b3ull; } sh->hash = h | 1; }
  return sh->hash;
}
static int sm_shader(Shader9 *sh, const SmLinkKey *link, SmShader *out) {
  shader_hash(sh);
  for (u32 i = 0; i < sm_count; i++) if (sm_shaders[i].hash == sh->hash && sm_shaders[i].count == sh->count && !memcmp(&sm_shaders[i].link, link, sizeof *link)) { *out = sm_shaders[i]; return out->id != 0; }
  static char *text; enum { TEXT = 1 << 20 }; if (!text) text = malloc(TEXT);
  SmShader e; memset(&e, 0, sizeof e); e.hash = sh->hash; e.count = sh->count; e.link = *link;
  size_t len = sm_wgsl(sh->tokens, sh->count, link, &e.info, text, TEXT);
  char name[16]; sm_version_name(sh->tokens[0], name, sizeof name);
  if (len) { e.id = shader_record(text, len); if (d3d9_stats) rt_log("Direct3D 9 shader %s %016llx: %zu bytes of WGSL", name, (unsigned long long)sh->hash, len); }
  else com_unsure("Direct3D 9: %s %016llx is not translated: %s", name, (unsigned long long)sh->hash, text);
  TABLE_ADD(sm_shaders, sm_count, e); *out = e; return e.id != 0;
}
// a declaration's element type -> the ring's vertex format, and how the shader takes it (UDEC3, DEC3N: none)
static const struct { u8 dxgi, type; } decl_formats[17] = {
  {41, SM_INPUT_FLOAT}, {16, SM_INPUT_FLOAT}, {6, SM_INPUT_FLOAT}, {2, SM_INPUT_FLOAT},   // FLOAT1 .. FLOAT4
  {28, SM_INPUT_BGRA},                                                                    // D3DCOLOR
  {30, SM_INPUT_UINT},                                                                    // UBYTE4
  {38, SM_INPUT_SINT}, {14, SM_INPUT_SINT},                                               // SHORT2, SHORT4
  {28, SM_INPUT_FLOAT}, {37, SM_INPUT_FLOAT}, {13, SM_INPUT_FLOAT}, {35, SM_INPUT_FLOAT}, {11, SM_INPUT_FLOAT},   // UBYTE4N, SHORT2N, SHORT4N, USHORT2N, USHORT4N
  {0, 0}, {0, 0}, {34, SM_INPUT_FLOAT}, {10, SM_INPUT_FLOAT}};                           // UDEC3, DEC3N, FLOAT16_2, FLOAT16_4
// the uniform block (d3d9_sm.h SmUniforms), as far as the vertex shader's constants go; the whole of it for a pixel shader
// of model 3 that reads c32 or a later one (`ps`: 0 with the fixed-function fragment stage)
typedef struct { const SmInfo *vs, *ps; } SmStages;
static int sm_more(const SmStages *st) { return st->ps && st->ps->float_count > SM_PS_FLOATS; }
static u32 sm_bytes(const SmStages *st) { return sm_more(st) ? (u32)sizeof(SmUniforms) : (u32)SM_UNIFORM_BYTES(st->vs->float_count); }
static void sm_fill(const Device9 *d, const void *ctx, u8 *block) {
  const SmStages *st = (const SmStages *)ctx; const SmInfo *vi = st->vs; const State9 *s = &d->state; const Viewport9 *vp = &s->viewport; SmUniforms *u = (SmUniforms *)block;
  float w = vp->width ? (float)vp->width : 1.0f, h = vp->height ? (float)vp->height : 1.0f;
  u->fx.half_pixel[0] = 1.0f / w; u->fx.half_pixel[1] = -1.0f / h;   // as the fixed-function vertex stage moves it (see uniforms())
  color_rgba(s->rs[RS_FOGCOLOR], u->fx.fog_color);
  u->fx.misc[0] = (float)(s->rs[RS_ALPHAREF] & 255);
  float fog_start = f32_of(s->rs[RS_FOGSTART]), fog_end = f32_of(s->rs[RS_FOGEND]);
  // (only table fog reads the scale here. Start and end the same: clear before that depth and in the fog from it on, see uniforms())
  u->fx.misc[1] = fog_end; u->fx.misc[2] = fog_end != fog_start ? 1.0f / (fog_end - fog_start) : 1e30f; u->fx.misc[3] = f32_of(s->rs[RS_FOGDENSITY]);
  u->fx.point[0] = f32_of(s->rs[RS_POINTSIZE]); u->fx.point[1] = f32_of(s->rs[RS_POINTSIZE_MIN]); u->fx.point[2] = f32_of(s->rs[RS_POINTSIZE_MAX]); u->fx.point[3] = h;
  memcpy(u->ps_f, s->ps_float, sizeof u->ps_f);
  for (u32 i = 0; i < 16; i++) { memcpy(u->ps_i[i], s->ps_int[i], 16); u->ps_b[i][0] = s->ps_bool[i] != 0; memcpy(u->vs_i[i], s->vs_int[i], 16); u->vs_b[i][0] = s->vs_bool[i] != 0; }
  memcpy(u->vs_f, s->vs_float, 16 * (size_t)vi->float_count);
  if (sm_more(st)) memcpy(u->ps_more, s->ps_float[SM_PS_FLOATS], 16 * (size_t)(st->ps->float_count - SM_PS_FLOATS));
}
// ---- the fixed-function fragment stage: the texture stages up to the first that is off, the alpha test, fog. `tex`
// gets the texture each stage reads (null: none). 0: said why, the draw is left out ----
static u32 stage_texture(Texture9 *t, u32 stage) {
  if (!t) return FFP_TEXTURE_NONE;
  if (!texture_format(t->format)) { UNSURE_ONCE("Direct3D 9: a texture of format %u is not sampled: drawn as if none were bound", t->format); return FFP_TEXTURE_NONE; }
  // (a depth buffer read as a texture is no colour for a stage: its binding is a float texture's)
  if (t->usage & USAGE_DEPTHSTENCIL) { UNSURE_ONCE("Direct3D 9: a depth texture (format %u) at fixed-function stage %u is drawn as if none were bound", t->format, stage); return FFP_TEXTURE_NONE; }
  if (t->o.kind == K_CUBETEXTURE) { UNSURE_ONCE("Direct3D 9: a cube texture at fixed-function stage %u is drawn as if none were bound", stage); return FFP_TEXTURE_NONE; }
  return t->o.kind == K_VOLUMETEXTURE ? FFP_TEXTURE_3D : FFP_TEXTURE_2D;
}
// How a pixel is fogged: 0 not, 1 by the vertex's factor, else table fog, which wins over the vertex's when both are
// set, whatever the vertex stage is. By w, unless the projection matrix leaves w alone (its last column 0 0 0 1: "Fog").
// The factor of a vertex shader that writes no oFog is 0, all fog: what Wine's fog_with_shader_test measured on Windows.
static u8 pixel_fog(const State9 *s) {
  if (!s->rs[RS_FOGENABLE]) return 0;
  u32 mode = s->rs[RS_FOGTABLEMODE]; const float *p = s->transforms[TS_PROJECTION].m;
  if (mode < 1 || mode > 3) return 1;
  int affine = p[3] == 0.0f && p[7] == 0.0f && p[11] == 0.0f && p[15] == 1.0f;
  return (u8)(FFP_FOG_TABLE | mode | (affine ? 0 : FFP_FOG_TABLE_W));
}
static int stage_known(const u32 *tss, u32 stage) {
  if (tss[TSS_COLOROP] > 255 || tss[TSS_ALPHAOP] > 255 || tss[TSS_COLORARG1] > 255 || tss[TSS_COLORARG2] > 255 || tss[TSS_ALPHAARG1] > 255 || tss[TSS_ALPHAARG2] > 255) {
    UNSURE_ONCE("Direct3D 9: texture stage %u with operations %u / %u is not drawn", stage, tss[TSS_COLOROP], tss[TSS_ALPHAOP]); return 0; }
  if (tss[TSS_RESULTARG] != 1) UNSURE_ONCE("Direct3D 9: texture stage %u writes the temporary register: drawn as if it wrote the current colour", stage);
  return 1;
}
static int fragment_key(const State9 *s, FfpFragmentKey *fk, Texture9 *tex[FFP_STAGES]) {
  memset(fk, 0, sizeof *fk); memset(tex, 0, FFP_STAGES * sizeof *tex);
  const u32 *tss = s->tss[0];
  fk->color_op = (u8)tss[TSS_COLOROP];
  if (fk->color_op != 1) {   // D3DTOP_DISABLE: nothing else of the stage counts, nor of those after it
    if (!stage_known(tss, 0)) return 0;
    fk->color_arg1 = (u8)tss[TSS_COLORARG1]; fk->color_arg2 = (u8)tss[TSS_COLORARG2];
    fk->alpha_op = (u8)tss[TSS_ALPHAOP]; fk->alpha_arg1 = (u8)tss[TSS_ALPHAARG1]; fk->alpha_arg2 = (u8)tss[TSS_ALPHAARG2];
    if (ffp_op_uses0(fk->color_op)) fk->color_arg0 = (u8)tss[TSS_COLORARG0];
    if (ffp_op_uses0(fk->alpha_op)) fk->alpha_arg0 = (u8)tss[TSS_ALPHAARG0];
    fk->texture = (u8)stage_texture(s->textures[0], 0);
    if (!ffp_fragment_samples(fk)) fk->texture = FFP_TEXTURE_NONE; else { tex[0] = s->textures[0]; fk->texture_opaque = tex[0]->format == FMT_X8R8G8B8; }
    for (u32 i = 1; i < STAGES && s->tss[i][TSS_COLOROP] != 1; i++) {
      tss = s->tss[i];
      if (i == FFP_STAGES) { UNSURE_ONCE("Direct3D 9: texture stage %u is on (operation %u): only the first %u are drawn", i, tss[TSS_COLOROP], FFP_STAGES); break; }
      if (!stage_known(tss, i)) break;
      FfpFragmentMore *m = &fk->more[i - 1];
      m->color_op = (u8)tss[TSS_COLOROP]; m->color_arg1 = (u8)tss[TSS_COLORARG1]; m->color_arg2 = (u8)tss[TSS_COLORARG2];
      m->alpha_op = (u8)tss[TSS_ALPHAOP]; m->alpha_arg1 = (u8)tss[TSS_ALPHAARG1]; m->alpha_arg2 = (u8)tss[TSS_ALPHAARG2];
      if (ffp_op_uses0(m->color_op)) m->color_arg0 = (u8)tss[TSS_COLORARG0];
      if (ffp_op_uses0(m->alpha_op)) m->alpha_arg0 = (u8)tss[TSS_ALPHAARG0];
      m->texture = (u8)stage_texture(s->textures[i], i);
      if (!ffp_fragment_samples_more(m)) m->texture = FFP_TEXTURE_NONE;
      // a stage the generator does not have ends the list: what the stages before it give is drawn, not nothing
      if (!ffp_more_covered(m)) {
        UNSURE_ONCE("Direct3D 9: texture stage %u (operations %u / %u, arguments 0x%x 0x%x / 0x%x 0x%x) is not drawn: the stages before it are", i, m->color_op, m->alpha_op, m->color_arg1, m->color_arg2, m->alpha_arg1, m->alpha_arg2);
        memset(m, 0, sizeof *m); break;
      }
      if (m->texture) { tex[i] = s->textures[i]; m->texture_opaque = tex[i]->format == FMT_X8R8G8B8; }
    }
  }
  if (s->rs[RS_ALPHATESTENABLE] && s->rs[RS_ALPHAFUNC] >= 1 && s->rs[RS_ALPHAFUNC] < 8) fk->alpha_test = (u8)s->rs[RS_ALPHAFUNC];
  fk->flat = s->rs[RS_SHADEMODE] == 1; fk->fog = pixel_fog(s); fk->specular_add = s->rs[RS_SPECULARENABLE] != 0;
  return 1;
}
static void bind_stages(PipelineKey *pk, Bound *bound, const State9 *s, Texture9 *const tex[FFP_STAGES]) {
  for (u32 i = 0; i < FFP_STAGES; i++) if (tex[i]) { pk->sampler_mask |= (u16)(1u << i); pk->kinds[i] = (u8)bind_kind(tex[i]); bound[i].tex = tex[i]; bound[i].samp = s->samp[i]; }
}
// the block of an app's vertex shader with the fixed-function fragment stage: the texture factor in the place of the
// pixel shader's first constant
static void sm_ffp_fill(const Device9 *d, const void *ctx, u8 *block) { sm_fill(d, ctx, block); color_rgba(d->state.rs[RS_TEXTUREFACTOR], ((SmUniforms *)block)->ps_f[0]); }

static void draw_shaders(Device9 *d, u32 type, s32 base, u32 first, u32 primitives, int indexed) {
  const State9 *s = &d->state; PipelineKey pk; memset(&pk, 0, sizeof pk);
  Shader9 *vsh = s->vertex_shader, *psh = s->pixel_shader;
  if (!vsh) { UNSURE_ONCE("Direct3D 9: a pixel shader with the fixed-function vertex stage is not drawn yet"); skip("one stage fixed"); return; }
  if (type == PT_POINTLIST) { UNSURE_ONCE("Direct3D 9: a point list with a vertex shader is not drawn yet"); skip("shader points"); return; }
  const Declaration9 *decl = s->declaration; if (!decl) { skip("no declaration"); return; }
  // the vertex shader's inputs, by the usage it declared them with: the declaration's element of the same usage
  SmLinkKey vl, pl; memset(&vl, 0, sizeof vl); memset(&pl, 0, sizeof pl);
  vl.flat = pl.flat = s->rs[RS_SHADEMODE] == 1;
  SmShader vs, ps;
  if (!sm_shader(vsh, &vl, &vs)) { skip("vertex shader"); return; }
  u8 streams[MAX_VB];
  for (u32 r = 0; r < 16; r++) if (vs.info.inputs & (1u << r)) {
    const Element9 *e = 0;
    for (u32 i = 0; i + 1 < decl->count && decl->elements[i].stream != 0xFF; i++)
      if (decl->elements[i].usage == vs.info.usage[r] && decl->elements[i].usage_index == vs.info.usage_index[r]) { e = &decl->elements[i]; break; }
    if (!e) { UNSURE_ONCE("Direct3D 9: a vertex shader reads v%u (usage %u, index %u), which the declaration does not have: not drawn", r, vs.info.usage[r], vs.info.usage_index[r]); skip("input"); return; }
    if (e->type > 16 || !decl_formats[e->type].dxgi) { UNSURE_ONCE("Direct3D 9: a vertex element of type %u is not drawn", e->type); skip("element type"); return; }
    vl.input_types[r] = decl_formats[e->type].type;
    u32 slot = 0; while (slot < pk.buffers && streams[slot] != e->stream) slot++;
    if (slot == pk.buffers) { if (slot == MAX_VB || e->stream >= STREAMS) { UNSURE_ONCE("Direct3D 9: a vertex declaration over more than %u streams is not drawn", MAX_VB); skip("streams"); return; } streams[pk.buffers++] = (u8)e->stream; }
    pk.attr[pk.attributes].location = (u8)r; pk.attr[pk.attributes].buffer = (u8)slot; pk.attr[pk.attributes].format = decl_formats[e->type].dxgi; pk.attr[pk.attributes].offset = e->offset; pk.attributes++;
  }
  if (!sm_shader(vsh, &vl, &vs)) { skip("vertex shader"); return; }
  Bound bound[MAX_SAMPLERS]; memset(bound, 0, sizeof bound);
  if (!psh) {   // the fixed-function fragment stage: stage N reads the shader's texture coordinates N
    FfpFragmentKey fk; Texture9 *tex[FFP_STAGES];
    if (!fragment_key(s, &fk, tex)) { skip("stage operation"); return; }
    fk.app_vertex = 1;
    for (u32 i = 0; i < FFP_STAGES; i++) if (tex[i] && (s->tss[i][TSS_TEXTURETRANSFORMFLAGS] & 256)) {   // D3DTTFF_PROJECTED: by the last coordinate used
      u32 by = s->tss[i][TSS_TEXTURETRANSFORMFLAGS] & 0xFF; by = by >= 2 && by <= 4 ? by : 4;
      if (i) fk.more[i - 1].projected = (u8)by; else fk.projected = (u8)by;
    }
    pk.vs = vs.id; pk.fs = fragment_shader(&fk);
    if (!pk.fs) { skip("no shader"); return; }
    bind_stages(&pk, bound, s, tex);
    SmStages st = {&vs.info, 0}; pk.uniform_bytes = (u16)sm_bytes(&st);
    draw_with(d, &pk, streams, bound, type, base, first, primitives, indexed, sm_ffp_fill, &st);
    return;
  }
  // the pixel stage: fog and the alpha test after it, as Direct3D does them. (The fog is a shader's own from model 3 on)
  pl.fog = ((psh->tokens[0] >> 8) & 0xFF) >= 3 ? 0 : pixel_fog(s);
  if (s->rs[RS_ALPHATESTENABLE] && s->rs[RS_ALPHAFUNC] >= 1 && s->rs[RS_ALPHAFUNC] < 8) pl.alpha_test = (u8)s->rs[RS_ALPHAFUNC];
  if (((psh->tokens[0] >> 8) & 0xFF) == 1)   // ps_1_x declares no samplers: the bound textures' kinds
    for (u32 i = 0; i < 16; i++) if (s->textures[i]) pl.sampler_types[i] = s->textures[i]->o.kind == K_CUBETEXTURE ? SM_TEX_CUBE : s->textures[i]->o.kind == K_VOLUMETEXTURE ? SM_TEX_3D : SM_TEX_2D;
  if (!sm_shader(psh, &pl, &ps)) { skip("pixel shader"); return; }
  if (ps.info.varyings & ~vs.info.varyings) { UNSURE_ONCE("Direct3D 9: a pixel shader reads what its vertex shader does not write (locations 0x%x): not drawn", ps.info.varyings & ~vs.info.varyings); skip("varyings"); return; }
  pk.vs = vs.id; pk.fs = ps.id;
  for (u32 i = 0; i < MAX_SAMPLERS; i++) if (ps.info.samplers & (1u << i)) {
    Texture9 *t = s->textures[i];
    u32 want = ps.info.sampler_types[i] == SM_TEX_CUBE ? GPU_BIND_TEXTURE_CUBE : ps.info.sampler_types[i] == SM_TEX_3D ? GPU_BIND_TEXTURE_3D : GPU_BIND_TEXTURE_2D;
    if (t && bind_kind(t) != want) { UNSURE_ONCE("Direct3D 9: s%u is a texture of another kind than the shader declares: not drawn", i); skip("texture kind"); return; }
    pk.sampler_mask |= (u16)(1u << i); pk.kinds[i] = (u8)want; bound[i].tex = t; bound[i].samp = s->samp[i];
  }
  SmStages st = {&vs.info, &ps.info}; pk.uniform_bytes = (u16)sm_bytes(&st);
  draw_with(d, &pk, streams, bound, type, base, first, primitives, indexed, sm_fill, &st);
}

// ---- the record of a run's pipelines, made at the start of another (docs/spec/shaders.md#direct3d-9s-record) ----
// A GPU compiles a pipeline's shaders when the pipeline is made, a hundred milliseconds of it at worst, and Direct3D 9
// says what a pipeline is only at the draw that needs it. The record says it before: `shaders/pipelines.txt` in the
// folder of the app's exe (a recipe's `[shaders] pipelines`), written out by a run with SW_D3D9_PIPELINES=1. It holds
// state only: fixed-function keys and pipeline keys as this file has them, and an app's shader by its hash. Its
// pipelines are made at the first pass, one that has a shader of the app's once the app creates that shader; a draw
// finds them as it finds one drawn with before. What the record does not know is made at its draw, as without one.
enum { PIPELINE_RECORD = 1, STATE_AT = offsetof(PipelineKey, color_format), STATE_BYTES = sizeof(PipelineKey) - STATE_AT };
typedef struct { u32 id; int app; u64 hash; u32 count; SmLinkKey link; } WarmStage;   // id: 0 until it is made (an app's shader)
typedef struct { u32 vs, fs, done; PipelineKey key; } WarmPipeline;                    // vs, fs: places in the stages
static struct { WarmStage *stages; WarmPipeline *pipes; u32 stage_count, pipe_count; } warm;
static const char record_head[] = "pisco d3d9 pipelines";
// bytes as hex, without the zeros at their end ("-": all zeros), and back
static const char *hex_of(const void *bytes, size_t n, char *out) {
  while (n && !((const u8 *)bytes)[n - 1]) n--;
  if (!n) return "-";
  ffp_key_hex(bytes, n, out); return out;
}
static int hex_to(const char *s, void *out, size_t n) {
  memset(out, 0, n); if (!strcmp(s, "-")) return 1;
  size_t l = strlen(s); return l <= 2 * n && !(l & 1) && ffp_key_parse(s, out, l / 2);
}
static void warm_pipelines(void) {
  for (u32 i = 0; i < warm.pipe_count; i++) {
    WarmPipeline *p = &warm.pipes[i]; if (p->done || !warm.stages[p->vs].id || !warm.stages[p->fs].id) continue;
    p->done = 1; p->key.vs = warm.stages[p->vs].id; p->key.fs = warm.stages[p->fs].id; pipeline(&p->key, 0);
  }
}
static void warm_line(char *line) {
  char *f[5] = {0}, *rest; u32 n = 0; for (char *t = strtok_r(line, " \r", &rest); t && n < 5; t = strtok_r(0, " \r", &rest)) f[n++] = t;
  if (n < 2) return;
  if (f[0][0] == 'p') {
    WarmPipeline p; memset(&p, 0, sizeof p); if (n < 4) return;
    p.vs = (u32)strtoul(f[1], 0, 10); p.fs = (u32)strtoul(f[2], 0, 10);
    if (p.vs >= warm.stage_count || p.fs >= warm.stage_count || !hex_to(f[3], (u8 *)&p.key + STATE_AT, STATE_BYTES) || p.key.buffers > MAX_VB || p.key.attributes > MAX_ATTR) return;
    warm.pipes = realloc(warm.pipes, (warm.pipe_count + 1) * sizeof p); warm.pipes[warm.pipe_count++] = p;
    return;
  }
  WarmStage s; memset(&s, 0, sizeof s);   // (one that cannot be made keeps its place: the pipelines count them)
  if (f[0][0] == 'v') { FfpVertexKey k; if (hex_to(f[1], &k, sizeof k)) s.id = vertex_shader(&k); }
  else if (f[0][0] == 'f') { FfpFragmentKey k; if (hex_to(f[1], &k, sizeof k)) s.id = fragment_shader(&k); }
  else if (f[0][0] == 's' && n >= 4) { s.app = hex_to(f[3], &s.link, sizeof s.link); s.hash = strtoull(f[1], 0, 16); s.count = (u32)strtoul(f[2], 0, 10); }
  warm.stages = realloc(warm.stages, (warm.stage_count + 1) * sizeof s); warm.stages[warm.stage_count++] = s;
}
// The app's shaders made before the record is read (it is read once the ring is there, and a game may create its shaders
// before its first record): matched when it is. A table of the runtime's own, not one of malloc's blocks among a 32-bit
// app's; a shader past its end is made at its draw, as without a record
static Shader9 *early[256]; static u32 early_count;
static int warm_match(Shader9 *sh) {
  int found = 0;
  for (u32 i = 0; i < warm.stage_count; i++) {
    WarmStage *w = &warm.stages[i]; SmShader e; if (!w->app || w->id || w->count != sh->count || w->hash != shader_hash(sh)) continue;
    if (sm_shader(sh, &w->link, &e)) { w->id = e.id; found = 1; }
  }
  return found;
}
static void warm_lines(void) {
  u32 err = 0; VFile *f = vfs_open("game:\\shaders\\pipelines.txt", 0x80000000u, 3, &err);   // GENERIC_READ, OPEN_EXISTING
  if (!f) return;
  u64 size = vfs_size(f); char *text = size && size < 16u << 20 ? malloc(size + 1) : 0; s64 got = text ? vfs_read(f, text, size) : 0; vfs_close(f);
  if (got <= 0) { free(text); return; }
  text[got] = 0;
  char want[96]; snprintf(want, sizeof want, "%s %u %u %u %u %u", record_head, PIPELINE_RECORD, (u32)sizeof(FfpVertexKey), (u32)sizeof(FfpFragmentKey), (u32)sizeof(SmLinkKey), (u32)sizeof(PipelineKey));
  char *next = text; int ours = 0;
  for (char *line; (line = next) && *line;) {
    next = strchr(line, '\n'); if (next) *next++ = 0;
    line[strcspn(line, "\r")] = 0;
    if (!ours) { ours = !strcmp(line, want); if (!ours) { if (!strncmp(line, record_head, sizeof record_head - 1)) rt_log("Direct3D 9: the pipelines' record is of another version (%s, not %s): not used", line, want); break; } }
    else warm_line(line);
  }
  free(text);
}
static void warm_read(void) {
  if (warm_tried || !rt_gpu_ring) return;
  warm_tried = 1; warm_lines();
  for (u32 i = 0; i < early_count; i++) warm_match(early[i]);
  early_count = 0; warm_pipelines();
}
// An app created a shader: the record's pipelines that were waiting for it are made
void d3d9_gpu_shader_made(Shader9 *sh) {
  warm_read();
  if (!warm_tried) { if (early_count < sizeof early / sizeof *early) early[early_count++] = sh; return; }
  if (warm_match(sh)) warm_pipelines();
}
// and one released before the record was read is not looked at then
void d3d9_gpu_shader_gone(Shader9 *sh) { for (u32 i = 0; i < early_count; i++) if (early[i] == sh) { early[i] = early[--early_count]; return; } }
// SW_D3D9_PIPELINES=1: this run's record, the stages its pipelines have and then the pipelines, a line of the log each
static int record_stage(u32 id, u32 *ids, u32 *n) {
  for (u32 i = 0; i < pipeline_count; i++) if (id && (pipelines[i].key.vs == id || pipelines[i].key.fs == id)) { ids[(*n)++] = id; return 1; }
  return 0;
}
static void record_print(void) {
  char a[2 * sizeof(PipelineKey) + 1]; u32 *ids = malloc((vertex_shader_count + fragment_shader_count + sm_count + 1) * sizeof *ids), n = 0;
  rt_log("d3d9 record: %s %u %u %u %u %u", record_head, PIPELINE_RECORD, (u32)sizeof(FfpVertexKey), (u32)sizeof(FfpFragmentKey), (u32)sizeof(SmLinkKey), (u32)sizeof(PipelineKey));
  for (u32 i = 0; i < vertex_shader_count; i++) if (record_stage(vertex_shaders[i].id, ids, &n)) rt_log("d3d9 record: v %s", hex_of(&vertex_shaders[i].key, sizeof(FfpVertexKey), a));
  for (u32 i = 0; i < fragment_shader_count; i++) if (record_stage(fragment_shaders[i].id, ids, &n)) rt_log("d3d9 record: f %s", hex_of(&fragment_shaders[i].key, sizeof(FfpFragmentKey), a));
  for (u32 i = 0; i < sm_count; i++) if (record_stage(sm_shaders[i].id, ids, &n)) rt_log("d3d9 record: s %016llx %u %s", (unsigned long long)sm_shaders[i].hash, sm_shaders[i].count, hex_of(&sm_shaders[i].link, sizeof(SmLinkKey), a));
  for (u32 i = 0; i < pipeline_count; i++) {
    u32 vs = 0, fs = 0; while (vs < n && ids[vs] != pipelines[i].key.vs) vs++; while (fs < n && ids[fs] != pipelines[i].key.fs) fs++;
    if (vs < n && fs < n) rt_log("d3d9 record: p %u %u %s", vs, fs, hex_of((const u8 *)&pipelines[i].key + STATE_AT, STATE_BYTES, a));
  }
  free(ids);
}

void d3d9_gpu_draw(Device9 *d, u32 type, s32 base, u32 first, u32 primitives, int indexed) {
  const State9 *s = &d->state;
  FfpVertexKey vk = {0}; FfpFragmentKey fk = {0}; PipelineKey pk; memset(&pk, 0, sizeof pk);
  stat.draws++;
  if (s->vertex_shader || s->pixel_shader) { draw_shaders(d, type, base, first, primitives, indexed); return; }

  Texture9 *tex[FFP_STAGES];
  if (!fragment_key(s, &fk, tex)) { skip("stage operation"); return; }
  const u32 *tss = s->tss[0]; int samples = tex[0] != 0;

  // ---- the vertex layout: the declaration's elements onto the shader's locations ----
  const Declaration9 *decl = s->declaration; if (!decl) { skip("no declaration"); return; }
  u32 coord_set = tss[TSS_TEXCOORDINDEX] & 0xFFFF, coord_gen = tss[TSS_TEXCOORDINDEX] >> 16;
  u8 streams[MAX_VB]; u32 located = 0;
  for (u32 i = 0; i + 1 < decl->count; i++) {
    const Element9 *e = &decl->elements[i]; int loc = -1; u32 format = 0;
    if (e->stream == 0xFF) break;
    switch (e->usage) {
    case USE_POSITIONT: case USE_POSITION:
      if (e->usage_index) break;
      if (e->usage == USE_POSITIONT && e->type == DECL_FLOAT4) { loc = FFP_LOC_POSITION; format = DXGI_R32G32B32A32_FLOAT; vk.pretransformed = 1; }
      else if (e->usage == USE_POSITION && e->type == DECL_FLOAT3) { loc = FFP_LOC_POSITION; format = DXGI_R32G32B32_FLOAT; }
      else { UNSURE_ONCE("Direct3D 9: a vertex position of declaration type %u is not drawn", e->type); skip("position"); return; }
      break;
    case USE_BLENDWEIGHT: if (!e->usage_index && e->type <= DECL_FLOAT3) { loc = FFP_LOC_WEIGHTS; format = float_format[e->type]; vk.weights = (u8)(e->type + 1); } break;
    case USE_NORMAL: if (!e->usage_index && e->type == DECL_FLOAT3) { loc = FFP_LOC_NORMAL; format = DXGI_R32G32B32_FLOAT; vk.normal = 1; } break;
    case USE_PSIZE: if (!e->usage_index && e->type == DECL_FLOAT1) { loc = FFP_LOC_PSIZE; format = DXGI_R32_FLOAT; vk.psize = 1; } break;
    case USE_COLOR:
      if (e->type != DECL_D3DCOLOR) break;
      if (e->usage_index == 0) { loc = FFP_LOC_DIFFUSE; vk.diffuse = 1; } else if (e->usage_index == 1) { loc = FFP_LOC_SPECULAR; vk.specular = 1; }
      format = DXGI_R8G8B8A8_UNORM;   // the bytes as they are; the shader puts them in order
      break;
    case USE_TEXCOORD: if (e->usage_index == coord_set && e->type <= DECL_FLOAT4) { loc = FFP_LOC_TEX; format = float_format[e->type]; vk.tex = (u8)(e->type + 1); } break;
    default: break;   // tangents, binormals, blend indices: nothing in the fixed-function pipeline reads them here
    }
    if (loc < 0 || (located & 1u << loc)) continue;   // a second element for the same input: the first counts
    located |= 1u << loc;
    u32 slot = 0; while (slot < pk.buffers && streams[slot] != e->stream) slot++;
    if (slot == pk.buffers) { if (slot == MAX_VB || e->stream >= STREAMS) { UNSURE_ONCE("Direct3D 9: a vertex declaration over more than %u streams is not drawn", MAX_VB); skip("streams"); return; } streams[pk.buffers++] = (u8)e->stream; }
    pk.attr[pk.attributes].location = (u8)loc; pk.attr[pk.attributes].buffer = (u8)slot; pk.attr[pk.attributes].format = (u8)format; pk.attr[pk.attributes].offset = e->offset; pk.attributes++;
  }
  if (!(located & 1u << FFP_LOC_POSITION)) { skip("no position"); return; }
  // the coordinates of the stages past the first: each its own attribute, though two may read the same set
  for (u32 i = 1; i < FFP_STAGES; i++) if (tex[i]) {
    FfpVertexMore *m = &vk.more[i - 1]; u32 index = s->tss[i][TSS_TEXCOORDINDEX], flags = s->tss[i][TSS_TEXTURETRANSFORMFLAGS]; m->on = 1;
    if ((index >> 16) > FFP_TEXGEN_REFLECTION) UNSURE_ONCE("Direct3D 9: texture coordinate generation %u is drawn as the vertex's own coordinates", index >> 16);
    else if (!vk.pretransformed) m->tex_gen = (u8)(index >> 16);
    if (!vk.pretransformed && (flags & 0xFF) >= 1 && (flags & 0xFF) <= 4) { m->tex_transform = (u8)(flags & 0xFF); if ((flags & 256) && m->tex_transform > 1) fk.more[i - 1].projected = m->tex_transform; }
    if (m->tex_gen) continue;
    for (u32 k = 0; k + 1 < decl->count && decl->elements[k].stream != 0xFF; k++) {
      const Element9 *e = &decl->elements[k];
      if (e->usage != USE_TEXCOORD || e->usage_index != (index & 0xFFFF) || e->type > DECL_FLOAT4) continue;
      u32 slot = 0; while (slot < pk.buffers && streams[slot] != e->stream) slot++;
      if (slot == pk.buffers) { if (slot == MAX_VB || e->stream >= STREAMS) { UNSURE_ONCE("Direct3D 9: a vertex declaration over more than %u streams is not drawn", MAX_VB); skip("streams"); return; } streams[pk.buffers++] = (u8)e->stream; }
      pk.attr[pk.attributes].location = (u8)(FFP_LOC_TEX_MORE + i - 1); pk.attr[pk.attributes].buffer = (u8)slot; pk.attr[pk.attributes].format = float_format[e->type]; pk.attr[pk.attributes].offset = e->offset; pk.attributes++;
      m->tex = (u8)(e->type + 1); break;
    }
  }

  vk.flat = fk.flat;
  // ---- the vertex key: transform, lighting, fog, texture coordinates, points ----
  if (!vk.pretransformed) {
    u32 blend = s->rs[RS_VERTEXBLEND];
    if (blend > 3 && blend != 256) UNSURE_ONCE("Direct3D 9: vertex blending mode %u (tweening) is drawn as none", blend);
    if (s->rs[RS_INDEXEDVERTEXBLENDENABLE]) UNSURE_ONCE("Direct3D 9: indexed vertex blending is drawn as plain blending");
    vk.matrices = (u8)(blend >= 1 && blend <= 3 ? blend + 1 : 1);
    vk.lighting = s->rs[RS_LIGHTING] != 0;
    if (vk.lighting) {
      u32 on = 0; for (u32 i = 0; i < s->light_count; i++) on += s->lights[i].set && s->lights[i].enabled;
      if (on > 8) { UNSURE_ONCE("Direct3D 9: %u lights are on; the 8 with the lowest numbers light the draw", on); on = 8; }
      vk.lights = (u8)on; vk.normalize = s->rs[RS_NORMALIZENORMALS] != 0;
      vk.specular_on = s->rs[RS_SPECULARENABLE] != 0; vk.local_viewer = vk.specular_on && s->rs[RS_LOCALVIEWER];
      // a colour comes from the vertex only when D3DRS_COLORVERTEX is on and the vertex has it; else from the material
      #define SOURCE(state) (u8)(!s->rs[RS_COLORVERTEX] ? FFP_SOURCE_MATERIAL : s->rs[state] == 1 && vk.diffuse ? FFP_SOURCE_DIFFUSE : s->rs[state] == 2 && vk.specular ? FFP_SOURCE_SPECULAR : FFP_SOURCE_MATERIAL)
      vk.diffuse_source = SOURCE(RS_DIFFUSEMATERIALSOURCE); vk.ambient_source = SOURCE(RS_AMBIENTMATERIALSOURCE);
      vk.specular_source = vk.specular_on ? SOURCE(RS_SPECULARMATERIALSOURCE) : 0; vk.emissive_source = SOURCE(RS_EMISSIVEMATERIALSOURCE);
      #undef SOURCE
    }
  } else vk.matrices = 1;
  if (fk.fog == 1 && vk.pretransformed) {
    // the factor is the vertex's own, in its specular colour's alpha; a vertex without one is not fogged
    if (vk.specular) vk.fog = FFP_FOG_LINEAR; else fk.fog = 0;
  } else if (fk.fog == 1) {
    u32 mode = s->rs[RS_FOGVERTEXMODE];
    vk.fog = (u8)(mode <= 3 ? mode : 0);
    if (!vk.fog) fk.fog = 0;   // no mode: the factor would again be the specular colour's alpha; drawn without fog
    vk.range_fog = vk.fog && s->rs[RS_RANGEFOGENABLE];
  }
  if (samples) {
    if (coord_gen > FFP_TEXGEN_REFLECTION) UNSURE_ONCE("Direct3D 9: texture coordinate generation %u is drawn as the vertex's own coordinates", coord_gen);
    else if (!vk.pretransformed) vk.tex_gen = (u8)coord_gen;
    u32 flags = tss[TSS_TEXTURETRANSFORMFLAGS];
    if (!vk.pretransformed && (flags & 0xFF) >= 1 && (flags & 0xFF) <= 4) { vk.tex_transform = (u8)(flags & 0xFF); if ((flags & 256) && vk.tex_transform > 1) fk.projected = vk.tex_transform; }
  } else vk.tex = 0;
  if (type == PT_POINTLIST) { vk.point = 1; vk.point_scale = !vk.pretransformed && s->rs[RS_POINTSCALEENABLE]; vk.point_sprite = samples && s->rs[RS_POINTSPRITEENABLE]; }
  // what the key does not use is not fetched: fewer shaders and pipelines
  if (vk.matrices == 1) vk.weights = 0;
  int normals = vk.lighting; const u8 gens[FFP_STAGES] = {vk.tex_gen, vk.more[0].tex_gen, vk.more[1].tex_gen, vk.more[2].tex_gen};
  for (u32 i = 0; i < FFP_STAGES; i++) normals |= gens[i] == FFP_TEXGEN_NORMAL || gens[i] == FFP_TEXGEN_REFLECTION;
  if (!normals) vk.normal = 0;
  if (!vk.point) vk.psize = 0;
  if (vk.tex_gen || vk.point_sprite) vk.tex = 0;
  u32 kept = 0;
  for (u32 i = 0; i < pk.attributes; i++) {
    u8 loc = pk.attr[i].location;
    if ((loc == FFP_LOC_WEIGHTS && !vk.weights) || (loc == FFP_LOC_NORMAL && !vk.normal) || (loc == FFP_LOC_PSIZE && !vk.psize) || (loc == FFP_LOC_TEX && !vk.tex)) continue;
    pk.attr[kept++] = pk.attr[i];
  }
  memset(&pk.attr[kept], 0, (pk.attributes - kept) * sizeof pk.attr[0]); pk.attributes = (u8)kept;

  pk.vs = vertex_shader(&vk); pk.fs = fragment_shader(&fk);
  if (!pk.vs || !pk.fs) { skip("no shader"); return; }

  pk.uniform_bytes = (u16)(FFP_UNIFORM_BYTES(vk.lighting ? vk.lights : 0) + (ffp_vertex_more_matrices(&vk) ? FFP_MORE_MATRICES_BYTES : 0));
  Bound bound[MAX_SAMPLERS] = {{0}};
  bind_stages(&pk, bound, s, tex);
  draw_with(d, &pk, streams, bound, type, base, first, primitives, indexed, ffp_fill, &vk);
}

// ---- StretchRect: a rectangle of a surface drawn onto one of a target, point or linear filtered. WebGPU's own copy
// wants two textures of one format and size, so it is a draw: a strip of four vertices over the destination's
// rectangle, reading the source's level at the source's rectangle ----
int d3d9_gpu_stretch(Surface9 *src, const Rect9 *from, Surface9 *dst, const Rect9 *to, int linear) {
  static u32 vs, fs, pipes[8][3], npipes; u32 smip, dmip, sid = target(src, &smip), did = target(dst, &dmip);
  u32 format = dxgi_of(dst->desc.format);
  if (!sid || !did || sid == did || !format) return 0;
  if (!vs) {
    static const char block[] = "struct U { uv: vec4f, level: vec4f }\n@group(0) @binding(0) var<uniform> u: U;\nstruct V { @builtin(position) p: vec4f, @location(0) uv: vec2f }\n";
    static char text[1024]; int n = snprintf(text, sizeof text, "%s@vertex fn main(@builtin(vertex_index) i: u32) -> V {\n  let c = vec2f(f32(i & 1u), f32(i >> 1u));\n"
      "  return V(vec4f(c.x * 2.0 - 1.0, 1.0 - c.y * 2.0, 0.0, 1.0), mix(u.uv.xy, u.uv.zw, c));\n}\n", block);
    vs = shader_record(text, (size_t)n);
    n = snprintf(text, sizeof text, "%s@group(0) @binding(1) var t: texture_2d<f32>;\n@group(0) @binding(2) var s: sampler;\n@fragment fn main(v: V) -> @location(0) vec4f { return textureSampleLevel(t, s, v.uv, u.level.x); }\n", block);
    fs = shader_record(text, (size_t)n);
  }
  u32 id = 0; for (u32 i = 0; i < npipes; i++) if (pipes[i][0] == format) id = pipes[i][1];
  if (!id) {
    if (npipes == 8) return 0;
    id = next_id++;
    u32 w[GPU_PIPELINE_WORDS + 9] = {id, vs, fs, 5, 0, 1, format, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0,
      0, GPU_BIND_UNIFORM, 32, 1, GPU_BIND_TEXTURE_2D, 0, 2, GPU_BIND_SAMPLER, 0};
    rec(GPU_R_PIPELINE, w, GPU_PIPELINE_WORDS + 9); pipes[npipes][0] = format; pipes[npipes++][1] = id;
  }
  u32 st[SAMP_COUNT] = {0}; st[SAMP_ADDRESSU] = st[SAMP_ADDRESSV] = st[SAMP_ADDRESSW] = 3; st[SAMP_MAGFILTER] = st[SAMP_MINFILTER] = linear ? 2 : 1; st[SAMP_MIPFILTER] = 1;
  u32 samp = sampler(st);
  u32 p[10] = {did, dmip}; rec(GPU_R_PASS, p, 10); stat.passes++;
  end_pass();
  u32 x = (u32)to->left, y = (u32)to->top, w = (u32)(to->right - to->left), h = (u32)(to->bottom - to->top);
  u32 v[10] = {bits_of((float)x), bits_of((float)y), bits_of((float)w), bits_of((float)h), bits_of(0.0f), bits_of(1.0f), x, y, w, h}; rec(GPU_R_VIEWPORT, v, 10);
  u32 dr[GPU_DRAW_WORDS + 3 + 8] = {id, 0, 4, 1, 0, 0, 0, 0, 0, 0, 3, 32, 0, sid, samp}; float sw = (float)src->desc.width, sh = (float)src->desc.height;
  float u[8] = {(float)from->left / sw, (float)from->top / sh, (float)from->right / sw, (float)from->bottom / sh, (float)smip};
  memcpy(dr + GPU_DRAW_WORDS + 3, u, sizeof u); rec(GPU_R_DRAW, dr, GPU_DRAW_WORDS + 3 + 8);
  return 1;
}
// The device was reset: its surfaces are new ones, so no pass or viewport said before stands
void d3d9_gpu_reset(void) { memset(&pass, 0, sizeof pass); memset(&view, 0, sizeof view); }

// ---- the frame's end ----
void d3d9_gpu_present(Device9 *d, Surface9 *s) {
  u32 mip, id = target(s, &mip);
  if (id) rt_gpu_present(id, d->frames, 1);
}
// a session's `shot` step (rt/input.c): the checkpoint line with the Direct3D calls since the last, and the frame
void rt_session_shot(const char *name, u32 frame) { char title[80]; snprintf(title, sizeof title, "checkpoint %s frame %u", name, frame); d3d9_stats_print(title, 1); d3d9_gpu_shot(name); }
void d3d9_gpu_shot(const char *name) {
  if (!rt_gpu_ring) return;
  char text[64]; int n = snprintf(text, sizeof text, "shot %s", name);
  u8 *p = rt_gpu_rec_begin(GPU_R_MARK, (u32)n); memcpy(p, text, (size_t)n); rt_gpu_rec_end();
}
void d3d9_gpu_stats(void) {
  if (!rt_gpu_ring) return;
  rt_log("== Direct3D 9 on the GPU: %u vertex shaders, %u fragment shaders, %u pipelines, %u samplers; %llu draws (%llu left out) in %llu passes; %u buffers, %llu writes, %llu bytes (%llu not sent: unchanged); %u textures, %llu writes, %llu bytes; %llu bytes of uniforms; %llu read-backs",
         vertex_shader_count, fragment_shader_count, pipeline_count, sampler_count, stat.draws, stat.skipped, stat.passes, stat.buffers, stat.buffer_writes, stat.buffer_bytes, stat.buffer_bytes_kept, stat.textures, stat.texture_writes, stat.texture_bytes, stat.uniform_bytes, stat.readbacks);
  if (warm.pipe_count) {
    u32 made = 0, hit = 0, fresh = 0;
    for (u32 i = 0; i < warm.pipe_count; i++) made += warm.pipes[i].done;
    for (u32 i = 0; i < pipeline_count; i++) { int recorded = 0; for (u32 j = 0; j < warm.pipe_count; j++) if (warm.pipes[j].done && !memcmp(&warm.pipes[j].key, &pipelines[i].key, sizeof(PipelineKey))) recorded = 1; hit += recorded && pipelines[i].drawn; fresh += !recorded; }
    rt_log("Direct3D 9: %u of the record's %u pipelines made ahead, %u then drawn with; %u drawn with that it does not have", made, warm.pipe_count, hit, fresh);
  }
}
void d3d9_gpu_finish(void) { const char *e = getenv("SW_D3D9_PIPELINES"); if (e && *e == '1') record_print(); rt_gpu_finish(); }
