// SPDX-License-Identifier: GPL-2.0-or-later
// DirectDraw 1 and 4 for games of the Direct3D 6 era: the DirectDraw object, surfaces and flipping chains, palettes,
// clippers, the display's mode. See directdraw.h.
// A surface's bytes are in guest memory, in the format the app asked for, so Lock gives a pointer and Blt works on
// the CPU. The ones that are shown or drawn into (the primary, its back buffers) are X8R8G8B8 render targets on the
// GPU as well. Lock reads the target back if Direct3D drew into it since; Unlock sends the pixels that differ from what
// the app was given. So a game may draw a scene with Direct3D and its panels with its own code (Thief).
// Flip shows the back buffer. A game may also draw into the primary itself, with no Flip (Thief's menus): it is shown
// at the next look at the message queue, at most once per 1/60 s of the host's clock.
#include "directdraw.h"
#include "ddraw_layout.gen.h"
#include "ddraw_oracle.gen.h"
#include "d3d9_oracle.gen.h"
#include "win32.h"

#define UNSURE_ONCE(...) do { static int told_; if (!told_++) com_unsure(__VA_ARGS__); } while (0)
int rt_window_fullscreen(Cpu *c, u64 hwnd, int on, u32 w, u32 h);   // user32.c
#define IID_DIRECTDRAW "6c14db80-a733-11ce-a521-0020af0be560"
#define IID_DIRECTDRAW4 "9c59509a-39bd-11d1-8c4a-00c04fd930c5"
#define IID_DIRECT3D3 "bb223240-e72b-11d0-a9b4-00aa00c0993e"
#define IID_SURFACE "6c14db81-a733-11ce-a521-0020af0be560"
#define IID_SURFACE4 "0b2b8630-ad35-11d0-8ea6-00609797ea5b"
#define IID_GAMMA "69c11c3e-b46b-11d1-ad7a-00c04fc29b4e"
#define IID_TEXTURE2 "93281502-8cf8-11d0-89ab-00a0c9054129"

u32 dd_guest_call(Cpu *c, u32 fn, const u32 *args, u32 n) {
  u32 sp = (u32)R[RSP]; void (*at)(Cpu *) = rt_lifted_at(fn);
  R[RSP] = (sp - 4 * n) & ~3u;
  for (u32 i = 0; i < n; i++) M32(R[RSP] + 4 * i) = args[i];
  PUSH32(0);
  int turn = rt_turn_enter(); if (at) at(c); else rt_call(c, fn);
  rt_turn_leave(turn);
  R[RSP] = sp;
  return (u32)R[RAX];
}
void dd_put_format(u64 at, const u32 *seven) { M32(at) = 32; memcpy((void *)GP(at + 4), seven, 28); }

// ---- the device everything is drawn with ----
Device9 *dd_device;
Device9 *dd_device_get(void) {
  if (dd_device) return dd_device;
  // (its own back buffer is never drawn into: the target is a surface of the app's)
  Present9 pp = {.width = 1, .height = 1, .format = FMT_X8R8G8B8, .count = 1, .windowed = 1};
  Object9 *d3d = d3d9_direct3d();
  dd_device = d3d9_device_new(d3d, 1, 0, 0x40, &pp);
  return dd_device;
}

// ---- pixels: the app's format and the target's X8R8G8B8 ----
static Surface *primary;
// (a surface with no palette of its own has the primary's, which is the display's: its back buffers are written so)
static const Palette *palette_of(const Surface *s) { return s->palette ? s->palette : primary ? primary->palette : 0; }
static u32 palette_rgb(const Surface *s, u32 i) {
  const Palette *p = palette_of(s); if (!p) return i * 0x010101u;
  return (u32)p->entries[i][0] << 16 | (u32)p->entries[i][1] << 8 | p->entries[i][2];
}
static u32 widen(const Surface *s, const u8 *p) {
  u32 v;
  #define UP5(x) (((x) & 31) << 3 | ((x) & 31) >> 2)
  #define UP6(x) (((x) & 63) << 2 | ((x) & 63) >> 4)
  switch (s->format9) {
  case 23: v = *(const u16 *)p; return UP5(v >> 11) << 16 | UP6(v >> 5) << 8 | UP5(v);
  case 24: v = *(const u16 *)p; return UP5(v >> 10) << 16 | UP5(v >> 5) << 8 | UP5(v);
  case 41: return palette_rgb(s, *p);
  default: return *(const u32 *)p & 0xFFFFFF;
  }
}
static u32 bytes_of(const Surface *s) { return s->format.bits / 8; }
// The target's pixels as the app has them, where Direct3D drew into it
static void read_back(Surface *s) {
  if (!s->target || !s->drawn) return;
  Surface9 *t = s->target; s->drawn = 0;
  if (!d3d9_gpu_read(t, t->bits, t->pitch)) return;
  for (u32 y = 0; y < s->height; y++) {
    const u32 *from = (const u32 *)(t->bits + (size_t)y * t->pitch); u8 *to = s->bits + (size_t)y * s->pitch;
    if (s->format9 == 23) for (u32 x = 0; x < s->width; x++) ((u16 *)to)[x] = (u16)((from[x] >> 8 & 0xF800) | (from[x] >> 5 & 0x7E0) | (from[x] >> 3 & 0x1F));
    else if (s->format9 == 24) for (u32 x = 0; x < s->width; x++) ((u16 *)to)[x] = (u16)((from[x] >> 9 & 0x7C00) | (from[x] >> 6 & 0x3E0) | (from[x] >> 3 & 0x1F));
    else if (s->format9 == FMT_X8R8G8B8) memcpy(to, from, 4 * (size_t)s->width);
    else UNSURE_ONCE("DirectDraw: a %u-bit surface Direct3D drew into is not read back", s->format.bits);
  }
  memcpy(s->sent, s->bits, s->size);
}
// What the app wrote goes to the target: the pixels that differ from what it was given, and no others, so that a
// drawn picture keeps the bits a 16-bit pixel does not have
static void send(Surface *s, int all) {
  if (!s->target) return;
  Surface9 *t = s->target; u32 n = bytes_of(s); Rect9 r = {(s32)s->width, (s32)s->height, 0, 0};
  for (u32 y = 0; y < s->height; y++) {
    const u8 *now = s->bits + (size_t)y * s->pitch; u8 *was = s->sent + (size_t)y * s->pitch;
    u32 bytes = s->width * n, lo = 0, hi = s->width;
    if (!all) {
      if (!memcmp(now, was, bytes)) continue;
      while (!memcmp(now + lo * n, was + lo * n, n)) lo++;
      while (!memcmp(now + (hi - 1) * n, was + (hi - 1) * n, n)) hi--;
    }
    u32 *to = (u32 *)(t->bits + (size_t)y * t->pitch);
    for (u32 x = lo; x < hi; x++) if (all || memcmp(now + x * n, was + x * n, n)) to[x] = widen(s, now + x * n);
    memcpy(was + lo * n, now + lo * n, (hi - lo) * n);
    if ((s32)lo < r.left) r.left = (s32)lo; if ((s32)hi > r.right) r.right = (s32)hi;
    if ((s32)y < r.top) r.top = (s32)y; r.bottom = (s32)y + 1;
  }
  if (r.bottom > r.top) d3d9_gpu_write(t, &r);
}

