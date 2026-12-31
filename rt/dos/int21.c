// SPDX-License-Identifier: GPL-2.0-or-later
// DOS (int 21h) as a DOS extender passes it through for a 32-bit program: pointers are selector:offset with 32-bit
// offsets (DS:EDX, ES:EDI), and as a real-mode program calls it (dos_real: 16-bit offsets, memory in paragraphs).
// Files are the app's (rt/vfs.c): its folder is that of its program on C: (SW_EXE, a recipe's run.exe; without it
// C:\DAGGER), and the same on D:, the CD's; what
// it writes there is kept (the host's saves), the rest of C: and D: is empty. Handles 0-4 are the standard devices;
// what is written to them goes to the log.
#include <time.h>
#include "dos.h"
#include "vfs.h"

const int vfs_writable_game = 1;   // the game's saves and settings, in its own folder, persist (rt/vfs.c)

#define HANDLES 64
static VFile *files[HANDLES];
static char *unwritten[HANDLES];   // the path of a file open for writing too, until it is written to (to_write)
static char folder[72] = "\\DAGGER";   // the app's folder ("" for the drive's root)
static char cwd[128];                 // the current directory of drive C (the only one)
static u32 dta = DTA_DEFAULT;
static u16 last_error;

void dos_files_init(void) {
  const char *t = vfs_title_dir(), *e = getenv("SW_EXE");
  if (t || (e && e[0] && e[1] == ':')) snprintf(folder, sizeof folder, "%s%s", t ? "\\" : "", t ? t : "");
  for (char *q = folder; *q; q++) *q = *q == '/' ? '\\' : *q >= 'a' && *q <= 'z' ? *q - 32 : *q;
  snprintf(cwd, sizeof cwd, "%s", folder);
}
const char *dos_folder(void) { return folder; }

// ---- conventional memory (a real-mode program's: 48h, 49h, 4Ah), in paragraphs: the program's own block, then others ----
#define MEM_TOP 0x9FC0
static struct { u16 at, size; } block[64]; static u32 blocks;   // by address
static void mem_init(void) { if (!blocks) { block[0].at = PSP_LINEAR >> 4; block[0].size = MEM_TOP - block[0].at; blocks = 1; } }
static u16 mem_alloc(u16 size, u16 *most) {
  mem_init(); *most = 0;
  for (u32 i = 0; i <= blocks && blocks < 64; i++) {   // the first gap that holds it
    u32 a = i ? block[i - 1].at + block[i - 1].size : PSP_LINEAR >> 4, b = i < blocks ? block[i].at : MEM_TOP;
    if (b - a > *most) *most = (u16)(b - a);
    if (size && b - a >= size) { memmove(&block[i + 1], &block[i], (blocks - i) * sizeof block[0]); block[i].at = (u16)a; block[i].size = size; blocks++; return (u16)a; }
  }
  return 0;
}
void dos_mem_program(u32 paragraphs) { mem_init(); if (paragraphs < block[0].size) block[0].size = (u16)paragraphs; }
u16 dos_mem_end(void) { mem_init(); return (u16)(block[0].at + block[0].size); }
static int mem_find(u16 at) { mem_init(); for (u32 i = 0; i < blocks; i++) if (block[i].at == at) return (int)i; return -1; }

// "C:\DAGGER\ARENA2\X.BSA", "ARENA2\X.BSA", "..\DAGGER\Z.CFG" -> "g:/arena2/x.bsa" (the app's folder), else "c:/..."
void dos_path(const char *in, char *out, size_t cap) {
  char full[300]; const char *p = in;
  if (p[0] && p[1] == ':') p += 2;
  if (*p == '\\' || *p == '/') snprintf(full, sizeof full, "%s", p); else snprintf(full, sizeof full, "%s\\%s", cwd, p);
  // components, with . and .. resolved, upper case
  char norm[300]; size_t n = 0; const char *s = full;
  while (*s) {
    while (*s == '\\' || *s == '/') s++;
    if (!*s) break;
    const char *e = s; while (*e && *e != '\\' && *e != '/') e++;
    size_t l = (size_t)(e - s);
    if (l == 1 && *s == '.') { s = e; continue; }
    if (l == 2 && s[0] == '.' && s[1] == '.') { while (n && norm[n - 1] != '\\') n--; if (n) n--; s = e; continue; }
    if (n + l + 2 >= sizeof norm) break;
    norm[n++] = '\\'; for (size_t i = 0; i < l; i++) norm[n++] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
    s = e;
  }
  norm[n] = 0;
  size_t f = strlen(folder);
  if (!strncmp(norm, folder, f) && (!norm[f] || norm[f] == '\\')) snprintf(out, cap, "g:%s", norm[f] ? norm + f : "\\");
  else snprintf(out, cap, "c:%s", n ? norm : "\\");
}

