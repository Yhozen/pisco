// SPDX-License-Identifier: GPL-2.0-or-later
// Direct3D 6 (IDirect3D3, IDirect3DDevice3 and what goes with them) on the Direct3D 9 device of d3d9*.c. See directdraw.h.
// Direct3D 9 is Direct3D 6's descendant: most render states and texture stage states have the same numbers and
// meanings, a vertex is described by the same codes, and a draw from memory is DrawPrimitiveUP. What differs is here:
// a stage's filters and addressing became sampler states, a viewport is an object, the target is a DirectDraw surface.
// The device keeps its states as the app set them, for the Get methods, and hands each on as it is set.
// Not here, and said when asked for: lights, vertex buffers, strided draws, colour-keyed textures.
#include "directdraw.h"
#include "d3d6_layout.gen.h"
#include "ddraw_oracle.gen.h"

#define UNSURE_ONCE(...) do { static int told_; if (!told_++) com_unsure(__VA_ARGS__); } while (0)
u32 dd_query(DirectDraw *d, u64 iid, u64 out);   // directdraw.c
#define IID_VIEWPORT3 "b0ab3b61-33d7-11d1-a981-00c04fd7b174"
#define IID_MATERIAL3 "ca9c46f4-d3c5-11d1-b75a-00600852b312"
#define IID_DEVICE3 "b0ab3b60-33d7-11d1-a981-00c04fd7b174"
// {a4665c60-2673-11cf-a31a-00aa00b93356} and {84e63de0-46aa-11cf-816f-0000c020156e}, as they lie in memory
static u8 rgb_guid[16] = {0x60, 0x5C, 0x66, 0xA4, 0x73, 0x26, 0xCF, 0x11, 0xA3, 0x1A, 0, 0xAA, 0, 0xB9, 0x33, 0x56};
static u8 hal_guid[16] = {0xE0, 0x3D, 0xE6, 0x84, 0xAA, 0x46, 0xCF, 0x11, 0x81, 0x6F, 0, 0, 0xC0, 0x20, 0x15, 0x6E};

enum { STATES = 256, STAGE_STATES = 24 };
typedef struct Viewport { u32 vtable; s32 refs; struct Device *device; u32 x, y, width, height; float clip_x, clip_y, clip_width, clip_height, min_z, max_z; u32 background; struct Viewport *next; } Viewport;
typedef struct Material { u32 vtable; s32 refs; u32 handle; u8 bytes[80]; } Material;   // D3DMATERIAL: size, diffuse, ambient, specular, emissive, power, texture, ramp
typedef struct Device {
  u32 vtable; s32 refs; DirectDraw *dd; Surface *target; int hal;
  Viewport *viewports, *current;
  u32 rs[STATES], tss[STAGES][STAGE_STATES], light[8]; Surface *textures[STAGES];
  Matrix9 world, view, projection;
} Device;
static Device *active;   // the one whose states the Direct3D 9 device has
static Material *materials[256]; static u32 material_count = 1;   // by handle; 0 is none

static void iface_new(void *o, const ComInterface *i) { *(u32 *)o = com_vtable("ddraw", i); }
void d3d6_faces(DirectDraw *d) { d->d3d3.vtable = com_vtable("ddraw", &IDirect3D3_interface); d->d3d3.version = 3; d->d3d3.self = d; }
void d3d6_texture_face(Surface *s) { s->texture.vtable = com_vtable("ddraw", &IDirect3DTexture2_interface); s->texture.version = 2; s->texture.self = s; }
static u32 query(Cpu *c, void *o, s32 *refs, const char *iid) {
  u64 out = ARG(2); if (!out) return DDERR_INVALIDPARAMS;
  if (com_is_iid(ARG(1), IID_IUnknown_text) || com_is_iid(ARG(1), iid)) { ++*refs; M32(out) = (u32)(uptr)o; return D3D_OK; }
  M32(out) = 0; return E_NOINTERFACE;
}