// ---- what is shown ----
static int front_written; static u64 written_us, shown_us;
static void show(Surface *s, u32 blanks) { front_written = 0; shown_us = rt_uptime_us(); d3d9_present(dd_device_get(), s->target, blanks); }
void dd_flush(void) { if (front_written && primary) show(primary, 0); }
// the app looks at its message queue (user32.c): a turn of its loop is over. `idle`: it waits there
void rt_ddraw_pump(int idle) {
  if (front_written && primary && !primary->locked && (idle || rt_clock_virtual() || rt_uptime_us() - shown_us >= 1000000 / 60)) dd_flush();
}
static void front_touched(void) {   // what the front surface shows is another
  u64 now = rt_uptime_us();
  if (!front_written) { front_written = 1; written_us = now; }
  else if (now - written_us >= 50000) dd_flush();   // an app that draws and never looks at the queue (a film, a loading bar)
}
static void written(Surface *s) {   // the app's bytes of `s` changed: the GPU's, or the texture's
  if (s->texture9) s->texture9->surfaces[s->level]->dirty++;
  if (!s->target) return;
  send(s, s->replaced); s->replaced = 0;
  if (s == primary) front_touched();
}

// ---- surfaces ----
static const ComInterface surface1 = {"IDirectDrawSurface4", IID_SURFACE, IDirectDrawSurface_methods, 36};   // the first 36 methods are the same functions
static void face(Face *f, const char *dll, const ComInterface *iface, u32 version, void *self) { f->vtable = com_vtable(dll, iface); f->version = version; f->self = self; }
// DDPIXELFORMAT -> D3DFORMAT, 0: not one there is
static u32 format9_of(const PixelFormat *f) {
  if (f->flags & PF_FOURCC) return (f->fourcc & 0xFFFFFF) == 0x545844 && (f->fourcc >> 24) - '1' < 5 ? f->fourcc : 0;   // DXT1 to DXT5
  if (f->flags & PF_ZBUFFER) return f->bits == 16 ? 80 : f->bits == 24 || f->bits == 32 ? (f->flags & PF_STENCIL ? 75 : 77) : 0;
  if (f->flags & PF_PALETTE8) return 41;
  if (!(f->flags & PF_RGB)) return 0;
  int a = (f->flags & PF_ALPHAPIXELS) != 0;
  if (f->bits == 16) return f->r == 0xF800 && !a ? 23 : f->r == 0x7C00 ? (a ? 25 : 24) : f->r == 0xF00 ? (a ? 26 : 30) : 0;
  if (f->bits == 32 && f->r == 0xFF0000) return a ? FMT_A8R8G8B8 : FMT_X8R8G8B8;
  if (f->bits == 24 && f->r == 0xFF0000) return FMT_R8G8B8;
  return 0;
}
static PixelFormat display_format(u32 bits) {
  if (bits == 8) return (PixelFormat){32, PF_RGB | PF_PALETTE8, 0, 8, 0, 0, 0, 0};
  if (bits == 16) return (PixelFormat){32, PF_RGB, 0, 16, 0xF800, 0x7E0, 0x1F, 0};
  return (PixelFormat){32, PF_RGB, 0, 32, 0xFF0000, 0xFF00, 0xFF, 0};
}
static Surface *surface_new(DirectDraw *dd, u32 caps, u32 caps2, u32 w, u32 h, const PixelFormat *f, u32 format9, Surface *root) {
  Surface *s = calloc(1, sizeof *s);
  face(&s->v1, "ddraw", &surface1, 1, s); face(&s->v4, "ddraw", &IDirectDrawSurface4_interface, 4, s); face(&s->gamma, "ddraw", &IDirectDrawGammaControl_interface, 1, s); d3d6_texture_face(s);
  s->dd = dd; s->caps = caps; s->caps2 = caps2; s->width = w; s->height = h; s->format = *f; s->format9 = format9; s->root = root; s->refs = root ? 0 : 1;
  const Format9 *k = d3d9_format(format9); s->pitch = (d3d9_pitch(k, w) + 7) & ~7u; if (k->block) s->pitch = d3d9_pitch(k, w); s->size = s->pitch * d3d9_rows(k, h);
  return s;
}
static void own_bits(Surface *s) { s->bits = calloc(1, s->size ? s->size : 1); s->own_bits = 1; }
static void make_target(Surface *s) {
  s->target = d3d9_surface_new(dd_device_get(), 0, 0, s->width, s->height, FMT_X8R8G8B8, USAGE_RENDERTARGET, POOL_DEFAULT, 0, 0); d3d9_hold(&s->target->o);
  s->sent = calloc(1, s->size);
}
static void palette_release(Palette *p) { if (p && --p->refs == 0) free(p); }
static void clipper_release(Clipper *k) { if (k && --k->refs == 0) free(k); }
// The video memory the surfaces take: what is free falls as they are made. An app that does not know what a texture
// takes (Thief Gold) makes one and asks again; an answer that stays has it free its textures and try for ever
static u32 video_used;
static u32 video_size(const Surface *s) { return (s->caps & CAPS_SYSTEMMEMORY) ? 0 : s->size; }
static void surface_free(Surface *s) {
  video_used -= video_size(s);
  d3d6_surface_gone(s);
  if (s == primary) { primary = 0; front_written = 0; }
  if (s->z) { dd_surface_release(s->z); s->z = 0; }
  palette_release(s->palette); clipper_release(s->clipper);
  if (s->target) d3d9_unhold(&s->target->o);
  if (s->depth) d3d9_unhold(&s->depth->o);
  if (s->texture9 && !s->root) d3d9_release(&s->texture9->o);
  if (s->own_bits) free(s->bits);
  free(s->sent); s->v1.vtable = s->v4.vtable = 0; free(s);
}
u32 dd_surface_addref(Surface *s) { return (u32)++s->refs; }
u32 dd_surface_release(Surface *s) {
  if (s->refs <= 0) { UNSURE_ONCE("DirectDraw: Release of a surface that has no reference left"); return 0; }
  if (--s->refs) return (u32)s->refs;
  if (s->root) return 0;   // it goes with the surface it was made with
  DirectDraw *dd = s->dd;
  for (Surface *k = s->next, *next; k && k != s; k = next) { next = k->next; surface_free(k); }
  surface_free(s); dd->surfaces--; if (!dd->refs && !dd->surfaces) free(dd);
  return 0;
}
static u32 create_surface(DirectDraw *dd, const SurfaceDesc *d, u32 caps2, u32 version, u64 out) {
  u32 caps = (d->flags & SD_CAPS) ? d->caps : 0, w = d->width, h = d->height; PixelFormat f;
  if (caps & CAPS_PRIMARY) {
    if (primary) return DDERR_PRIMARYSURFACEALREADYEXISTS;
    w = dd->width; h = dd->height; f = display_format(dd->bits); caps |= CAPS_VISIBLE;
    if (!(dd->level & 0x10)) UNSURE_ONCE("DirectDraw: a primary surface without exclusive mode is the whole screen, not the window's part of it");
  } else {
    if (!(d->flags & SD_WIDTH) || !(d->flags & SD_HEIGHT) || !w || !h) return DDERR_INVALIDPARAMS;
    if (d->flags & SD_PIXELFORMAT) f = d->format;
    else if ((caps & CAPS_ZBUFFER) && (d->flags & SD_ZBUFFERBITDEPTH)) f = (PixelFormat){32, PF_ZBUFFER, 0, d->mipmaps, 0, d->mipmaps == 16 ? 0xFFFF : 0xFFFFFF, 0, 0};
    else f = display_format(dd->bits);
  }
  u32 format9 = format9_of(&f);
  if (!format9) { com_unsure("DirectDraw: a surface of pixel format flags 0x%x, fourcc 0x%x, %u bits, masks 0x%x 0x%x 0x%x 0x%x is not implemented", f.flags, f.fourcc, f.bits, f.r, f.g, f.b, f.a); return DDERR_INVALIDPIXELFORMAT; }
  if (!(caps & (CAPS_SYSTEMMEMORY | CAPS_VIDEOMEMORY))) caps |= CAPS_VIDEOMEMORY | CAPS_LOCALVIDMEM; else if (caps & CAPS_VIDEOMEMORY) caps |= CAPS_LOCALVIDMEM;
  if (!(caps & (CAPS_PRIMARY | CAPS_TEXTURE | CAPS_ZBUFFER | CAPS_OFFSCREENPLAIN | CAPS_3DDEVICE))) caps |= CAPS_OFFSCREENPLAIN;
  Surface *s; u32 backs = (caps & CAPS_FLIP) && (d->flags & SD_BACKBUFFERCOUNT) ? d->back_buffers : 0;
  if (caps & CAPS_ZBUFFER) {
    s = surface_new(dd, caps, caps2, w, h, &f, format9, 0); own_bits(s);
    s->depth = d3d9_surface_new(dd_device_get(), 0, 0, w, h, format9, USAGE_DEPTHSTENCIL, POOL_DEFAULT, 0, 0); d3d9_hold(&s->depth->o);
  } else if (caps & CAPS_TEXTURE) {
    if (caps & CAPS_3DDEVICE) UNSURE_ONCE("DirectDraw: a texture that is a 3D target is a texture only");
    u32 levels = 1;
    if (caps & CAPS_MIPMAP) {
      u32 full = 1; for (u32 m = w > h ? w : h; m > 1; m >>= 1) full++;
      levels = (d->flags & SD_MIPMAPCOUNT) && d->mipmaps ? d->mipmaps : (caps & CAPS_COMPLEX) ? full : 1; if (levels > full) levels = full;
    }
    Texture9 *t = d3d9_texture_new(dd_device_get(), w, h, levels, 0, format9, (caps & CAPS_SYSTEMMEMORY) ? POOL_SYSTEMMEM : POOL_MANAGED);
    Surface *last = s = 0;
    for (u32 i = 0; i < levels; i++) {
      Surface9 *l = t->surfaces[i]; Surface *k = surface_new(dd, caps, caps2, l->desc.width, l->desc.height, &f, format9, s);
      k->texture9 = t; k->level = i; k->bits = l->bits; k->pitch = l->pitch; k->size = l->size; k->mipmaps = levels - i;
      if (last) last->next = k; else s = k;
      last = k;
    }
  } else {
    s = surface_new(dd, caps, caps2, w, h, &f, format9, 0); own_bits(s);
    if (caps & (CAPS_PRIMARY | CAPS_3DDEVICE)) make_target(s);
    if (caps & CAPS_PRIMARY) { primary = s; front_written = 0; }
    Surface *last = s; s->back_buffers = backs;
    if (backs) s->caps |= CAPS_FRONTBUFFER;
    for (u32 i = 0; i < backs; i++) {
      Surface *k = surface_new(dd, (caps & ~(CAPS_PRIMARY | CAPS_VISIBLE | CAPS_FRONTBUFFER)) | (i ? 0 : CAPS_BACKBUFFER), caps2, w, h, &f, format9, s);
      own_bits(k); make_target(k); last->next = k; last = k;
    }
    if (backs) last->next = s;
  }
  dd->surfaces++;
  Surface *k = s; do { video_used += video_size(k); k = k->next; } while (k && k != s);
  if (rt_trace) rt_log("DirectDraw surface %ux%u format %u, caps 0x%x, %u back buffers", w, h, format9, caps, backs);
  M32(out) = version == 1 ? ADDRESS(s->v1) : ADDRESS(s->v4);
  return DD_OK;
}
#define SURF ((Surface *)FACE_OF(ARG(0))->self)
#define VERSION (FACE_OF(ARG(0))->version)
static Surface *surface_at(u64 p) { return p ? (Surface *)FACE_OF(p)->self : 0; }
static u32 surface_face(Surface *s, u32 version) { return version == 1 ? ADDRESS(s->v1) : ADDRESS(s->v4); }

