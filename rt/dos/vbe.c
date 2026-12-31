// SPDX-License-Identifier: GPL-2.0-or-later
// The VESA BIOS extensions (VBE 2.0, int 10h AH = 4Fh): modes of 256 colours with a linear frame buffer. The frame
// buffer is a block of the runtime's heap, and its "physical" address the block's own (DPMI 0800h maps an address to
// itself), so a program draws into it as into any memory; what 4F07h says is shown is what vga.c presents. There is
// no banked window at A000h (lifted code writes memory without asking anyone: a bank could not be switched under
// it), and the modes say so; no protected-mode interface either (4F0Ah: code of the BIOS's, which nothing lifted).
#include "dos.h"

#define LFB_BYTES (4u << 20)       // the card's memory: 4 MiB
#define ROM 0xC0100u               // the mode list and the names, in the video BIOS's segment (C000h)
typedef struct { u16 n, w, h; } Mode;
static const Mode modes[] = { {0x100, 640, 400}, {0x101, 640, 480}, {0x103, 800, 600}, {0x105, 1024, 768}, {0x107, 1280, 1024},
  {0x150, 320, 200}, {0x151, 320, 240}, {0x152, 320, 400}, {0x153, 320, 480}, {0x154, 512, 384} };
#define MODES (sizeof modes / sizeof modes[0])
static u32 lfb, pitch, start_x, start_y; static const Mode *cur;

static u32 frame_buffer(void) { if (!lfb) { lfb = (u32)rt_valloc(LFB_BYTES, 0x10000); if (lfb) memset((void *)GP(lfb), 0, LFB_BYTES); } return lfb; }
static const Mode *find(u32 n) { for (unsigned i = 0; i < MODES; i++) if (modes[i].n == (n & 0x1FF)) return &modes[i]; return 0; }
static void lo16(u32 *r, u32 v) { *r = (*r & ~0xFFFFu) | (u16)v; }
static void show(void) { dos_vga_vbe_start(lfb + start_y * pitch + start_x, pitch); }

void dos_vbe_off(void) { cur = 0; }    // a mode of the VGA's set (bios.c)
u32 dos_vbe_mode(void) { return cur ? cur->n | 0x4000u : 0; }