// ---- states: Direct3D 6's as Direct3D 9's ----
static void bind_texture(u32 stage, Surface *s) {
  Device9 *g = dd_device_get(); Texture9 *t = s ? s->texture9 : 0, *old = g->state.textures[stage];
  if (t == old) return;
  d3d9_hold((Object9 *)t); g->state.textures[stage] = t; d3d9_unhold((Object9 *)old);
}
static void apply_stage(const Device *d, u32 stage, u32 type) {
  State9 *s = &dd_device_get()->state; u32 v = d->tss[stage][type];
  switch (type) {
  case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 11: case 22: case 23: s->tss[stage][type] = v; break;   // the operations, the bump matrix, the coordinates
  case 12: s->samp[stage][1] = s->samp[stage][2] = v; break;    // ADDRESS: both
  case 13: s->samp[stage][1] = v; break;
  case 14: s->samp[stage][2] = v; break;
  case 15: s->samp[stage][4] = v; break;                        // the border's colour
  case 16: s->samp[stage][5] = v == 5 ? 3 : v >= 2 ? 2 : 1; break;   // MAGFILTER: point, linear, two cubic ones, anisotropic
  case 17: s->samp[stage][6] = v; break;                        // MINFILTER: point, linear, anisotropic
  case 18: s->samp[stage][7] = v ? v - 1 : 0; break;            // MIPFILTER: 1 none, 2 point, 3 linear
  case 19: s->samp[stage][8] = v; break;                        // the level bias,
  case 20: s->samp[stage][9] = v; break;                        // the largest level,
  case 21: s->samp[stage][10] = v; break;                       // the anisotropy
  default: break;
  }
}
static void set_stage(Device *d, u32 stage, u32 type, u32 v) {
  if (type == 12) d->tss[stage][13] = d->tss[stage][14] = v;
  d->tss[stage][type] = v; if (d == active) apply_stage(d, stage, type);
}
static void apply_state(const Device *d, u32 state) {
  State9 *s = &dd_device_get()->state; u32 v = d->rs[state];
  switch (state) {
  case 7: case 8: case 9: case 14: case 15: case 16: case 19: case 20: case 22: case 23: case 24: case 25: case 26: case 27: case 28: case 29: case 34: case 35: case 36: case 37: case 38: case 48:
  case 52: case 53: case 54: case 55: case 56: case 57: case 58: case 59: case 60: s->rs[state] = v; break;
  default: if (state >= 128 && state < 136) s->rs[state] = v; break;   // wrapping, by coordinate set
  }
}
// The states of Direct3D 5 for the one texture there was then: they set the first stage's
static void old_state(Device *d, u32 state, u32 v) {
  switch (state) {
  case 3: set_stage(d, 0, 12, v); break;
  case 44: set_stage(d, 0, 13, v); break;
  case 45: set_stage(d, 0, 14, v); break;
  case 17: set_stage(d, 0, 16, v == 2 ? 2 : 1); break;   // D3DTFN_LINEAR
  case 18:   // nearest, linear, then with levels: mipnearest, miplinear, linearmipnearest, linearmiplinear
    set_stage(d, 0, 17, v == 2 || v == 4 || v == 6 ? 2 : 1); set_stage(d, 0, 18, v <= 2 ? 1 : v <= 4 ? 2 : 3); break;
  case 21: {   // TEXTUREMAPBLEND
    static const u8 ops[9][2] = {{4, 2}, {2, 2}, {4, 2}, {12, 3}, {4, 4}, {4, 2}, {4, 2}, {2, 2}, {7, 3}};   // the colour's and the alpha's operation; 1 decal, 2 modulate, 3 decal alpha, 4 modulate alpha, 7 copy, 8 add
    if (v > 8 || v == 5 || v == 6) { UNSURE_ONCE("Direct3D 6: texture blending mode %u is drawn as modulation", v); v = 2; }
    set_stage(d, 0, 1, ops[v][0]); set_stage(d, 0, 2, 2); set_stage(d, 0, 3, 1); set_stage(d, 0, 4, ops[v][1]); set_stage(d, 0, 5, 2); set_stage(d, 0, 6, 1); break; }
  case 41: if (v) UNSURE_ONCE("Direct3D 6: textures are drawn without their colour key"); break;
  default: break;
  }
}
static void apply_viewport(const Device *d) {
  State9 *s = &dd_device_get()->state; const Viewport *v = d->current; const Surface *t = d->target;
  s->transforms[256] = d->world; s->transforms[2] = d->view; s->transforms[3] = d->projection;
  if (!v) { s->viewport = (Viewport9){0, 0, t->width, t->height, 0, 1}; return; }
  u32 x = v->x < t->width ? v->x : 0, y = v->y < t->height ? v->y : 0;
  s->viewport = (Viewport9){x, y, v->width < t->width - x ? v->width : t->width - x, v->height < t->height - y ? v->height : t->height - y, 0, 1};
  // the clipping volume the app named becomes Direct3D 9's fixed one: x and y from -1 to 1, z from 0 to 1
  float w = v->clip_width, h = v->clip_height, z = v->max_z - v->min_z; if (w == 0 || h == 0 || z == 0) return;
  Matrix9 *p = &s->transforms[3];
  for (u32 i = 0; i < 4; i++) {
    float *r = p->m + 4 * i;
    r[0] = r[0] * 2 / w - r[3] * (2 * v->clip_x + w) / w; r[1] = r[1] * 2 / h - r[3] * (2 * v->clip_y - h) / h; r[2] = (r[2] - r[3] * v->min_z) / z;
  }
}
// The Direct3D 9 device draws for `d` from here on: into its target, with its states
static int use(Device *d) {
  Device9 *g = dd_device_get(); Surface *t = d->target;
  if (!t || !t->target) return 0;
  if (active != d) {
    active = d;
    for (u32 i = 0; i < STAGES; i++) { bind_texture(i, d->textures[i]); for (u32 k = 1; k < STAGE_STATES; k++) if (k != 12) apply_stage(d, i, k); }
    for (u32 i = 0; i < STATES; i++) apply_state(d, i);
    g->state.rs[137] = 0;   // lighting: the vertices bring their colours
    apply_viewport(d);
  }
  if (g->targets[0] != t->target) { d3d9_hold(&t->target->o); d3d9_unhold((Object9 *)g->targets[0]); g->targets[0] = t->target; }
  Surface9 *z = t->z ? t->z->depth : 0;
  if (g->depth != z) { d3d9_hold((Object9 *)z); d3d9_unhold((Object9 *)g->depth); g->depth = z; }
  g->state.rs[7] = z ? d->rs[7] : 0;
  return 1;
}
void d3d6_surface_gone(Surface *s) {
  if (!dd_device) return;
  if (active) { for (u32 i = 0; i < STAGES; i++) if (active->textures[i] == s) { active->textures[i] = 0; bind_texture(i, 0); } }
  if (s->depth && dd_device->depth == s->depth) { d3d9_unhold(&s->depth->o); dd_device->depth = 0; }
  if (s->target && dd_device->targets[0] == s->target) { d3d9_unhold(&s->target->o); dd_device->targets[0] = dd_device->back_buffer; d3d9_hold(&dd_device->back_buffer->o); }
}