u32 dd_query_surface(Cpu *c, Surface *s, u64 iid, u64 out) {
  if (!out) return DDERR_INVALIDPARAMS;
  u32 p = com_is_iid(iid, IID_IUnknown_text) || com_is_iid(iid, IID_SURFACE) ? ADDRESS(s->v1) : com_is_iid(iid, IID_SURFACE4) ? ADDRESS(s->v4)
    : com_is_iid(iid, IID_GAMMA) && (s->caps & CAPS_PRIMARY) ? ADDRESS(s->gamma) : com_is_iid(iid, IID_TEXTURE2) && s->texture9 ? ADDRESS(s->texture) : 0;
  M32(out) = p;
  if (p) { dd_surface_addref(s); return DD_OK; }
  com_unsure("DirectDraw: a surface has no interface {%08x-%04x-%04x-...} here", M32(iid), M16(iid + 4), M16(iid + 6));
  return E_NOINTERFACE;
}
IMP(ddraw, IDirectDrawSurface4_QueryInterface) { STAT(ddsurface_QueryInterface); RET(dd_query_surface(c, SURF, ARG(1), ARG(2))); }
IMP(ddraw, IDirectDrawSurface4_AddRef) { STAT(ddsurface_AddRef); RET(dd_surface_addref(SURF)); }
IMP(ddraw, IDirectDrawSurface4_Release) { STAT(ddsurface_Release); RET(dd_surface_release(SURF)); }
IMP(ddraw, IDirectDrawSurface4_AddAttachedSurface) {
  STAT(ddsurface_AddAttachedSurface); Surface *s = SURF, *k = surface_at(ARG(1));
  if (!k) { RET(DDERR_INVALIDPARAMS); return; }
  if (!(k->caps & CAPS_ZBUFFER) || k == s) { com_unsure("DirectDraw: AddAttachedSurface of a surface that is no depth buffer (caps 0x%x) is not implemented", k->caps); RET(DDERR_CANNOTATTACHSURFACE); return; }
  dd_surface_addref(k); if (s->z) dd_surface_release(s->z); s->z = k; RET(DD_OK);
}
IMP(ddraw, IDirectDrawSurface4_DeleteAttachedSurface) { // (this, flags, surface or null for all)
  STAT(ddsurface_DeleteAttachedSurface); Surface *s = SURF, *k = surface_at(ARG(2));
  if (!s->z || (k && k != s->z)) { RET(k ? DDERR_SURFACENOTATTACHED : DD_OK); return; }
  k = s->z; s->z = 0; dd_surface_release(k); RET(DD_OK);
}
// the surfaces attached to one: its chain's next, its depth buffer, a texture's next level
IMP(ddraw, IDirectDrawSurface4_GetAttachedSurface) { // (this, DDSCAPS *, surface **)
  STAT(ddsurface_GetAttachedSurface); Surface *s = SURF; u64 out = ARG(2);
  if (!ARG(1) || !out) { RET(DDERR_INVALIDPARAMS); return; }
  u32 want = M32(ARG(1)); M32(out) = 0;
  if (s->z && (s->z->caps & want) == want) { dd_surface_addref(s->z); M32(out) = surface_face(s->z, VERSION); RET(DD_OK); return; }
  for (Surface *k = s->next; k && k != s; k = k->next) {
    if ((k->caps & want) == want) { dd_surface_addref(k); M32(out) = surface_face(k, VERSION); RET(DD_OK); return; }
    if (s->texture9) break;   // (only the next level is attached to a level)
  }
  RET(DDERR_NOTFOUND);
}
IMP(ddraw, IDirectDrawSurface4_EnumAttachedSurfaces) { // (this, context, callback(surface, desc, context))
  STAT(ddsurface_EnumAttachedSurfaces); com_unsure("DirectDraw: EnumAttachedSurfaces is not implemented: it names none"); RET(DD_OK);
}
static void put_desc(const Surface *s, u64 p, u32 version, int locked) {
  SurfaceDesc *d = (SurfaceDesc *)GP(p); u32 size = d->size; memset(d, 0, version == 1 ? sizeof(SurfaceDesc) : sizeof(SurfaceDesc2)); d->size = size;
  int block = d3d9_format(s->format9)->block != 0;
  d->flags = SD_CAPS | SD_HEIGHT | SD_WIDTH | SD_PIXELFORMAT | (block ? SD_LINEARSIZE : SD_PITCH);
  d->width = s->width; d->height = s->height; d->pitch = block ? s->size : s->pitch; d->format = s->format; d->format.size = 32; d->caps = s->caps;
  if (s->back_buffers) { d->flags |= SD_BACKBUFFERCOUNT; d->back_buffers = s->back_buffers; }
  if (s->mipmaps && (s->caps & CAPS_MIPMAP)) { d->flags |= SD_MIPMAPCOUNT; d->mipmaps = s->mipmaps; }
  if ((s->caps & CAPS_ZBUFFER) && version == 1) { d->flags |= SD_ZBUFFERBITDEPTH; d->mipmaps = s->format.bits; }
  if (s->key_set) { d->flags |= SD_CKSRCBLT; d->ck_src_blt[0] = s->key[0]; d->ck_src_blt[1] = s->key[1]; }
  if (version != 1) ((SurfaceDesc2 *)d)->caps2 = s->caps2;
  if (locked) { d->flags |= SD_LPSURFACE; d->bits = (u32)(uptr)s->bits; }
}
static int desc_size_ok(u64 p, u32 version) { return p && M32(p) == (version == 1 ? sizeof(SurfaceDesc) : sizeof(SurfaceDesc2)); }
IMP(ddraw, IDirectDrawSurface4_GetSurfaceDesc) {
  STAT(ddsurface_GetSurfaceDesc);
  if (!desc_size_ok(ARG(1), VERSION)) { RET(DDERR_INVALIDPARAMS); return; }
  put_desc(SURF, ARG(1), VERSION, 0); RET(DD_OK);
}
IMP(ddraw, IDirectDrawSurface4_GetPixelFormat) { STAT(ddsurface_GetPixelFormat); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } dd_put_format(ARG(1), &SURF->format.flags); RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_GetCaps) { STAT(ddsurface_GetCaps); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } Surface *s = SURF; M32(ARG(1)) = s->caps; if (VERSION != 1) { M32(ARG(1) + 4) = s->caps2; M32(ARG(1) + 8) = 0; M32(ARG(1) + 12) = 0; } RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_IsLost) { STAT(ddsurface_IsLost); RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_Restore) { STAT(ddsurface_Restore); RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_GetFlipStatus) { STAT(ddsurface_GetFlipStatus); RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_GetBltStatus) { STAT(ddsurface_GetBltStatus); RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_PageLock) { RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_PageUnlock) { RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_GetDDInterface) { STAT(ddsurface_GetDDInterface); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } DirectDraw *d = SURF->dd; dd_addref(d); M32(ARG(1)) = ADDRESS(d->v4); RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_GetDC) { STAT(ddsurface_GetDC); com_unsure("DirectDraw: GetDC of a surface is not implemented"); if (ARG(1)) M32(ARG(1)) = 0; RET(DDERR_CANTCREATEDC); }

