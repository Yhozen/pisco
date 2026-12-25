// SPDX-License-Identifier: GPL-2.0-or-later
// The VGA: the BIOS's modes (3, 80x25 text; 13h, 320x200 in 256 colours at 0xA0000), the DAC's palette (ports
// 3C7h-3C9h), the status register a program waits on for vertical retrace (3DAh), and the index registers it may
// program (kept, mostly unused). The picture is what video memory holds: at 60 frames a second of the app's clock
// (and when the program ends) it goes to the page through the palette as an RGBA texture, as rt/ps5/videoout.c sends
// a PS5 app's frame buffer.
// And a VESA BIOS of version 2.0 (int 10h AH=4Fh): the 256-colour modes from 640x400 to 1280x1024, with a linear frame
// buffer of 4 MiB in the program's memory (its physical address is its linear one: DPMI 0800h maps it where it is). No
// banks at 0xA0000: each mode says it is not windowed. The buffer is taken when a mode's information is first asked for.
#include "dos.h"
#include "gpu_ring.h"
HOST("frame_dump") void host_frame_dump(u32 pixels, u32 width, u32 height, u32 frame);
void session_frame(u32 frame);

u8 dos_pal[256][3];
static u32 mode = 3, width = 640, height = 400;
static u8 dac_w, dac_r, dac_wc, dac_rc, dac_mask = 0xFF;
static u8 seq_i, seq[8], gc_i, gc[16], crtc_i, crtc[32], attr_i, attr_flip, misc = 0x63;
static u32 status_reads;
static u64 frames, next_frame_us;
static u32 texture, tex_w, tex_h;
static u8 *rgba; static u32 rgba_size;
static u32 vbe_mode, vbe_pitch, vbe_start;   // the VBE mode set (0: none), its bytes a line, and where in the buffer the picture starts
static u32 lfb;

static const u8 ega[16][3] = { {0,0,0},{0,0,42},{0,42,0},{0,42,42},{42,0,0},{42,0,42},{42,21,0},{42,42,42},{21,21,21},{21,21,63},{21,63,21},{21,63,63},{63,21,21},{63,21,63},{63,63,21},{63,63,63} };
u32 dos_vga_mode(void) { return mode; }
void dos_vga_set_mode(u32 m) {
  int keep = m & 0x80; m &= 0x7F; vbe_mode = 0;
  mode = m; M8(BDA(0x49)) = (u8)m;
  for (int i = 0; i < 16; i++) memcpy(dos_pal[i], ega[i], 3);
  for (int i = 16; i < 32; i++) dos_pal[i][0] = dos_pal[i][1] = dos_pal[i][2] = (u8)((i - 16) * 63 / 15);
  if (m == 0x13) { width = 320; height = 200; if (!keep) memset((void *)GP(0xA0000), 0, 0x10000); M16(BDA(0x4A)) = 40; }
  else { width = 640; height = 400; if (!keep) for (u32 i = 0; i < 80 * 25; i++) M16(0xB8000 + 2 * i) = 0x0720; M16(BDA(0x4A)) = 80; }
  seq[4] = m == 0x13 ? 0x0E : 0x02;
  DOS_LOG("dos: video mode 0x%x", m);
}