// ---- IDirect3D3 ----
#define DD ((DirectDraw *)FACE_OF(ARG(0))->self)
IMP(ddraw, IDirect3D3_QueryInterface) { STAT(d3d3_QueryInterface); RET(dd_query(DD, ARG(1), ARG(2))); }
IMP(ddraw, IDirect3D3_AddRef) { RET(dd_addref(DD)); }
IMP(ddraw, IDirect3D3_Release) { RET(dd_release(DD)); }
IMP(ddraw, IDirect3D3_EvictManagedTextures) { RET(D3D_OK); }
// EnumDevices(this, callback(guid, description, name, what the hardware does, what the software does, context), context)
IMP(ddraw, IDirect3D3_EnumDevices) {
  STAT(d3d3_EnumDevices); u32 fn = (u32)ARG(1), context = (u32)ARG(2); if (!fn) { RET(DDERR_INVALIDPARAMS); return; }
  static char rgb_text[] = "RGB Direct3D emulation", rgb_name[] = "RGB Emulation", hal_text[] = "Direct3D HAL", hal_name[] = "Direct3D HAL";
  // (copies: the app may write into them)
  u32 *caps = malloc(4 * sizeof oracle_hal_hal); const u32 n = sizeof oracle_hal_hal / 4;
  memcpy(caps, oracle_rgb_hal, 4 * n); memcpy(caps + n, oracle_rgb_hel, 4 * n); memcpy(caps + 2 * n, oracle_hal_hal, 4 * n); memcpy(caps + 3 * n, oracle_hal_hel, 4 * n);
  if (dd_guest_call(c, fn, (u32[]){(u32)(uptr)rgb_guid, (u32)(uptr)rgb_text, (u32)(uptr)rgb_name, (u32)(uptr)caps, (u32)(uptr)(caps + n), context}, 6))
    dd_guest_call(c, fn, (u32[]){(u32)(uptr)hal_guid, (u32)(uptr)hal_text, (u32)(uptr)hal_name, (u32)(uptr)(caps + 2 * n), (u32)(uptr)(caps + 3 * n), context}, 6);
  free(caps); RET(D3D_OK);
}
IMP(ddraw, IDirect3D3_CreateMaterial) {
  STAT(d3d3_CreateMaterial); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; }
  Material *m = calloc(1, sizeof *m); iface_new(m, &IDirect3DMaterial3_interface); m->refs = 1; *(u32 *)m->bytes = 80; M32(ARG(1)) = (u32)(uptr)m; RET(D3D_OK);
}
IMP(ddraw, IDirect3D3_CreateViewport) {
  STAT(d3d3_CreateViewport); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; }
  Viewport *v = calloc(1, sizeof *v); iface_new(v, &IDirect3DViewport3_interface); v->refs = 1; v->clip_x = -1; v->clip_y = 1; v->clip_width = v->clip_height = 2; v->max_z = 1; M32(ARG(1)) = (u32)(uptr)v; RET(D3D_OK);
}
IMP(ddraw, IDirect3D3_EnumZBufferFormats) { // (this, device guid, callback(DDPIXELFORMAT *, context), context)
  STAT(d3d3_EnumZBufferFormats); if (!ARG(2)) { RET(DDERR_INVALIDPARAMS); return; }
  u32 fn = (u32)ARG(2), context = (u32)ARG(3); PixelFormat *f = malloc(sizeof *f);
  for (u32 i = 0; i < sizeof oracle_depth_formats / sizeof oracle_depth_formats[0]; i++) { dd_put_format((uptr)f, &oracle_depth_formats[i].flags); if (!dd_guest_call(c, fn, (u32[]){(u32)(uptr)f, context}, 2)) break; }
  free(f); RET(D3D_OK);
}
IMP(ddraw, IDirect3D3_CreateDevice) { // (this, guid, target, device **, outer)
  STAT(d3d3_CreateDevice); if (!ARG(1) || !ARG(2) || !ARG(3)) { RET(DDERR_INVALIDPARAMS); return; }
  int hal = !memcmp((const void *)GP(ARG(1)), hal_guid, 16); Surface *t = (Surface *)FACE_OF(ARG(2))->self; M32(ARG(3)) = 0;
  if (!hal && memcmp((const void *)GP(ARG(1)), rgb_guid, 16)) { com_unsure("Direct3D 6: only the RGB and the HAL device exist"); RET(DDERR_INVALIDPARAMS); return; }
  if (!t->target) { com_unsure("Direct3D 6: CreateDevice on a surface of caps 0x%x, which nothing is drawn into", t->caps); RET(DDERR_INVALIDPARAMS); return; }
  Device *d = calloc(1, sizeof *d); iface_new(d, &IDirect3DDevice3_interface); d->refs = 1; d->dd = DD; d->hal = hal; d->target = t; dd_addref(d->dd); dd_surface_addref(t);
  for (u32 i = 0; i < sizeof oracle_render_states6 / 4; i++) d->rs[i] = oracle_render_states6[i];
  d->rs[7] = t->z != 0;
  for (u32 i = 0; i < STAGES; i++) { memcpy(d->tss[i], oracle_stage_states6 + (i ? STAGE_STATES : 0), sizeof d->tss[i]); d->tss[i][11] = i; }
  for (u32 i = 0; i < 4; i++) d->world.m[5 * i] = d->view.m[5 * i] = d->projection.m[5 * i] = 1;
  if (rt_trace) rt_log("Direct3D 6 device (%s) on a %ux%u surface, %s", hal ? "HAL" : "RGB", t->width, t->height, t->z ? "with a depth buffer" : "no depth buffer");
  M32(ARG(3)) = (u32)(uptr)d; RET(D3D_OK);
}