// Lock(this, RECT * or null, desc *, flags, event): the pointer is to the rectangle's first pixel
IMP(ddraw, IDirectDrawSurface4_Lock) {
  STAT(ddsurface_Lock); ARGV("ddsurface_Lock flags", ARG(3)); Surface *s = SURF; u64 rect = ARG(1), out = ARG(2);
  if (!desc_size_ok(out, VERSION)) { RET(DDERR_INVALIDPARAMS); return; }
  if (s->locked) { RET(DDERR_SURFACEBUSY); return; }
  const Format9 *f = d3d9_format(s->format9); u32 at = 0;
  if (rect) {
    const Rect9 *r = (const Rect9 *)GP(rect);
    if (r->left < 0 || r->top < 0 || r->left >= r->right || r->top >= r->bottom || (u32)r->right > s->width || (u32)r->bottom > s->height) { RET(DDERR_INVALIDPARAMS); return; }
    at = f->block ? (u32)r->top / 4 * s->pitch + (u32)r->left / 4 * f->block_bytes : (u32)r->top * s->pitch + (u32)r->left * f->bytes;
  }
  if (s->depth) UNSURE_ONCE("DirectDraw: a locked depth buffer does not have what Direct3D drew");
  read_back(s);
  put_desc(s, out, VERSION, 1); ((SurfaceDesc *)GP(out))->bits += at;
  s->locked = (ARG(3) & LOCK_READONLY) ? 2 : 1; RET(DD_OK);
}
IMP(ddraw, IDirectDrawSurface4_Unlock) {
  STAT(ddsurface_Unlock); Surface *s = SURF;
  if (!s->locked) { RET(DDERR_NOTLOCKED); return; }
  int wrote = s->locked == 1; s->locked = 0; if (wrote) written(s);
  RET(DD_OK);
}

// Flip(this, surface or null, flags): the next surface of the chain is shown, and every surface has the bytes of the
// one after it. DDFLIP_NOVSYNC (8) does not wait
IMP(ddraw, IDirectDrawSurface4_Flip) {
  STAT(ddsurface_Flip); ARGV("ddsurface_Flip flags", ARG(2)); Surface *s = SURF, *to = surface_at(ARG(1));
  if (!s->back_buffers) { RET(DDERR_NOTFLIPPABLE); return; }
  if (!to) to = s->next;
  Surface *before = s; while (before->next != to && before->next != s) before = before->next;
  if (before->next != to || to == s) { RET(DDERR_NOTFLIPPABLE); return; }
  if (s->locked || to->locked) { RET(DDERR_SURFACEBUSY); return; }
  // (what a surface is made of moves; the surfaces, which the app has pointers to, stay)
  Surface *a = s;
  do {
    Surface *b = to == s->next ? a->next : to; if (b == s) break;
    Surface t = *a; a->bits = b->bits; a->sent = b->sent; a->target = b->target; a->drawn = b->drawn;
    b->bits = t.bits; b->sent = t.sent; b->target = t.target; b->drawn = t.drawn;
    if (to != s->next) break;   // (another than the next: the two change places)
    a = b;
  } while (a->next != s);
  if (s == primary) show(s, (ARG(2) & 8) ? 0 : 1);
  RET(DD_OK);
}