static char *gstr(u32 linear) { return (char *)GP(linear); }
// how many of `n` bytes from `linear` are in the memory there is: in real mode a segment and offset reach 0x10FFEF, and a
// buffer there past the end of the 64 KiB above the first megabyte
static u32 in_memory(u32 linear, u32 n) { return dos_real && linear + n > 0x110000 ? 0x110000 - linear : n; }
#define DSX(r) ((u32)(c->sb[3] + OFF(r)))
#define ESX(r) ((u32)(c->sb[0] + OFF(r)))
static void ok(Flags *f) { f->cf = 0; }
static void fail(Cpu *c, Flags *f, u16 err) { f->cf = 1; R[RAX] = (R[RAX] & ~0xFFFFull) | err; last_error = err; }
static void set_count(Cpu *c, u32 v) { R[RAX] = dos_real ? (R[RAX] & ~0xFFFFull) | (u16)v : v; }   // (EAX in a 32-bit program)
static void set_ax(Cpu *c, u32 v) { R[RAX] = (R[RAX] & ~0xFFFFull) | (u16)v; }

static int open_file(const char *dos, u32 access, u32 disposition, u16 *err) {
  char p[300]; dos_path(dos, p, sizeof p);
  int h = 5; while (h < HANDLES && files[h]) h++;
  if (h == HANDLES) { *err = 4; return -1; }
  size_t dl = strlen(dos);
  if (disposition != 3 && dl && (dos[dl - 1] == '\\' || dos[dl - 1] == '/')) { *err = 3; return -1; }   // a folder's name makes no file
  // an existing file opened for reading and writing (Build opens its 43 MB NAM.GRP so, and only reads it): for reading,
  // until the first write. Open for writing, the file layer copies it whole, and the page stores the copy with the saves
  int later = disposition == 3 && access == 0xC0000000u;
  u32 e = 0; VFile *v = vfs_open(p, later ? 0x80000000u : access, disposition, &e);
  if (!v) { *err = e == 3 ? 3 : e == 5 ? 5 : 2; DOS_LOG("dos: open %s (%s): not found", dos, p); return -1; }
  if (vfs_is_dir(v)) { vfs_close(v); *err = 5; return -1; }
  files[h] = v; unwritten[h] = later ? strdup(p) : 0;
  DOS_LOG("dos: open %s -> %d (%llu bytes)", p, h, vfs_size(v));
  return h;
}

static int to_write(int h) {   // 0: it cannot be written
  if (!unwritten[h]) return 1;
  u32 e = 0; VFile *v = vfs_open(unwritten[h], 0xC0000000u, 3, &e); if (!v) return 0;
  *vfs_pos(v) = *vfs_pos(files[h]); vfs_close(files[h]); files[h] = v;
  free(unwritten[h]); unwritten[h] = 0; return 1;
}

// ---- find first / next: the DTA holds our state (the match list's index) in its reserved bytes ----
typedef struct { char name[13]; u8 attr; u32 size; } Found;
static Found found[4096]; static u32 found_n, found_at;
static int match(const char *pat, const char *name) {   // 8.3 wildcards, case-insensitive
  char pb[9] = "", pe[4] = "", nb[9] = "", ne[4] = "";
  #define SPLIT(s, b, e) { const char *d = strrchr(s, '.'); size_t bl = d ? (size_t)(d - s) : strlen(s); if (bl > 8) bl = 8; memcpy(b, s, bl); b[bl] = 0; if (d) { snprintf(e, 4, "%s", d + 1); } }
  SPLIT(pat, pb, pe) SPLIT(name, nb, ne)
  for (int part = 0; part < 2; part++) {
    const char *p = part ? pe : pb, *n = part ? ne : nb; int len = part ? 3 : 8;
    for (int i = 0; i < len; i++) {
      char pc = p[i], nc = n[i];
      if (pc == '*') break;
      if (!pc) { if (nc) return 0; break; }
      if (pc == '?') { if (!nc) continue; if (!n[i]) break; continue; }
      if ((pc | 32) != (nc | 32)) return 0;
      if (!nc) break;
    }
  }
  return 1;
}
static char find_pat[16]; static u16 find_attr;
static void collect(void *ctx, const char *name, int dir, u64 size) {
  (void)ctx;
  size_t len = strlen(name);
  if (found_n >= 4096 || len >= sizeof found[0].name) return;
  if (dir && !(find_attr & 0x10)) return;
  if (!match(find_pat, name)) return;
  Found *e = &found[found_n++];
  for (size_t i = 0; i < len; i++) e->name[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 32 : name[i]);
  e->name[len] = 0;
  e->attr = dir ? 0x10 : 0x20; e->size = (u32)size;
}
static int find_next(void) {
  if (found_at >= found_n) return 0;
  Found *e = &found[found_at++];
  M8(dta + 0x15) = e->attr; M16(dta + 0x16) = 12 << 11; M16(dta + 0x18) = (16 << 9) | (8 << 5) | 30; M32(dta + 0x1A) = e->size;
  memset(gstr(dta + 0x1E), 0, 13); memcpy(gstr(dta + 0x1E), e->name, strlen(e->name));
  return 1;
}