// ---- viewports ----
#define VIEW ((Viewport *)GP(ARG(0)))
static void viewport_release(Viewport *v) { if (--v->refs == 0) free(v); }
IMP(ddraw, IDirect3DViewport3_QueryInterface) { RET(query(c, VIEW, &VIEW->refs, IID_VIEWPORT3)); }
IMP(ddraw, IDirect3DViewport3_AddRef) { RET(++VIEW->refs); }
IMP(ddraw, IDirect3DViewport3_Release) { Viewport *v = VIEW; u32 n = (u32)v->refs - 1; viewport_release(v); RET(n); }
static void viewport_changed(Viewport *v) { if (active && active == v->device && active->current == v) apply_viewport(active); }
IMP(ddraw, IDirect3DViewport3_SetViewport2) { // D3DVIEWPORT2: size, x, y, width, height, the clipping volume's x, y, width, height, the least and the greatest z
  STAT(viewport_SetViewport2); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; }
  Viewport *v = VIEW; memcpy(&v->x, (const void *)GP(ARG(1) + 4), 40); viewport_changed(v); RET(D3D_OK);
}
IMP(ddraw, IDirect3DViewport3_GetViewport2) { STAT(viewport_GetViewport2); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = 44; memcpy((void *)GP(ARG(1) + 4), &VIEW->x, 40); RET(D3D_OK); }
IMP(ddraw, IDirect3DViewport3_SetViewport) { // D3DVIEWPORT: size, x, y, width, height, the scales of x and y, the greatest x and y, the least and the greatest z
  STAT(viewport_SetViewport); u64 p = ARG(1); if (!p) { RET(DDERR_INVALIDPARAMS); return; }
  Viewport *v = VIEW; memcpy(&v->x, (const void *)GP(p + 4), 16);
  float sx = MF32(p + 20), sy = MF32(p + 24);
  v->clip_width = sx != 0 ? (float)v->width / sx : 2; v->clip_height = sy != 0 ? (float)v->height / sy : 2; v->clip_x = -v->clip_width / 2; v->clip_y = v->clip_height / 2; v->min_z = 0; v->max_z = 1;
  viewport_changed(v); RET(D3D_OK);
}
IMP(ddraw, IDirect3DViewport3_SetBackground) { VIEW->background = (u32)ARG(1); RET(D3D_OK); }
IMP(ddraw, IDirect3DViewport3_GetBackground) { if (ARG(1)) M32(ARG(1)) = VIEW->background; if (ARG(2)) M32(ARG(2)) = VIEW->background != 0; RET(D3D_OK); }
static void vertex_format(Device9 *g, u32 fvf) {
  State9 *s = &g->state; if (s->fvf == fvf && s->declaration) return;
  Declaration9 *v = d3d9_fvf_declaration(g, fvf); d3d9_hold(&v->o); d3d9_unhold((Object9 *)s->declaration); s->declaration = v; s->fvf = fvf;
}
// A clear of a part of the target: a rectangle drawn at that depth with everything else that can touch a pixel off
// (Thief Gold clears the depth behind its light gem, 113x35 pixels of the status bar, each frame)
static void clear_part(Device *d, const Rect9 *r, u32 flags, u32 color, float z, u32 stencil) {
  Device9 *g = dd_device; State9 *s = &g->state; u32 rs[RS_COUNT], tss[2][TSS_COUNT]; Viewport9 view = s->viewport;
  memcpy(rs, s->rs, sizeof rs); memcpy(tss, s->tss, sizeof tss);
  s->viewport = (Viewport9){0, 0, d->target->width, d->target->height, 0, 1};
  s->rs[7] = g->depth != 0; s->rs[14] = (flags & 2) != 0; s->rs[23] = 8;   // the depth: written or not, whatever is there
  s->rs[168] = (flags & 1) ? 15 : 0; s->rs[8] = 3; s->rs[22] = 1; s->rs[15] = s->rs[27] = s->rs[28] = 0;   // the colours written; no culling, alpha test, blending, fog
  s->rs[52] = (flags & 4) != 0; s->rs[56] = 8; s->rs[57] = stencil; s->rs[58] = s->rs[59] = 0xFF; s->rs[53] = s->rs[54] = s->rs[55] = 3;   // the stencil: replaced
  s->tss[0][1] = s->tss[0][4] = 3; s->tss[0][3] = s->tss[0][6] = 0; s->tss[1][1] = s->tss[1][4] = 1;   // the vertex's colour
  float l = (float)r->left, t = (float)r->top, e = (float)r->right, b = (float)r->bottom;
  struct { float x, y, z, w; u32 color; } q[4] = {{l, t, z, 1, color}, {e, t, z, 1, color}, {e, b, z, 1, color}, {l, b, z, 1, color}};
  vertex_format(g, 0x44); d3d9_draw_up(g, 6, 2, q, sizeof q[0]);   // D3DFVF_XYZRHW | DIFFUSE, a fan
  memcpy(s->rs, rs, sizeof rs); memcpy(s->tss, tss, sizeof tss); s->viewport = view;
}
static u32 clear(Viewport *v, u32 count, u64 rects, u32 flags, u32 color, float z, u32 stencil) {
  Device *d = v->device; if (!d) return DDERR_INVALIDPARAMS;
  if (!count || !rects || !use(d)) return D3D_OK;
  if (!dd_device->depth) flags &= 1;
  if (!flags) return D3D_OK;
  dd_flush(); if (flags & 1) d->target->drawn = 1;
  // each rectangle's part of the viewport
  const Surface *t = d->target; s32 right = (s32)(v->x + v->width), bottom = (s32)(v->y + v->height);
  if (right > (s32)t->width) right = (s32)t->width;
  if (bottom > (s32)t->height) bottom = (s32)t->height;
  for (u32 i = 0; i < count; i++) {
    Rect9 r = *(const Rect9 *)GP(rects + 16 * i);
    if (r.left < (s32)v->x) r.left = (s32)v->x;
    if (r.top < (s32)v->y) r.top = (s32)v->y;
    if (r.right > right) r.right = right;
    if (r.bottom > bottom) r.bottom = bottom;
    if (r.left >= r.right || r.top >= r.bottom) continue;
    if (!r.left && !r.top && r.right == (s32)t->width && r.bottom == (s32)t->height) { d3d9_gpu_clear(dd_device, flags, color, z, stencil); break; }
    clear_part(d, &r, flags, color, z, stencil);
  }
  return D3D_OK;
}
IMP(ddraw, IDirect3DViewport3_Clear) { // (this, count, D3DRECT *, flags): to the background material's colour, and to the depth 1
  STAT(viewport_Clear); Viewport *v = VIEW; u32 color = 0xFF000000; const Material *m = v->background < 256 ? materials[v->background] : 0;
  if (m) { const float *f = (const float *)(m->bytes + 4); color = 0; for (u32 i = 0; i < 3; i++) { float x = f[i] < 0 ? 0 : f[i] > 1 ? 1 : f[i]; color = color << 8 | (u32)(x * 255 + 0.5f); } color |= 0xFF000000; }
  RET(clear(v, (u32)ARG(1), ARG(2), (u32)ARG(3) & 3, color, 1, 0));
}
IMP(ddraw, IDirect3DViewport3_Clear2) { STAT(viewport_Clear2); RET(clear(VIEW, (u32)ARG(1), ARG(2), (u32)ARG(3) & 7, (u32)ARG(4), MF32(R[RSP] + 4 + 4 * 5), (u32)ARG(6))); }