// ---- Blt and BltFast, on the CPU ----
static int clip_rect(const Surface *s, const Rect9 *r) { return r->left >= 0 && r->top >= 0 && r->left < r->right && r->top < r->bottom && (u32)r->right <= s->width && (u32)r->bottom <= s->height; }
static int whole(const Surface *s, const Rect9 *r) { return !r->left && !r->top && (u32)r->right == s->width && (u32)r->bottom == s->height; }
static u32 pixel_at(const u8 *p, u32 n) { return n == 1 ? *p : n == 2 ? *(const u16 *)p : n == 4 ? *(const u32 *)p : (u32)(p[0] | p[1] << 8 | p[2] << 16); }
static void pixel_put(u8 *p, u32 n, u32 v) { if (n == 1) *p = (u8)v; else if (n == 2) *(u16 *)p = (u16)v; else if (n == 4) *(u32 *)p = v; else { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); } }
// all of the surface is about to be written: nothing of what Direct3D drew is left, and the target gets every pixel, also
// those that are what it was last given
static void replace(Surface *s) { if (s->drawn) s->replaced = 1; s->drawn = 0; }
static void fill(Surface *s, const Rect9 *r, u32 color) {
  if (whole(s, r)) replace(s); else read_back(s);
  u32 n = bytes_of(s);
  for (s32 y = r->top; y < r->bottom; y++) for (s32 x = r->left; x < r->right; x++) pixel_put(s->bits + (size_t)y * s->pitch + (size_t)x * n, n, color);
}
static u32 copy(Surface *d, const Rect9 *to, Surface *s, const Rect9 *from, const u32 *key) {
  if (s->format9 != d->format9) { com_unsure("DirectDraw: a Blt from format %u to format %u is not implemented", s->format9, d->format9); return DDERR_UNSUPPORTED; }
  u32 n = bytes_of(s); s32 w = to->right - to->left, h = to->bottom - to->top, sw = from->right - from->left, sh = from->bottom - from->top;
  if (d3d9_format(s->format9)->block) {
    if (!whole(s, from) || !whole(d, to) || s->size != d->size) { com_unsure("DirectDraw: a Blt of a part of a compressed surface is not implemented"); return DDERR_UNSUPPORTED; }
    memcpy(d->bits, s->bits, s->size); return DD_OK;
  }
  read_back(s); if (key || !whole(d, to)) read_back(d); else replace(d);
  if (w == sw && h == sh && !key) {
    int down = s == d && to->top > from->top;   // (within one surface, rows that overlap)
    for (s32 i = 0; i < h; i++) { s32 y = down ? h - 1 - i : i; memmove(d->bits + (size_t)(to->top + y) * d->pitch + (size_t)to->left * n, s->bits + (size_t)(from->top + y) * s->pitch + (size_t)from->left * n, (size_t)w * n); }
    return DD_OK;
  }
  u32 mask = n == 4 ? 0xFFFFFF : 0xFFFFFFFF;
  for (s32 y = 0; y < h; y++) {
    const u8 *src = s->bits + (size_t)(from->top + (s32)((s64)y * sh / h)) * s->pitch + (size_t)from->left * n; u8 *dst = d->bits + (size_t)(to->top + y) * d->pitch + (size_t)to->left * n;
    for (s32 x = 0; x < w; x++) { u32 v = pixel_at(src + (size_t)((s64)x * sw / w) * n, n); if (key && (v & mask) >= (key[0] & mask) && (v & mask) <= (key[1] & mask)) continue; pixel_put(dst + (size_t)x * n, n, v); }
  }
  return DD_OK;
}
enum { BLT_KEYSRC = 0x8000, BLT_KEYSRCOVERRIDE = 0x10000, BLT_COLORFILL = 0x400, BLT_DEPTHFILL = 0x2000000, BLT_ROP = 0x20000, BLT_KNOWN = 0x1000000 | 0x200 | 0x8000000 | BLT_KEYSRC | BLT_KEYSRCOVERRIDE | BLT_COLORFILL | BLT_DEPTHFILL | BLT_ROP };
IMP(ddraw, IDirectDrawSurface4_Blt) { // (this, RECT *, source, RECT *, flags, DDBLTFX *)
  STAT(ddsurface_Blt); Surface *d = SURF, *s = surface_at(ARG(2)); u32 flags = (u32)ARG(4); u64 fx = ARG(5);
  ARGV("ddsurface_Blt flags", flags);
  Rect9 to = ARG(1) ? *(const Rect9 *)GP(ARG(1)) : (Rect9){0, 0, (s32)d->width, (s32)d->height};
  if (!clip_rect(d, &to)) {
    if (!d->clipper) { RET(DDERR_INVALIDRECT); return; }
    if (to.left < 0 || to.top < 0 || (u32)to.right > d->width || (u32)to.bottom > d->height) { UNSURE_ONCE("DirectDraw: a clipped Blt is left out"); RET(DD_OK); return; }
  }
  if (d->locked || (s && s->locked)) { RET(DDERR_SURFACEBUSY); return; }
  if (flags & ~(u32)BLT_KNOWN) UNSURE_ONCE("DirectDraw: Blt with flags 0x%x: 0x%x of them do nothing here", flags, flags & ~(u32)BLT_KNOWN);
  if (flags & BLT_DEPTHFILL) {
    if (!fx || !d->depth) { RET(DDERR_INVALIDPARAMS); return; }
    if (!whole(d, &to)) UNSURE_ONCE("DirectDraw: a depth fill of a part of the buffer fills all of it");
    Device9 *g = dd_device_get(); Surface9 *was = g->depth; u32 most = d->format.bits == 16 ? 0xFFFF : 0xFFFFFF;
    // (a pass wants a target as large as the depth buffer: the primary's, which is the one it is used with)
    Surface9 *target = g->targets[0];
    if (target->desc.width != d->width || target->desc.height != d->height) { UNSURE_ONCE("DirectDraw: a depth fill before Direct3D draws into a target of its size is left out"); RET(DD_OK); return; }
    g->depth = d->depth; d3d9_gpu_clear(g, 2, 0, (float)(M32(fx + 80) & most) / (float)most, 0); g->depth = was; RET(DD_OK); return;
  }
  if (flags & BLT_COLORFILL) { if (!fx) { RET(DDERR_INVALIDPARAMS); return; } if (d3d9_format(d->format9)->block) { RET(DDERR_INVALIDPARAMS); return; }   /* a compressed one, as Wine */ fill(d, &to, M32(fx + 80)); written(d); RET(DD_OK); return; }
  if (!s) { RET(DDERR_INVALIDPARAMS); return; }
  if ((flags & BLT_ROP) && fx && M32(fx + 8) != 0x00CC0020) UNSURE_ONCE("DirectDraw: Blt with raster operation 0x%x copies", M32(fx + 8));   // (SRCCOPY)
  Rect9 from = ARG(3) ? *(const Rect9 *)GP(ARG(3)) : (Rect9){0, 0, (s32)s->width, (s32)s->height};
  if (!clip_rect(s, &from)) { RET(DDERR_INVALIDRECT); return; }
  u32 key[2]; int keyed = 0;
  if ((flags & BLT_KEYSRCOVERRIDE) && fx) { key[0] = M32(fx + 92); key[1] = M32(fx + 96); keyed = 1; }
  else if (flags & BLT_KEYSRC) { if (!s->key_set) { RET(DDERR_INVALIDPARAMS); return; } memcpy(key, s->key, 8); keyed = 1; }
  u32 hr = copy(d, &to, s, &from, keyed ? key : 0); if (!hr) written(d);
  RET(hr);
}
IMP(ddraw, IDirectDrawSurface4_BltFast) { // (this, x, y, source, RECT *, flags: 1 the source's colour key)
  STAT(ddsurface_BltFast); Surface *d = SURF, *s = surface_at(ARG(3)); u32 flags = (u32)ARG(5);
  if (!s) { RET(DDERR_INVALIDPARAMS); return; }
  Rect9 from = ARG(4) ? *(const Rect9 *)GP(ARG(4)) : (Rect9){0, 0, (s32)s->width, (s32)s->height};
  if (!clip_rect(s, &from)) { RET(DDERR_INVALIDRECT); return; }
  Rect9 to = {(s32)ARG(1), (s32)ARG(2), (s32)ARG(1) + from.right - from.left, (s32)ARG(2) + from.bottom - from.top};
  if (!clip_rect(d, &to)) { RET(DDERR_INVALIDRECT); return; }
  if (d->locked || s->locked) { RET(DDERR_SURFACEBUSY); return; }
  if (flags & 2) UNSURE_ONCE("DirectDraw: BltFast with the destination's colour key copies without it");
  u32 hr = copy(d, &to, s, &from, (flags & 1) && s->key_set ? s->key : 0); if (!hr) written(d);   // (no key was set: a plain copy, as Wine's)
  RET(hr);
}
IMP(ddraw, IDirectDrawSurface4_SetColorKey) { // (this, DDCKEY_*, DDCOLORKEY * or null)
  STAT(ddsurface_SetColorKey); Surface *s = SURF; u32 which = (u32)ARG(1);
  if (!(which & 8)) { UNSURE_ONCE("DirectDraw: a colour key that is not the source's (0x%x) is not kept", which); RET(DD_OK); return; }   // DDCKEY_SRCBLT
  s->key_set = ARG(2) != 0; if (ARG(2)) { s->key[0] = M32(ARG(2)); s->key[1] = (which & 1) ? M32(ARG(2) + 4) : s->key[0]; }   // DDCKEY_COLORSPACE
  RET(DD_OK);
}
IMP(ddraw, IDirectDrawSurface4_GetColorKey) {
  STAT(ddsurface_GetColorKey); Surface *s = SURF; if (!ARG(2)) { RET(DDERR_INVALIDPARAMS); return; }
  if (!(ARG(1) & 8) || !s->key_set) { RET(DDERR_NOCOLORKEY); return; }
  M32(ARG(2)) = s->key[0]; M32(ARG(2) + 4) = s->key[1]; RET(DD_OK);
}