void dos_int21(Cpu *c, Flags *f) {
  u8 ah = (u8)(R[RAX] >> 8), al = (u8)R[RAX];
  if (rt_trace && (ah == 0x39 || ah == 0x3A || ah == 0x3B || ah == 0x3C || ah == 0x41 || ah == 0x43 || ah == 0x4E || ah == 0x56 || ah == 0x5B)) rt_log("dos: function %02xh of \"%s\"", ah, gstr(DSX(RDX)));
  if (rt_trace > 1 && dos_real) rt_log("int 21h from %04x:%04x: ax %04x bx %04x cx %04x dx %04x ds %04x es %04x", c->sel[1], (u16)(d16_ip - 2), (u16)R[RAX], (u16)R[RBX], (u16)R[RCX], (u16)R[RDX], c->sel[3], c->sel[0]);
  else if (rt_trace > 1) rt_log("int21 ah=%02x al=%02x ebx=%x ecx=%x edx=%x", ah, al, (u32)R[RBX], (u32)R[RCX], (u32)R[RDX]);
  ok(f);
  switch (ah) {
  case 0x02: { char ch = (char)R[RDX]; host_log(&ch, 1); return; }
  case 0x06: if ((u8)R[RDX] != 0xFF) { char ch = (char)R[RDX]; host_log(&ch, 1); } else { R[RAX] &= ~0xFFull; f->zf = 1; } return;
  case 0x09: { char *s = gstr(DSX(RDX)); char *e = strchr(s, '$'); if (e) host_log(s, (u32)(e - s)); return; }
  case 0x01: case 0x07: case 0x08: {   // a key: from the BIOS's buffer
    RealRegs r = {0}; r.eax = 0; dos_int16(c, &r); R[RAX] = (R[RAX] & ~0xFFull) | (u8)r.eax; return;
  }
  case 0x0B: R[RAX] &= ~0xFFull; if (M16(BDA(0x1A)) != M16(BDA(0x1C))) R[RAX] |= 0xFF; return;
  case 0x0C: return;
  case 0x0D: return;
  case 0x0E: R[RAX] = (R[RAX] & ~0xFFull) | 26; return;   // select a drive: 26 drives
  case 0x19: R[RAX] = (R[RAX] & ~0xFFull) | 2; return;    // the current drive: C
  case 0x1A: dta = DSX(RDX); return;
  case 0x2F: if (dos_real) { rt_wseg(c, 0, (u16)(dta >> 4)); R[RBX] = (R[RBX] & ~0xFFFFull) | (dta & 15); return; } rt_wseg(c, 0, SEL_DATA); R[RBX] = dta; return;
  case 0x25: if (dos_real) { M32(4 * al) = (u32)c->sel[3] << 16 | (u16)R[RDX]; DOS_LOG("dos: vector 0x%x -> %04x:%04x", al, c->sel[3], (u16)R[RDX]); return; }
    dos_pm_vec[al].sel = c->sel[3]; dos_pm_vec[al].off = (u32)R[RDX]; DOS_LOG("dos: vector 0x%x -> %x:%x", al, c->sel[3], (u32)R[RDX]); return;
  case 0x35: if (dos_real) { rt_wseg(c, 0, M16(4 * al + 2)); R[RBX] = (R[RBX] & ~0xFFFFull) | M16(4 * al); return; }
    rt_wseg(c, 0, dos_pm_vec[al].sel); R[RBX] = dos_pm_vec[al].off; return;
  case 0x2A: { time_t t = (time_t)(rt_now_us() / 1000000); struct tm tm; gmtime_r(&t, &tm);
    R[RCX] = (R[RCX] & ~0xFFFFull) | (u16)(tm.tm_year + 1900); R[RDX] = (R[RDX] & ~0xFFFFull) | (u16)((tm.tm_mon + 1) << 8 | tm.tm_mday); R[RAX] = (R[RAX] & ~0xFFull) | (u8)tm.tm_wday; return; }
  case 0x2C: { u64 us = rt_now_us(); time_t t = (time_t)(us / 1000000); struct tm tm; gmtime_r(&t, &tm);
    R[RCX] = (R[RCX] & ~0xFFFFull) | (u16)(tm.tm_hour << 8 | tm.tm_min); R[RDX] = (R[RDX] & ~0xFFFFull) | (u16)(tm.tm_sec << 8 | (us % 1000000) / 10000); return; }
  case 0x2B: case 0x2D: R[RAX] &= ~0xFFull; return;
  case 0x30: R[RAX] = 0x0005; R[RBX] = 0; R[RCX] = 0; return;   // DOS 5.0 (and no Phar Lap: the high word of EAX is 0)
  case 0x33: if (al == 0 || al == 2) R[RDX] &= ~0xFFull; if (al == 5) R[RDX] = (R[RDX] & ~0xFFull) | 3; return;
  case 0x36: set_ax(c, 64); R[RBX] = (R[RBX] & ~0xFFFFull) | 0xFFFF; R[RCX] = (R[RCX] & ~0xFFFFull) | 512; R[RDX] = (R[RDX] & ~0xFFFFull) | 0xFFFF; return;   // 2 GiB free
  case 0x38: R[RBX] = (R[RBX] & ~0xFFFFull) | 1; return;
  case 0x39: { char p[300]; dos_path(gstr(DSX(RDX)), p, sizeof p); u32 e = vfs_mkdir(p); if (e && e != 183) fail(c, f, 5); return; }
  case 0x3A: { char p[300]; dos_path(gstr(DSX(RDX)), p, sizeof p); if (vfs_remove(p, 1)) fail(c, f, 5); return; }
  case 0x3B: {
    const char *d = gstr(DSX(RDX)); char p[300]; dos_path(d, p, sizeof p);
    if (vfs_stat(p, 0) != 2) { fail(c, f, 3); return; }
    // the new directory as DOS keeps it: from the root of C, without the drive
    char tmp[300]; if (d[0] && d[1] == ':') d += 2;
    if (*d == '\\' || *d == '/') snprintf(tmp, sizeof tmp, "%s", d); else snprintf(tmp, sizeof tmp, "%s\\%s", cwd, d);
    char g[300]; dos_path(tmp, g, sizeof g);   // (normalised, as g:\... or c:\...)
    if (!strncmp(g, "g:", 2)) snprintf(cwd, sizeof cwd, "%s%s", folder, strcmp(g + 2, "\\") ? g + 2 : ""); else snprintf(cwd, sizeof cwd, "%s", strcmp(g + 2, "\\") ? g + 2 : "");
    for (char *q = cwd; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;
    return;
  }
  case 0x47: { u32 at = DSX(RSI); snprintf(gstr(at), in_memory(at, 64), "%s", cwd[0] == '\\' ? cwd + 1 : cwd); return; }
  case 0x3C: case 0x5B: { u16 e = 0; int h = open_file(gstr(DSX(RDX)), 0xC0000000u, ah == 0x5B ? 1 : 2, &e); if (h < 0) fail(c, f, e); else set_ax(c, (u32)h); return; }
  case 0x3D: { u16 e = 0; u32 acc = (al & 3) == 0 ? 0x80000000u : (al & 3) == 1 ? 0x40000000u : 0xC0000000u;
    int h = open_file(gstr(DSX(RDX)), acc, 3, &e); if (h < 0) fail(c, f, e); else set_ax(c, (u32)h); return; }
  case 0x6C: { u16 e = 0; u32 bx = (u16)R[RBX], dx = (u16)R[RDX]; u32 acc = (bx & 3) == 0 ? 0x80000000u : (bx & 3) == 1 ? 0x40000000u : 0xC0000000u;
    u32 disp = (dx & 0x10) ? ((dx & 3) == 1 ? 4 : (dx & 3) == 2 ? 2 : 1) : ((dx & 3) == 1 ? 3 : 5);
    int h = open_file(gstr(DSX(RSI)), acc, disp, &e); if (h < 0) fail(c, f, e); else { set_ax(c, (u32)h); R[RCX] = (R[RCX] & ~0xFFFFull) | 1; } return; }
  case 0x3E: { u16 h = (u16)R[RBX]; if (h < 5) return; if (h >= HANDLES || !files[h]) { fail(c, f, 6); return; } vfs_close(files[h]); files[h] = 0; free(unwritten[h]); unwritten[h] = 0; return; }
  case 0x3F: {
    u16 h = (u16)R[RBX]; u32 n = OFF(RCX), dst = DSX(RDX);
    if (h < 5) { set_count(c, 0); return; }   // standard input: nothing
    n = in_memory(dst, n);
    if (h >= HANDLES || !files[h]) { fail(c, f, 6); return; }
    s64 got = vfs_read(files[h], gstr(dst), n); if (got < 0) { fail(c, f, 5); return; }
    set_count(c, (u32)got); return;
  }
  case 0x40: {
    u16 h = (u16)R[RBX]; u32 src = DSX(RDX), n = in_memory(src, OFF(RCX));
    if (h == 1 || h == 2) { if (n) host_log(gstr(src), n); set_count(c, n); return; }
    if (h < 5) { set_count(c, n); return; }
    if (h >= HANDLES || !files[h]) { fail(c, f, 6); return; }
    if (!to_write(h)) { fail(c, f, 5); return; }
    if (!n) { vfs_truncate(files[h], *vfs_pos(files[h])); set_count(c, 0); return; }
    s64 put = vfs_write(files[h], gstr(src), n); if (put < 0) { fail(c, f, 5); return; }
    set_count(c, (u32)put); return;
  }
  case 0x41: { char p[300]; dos_path(gstr(DSX(RDX)), p, sizeof p); if (vfs_remove(p, 0)) fail(c, f, 2); return; }
  case 0x42: {
    u16 h = (u16)R[RBX]; if (h < 5) { set_count(c, 0); R[RDX] &= ~0xFFFFull; return; }
    if (h >= HANDLES || !files[h]) { fail(c, f, 6); return; }
    s64 off = (s32)((u32)(u16)R[RCX] << 16 | (u16)R[RDX]); u64 *pos = vfs_pos(files[h]);
    s64 np = al == 0 ? off : al == 1 ? (s64)*pos + off : (s64)vfs_size(files[h]) + off;
    if (np < 0) { fail(c, f, 0x19); return; }
    *pos = (u64)np; set_count(c, (u16)np); R[RDX] = (R[RDX] & ~0xFFFFull) | (u16)(np >> 16);
    return;
  }
  case 0x43: { char p[300]; dos_path(gstr(DSX(RDX)), p, sizeof p); u32 k = vfs_stat(p, 0); if (!k) { fail(c, f, 2); return; } if (al == 0) R[RCX] = (R[RCX] & ~0xFFFFull) | (k == 2 ? 0x10 : 0x20); return; }
  case 0x44: {
    u16 h = (u16)R[RBX];
    switch (al) {
    case 0x00: R[RDX] = (R[RDX] & ~0xFFFFull) | (h < 5 ? (h == 0 ? 0x80C1 : h == 1 || h == 2 ? 0x80C2 : 0x8080) : 0x0002); return;
    case 0x01: return;
    case 0x06: R[RAX] = (R[RAX] & ~0xFFull) | 0xFF; return;
    case 0x07: R[RAX] = (R[RAX] & ~0xFFull) | 0xFF; return;
    case 0x08: set_ax(c, 1); return;   // not removable
    case 0x09: R[RDX] = (R[RDX] & ~0xFFFFull); return;   // a local drive
    case 0x0E: R[RAX] &= ~0xFFull; return;
    }
    fail(c, f, 1); return;
  }
  case 0x45: { u16 h = (u16)R[RBX]; if (h < 5) { set_ax(c, h); return; } fail(c, f, 4); return; }
  case 0x46: return;
  case 0x48: case 0x49: case 0x4A: if (dos_real) {
    u16 want = (u16)R[RBX], most; int i = ah == 0x48 ? 0 : mem_find(c->sel[0]);
    if (i < 0) { fail(c, f, 9); return; }   // no block starts there
    if (ah == 0x48) { u16 at = mem_alloc(want, &most); if (at) set_ax(c, at); else { fail(c, f, 8); R[RBX] = (R[RBX] & ~0xFFFFull) | most; } return; }
    if (ah == 0x49) { memmove(&block[i], &block[i + 1], (--blocks - (u32)i) * sizeof block[0]); return; }
    most = (u16)(((u32)i + 1 < blocks ? block[i + 1].at : MEM_TOP) - block[i].at);
    if (want > most) { block[i].size = most; fail(c, f, 8); R[RBX] = (R[RBX] & ~0xFFFFull) | most; } else block[i].size = want;
    return;
  }
    if (ah != 0x48) return;
    fail(c, f, 8); R[RBX] &= ~0xFFFFull; return;   // DOS memory goes through DPMI 0100h
  case 0x4C: rt_log("dos: the program ends (int 21h 4Ch, code %u)", al); dos_exit(al);
  case 0x4E: {
    const char *pat = gstr(DSX(RDX)); char dir[300], p[300]; snprintf(dir, sizeof dir, "%s", pat);
    char *sl = strrchr(dir, '\\'); if (!sl) sl = strrchr(dir, '/'); if (!sl && dir[0] && dir[1] == ':') sl = dir + 1;
    const char *name = sl ? sl + 1 : dir; snprintf(find_pat, sizeof find_pat, "%s", name);
    if (sl) sl[1] = 0; else dir[0] = 0;
    char d2[300]; snprintf(d2, sizeof d2, "%s.", dir); dos_path(d2, p, sizeof p);
    find_attr = (u16)R[RCX]; found_n = found_at = 0;
    if (find_attr == 8) { fail(c, f, 0x12); return; }   // a volume label and nothing else: none
    vfs_list(p, collect, 0);
    DOS_LOG("dos: find %s in %s: %u", find_pat, p, found_n);
    if (!find_next()) fail(c, f, 0x12);
    return;
  }
  case 0x4F: if (!find_next()) fail(c, f, 0x12); return;
  case 0x50: return;
  case 0x51: case 0x62: R[RBX] = (R[RBX] & ~0xFFFFull) | (dos_real ? PSP_LINEAR >> 4 : SEL_PSP); return;
  case 0x54: R[RAX] &= ~0xFFull; return;
  case 0x56: { char a[300], b[300]; dos_path(gstr(DSX(RDX)), a, sizeof a); dos_path(gstr(ESX(RDI)), b, sizeof b); if (vfs_rename(a, b, 0)) fail(c, f, 5); return; }
  case 0x57: if (al == 0) { R[RCX] = (R[RCX] & ~0xFFFFull) | (12 << 11); R[RDX] = (R[RDX] & ~0xFFFFull) | ((16 << 9) | (8 << 5) | 30); } return;
  case 0x58: R[RAX] &= ~0xFFFFull; return;
  case 0x59: set_ax(c, last_error); R[RBX] = (R[RBX] & ~0xFFFFull) | 0x0101; R[RCX] &= ~0xFF00ull; return;
  case 0x5D: case 0x5E: case 0x5F: fail(c, f, 1); return;
  case 0x63: fail(c, f, 1); return;
  case 0x65: case 0x66: fail(c, f, 1); return;
  case 0x67: return;
  case 0x68: return;
  case 0x29: R[RAX] &= ~0xFFull; return;
  case 0xFF:
    // DOS/4GW's own: "are you DOS/4G?" (DX 0078h). Watcom's start-up takes the DOS/4G way when AL is not 0
    if (al == 0 && (u16)R[RDX] == 0x78) { R[RAX] = 0xFFFF3447; return; }
    fail(c, f, 1); return;
  }
  rt_log("dos: int 21h ah=0x%02x al=0x%02x is not answered", ah, al);
  if (dos_strict()) rt_fatal("dos: int 21h ah=0x%02x not answered (SW_STRICT)", ah);
  fail(c, f, 1);
}
void dos_int21_real(Cpu *c, RealRegs *r) {
  u8 ah = (u8)(r->eax >> 8);
  switch (ah) {
  case 0x30: r->eax = 0x0005; return;
  case 0x19: r->eax = (r->eax & ~0xFFu) | 2; return;
  case 0x36: r->eax = 64; r->ebx = 0xFFFF; r->ecx = 512; r->edx = 0xFFFF; return;
  case 0x44: if ((u8)r->eax == 0x08) { r->eax = 1; return; } if ((u8)r->eax == 0x09) { r->edx = 0; return; } break;
  case 0x32: case 0x1F: r->eax |= 0xFF; return;
  }
  rt_log("dos: int 21h ah=0x%02x through DPMI 0300h is not answered", ah);
  (void)c; r->flags |= 1;
}