// ---- materials: a viewport's background is one. Nothing is lit with them ----
#define MAT ((Material *)GP(ARG(0)))
IMP(ddraw, IDirect3DMaterial3_QueryInterface) { RET(query(c, MAT, &MAT->refs, IID_MATERIAL3)); }
IMP(ddraw, IDirect3DMaterial3_AddRef) { RET(++MAT->refs); }
IMP(ddraw, IDirect3DMaterial3_Release) { Material *m = MAT; u32 n = (u32)--m->refs; if (!n) { if (m->handle) materials[m->handle] = 0; free(m); } RET(n); }
IMP(ddraw, IDirect3DMaterial3_SetMaterial) { STAT(material_SetMaterial); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } memcpy(MAT->bytes, (const void *)GP(ARG(1)), 80); RET(D3D_OK); }
IMP(ddraw, IDirect3DMaterial3_GetMaterial) { STAT(material_GetMaterial); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } memcpy((void *)GP(ARG(1)), MAT->bytes, 80); RET(D3D_OK); }
IMP(ddraw, IDirect3DMaterial3_GetHandle) { // (this, device, handle *)
  STAT(material_GetHandle); Material *m = MAT; if (!ARG(2)) { RET(DDERR_INVALIDPARAMS); return; }
  if (!m->handle) {
    for (u32 i = 1; i < 256 && !m->handle; i++) if (!materials[i]) { materials[i] = m; m->handle = i; if (i >= material_count) material_count = i + 1; }
    if (!m->handle) { com_unsure("Direct3D 6: more than 255 materials have handles"); RET(E_OUTOFMEMORY); return; }
  }
  M32(ARG(2)) = m->handle; RET(D3D_OK);
}