// ---- palettes and clippers ----
// the display's palette is another: the primary and its back buffers have other colours, and what is on the screen too
static void recolour(void) {
  if (primary->format9 != 41) return;
  Surface *s = primary; do { if (s->target && !s->drawn) send(s, 1); s = s->next; } while (s && s != primary);
  if (primary->target) front_touched();
}
IMP(ddraw, IDirectDrawSurface4_SetPalette) {
  STAT(ddsurface_SetPalette); Surface *s = SURF; Palette *p = ARG(1) ? (Palette *)FACE_OF(ARG(1))->self : 0;
  if (p) p->refs++;
  palette_release(s->palette); s->palette = p;
  if (s == primary) recolour(); else if (s->format9 == 41 && s->target) send(s, 1);
  RET(DD_OK);
}
IMP(ddraw, IDirectDrawSurface4_GetPalette) { STAT(ddsurface_GetPalette); Surface *s = SURF; if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = 0; if (!s->palette) { RET(DDERR_NOPALETTEATTACHED); return; } s->palette->refs++; M32(ARG(1)) = ADDRESS(s->palette->v1); RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_SetClipper) { STAT(ddsurface_SetClipper); Surface *s = SURF; Clipper *k = ARG(1) ? (Clipper *)FACE_OF(ARG(1))->self : 0; if (k) k->refs++; clipper_release(s->clipper); s->clipper = k; RET(DD_OK); }
IMP(ddraw, IDirectDrawSurface4_GetClipper) { STAT(ddsurface_GetClipper); Surface *s = SURF; if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = 0; if (!s->clipper) { RET(DDERR_NOCLIPPERATTACHED); return; } s->clipper->refs++; M32(ARG(1)) = ADDRESS(s->clipper->v1); RET(DD_OK); }
#define PAL ((Palette *)FACE_OF(ARG(0))->self)
IMP(ddraw, IDirectDrawPalette_AddRef) { RET(++PAL->refs); }
IMP(ddraw, IDirectDrawPalette_Release) { Palette *p = PAL; u32 n = (u32)p->refs - 1; palette_release(p); RET(n); }
IMP(ddraw, IDirectDrawPalette_GetCaps) { if (ARG(1)) M32(ARG(1)) = PAL->caps; RET(DD_OK); }
IMP(ddraw, IDirectDrawPalette_GetEntries) { // (this, flags, first, count, PALETTEENTRY *)
  STAT(ddpalette_GetEntries); u32 first = (u32)ARG(2), n = (u32)ARG(3); if (!ARG(4) || first > 256 || n > 256 - first) { RET(DDERR_INVALIDPARAMS); return; }
  memcpy((void *)GP(ARG(4)), PAL->entries[first], 4 * n); RET(DD_OK);
}
IMP(ddraw, IDirectDrawPalette_SetEntries) {
  STAT(ddpalette_SetEntries); Palette *p = PAL; u32 first = (u32)ARG(2), n = (u32)ARG(3); if (!ARG(4) || first > 256 || n > 256 - first) { RET(DDERR_INVALIDPARAMS); return; }
  memcpy(p->entries[first], (const void *)GP(ARG(4)), 4 * n);
  if (primary && primary->palette == p) recolour();
  RET(DD_OK);
}
#define CLIP ((Clipper *)FACE_OF(ARG(0))->self)
IMP(ddraw, IDirectDrawClipper_AddRef) { RET(++CLIP->refs); }
IMP(ddraw, IDirectDrawClipper_Release) { Clipper *k = CLIP; u32 n = (u32)k->refs - 1; clipper_release(k); RET(n); }
IMP(ddraw, IDirectDrawClipper_SetHWnd) { CLIP->window = (u32)ARG(2); RET(DD_OK); }
IMP(ddraw, IDirectDrawClipper_GetHWnd) { if (ARG(1)) M32(ARG(1)) = CLIP->window; RET(DD_OK); }

// ---- the gamma ramp: the primary's, kept and given back. The picture is shown as it was drawn, as d3d9.c's is ----
static u16 ramp[768]; static int ramp_set;
static void ramp_line(void) { if (!ramp_set) for (u32 i = 0; i < 768; i++) ramp[i] = (u16)((i & 255) * 257); ramp_set = 1; }
IMP(ddraw, IDirectDrawGammaControl_QueryInterface) { RET(dd_query_surface(c, SURF, ARG(1), ARG(2))); }
IMP(ddraw, IDirectDrawGammaControl_AddRef) { RET(dd_surface_addref(SURF)); }
IMP(ddraw, IDirectDrawGammaControl_Release) { RET(dd_surface_release(SURF)); }
IMP(ddraw, IDirectDrawGammaControl_GetGammaRamp) { STAT(ddgamma_GetGammaRamp); if (!ARG(2)) { RET(DDERR_INVALIDPARAMS); return; } ramp_line(); memcpy((void *)GP(ARG(2)), ramp, sizeof ramp); RET(DD_OK); }
IMP(ddraw, IDirectDrawGammaControl_SetGammaRamp) {
  STAT(ddgamma_SetGammaRamp); if (!ARG(2)) { RET(DDERR_INVALIDPARAMS); return; }
  ramp_line(); memcpy(ramp, (const void *)GP(ARG(2)), sizeof ramp);
  static int told; u32 far = 0;
  for (u32 i = 0; i < 768; i++) { u32 line = (i & 255) * 257, v = ramp[i], off = v > line ? v - line : line - v; if (off > far) far = off; }
  if (far > 512 && !told++) rt_log("DirectDraw: a gamma ramp up to %.0f %% from the straight line is not applied", far / 655.35);
  RET(DD_OK);
}