// `at`: the linear address of ES:(E)DI
void dos_vbe(RealRegs *r, u32 at) {
  u32 ok = 0x004F, bad = 0x014F, ret = ok;
  u8 bl = (u8)r->ebx;
  switch ((u8)r->eax) {
  case 0x00: {   // the controller
    if (!frame_buffer()) { ret = bad; break; }
    int two = M32(at) == 0x32454256;   // "VBE2": the block is 512 bytes
    memset((void *)GP(at), 0, two ? 512 : 256);
    strcpy((char *)GP(ROM), "PISCO"); u32 list = ROM + 16;
    for (unsigned i = 0; i < MODES; i++) M16(list + 2 * i) = modes[i].n;
    M16(list + 2 * MODES) = 0xFFFF;
    #define FAR(a) (0xC0000000u | ((a) - 0xC0000u))
    memcpy((void *)GP(at), "VESA", 4); M16(at + 4) = 0x0200; M32(at + 6) = FAR(ROM); M32(at + 10) = 0; M32(at + 14) = FAR(list); M16(at + 18) = LFB_BYTES >> 16;
    if (two) { M16(at + 20) = 0x0100; M32(at + 22) = FAR(ROM); M32(at + 26) = FAR(ROM); M32(at + 30) = FAR(ROM); }
    break;
  }
  case 0x01: {   // a mode
    const Mode *m = find((u16)r->ecx); if (!m || !frame_buffer()) { ret = bad; break; }
    memset((void *)GP(at), 0, 256);
    M16(at) = 0x00DB;   // supported, colour, graphics, no window (bit 6), a linear frame buffer (bit 7)
    M16(at + 0x10) = m->w; M16(at + 0x12) = m->w; M16(at + 0x14) = m->h; M8(at + 0x16) = 8; M8(at + 0x17) = 16;
    M8(at + 0x18) = 1; M8(at + 0x19) = 8; M8(at + 0x1A) = 1; M8(at + 0x1B) = 4;   // a plane, 8 bits, packed pixels
    M8(at + 0x1D) = (u8)(LFB_BYTES / ((u32)m->w * m->h) - 1); M8(at + 0x1E) = 1;
    M32(at + 0x28) = lfb;
    break;
  }
  case 0x02: {   // set a mode
    u32 bx = (u16)r->ebx;
    if ((bx & 0x1FF) < 0x100) { dos_vga_set_mode((bx & 0x7F) | (bx & 0x8000 ? 0x80 : 0)); cur = 0; break; }
    const Mode *m = find(bx); if (!m || !(bx & 0x4000) || !frame_buffer()) { ret = bad; break; }
    dos_vga_set_mode(0x13 | 0x80);   // (the DAC, and the registers a graphics mode leaves)
    if (!(bx & 0x8000)) memset((void *)GP(lfb), 0, LFB_BYTES);
    cur = m; pitch = m->w; start_x = start_y = 0;
    dos_vga_vbe(m->n, m->w, m->h); show();
    rt_log("dos: VESA mode 0x%x, %ux%u", m->n, m->w, m->h);
    break;
  }
  case 0x03: lo16(&r->ebx, cur ? cur->n | 0x4000u : dos_vga_mode()); break;
  case 0x06: {   // the length of a line, in pixels or (2) bytes: the same here
    if (!cur) { ret = bad; break; }
    if (bl == 0 || bl == 2) { u32 n = ((u16)r->ecx + 7u) & ~7u; if (n < cur->w || (start_y + cur->h) * n + start_x > LFB_BYTES) { ret = 0x024F; break; } pitch = n; show(); }
    u32 n = bl == 3 ? (LFB_BYTES / cur->h) & 0xFFF8 : pitch;
    lo16(&r->ebx, n); lo16(&r->ecx, n); lo16(&r->edx, LFB_BYTES / n > 0xFFFF ? 0xFFFF : LFB_BYTES / n);
    break;
  }
  case 0x07:   // what is shown (80h: from the next retrace, which is when the page's next frame is taken)
    if (!cur) { ret = bad; break; }
    if (bl == 1) { r->ebx &= ~0xFF00u; lo16(&r->ecx, start_x); lo16(&r->edx, start_y); break; }
    { u32 x = (u16)r->ecx, y = (u16)r->edx; if ((y + cur->h) * pitch + x > LFB_BYTES) { ret = bad; break; } start_x = x; start_y = y; show(); }
    break;
  case 0x08: r->ebx = (r->ebx & ~0xFF00u) | 0x0600; break;   // the DAC: 6 bits a colour, always
  case 0x09:   // the palette: blue, green, red and a byte nobody reads
    for (u32 k = 0; k < (u16)r->ecx; k++) {
      u32 a = at + 4 * k; u8 *p = dos_pal[(u8)(r->edx + k)];
      if (bl == 1) { M8(a) = p[2]; M8(a + 1) = p[1]; M8(a + 2) = p[0]; M8(a + 3) = 0; }
      else { p[2] = M8(a) & 63; p[1] = M8(a + 1) & 63; p[0] = M8(a + 2) & 63; }
    }
    break;
  default: ret = bad;   // (the window, 4F05h; the state, 4F04h; the protected-mode interface, 4F0Ah)
  }
  DOS_LOG("dos: VBE ax=0x%04x bx=0x%04x cx=0x%04x dx=0x%04x -> 0x%04x", r->eax & 0xFFFF, r->ebx & 0xFFFF, r->ecx & 0xFFFF, r->edx & 0xFFFF, ret);
  lo16(&r->eax, ret);
}