// ---- textures ----
#define TEXTURE ((Surface *)FACE_OF(ARG(0))->self)
IMP(ddraw, IDirect3DTexture2_QueryInterface) { RET(dd_query_surface(c, TEXTURE, ARG(1), ARG(2))); }
IMP(ddraw, IDirect3DTexture2_AddRef) { RET(dd_surface_addref(TEXTURE)); }
IMP(ddraw, IDirect3DTexture2_Release) { RET(dd_surface_release(TEXTURE)); }
IMP(ddraw, IDirect3DTexture2_PaletteChanged) { RET(D3D_OK); }
IMP(ddraw, IDirect3DTexture2_Load) { // (this, source): every level the two have
  STAT(texture2_Load); Surface *d = TEXTURE; if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; }
  const Surface *s = (const Surface *)FACE_OF(ARG(1))->self;
  if (s->format9 != d->format9 || s->width != d->width || s->height != d->height) { com_unsure("Direct3D 6: Load of a %ux%u texture of format %u from a %ux%u one of format %u is not implemented", d->width, d->height, d->format9, s->width, s->height, s->format9); RET(D3DERR_INVALIDCALL); return; }
  for (; d && s; d = d->next, s = s->next) { memcpy(d->bits, s->bits, d->size); d->texture9->surfaces[d->level]->dirty++; }
  RET(D3D_OK);
}

// ---- the device ----
#define DEVICE ((Device *)GP(ARG(0)))
IMP(ddraw, IDirect3DDevice3_QueryInterface) { STAT(device3_QueryInterface); RET(query(c, DEVICE, &DEVICE->refs, IID_DEVICE3)); }
IMP(ddraw, IDirect3DDevice3_AddRef) { STAT(device3_AddRef); RET(++DEVICE->refs); }
IMP(ddraw, IDirect3DDevice3_Release) {
  STAT(device3_Release); Device *d = DEVICE; u32 n = (u32)--d->refs;
  if (!n) {
    if (active == d) { for (u32 i = 0; i < STAGES; i++) bind_texture(i, 0); active = 0; }
    for (u32 i = 0; i < STAGES; i++) if (d->textures[i]) dd_surface_release(d->textures[i]);
    for (Viewport *v = d->viewports, *next; v; v = next) { next = v->next; v->device = 0; v->next = 0; viewport_release(v); }
    dd_surface_release(d->target); dd_release(d->dd); free(d);
  }
  RET(n);
}
static u32 put_caps(u64 p, const u32 *caps) { if (!p) return D3D_OK; u32 n = M32(p); if (n < 8 || n > sizeof oracle_hal_hal) return DDERR_INVALIDPARAMS; memcpy((void *)GP(p), caps, n); M32(p) = n; return D3D_OK; }
IMP(ddraw, IDirect3DDevice3_GetCaps) { STAT(device3_GetCaps); int hal = DEVICE->hal; u32 hr = put_caps(ARG(1), hal ? oracle_hal_hal : oracle_rgb_hal); RET(hr ? hr : put_caps(ARG(2), hal ? oracle_hal_hel : oracle_rgb_hel)); }
IMP(ddraw, IDirect3DDevice3_GetDirect3D) { STAT(device3_GetDirect3D); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } dd_addref(DEVICE->dd); M32(ARG(1)) = ADDRESS(DEVICE->dd->d3d3); RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_AddViewport) {
  STAT(device3_AddViewport); Device *d = DEVICE; Viewport *v = (Viewport *)GP(ARG(1)); if (!ARG(1) || v->device) { RET(DDERR_INVALIDPARAMS); return; }
  v->refs++; v->device = d; v->next = d->viewports; d->viewports = v; RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_DeleteViewport) {
  STAT(device3_DeleteViewport); Device *d = DEVICE; Viewport *v = (Viewport *)GP(ARG(1)), **at = &d->viewports; if (!ARG(1) || v->device != d) { RET(DDERR_INVALIDPARAMS); return; }
  while (*at && *at != v) at = &(*at)->next;
  if (*at) *at = v->next;
  v->next = 0; v->device = 0; if (d->current == v) d->current = 0; viewport_release(v); RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_SetCurrentViewport) { STAT(device3_SetCurrentViewport); Device *d = DEVICE; Viewport *v = (Viewport *)GP(ARG(1)); if (!ARG(1) || v->device != d) { RET(DDERR_INVALIDPARAMS); return; } d->current = v; viewport_changed(v); RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_GetCurrentViewport) { STAT(device3_GetCurrentViewport); Device *d = DEVICE; if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = (u32)(uptr)d->current; if (!d->current) { RET(D3DERR_INVALIDCALL); return; } d->current->refs++; RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_SetRenderTarget) { // (this, surface, flags)
  STAT(device3_SetRenderTarget); Device *d = DEVICE; if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } Surface *t = (Surface *)FACE_OF(ARG(1))->self;
  if (!t->target) { com_unsure("Direct3D 6: SetRenderTarget to a surface of caps 0x%x, which nothing is drawn into", t->caps); RET(DDERR_INVALIDPARAMS); return; }
  dd_surface_addref(t); dd_surface_release(d->target); d->target = t; if (active == d) apply_viewport(d); RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_GetRenderTarget) { STAT(device3_GetRenderTarget); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } dd_surface_addref(DEVICE->target); M32(ARG(1)) = ADDRESS(DEVICE->target->v4); RET(D3D_OK); }