// ---- the VESA BIOS extensions ----
#define LFB_SIZE (4u << 20)
static const u16 vbe_modes[][3] = { {0x100, 640, 400}, {0x101, 640, 480}, {0x103, 800, 600}, {0x105, 1024, 768}, {0x107, 1280, 1024} };
#define VBE_MODES (sizeof vbe_modes / sizeof vbe_modes[0])
static u32 lfb_at(void) { if (!lfb && !(lfb = (u32)rt_valloc(LFB_SIZE, 0x10000))) rt_fatal("dos: no memory for the video card's %u bytes", LFB_SIZE); return lfb; }
void dos_vbe(Cpu *c, RealRegs *r, u32 info) {
  (void)c;
  #define AX(v) (r->eax = (r->eax & ~0xFFFFu) | (v))
  #define LOW(reg, v) (r->reg = (r->reg & ~0xFFFFu) | (u16)(v))
  u8 fn = (u8)r->eax, sub = (u8)r->ebx;
  DOS_LOG("dos: VBE function 0x%02x (bx 0x%x, cx 0x%x, dx 0x%x)", fn, r->ebx & 0xFFFF, r->ecx & 0xFFFF, r->edx & 0xFFFF);
  u32 at = VBE_MODES;   // the mode a function names
  if (fn == 1 || fn == 2) for (at = 0; at < VBE_MODES && vbe_modes[at][0] != ((fn == 1 ? r->ecx : r->ebx) & 0x1FF); at++) {}
  AX(0x004F);
  switch (fn) {
  case 0x00: {   // the card: 512 bytes for a program that says VBE2, else 256; the list of modes in the block itself
    int v2 = M32(info) == 0x32454256;
    memset((void *)GP(info), 0, v2 ? 512 : 256);
    memcpy((void *)GP(info), "VESA", 4); M16(info + 4) = 0x0200;
    // (real-mode pointers, segment:offset: the block is below 1 MiB, as a program that asks through DPMI 0300h has it)
    #define FAR(p) ((((p) >> 4) << 16) | ((p) & 15))
    M32(info + 6) = FAR(info + 0x60); strcpy((char *)GP(info + 0x60), "PISCO");
    M32(info + 0x0E) = FAR(info + 0x22);
    for (u32 i = 0; i < VBE_MODES; i++) M16(info + 0x22 + 2 * i) = vbe_modes[i][0];
    M16(info + 0x22 + 2 * VBE_MODES) = 0xFFFF;
    M16(info + 0x12) = LFB_SIZE >> 16;
    if (v2) { M16(info + 0x14) = 0x0100; M32(info + 0x16) = M32(info + 0x1A) = M32(info + 0x1E) = FAR(info + 0x60); }
    return;
  }
  case 0x01: {
    if (at == VBE_MODES) break;
    u32 w = vbe_modes[at][1], h = vbe_modes[at][2];
    memset((void *)GP(info), 0, 256);
    M16(info) = 0x00DB;           // supported, its fields below are there, colour, graphics, not windowed (bit 6), linear (bit 7)
    M16(info + 0x10) = (u16)w; M16(info + 0x12) = (u16)w; M16(info + 0x14) = (u16)h; M8(info + 0x16) = 8; M8(info + 0x17) = 16;
    M8(info + 0x18) = 1; M8(info + 0x19) = 8; M8(info + 0x1A) = 1; M8(info + 0x1B) = 4;   // one plane, 8 bits, packed pixels
    M8(info + 0x1D) = (u8)(LFB_SIZE / (w * h) - 1); M8(info + 0x1E) = 1;
    M32(info + 0x28) = lfb_at();
    return;
  }
  case 0x02: {
    u32 m = r->ebx & 0xFFFF;
    if ((m & 0x1FF) < 0x100) { dos_vga_set_mode((m & 0x7F) | (m >> 8 & 0x80)); return; }
    if (at == VBE_MODES || !(m & 0x4000)) break;   // (bit 14: the linear buffer; there is no other)
    vbe_mode = m & 0x1FF; mode = 0; width = vbe_pitch = vbe_modes[at][1]; height = vbe_modes[at][2]; vbe_start = 0;
    if (!(m & 0x8000)) memset((void *)GP(lfb_at()), 0, LFB_SIZE); else lfb_at();
    rt_log("dos: VBE mode 0x%x, %ux%u", vbe_mode, width, height);
    return;
  }
  case 0x03: LOW(ebx, vbe_mode ? vbe_mode | 0x4000 : mode); return;
  case 0x06:   // the length of a line: 0 set in pixels, 2 in bytes (the same here), 1 get, 3 the longest
    if (!vbe_mode) break;
    if (sub == 0 || sub == 2) { u32 n = ((r->ecx & 0xFFFF) + 7) & ~7u; if (n < width || n * height > LFB_SIZE) break; vbe_pitch = n; }
    { u32 n = sub == 3 ? LFB_SIZE / height & ~7u : vbe_pitch, lines = LFB_SIZE / n; LOW(ebx, n); LOW(ecx, n); LOW(edx, lines > 0xFFFF ? 0xFFFF : lines); }
    return;
  case 0x07: {   // where the picture starts: BL 0 or 80h (in the vertical retrace) set, 1 get
    if (!vbe_mode) break;
    if ((sub & 0x7F) == 1) { LOW(ebx, 0); LOW(ecx, vbe_start % vbe_pitch); LOW(edx, vbe_start / vbe_pitch); return; }
    u32 s = (r->edx & 0xFFFF) * vbe_pitch + (r->ecx & 0xFFFF);
    if (s + (height - 1) * vbe_pitch + width > LFB_SIZE) break;
    vbe_start = s; return;
  }
  case 0x08: LOW(ebx, 0x0600); return;   // the palette's width: 6 bits a colour, and no more
  case 0x09: {   // the palette: BL 0 or 80h set, 1 get; CX colours from DX, each blue, green, red, a byte unused
    u32 n = r->ecx & 0xFFFF, first = r->edx & 0xFFFF; if (first + n > 256) break;
    if ((sub & 0x7F) > 1) break;
    for (u32 i = 0; i < n; i++) for (u32 j = 0; j < 3; j++) { if (sub == 1) M8(info + 4 * i + j) = dos_pal[first + i][2 - j]; else dos_pal[first + i][2 - j] = M8(info + 4 * i + j) & 63; }
    return;
  }
  }
  AX(0x014F);   // (the function is there, and failed; 04h's state, 05h's banks and 0Ah's protected-mode entries are not)
}