// ---- the DirectDraw object ----
#define DD ((DirectDraw *)FACE_OF(ARG(0))->self)
static ComMethod methods1[23]; static ComInterface directdraw1 = {"IDirectDraw4", IID_DIRECTDRAW, methods1, 23};
static DirectDraw *directdraw_new(void) {
  if (!methods1[0].name) {   // IDirectDraw's methods are IDirectDraw4's, but for SetDisplayMode, which has two arguments fewer
    memcpy(methods1, IDirectDraw_methods, sizeof methods1);
    for (u32 i = 0; i < 23; i++) if (!strcmp(methods1[i].name, "SetDisplayMode")) methods1[i].name = "SetDisplayMode1";
  }
  DirectDraw *d = calloc(1, sizeof *d); s32 w, h;
  face(&d->v1, "ddraw", &directdraw1, 1, d); face(&d->v4, "ddraw", &IDirectDraw4_interface, 4, d); d3d6_faces(d);
  d->refs = 1; win32_screen_size(&w, &h); d->width = (u32)w; d->height = (u32)h; d->bits = 32;
  return d;
}
u32 dd_addref(DirectDraw *d) { return (u32)++d->refs; }
u32 dd_release(DirectDraw *d) {
  u32 n = (u32)--d->refs; if (n) return n;
  if (!d->surfaces) free(d);
  return 0;
}
static u32 query(DirectDraw *d, u64 iid, u64 out) {
  if (!out) return DDERR_INVALIDPARAMS;
  u32 p = com_is_iid(iid, IID_IUnknown_text) || com_is_iid(iid, IID_DIRECTDRAW) ? ADDRESS(d->v1) : com_is_iid(iid, IID_DIRECTDRAW4) ? ADDRESS(d->v4) : com_is_iid(iid, IID_DIRECT3D3) ? ADDRESS(d->d3d3) : 0;
  M32(out) = p;
  if (p) { dd_addref(d); return DD_OK; }
  com_unsure("DirectDraw: the interface {%08x-%04x-%04x-...} is not implemented: 1 and 4, and Direct3D 3 (of DirectX 6), are", M32(iid), M16(iid + 4), M16(iid + 6));
  return E_NOINTERFACE;
}
u32 dd_query(DirectDraw *d, u64 iid, u64 out) { return query(d, iid, out); }   // (IDirect3D3's)
// DirectDrawCreate(guid, IDirectDraw **, outer): ddraw.c calls this where the library is linked
u32 rt_ddraw_create(u64 out) { DirectDraw *d = directdraw_new(); M32(out) = ADDRESS(d->v1); return DD_OK; }
static u32 driver_strings(Cpu *c, u32 fn, u32 context, u32 n) {
  static char name[] = "display", text[] = "Primary Display Driver"; u32 a[5] = {0, (u32)(uptr)text, (u32)(uptr)name, context, 0};
  return dd_guest_call(c, fn, a, n);
}
IMP(ddraw, DirectDrawEnumerateA) { STAT(DirectDrawEnumerateA); if (!ARG(0)) { RET(DDERR_INVALIDPARAMS); return; } driver_strings(c, (u32)ARG(0), (u32)ARG(1), 4); RET(DD_OK); }
IMP(ddraw, DirectDrawEnumerateExA) { STAT(DirectDrawEnumerateExA); if (!ARG(0)) { RET(DDERR_INVALIDPARAMS); return; } driver_strings(c, (u32)ARG(0), (u32)ARG(1), 5); RET(DD_OK); }
IMP(ddraw, IDirectDraw4_QueryInterface) { STAT(ddraw_QueryInterface); RET(query(DD, ARG(1), ARG(2))); }
IMP(ddraw, IDirectDraw4_AddRef) { STAT(ddraw_AddRef); RET(dd_addref(DD)); }
IMP(ddraw, IDirectDraw4_Release) { STAT(ddraw_Release); RET(dd_release(DD)); }
IMP(ddraw, IDirectDraw4_Compact) { RET(DD_OK); }
IMP(ddraw, IDirectDraw4_Initialize) { RET(DD_OK); }
IMP(ddraw, IDirectDraw4_TestCooperativeLevel) { STAT(ddraw_TestCooperativeLevel); RET(DD_OK); }
IMP(ddraw, IDirectDraw4_RestoreAllSurfaces) { STAT(ddraw_RestoreAllSurfaces); RET(DD_OK); }
IMP(ddraw, IDirectDraw4_CreateClipper) { // (this, flags, clipper **, outer)
  STAT(ddraw_CreateClipper); if (!ARG(2)) { RET(DDERR_INVALIDPARAMS); return; }
  Clipper *k = calloc(1, sizeof *k); face(&k->v1, "ddraw", &IDirectDrawClipper_interface, 1, k); k->refs = 1; M32(ARG(2)) = ADDRESS(k->v1); RET(DD_OK);
}
IMP(ddraw, IDirectDraw4_CreatePalette) { // (this, flags, PALETTEENTRY *, palette **, outer)
  STAT(ddraw_CreatePalette); if (!ARG(3)) { RET(DDERR_INVALIDPARAMS); return; }
  if (!(ARG(1) & 4)) { com_unsure("DirectDraw: a palette of flags 0x%x is not implemented: 256 entries are", (u32)ARG(1)); RET(DDERR_UNSUPPORTED); return; }   // DDPCAPS_8BIT
  Palette *p = calloc(1, sizeof *p); face(&p->v1, "ddraw", &IDirectDrawPalette_interface, 1, p); p->refs = 1; p->caps = (u32)ARG(1);
  if (ARG(2)) memcpy(p->entries, (const void *)GP(ARG(2)), sizeof p->entries);
  M32(ARG(3)) = ADDRESS(p->v1); RET(DD_OK);
}
IMP(ddraw, IDirectDraw4_CreateSurface) { // (this, desc *, surface **, outer)
  STAT(ddraw_CreateSurface); if (!ARG(2) || !desc_size_ok(ARG(1), VERSION)) { RET(DDERR_INVALIDPARAMS); return; }
  M32(ARG(2)) = 0; const SurfaceDesc *d = (const SurfaceDesc *)GP(ARG(1));
  RET(create_surface(DD, d, VERSION == 1 ? 0 : ((const SurfaceDesc2 *)d)->caps2, VERSION, ARG(2)));
}
// the modes there are: the display's size is the canvas's, so any will do; the usual ones, at 8, 16 and 32 bits
static const struct { u16 w, h; } modes[] = {{640, 480}, {800, 600}, {1024, 768}, {1280, 960}, {1600, 1200}};
IMP(ddraw, IDirectDraw4_EnumDisplayModes) { // (this, flags, desc * or null, context, callback(desc *, context))
  STAT(ddraw_EnumDisplayModes); u32 version = VERSION, fn = (u32)ARG(4), context = (u32)ARG(3); if (!fn) { RET(DDERR_INVALIDPARAMS); return; }
  SurfaceDesc want = {0}; if (ARG(2)) want = *(const SurfaceDesc *)GP(ARG(2));
  SurfaceDesc2 *d = calloc(1, sizeof *d);
  for (u32 bits = 8; bits <= 32; bits *= 2) for (u32 i = 0; i < sizeof modes / sizeof modes[0]; i++) {
    if (((want.flags & SD_WIDTH) && want.width != modes[i].w) || ((want.flags & SD_HEIGHT) && want.height != modes[i].h) || ((want.flags & SD_PIXELFORMAT) && want.format.bits != bits)) continue;
    memset(d, 0, sizeof *d); d->v1.size = version == 1 ? sizeof(SurfaceDesc) : sizeof(SurfaceDesc2);
    d->v1.flags = SD_WIDTH | SD_HEIGHT | SD_PITCH | SD_PIXELFORMAT | SD_REFRESHRATE; d->v1.width = modes[i].w; d->v1.height = modes[i].h; d->v1.pitch = modes[i].w * bits / 8; d->v1.mipmaps = 60; d->v1.format = display_format(bits);
    if (!dd_guest_call(c, fn, (u32[]){(u32)(uptr)d, context}, 2)) { free(d); RET(DD_OK); return; }   // DDENUMRET_CANCEL
  }
  free(d); RET(DD_OK);
}
IMP(ddraw, IDirectDraw4_FlipToGDISurface) { STAT(ddraw_FlipToGDISurface); RET(DD_OK); }
enum { VIDEO_MEMORY = 256u << 20, VIDEO_MEMORY_FREE = 240u << 20 };   // as ddraw.c says
static u32 video_free(void) { return video_used < VIDEO_MEMORY_FREE ? VIDEO_MEMORY_FREE - video_used : 0; }
IMP(ddraw, IDirectDraw4_GetCaps) { // (this, DDCAPS * of the driver, DDCAPS * of the emulation)
  STAT(ddraw_GetCaps);
  for (u32 i = 1; i <= 2; i++) if (ARG(i)) {
    u64 p = ARG(i); u32 size = M32(p); if (size < 8 || size > sizeof oracle_ddcaps) { RET(DDERR_INVALIDPARAMS); return; }
    memcpy((void *)GP(p), oracle_ddcaps, size); M32(p) = size;
    if (size >= 68) { M32(p + 60) = VIDEO_MEMORY; M32(p + 64) = video_free(); }
  }
  RET(DD_OK);
}
IMP(ddraw, IDirectDraw4_GetAvailableVidMem) { STAT(ddraw_GetAvailableVidMem); if (ARG(2)) M32(ARG(2)) = VIDEO_MEMORY; if (ARG(3)) M32(ARG(3)) = video_free(); RET(DD_OK); }
IMP(ddraw, IDirectDraw4_GetDisplayMode) {
  STAT(ddraw_GetDisplayMode); u64 p = ARG(1); if (!desc_size_ok(p, VERSION)) { RET(DDERR_INVALIDPARAMS); return; }
  DirectDraw *d = DD; SurfaceDesc *s = (SurfaceDesc *)GP(p); u32 size = s->size; memset(s, 0, size); s->size = size;
  s->flags = SD_WIDTH | SD_HEIGHT | SD_PITCH | SD_PIXELFORMAT | SD_REFRESHRATE; s->width = d->width; s->height = d->height; s->pitch = d->width * d->bits / 8; s->mipmaps = 60; s->format = display_format(d->bits); RET(DD_OK);
}
static const u32 fourccs[] = {0x31545844, 0x32545844, 0x33545844, 0x34545844, 0x35545844};   // DXT1 to DXT5
IMP(ddraw, IDirectDraw4_GetFourCCCodes) { // (this, count *, codes * or null)
  STAT(ddraw_GetFourCCCodes); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } u32 n = M32(ARG(1));
  if (ARG(2)) for (u32 i = 0; i < n && i < 5; i++) M32(ARG(2) + 4 * i) = fourccs[i];
  M32(ARG(1)) = 5; RET(DD_OK);
}
IMP(ddraw, IDirectDraw4_GetGDISurface) { STAT(ddraw_GetGDISurface); if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = 0; if (!primary) { RET(DDERR_NOTFOUND); return; } dd_surface_addref(primary); M32(ARG(1)) = surface_face(primary, VERSION); RET(DD_OK); }
IMP(ddraw, IDirectDraw4_GetMonitorFrequency) { if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = 60; RET(DD_OK); }
IMP(ddraw, IDirectDraw4_GetScanLine) { if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = DD->height; RET(DD_OK); }   // (past the last line: in the blank)
IMP(ddraw, IDirectDraw4_GetVerticalBlankStatus) { STAT(ddraw_GetVerticalBlankStatus); static u32 in; if (!ARG(1)) { RET(DDERR_INVALIDPARAMS); return; } M32(ARG(1)) = in ^= 1; RET(DD_OK); }   // in it, then not: a loop that waits for either ends
IMP(ddraw, IDirectDraw4_WaitForVerticalBlank) { STAT(ddraw_WaitForVerticalBlank); dd_flush(); static VBlank waited; rt_clock_vblank_wait(&waited, (u32)rt_display_hz, 1); RET(DD_OK); }