// the formats the runtime samples: the bump-map ones the oracle has as well are left out
IMP(ddraw, IDirect3DDevice3_EnumTextureFormats) { // (this, callback(DDPIXELFORMAT *, context), context)
  STAT(device3_EnumTextureFormats); u32 fn = (u32)ARG(1), context = (u32)ARG(2); if (!fn) { RET(DDERR_INVALIDPARAMS); return; } PixelFormat *f = malloc(sizeof *f);
  for (u32 i = 0; i < sizeof oracle_texture_formats / sizeof oracle_texture_formats[0]; i++) {
    if (!(oracle_texture_formats[i].flags & (PF_RGB | PF_FOURCC))) continue;
    dd_put_format((uptr)f, &oracle_texture_formats[i].flags); if (!dd_guest_call(c, fn, (u32[]){(u32)(uptr)f, context}, 2)) break;
  }
  free(f); RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_BeginScene) { STAT(device3_BeginScene); RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_EndScene) { STAT(device3_EndScene); RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_SetRenderState) {
  STAT(device3_SetRenderState); Device *d = DEVICE; u32 state = (u32)ARG(1), v = (u32)ARG(2); ARGK("device3_SetRenderState", state, v);
  if (state >= STATES) { RET(D3D_OK); return; }
  d->rs[state] = v; old_state(d, state, v); if (d == active) apply_state(d, state);
  RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_GetRenderState) { STAT(device3_GetRenderState); if (!ARG(2) || ARG(1) >= STATES) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(2)) = DEVICE->rs[ARG(1)]; RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_SetTextureStageState) { // (this, stage, state, value)
  STAT(device3_SetTextureStageState); u32 stage = (u32)ARG(1), type = (u32)ARG(2); ARGK("device3_SetTextureStageState", type, ARG(3));
  if (stage < STAGES && type < STAGE_STATES) set_stage(DEVICE, stage, type, (u32)ARG(3));
  RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_GetTextureStageState) { STAT(device3_GetTextureStageState); if (!ARG(3) || ARG(1) >= STAGES || ARG(2) >= STAGE_STATES) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(3)) = DEVICE->tss[ARG(1)][ARG(2)]; RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_SetTexture) { // (this, stage, IDirect3DTexture2 * or null)
  STAT(device3_SetTexture); Device *d = DEVICE; u32 stage = (u32)ARG(1); if (stage >= STAGES) { RET(DDERR_INVALIDPARAMS); return; }
  Surface *s = ARG(2) ? (Surface *)FACE_OF(ARG(2))->self : 0, *old = d->textures[stage];
  if (s) dd_surface_addref(s);
  d->textures[stage] = s; if (d == active) bind_texture(stage, s);
  if (old) dd_surface_release(old);
  RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_GetTexture) { STAT(device3_GetTexture); if (!ARG(2) || ARG(1) >= STAGES) { RET(DDERR_INVALIDPARAMS); return; } Surface *s = DEVICE->textures[ARG(1)]; if (s) dd_surface_addref(s); M32(ARG(2)) = s ? ADDRESS(s->texture) : 0; RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_SetLightState) { // (this, state, value): 2 the ambient light, 4 the fog's mode, 5 to 7 its start, end and density
  STAT(device3_SetLightState); Device *d = DEVICE; u32 k = (u32)ARG(1), v = (u32)ARG(2); if (!k || k > 7) { RET(DDERR_INVALIDPARAMS); return; }
  d->light[k] = v; if (k >= 5) { d->rs[31 + k] = v; if (d == active) apply_state(d, 31 + k); }
  RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_GetLightState) { if (!ARG(2) || !ARG(1) || ARG(1) > 7) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(2)) = DEVICE->light[ARG(1)]; RET(D3D_OK); }