u32 dos_vga_in(u16 port) {
  switch (port) {
  case 0x3DA: case 0x3BA: {
    // vertical retrace for 2 reads in 8, the display disabled (horizontal retrace) every other read: a program's
    // wait for the retrace ends quickly, and its wait for the end of one too
    attr_flip = 0; u32 r = status_reads++;
    return ((r & 7) < 2 ? 0x08 : 0) | (r & 1);
  }
  case 0x3C7: return 3;
  case 0x3C8: return dac_w;
  case 0x3C9: { u8 v = dos_pal[dac_r][dac_rc] & 0x3F; if (++dac_rc == 3) { dac_rc = 0; dac_r++; } return v; }
  case 0x3C6: return dac_mask;
  case 0x3C4: return seq_i; case 0x3C5: return seq[seq_i & 7];
  case 0x3CE: return gc_i; case 0x3CF: return gc[gc_i & 15];
  case 0x3D4: case 0x3B4: return crtc_i; case 0x3D5: case 0x3B5: return crtc[crtc_i & 31];
  case 0x3CC: return misc;
  case 0x3C0: return attr_i; case 0x3C1: return 0;
  }
  return 0xFF;
}
void dos_vga_out(u16 port, u8 v) {
  switch (port) {
  case 0x3C8: dac_w = v; dac_wc = 0; return;
  case 0x3C7: dac_r = v; dac_rc = 0; return;
  case 0x3C9: dos_pal[dac_w][dac_wc] = v & 0x3F; if (++dac_wc == 3) { dac_wc = 0; dac_w++; } return;
  case 0x3C6: dac_mask = v; return;
  case 0x3C4: seq_i = v; return;
  case 0x3C5: seq[seq_i & 7] = v; if ((seq_i & 7) == 4 && mode == 0x13 && !(v & 8)) rt_log("dos: the VGA is set to unchained (mode X) memory, which is not modelled"); return;
  case 0x3CE: gc_i = v; return; case 0x3CF: gc[gc_i & 15] = v; return;
  case 0x3D4: case 0x3B4: crtc_i = v; return; case 0x3D5: case 0x3B5: crtc[crtc_i & 31] = v; return;
  case 0x3C0: if (!attr_flip) attr_i = v; attr_flip ^= 1; return;
  case 0x3C2: misc = v; return;
  }
}