// ---- the display ----
static void set_mode(Cpu *c, DirectDraw *d, u32 w, u32 h, u32 bits) {
  d->width = w; d->height = h; d->bits = bits;
  if (d->window) rt_window_fullscreen(c, d->window, 1, w, h);
}
static void leave_mode(Cpu *c, DirectDraw *d) {
  s32 w, h; if (d->window) rt_window_fullscreen(c, d->window, 0, 0, 0);
  win32_screen_size(&w, &h); d->width = (u32)w; d->height = (u32)h; d->bits = 32;
}
IMP(ddraw, IDirectDraw4_SetCooperativeLevel) { // (this, window, DDSCL_*): 1 full screen, 8 normal, 0x10 exclusive
  STAT(ddraw_SetCooperativeLevel); DirectDraw *d = DD; u32 level = (u32)ARG(2); ARGV("ddraw_SetCooperativeLevel flags", level);
  if ((level & 0x10) && !(level & 1)) { RET(DDERR_INVALIDPARAMS); return; }
  if (rt_trace) rt_log("DirectDraw cooperative level 0x%x, window 0x%x", level, (u32)ARG(1));
  if ((d->level & 0x10) && !(level & 0x10)) leave_mode(c, d);
  d->level = level; d->window = (u32)ARG(1);
  RET(DD_OK);
}
static u32 display_mode(Cpu *c, DirectDraw *d, u32 w, u32 h, u32 bits) {
  if (!w || !h || w > 4096 || h > 4096 || (bits != 8 && bits != 16 && bits != 32)) return DDERR_INVALIDMODE;
  if (rt_trace) rt_log("DirectDraw mode %ux%u, %u bits", w, h, bits);
  set_mode(c, d, w, h, bits); return DD_OK;
}
IMP(ddraw, IDirectDraw4_SetDisplayMode) { STAT(ddraw_SetDisplayMode); RET(display_mode(c, DD, (u32)ARG(1), (u32)ARG(2), (u32)ARG(3))); }    // (this, width, height, bits, refresh rate, flags)
IMP(ddraw, IDirectDraw4_SetDisplayMode1) { STAT(ddraw_SetDisplayMode); RET(display_mode(c, DD, (u32)ARG(1), (u32)ARG(2), (u32)ARG(3))); }   // IDirectDraw's: (this, width, height, bits)
IMP(ddraw, IDirectDraw4_RestoreDisplayMode) { STAT(ddraw_RestoreDisplayMode); leave_mode(c, DD); RET(DD_OK); }
IMP(ddraw, IDirectDraw4_GetDeviceIdentifier) { // (this, DDDEVICEIDENTIFIER *: 1064 bytes, flags)
  STAT(ddraw_GetDeviceIdentifier); u64 p = ARG(1); if (!p) { RET(DDERR_INVALIDPARAMS); return; }
  memset((void *)GP(p), 0, 1064); strcpy(GSTR(p), oracle_driver); strcpy(GSTR(p + 512), oracle_description);
  M32(p + 1024) = oracle_driver_version_low; M32(p + 1028) = oracle_driver_version_high; M32(p + 1032) = oracle_vendor; M32(p + 1036) = oracle_device; M32(p + 1040) = oracle_subsys; M32(p + 1044) = oracle_revision;
  memcpy((void *)GP(p + 1048), oracle_identifier, 16); RET(DD_OK);
}