static Matrix9 *transform(Device *d, u32 which) { return which == 1 ? &d->world : which == 2 ? &d->view : which == 3 ? &d->projection : 0; }
IMP(ddraw, IDirect3DDevice3_SetTransform) { STAT(device3_SetTransform); Device *d = DEVICE; Matrix9 *m = transform(d, (u32)ARG(1)); if (!m || !ARG(2)) { RET(DDERR_INVALIDPARAMS); return; } *m = *(const Matrix9 *)GP(ARG(2)); if (d == active) apply_viewport(d); RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_GetTransform) { STAT(device3_GetTransform); Matrix9 *m = transform(DEVICE, (u32)ARG(1)); if (!m || !ARG(2)) { RET(DDERR_INVALIDPARAMS); return; } *(Matrix9 *)GP(ARG(2)) = *m; RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_ValidateDevice) { STAT(device3_ValidateDevice); if (ARG(1)) M32(ARG(1)) = 1; RET(D3D_OK); }
IMP(ddraw, IDirect3DDevice3_SetClipStatus) { RET(D3D_OK); }

// ---- draws: the vertices are in the app's memory ----
static u32 stride_of(u32 fvf) {   // D3DFVF_*: the position (with w once transformed), a normal, one reserved, the two colours, the coordinates
  u32 n = (fvf & 0xE) == 4 ? 16 : 12; if (fvf & 0x10) n += 12; if (fvf & 0x20) n += 4; if (fvf & 0x40) n += 4; if (fvf & 0x80) n += 4;
  static const u8 floats[4] = {2, 3, 4, 1};
  for (u32 i = 0; i < ((fvf >> 8) & 15); i++) n += 4 * floats[fvf >> (16 + 2 * i) & 3];
  return n;
}
static u32 primitives_of(u32 type, u32 n) {
  switch (type) { case 1: return n; case 2: return n / 2; case 3: return n ? n - 1 : 0; case 4: return n / 3; case 5: case 6: return n > 2 ? n - 2 : 0; default: return 0; }
}
static int begin_draw(Device *d, u32 type, u32 fvf) {
  if (type < 1 || type > 6 || ((fvf & 0xE) != 2 && (fvf & 0xE) != 4)) { com_unsure("Direct3D 6: a draw of primitive type %u and vertex format 0x%x is left out", type, fvf); return 0; }
  if (!use(d)) return 0;
  if (fvf & 0x10) UNSURE_ONCE("Direct3D 6: vertices with normals are drawn without lights");
  vertex_format(dd_device, fvf); dd_flush(); d->target->drawn = 1; return 1;
}
IMP(ddraw, IDirect3DDevice3_DrawPrimitive) { // (this, type, vertex format, vertices, count, flags)
  STAT(device3_DrawPrimitive); u32 type = (u32)ARG(1), fvf = (u32)ARG(2), n = primitives_of(type, (u32)ARG(4)); ARGV("device3_DrawPrimitive primitive_type", type); ARGV("device3_DrawPrimitive fvf", fvf);
  if (!ARG(3)) { RET(DDERR_INVALIDPARAMS); return; }
  if (n && begin_draw(DEVICE, type, fvf)) d3d9_draw_up(dd_device, type, n, (const void *)GP(ARG(3)), stride_of(fvf));
  RET(D3D_OK);
}
IMP(ddraw, IDirect3DDevice3_DrawIndexedPrimitive) { // (this, type, vertex format, vertices, count, 16-bit indices, count, flags)
  STAT(device3_DrawIndexedPrimitive); u32 type = (u32)ARG(1), fvf = (u32)ARG(2), n = primitives_of(type, (u32)ARG(6)); ARGV("device3_DrawIndexedPrimitive primitive_type", type); ARGV("device3_DrawIndexedPrimitive fvf", fvf);
  if (!ARG(3) || !ARG(5)) { RET(DDERR_INVALIDPARAMS); return; }
  if (n && begin_draw(DEVICE, type, fvf)) d3d9_draw_indexed_up(dd_device, type, (u32)ARG(4), n, (const void *)GP(ARG(5)), FMT_INDEX16, (const void *)GP(ARG(3)), stride_of(fvf));
  RET(D3D_OK);
}