// a text screen as a picture: each cell's background, and its character as a block in its colour (the text itself is
// in the log, which is where a DOS program's messages are read)
static void text_picture(void) {
  for (u32 y = 0; y < 400; y++) for (u32 x = 0; x < 640; x++) {
    u32 cx = x / 8, cy = y / 16; u16 cell = M16(0xB8000 + 2 * (cy * 80 + cx)); u8 ch = (u8)cell, at = (u8)(cell >> 8);
    int on = ch > ' ' && (x % 8) >= 1 && (x % 8) <= 6 && (y % 16) >= 4 && (y % 16) <= 12;
    const u8 *p = dos_pal[on ? at & 15 : (at >> 4) & 7];
    u8 *o = rgba + 4 * (y * 640 + x); o[0] = (u8)(p[0] * 255 / 63); o[1] = (u8)(p[1] * 255 / 63); o[2] = (u8)(p[2] * 255 / 63); o[3] = 255;
  }
}
static u32 shot_every = ~0u;
void dos_vga_present(void) {
  if (rgba_size < width * height * 4) { free(rgba); rgba = malloc(rgba_size = width * height * 4); }
  if (mode == 0x13 || vbe_mode) {
    u32 lut[256];
    for (int i = 0; i < 256; i++) { const u8 *p = dos_pal[i]; lut[i] = (u32)(p[0] * 255 / 63) | (u32)(p[1] * 255 / 63) << 8 | (u32)(p[2] * 255 / 63) << 16 | 0xFF000000u; }
    const u8 *src = (const u8 *)GP(vbe_mode ? lfb + vbe_start : 0xA0000); u32 *dst = (u32 *)rgba, pitch = vbe_mode ? vbe_pitch : 320;
    for (u32 y = 0; y < height; y++, src += pitch, dst += width) for (u32 x = 0; x < width; x++) dst[x] = lut[src[x]];
  } else text_picture();
  // the picture is 640x400, as a VGA shows mode 13h (each pixel doubled across and its lines scanned twice), so that
  // text and mode 13h are one size on the page's canvas and in a recording; a VBE mode's is its own size
  u32 want_w = vbe_mode ? width : 640, want_h = vbe_mode ? height : 400;
  if (texture == 0 || tex_w != want_w || tex_h != want_h) {
    static u32 made;
    if (texture) rt_gpu_rec_words(GPU_R_DESTROY, &texture, 1);
    texture = 0x7001 + made++; tex_w = want_w; tex_h = want_h;
    u32 w[14] = { texture, 2, 28, tex_w, 0, tex_h, 1, 1, 1, 0, 0, 0, 0, 0 };   // a 2D RGBA8 texture (DXGI_FORMAT_R8G8B8A8_UNORM)
    rt_gpu_rec_words(GPU_R_RESOURCE, w, 14);
  }
  u32 pitch = tex_w * 4;
  u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + tex_h * pitch); u32 *w = (u32 *)p;
  w[0] = texture; w[1] = 0; w[2] = 0; w[3] = 0; w[4] = 0; w[5] = tex_w; w[6] = tex_h; w[7] = 1; w[8] = pitch;
  if (width == tex_w) memcpy(p + 36, rgba, (size_t)tex_h * pitch);
  else {
    const u32 *src = (const u32 *)rgba; u32 *dst = (u32 *)(p + 36);
    for (u32 y = 0; y < tex_h; y++) for (u32 x = 0; x < tex_w; x++) dst[y * tex_w + x] = src[(y * height / tex_h) * width + x * width / tex_w];
  }
  rt_gpu_rec_end_quiet();
  rt_gpu_present(texture, ++frames, 1);
  static int dump_raw = -1; static u32 max_frames;
  if (dump_raw < 0) { const char *d = getenv("SW_DUMP_RAW"), *m = getenv("SW_MAX_FRAMES"); dump_raw = d && *d; max_frames = m && *m ? (u32)atoi(m) : 0; }
  if (dump_raw && (mode == 0x13 || vbe_mode)) host_frame_dump((u32)(uptr)rgba, width, height, (u32)frames);
  if (shot_every == ~0u) { const char *e = getenv("SW_SHOT_EVERY"); shot_every = e ? (u32)atoi(e) : 0; }
  if (shot_every && frames % shot_every == 0) {
    char text[64]; int n = snprintf(text, sizeof text, "shot flip-%05llu", frames);
    u8 *q = rt_gpu_rec_begin(GPU_R_MARK, (u32)n + 1); memcpy(q, text, (size_t)n); rt_gpu_rec_end();
  }
  session_frame((u32)frames);
  if (max_frames && frames >= max_frames) { rt_log("dos: %u frames presented (SW_MAX_FRAMES)", max_frames); rt_gpu_drain(); rt_exit_process(0); }
}
void dos_vga_frame_due(void) {
  u64 now = rt_uptime_us();
  if (now < next_frame_us) return;
  next_frame_us = (next_frame_us && now - next_frame_us < 100000 ? next_frame_us : now) + 16667;
  dos_vga_present();
}
// a session's `shot` step (rt/input.c): the checkpoint line, and the frame just presented marked for the host to
// save (the page sends it to tools/serve.mjs --shots: <the wasm's folder>/shots/<name>.png)
void rt_session_shot(const char *name, u32 frame) {
  rt_log("checkpoint %s frame %u", name, frame);
  if (!rt_gpu_ring) return;
  char text[64]; int n = snprintf(text, sizeof text, "shot %s", name);
  u8 *p = rt_gpu_rec_begin(GPU_R_MARK, (u32)n); memcpy(p, text, (size_t)n); rt_gpu_rec_end();
}
