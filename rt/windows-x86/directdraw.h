// SPDX-License-Identifier: GPL-2.0-or-later
// DirectDraw 1 and 4 and Direct3D 6: what directdraw.c (the DirectDraw object, surfaces, palettes, clippers, the
// display) and direct3d6.c (IDirect3D3, the device, viewports, materials, textures) share. Both draw through the
// Direct3D 9 device of d3d9*.c: one device for the process, whose render target is the DirectDraw surface drawn into.
#pragma once
#include "d3d9.h"

#define DD_OK 0u
#define DDERR(n) (0x88760000u | (n))
#define DDERR_INVALIDPARAMS 0x80070057u
#define DDERR_UNSUPPORTED 0x80004001u
#define DDERR_CANNOTATTACHSURFACE DDERR(10)
#define DDERR_INVALIDMODE DDERR(120)
#define DDERR_INVALIDPIXELFORMAT DDERR(145)
#define DDERR_INVALIDRECT DDERR(150)
#define DDERR_NOCOLORKEY DDERR(215)
#define DDERR_NOTFOUND DDERR(255)
#define DDERR_SURFACEBUSY DDERR(430)
#define DDERR_SURFACENOTATTACHED DDERR(460)
#define DDERR_PRIMARYSURFACEALREADYEXISTS DDERR(564)
#define DDERR_NOCLIPPERATTACHED DDERR(568)
#define DDERR_NOPALETTEATTACHED DDERR(572)
#define DDERR_NOTFLIPPABLE DDERR(582)
#define DDERR_NOTLOCKED DDERR(584)
#define DDERR_CANTCREATEDC DDERR(585)

// DDSCAPS_*, DDSD_*, DDPF_* the two files name
enum { CAPS_BACKBUFFER = 4, CAPS_COMPLEX = 8, CAPS_FLIP = 0x10, CAPS_FRONTBUFFER = 0x20, CAPS_OFFSCREENPLAIN = 0x40, CAPS_PRIMARY = 0x200, CAPS_SYSTEMMEMORY = 0x800,
       CAPS_TEXTURE = 0x1000, CAPS_3DDEVICE = 0x2000, CAPS_VIDEOMEMORY = 0x4000, CAPS_VISIBLE = 0x8000, CAPS_ZBUFFER = 0x20000, CAPS_MIPMAP = 0x400000, CAPS_LOCALVIDMEM = 0x10000000 };
enum { SD_CAPS = 1, SD_HEIGHT = 2, SD_WIDTH = 4, SD_PITCH = 8, SD_BACKBUFFERCOUNT = 0x20, SD_ZBUFFERBITDEPTH = 0x40, SD_LPSURFACE = 0x800, SD_PIXELFORMAT = 0x1000, SD_CKSRCBLT = 0x10000, SD_MIPMAPCOUNT = 0x20000,
       SD_REFRESHRATE = 0x40000, SD_LINEARSIZE = 0x80000 };
enum { PF_ALPHAPIXELS = 1, PF_FOURCC = 4, PF_PALETTE8 = 0x20, PF_RGB = 0x40, PF_ZBUFFER = 0x400, PF_STENCIL = 0x4000 };
typedef struct { u32 size, flags, fourcc, bits, r, g, b, a; } PixelFormat;                      // DDPIXELFORMAT
typedef struct { u32 size, flags, height, width, pitch, back_buffers, mipmaps, alpha_depth, reserved, bits, ck_dest_overlay[2], ck_dest_blt[2], ck_src_overlay[2], ck_src_blt[2]; PixelFormat format; u32 caps; } SurfaceDesc;   // DDSURFACEDESC; `mipmaps` is the refresh rate or the depth's bits too
typedef struct { SurfaceDesc v1; u32 caps2, caps3, caps4, stage; } SurfaceDesc2;                // DDSURFACEDESC2
_Static_assert(sizeof(PixelFormat) == 32 && sizeof(SurfaceDesc) == 108 && sizeof(SurfaceDesc2) == 124, "DirectDraw structure sizes");

// An object has one face for each interface the app may hold it by: what the app's pointer points at is the face
typedef struct Face { u32 vtable, version; void *self; } Face;
#define FACE_OF(arg) ((Face *)GP(arg))
#define ADDRESS(face) ((u32)(uptr)&(face))

typedef struct DirectDraw {
  Face v1, v4, d3d3;
  s32 refs, surfaces;
  u32 window, level;           // SetCooperativeLevel
  u32 width, height, bits;     // the display's mode
} DirectDraw;
typedef struct Palette { Face v1; s32 refs; u32 caps; u8 entries[256][4]; } Palette;   // PALETTEENTRY: red, green, blue, flags
typedef struct Clipper { Face v1; s32 refs; u32 window; } Clipper;
typedef struct Surface {
  Face v1, v4, gamma, texture;
  s32 refs; DirectDraw *dd;
  u32 caps, caps2, width, height; PixelFormat format; u32 format9;   // format9: the D3DFORMAT of the same layout
  u8 *bits; u32 pitch, size;   // what the app locks, in its own format
  u8 own_bits, locked, key_set; u32 key[2];
  // a surface drawn into and shown (the primary, its back buffers, a 3D target): the GPU has it as X8R8G8B8
  Surface9 *target; u8 *sent;  // sent: `bits` as they were when they and the target last agreed
  u8 drawn;                    // Direct3D drew into the target since: `bits` are old
  u8 replaced;                 // all of `bits` is being written over what it drew: send every pixel
  Surface9 *depth;             // a depth buffer
  Texture9 *texture9; u32 level;   // a texture: all of its levels, and which of them this surface is
  struct Surface *next;        // the next of a flipping chain (the last one's is the first), or a texture's next level
  struct Surface *root;        // the surface this one was made with, 0 for one the app made
  struct Surface *z;           // the depth buffer attached
  u32 back_buffers, mipmaps;
  Palette *palette; Clipper *clipper;
} Surface;

// directdraw.c
extern Device9 *dd_device;
Device9 *dd_device_get(void);                 // made at the first use
u32 dd_surface_addref(Surface *s);
u32 dd_surface_release(Surface *s);
u32 dd_addref(DirectDraw *d);
u32 dd_release(DirectDraw *d);
void dd_flush(void);                          // a front buffer written since the last frame is shown
// a guest function with any number of arguments
u32 dd_guest_call(Cpu *c, u32 fn, const u32 *args, u32 n);
void dd_put_format(u64 at, const u32 *seven);   // a DDPIXELFORMAT from the oracle's
u32 dd_query_surface(Cpu *c, Surface *s, u64 iid, u64 out);
// direct3d6.c
void d3d6_faces(DirectDraw *d);               // sets the object's IDirect3D3 face
void d3d6_texture_face(Surface *s);           // sets a texture's IDirect3DTexture2 face
void d3d6_surface_gone(Surface *s);           // no device draws into it any more
