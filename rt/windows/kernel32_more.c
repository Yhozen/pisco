// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32's small functions both Windows desktop runtimes answer the same way (moved from the 32-bit runtime's
// kernel32_desktop.c when 64-bit apps asked for them: Microsoft's d3dcompiler_47.dll).
#include <strings.h>
#include "../rt.h"
#include "../vfs.h"

static void put_wide(u64 to, const char *s, u32 max) { u32 i = 0; for (; s[i] && i + 1 < max; i++) M16(to + 2 * i) = (u8)s[i]; M16(to + 2 * i) = 0; }

// A private heap is the process heap under another name: HeapAlloc and HeapFree take any heap handle
IMP(kernel32, HeapCreate) { RET((uptr)calloc(1, 64)); }
IMP(kernel32, HeapDestroy) { RET(1); }
IMP(kernel32, lstrcmpiA) { int r = strcasecmp(GSTR(ARG(0)), GSTR(ARG(1))); RET((u32)(r < 0 ? -1 : r > 0)); }
// (text, out, characters): no variables are set, so the text is copied as it is; the length with its terminator
IMP(kernel32, ExpandEnvironmentStringsA) {
  const char *s = GSTR(ARG(0)); u32 need = (u32)strlen(s) + 1;
  if (ARG(1) && (u32)ARG(2) >= need) memcpy(GSTR(ARG(1)), s, need);
  RET(need);
}
IMP(kernel32, ExpandEnvironmentStringsW) {
  u64 s = ARG(0); u32 need = 1; while (M16(s + 2ull * (need - 1))) need++;
  if (ARG(1) && (u32)ARG(2) >= need) memcpy((void *)GP(ARG(1)), (void *)GP(s), 2ull * need);
  RET(need);
}

// ---- moved from the 64-bit runtime's desktop.c when a 32-bit app asked for them (BioShock Remastered) ----
// (frames to skip, frames, buffer, hash): the lifted code keeps no frames to walk: none captured
IMP(kernel32, RtlCaptureStackBackTrace) { if (ARG(3)) M32(ARG(3)) = 0; RET(0); }
// (buffer, &size): the machine's name, "PISCO"; the size without the zero
IMP(kernel32, GetComputerNameA) { u32 n = M32(ARG(1)); if (n < 6) { M32(ARG(1)) = 6; SET_LAST_ERROR(111); RET(0); return; } strcpy(GSTR(ARG(0)), "PISCO"); M32(ARG(1)) = 5; RET(1); }
IMP(kernel32, GetComputerNameW) { u32 n = M32(ARG(1)); if (n < 6) { M32(ARG(1)) = 6; SET_LAST_ERROR(111); RET(0); return; } put_wide(ARG(0), "PISCO", 6); M32(ARG(1)) = 5; RET(1); }
// SYSTEMTIME (year, month, weekday, day, hour, minute, second, ms; 16-bit each) to a FILETIME (100 ns since 1601)
IMP(kernel32, SystemTimeToFileTime) {
  u64 st = ARG(0); s64 y = M16(st), m = M16(st + 2), d = M16(st + 6);
  static const u8 month_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;   // a day its month does not have is refused (30 February)
  if (m < 1 || m > 12 || d < 1 || d > month_days[m - 1] + (m == 2 && leap) || M16(st + 8) > 23 || M16(st + 10) > 59 || M16(st + 12) > 59 || M16(st + 14) > 999 || y < 1601) { SET_LAST_ERROR(87); RET(0); return; }
  y -= m <= 2; s64 era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  s64 days = era * 146097 + doe - 719468;   // days since 1970-01-01
  s64 s = days * 86400 + M16(st + 8) * 3600 + M16(st + 10) * 60 + M16(st + 12);
  M64(ARG(1)) = (u64)(s * 10000000 + (s64)M16(st + 14) * 10000 + 116444736000000000ll); RET(1);
}
// (root): DRIVE_FIXED (3) for C: (the current drive, when there is no root) and any other drive the app's file system
// has (S: for saves), DRIVE_NO_ROOT_DIR (1) for the others
IMP(kernel32, GetDriveTypeW) {
  u16 d = ARG(0) && M16(ARG(0)) ? M16(ARG(0)) : 'C'; char root[4] = {(char)(d < 128 ? d : '?'), ':', '\\', 0};
  RET(d == 'C' || d == 'c' || vfs_stat(root, 0) == 2 ? 3 : 1);
}

// ---- lstr*: kernel32's own string functions. A null pointer is an empty string to them (lstrlen answers 0) ----
IMP(kernel32, lstrlenA) { RET(ARG(0) ? strlen(GSTR(ARG(0))) : 0); }
IMP(kernel32, lstrlenW) { u64 s = ARG(0); u32 n = 0; if (s) while (M16(s + 2ull * n)) n++; RET(n); }
// (to, from, size): at most size - 1 characters and a zero; a size of 0 or less writes nothing. 0 when a pointer is null
IMP(kernel32, lstrcpynA) {
  u64 to = ARG(0), from = ARG(1); s32 n = (s32)ARG(2); if (!to || !from) { RET(0); return; }
  if (n > 0) { s32 i = 0; for (u8 ch; i < n - 1 && (ch = M8(from + i)); i++) M8(to + i) = ch; M8(to + i) = 0; }
  RET(to);
}
// lstrcmp compares as CompareString does with the user's locale and no flags (a word sort). Here, for the letters
// of ASCII: by the letter first, and between two strings that differ only in case the one whose first such letter
// is the small one is less ("a" < "A" < "b", as Windows orders them); every other character by its code. Not
// done: a word sort's hyphen and apostrophe (which it weighs last), and letters outside ASCII.
static int lstr_order(const u16 *a, const u16 *b) {
  int tie = 0;
  for (size_t i = 0;; i++) {
    u16 x = a[i], y = b[i];
    u16 fx = x >= 'A' && x <= 'Z' ? (u16)(x + 32) : x, fy = y >= 'A' && y <= 'Z' ? (u16)(y + 32) : y;
    if (fx != fy) return fx < fy ? -1 : 1;
    if (!x) return tie;
    if (!tie && x != y) tie = x > y ? -1 : 1;   // the same letter: the small one (the greater code) first
  }
}
static u16 *lstr_w(u64 s, int wide) {
  size_t n = 0; if (s) while (wide ? M16(s + 2 * n) : M8(s + n)) n++;
  u16 *w = malloc(2 * (n + 1)); for (size_t i = 0; i < n; i++) w[i] = wide ? M16(s + 2 * i) : M8(s + i); w[n] = 0; return w;
}
static void lstr_compare(Cpu *c, int wide) { u16 *a = lstr_w(ARG(0), wide), *b = lstr_w(ARG(1), wide); int r = lstr_order(a, b); free(a); free(b); RET((u32)r); }
IMP(kernel32, lstrcmpA) { lstr_compare(c, 0); }
IMP(kernel32, lstrcmpW) { lstr_compare(c, 1); }
// (FILETIME *local, FILETIME *utc): with the offset of now, whatever the date, as FileTimeToLocalFileTime (rt/zone.c)
IMP(kernel32, LocalFileTimeToFileTime) { M64(ARG(1)) = M64(ARG(0)) + (s64)rt_zone_bias_now() * 600000000; RET(1); }
// The system's language: US English (0x0409), as GetUserDefaultLCID's (locale.c)
IMP(kernel32, GetSystemDefaultLangID) { RET(0x0409); }
// ---- global atoms: a number (0xC000 and up) for a name, counted; the names compare without case. An integer atom
// ("#123", or a pointer below 0x10000) is its own number and is not kept. ----
static struct { char name[64]; u32 refs; } atoms[64];
static pthread_mutex_t atom_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 atom_add(const char *n) {
  if (n[0] == '#') { u32 v = (u32)strtoul(n + 1, 0, 10); return v && v < 0xC000 ? v : 0; }
  u32 a = 0; int free_one = -1;
  pthread_mutex_lock(&atom_lock);
  for (int i = 0; i < 64 && !a; i++) { if (!atoms[i].refs) { if (free_one < 0) free_one = i; } else if (!strcasecmp(atoms[i].name, n)) { atoms[i].refs++; a = 0xC000 + (u32)i; } }
  if (!a && free_one >= 0 && strlen(n) < sizeof atoms[0].name && n[0]) { strcpy(atoms[free_one].name, n); atoms[free_one].refs = 1; a = 0xC000 + (u32)free_one; }
  pthread_mutex_unlock(&atom_lock);
  return a;
}
IMP(kernel32, GlobalAddAtomA) { u64 p = ARG(0); if (p < 0x10000) { RET(p < 0xC000 ? p : 0); return; } u32 a = atom_add(GSTR(p)); if (!a) SET_LAST_ERROR(87); RET(a); }
IMP(kernel32, GlobalAddAtomW) {
  u64 p = ARG(0); if (p < 0x10000) { RET(p < 0xC000 ? p : 0); return; }
  char n[64]; u32 i = 0; for (; i < 63 && M16(p + 2 * i); i++) { u16 ch = M16(p + 2 * i); n[i] = ch < 256 ? (char)ch : '?'; } n[i] = 0;
  u32 a = M16(p + 2 * i) ? 0 : atom_add(n); if (!a) SET_LAST_ERROR(87); RET(a);
}
// (atom): 0 when it is done, the atom itself when there is no such atom
IMP(kernel32, GlobalDeleteAtom) {
  u32 a = (u32)ARG(0) & 0xFFFF; if (a < 0xC000) { RET(0); return; }
  pthread_mutex_lock(&atom_lock);
  int ok = a - 0xC000 < 64 && atoms[a - 0xC000].refs; if (ok) atoms[a - 0xC000].refs--;
  pthread_mutex_unlock(&atom_lock);
  if (!ok) SET_LAST_ERROR(6);
  RET(ok ? 0 : a);
}
// (thread, processor): the processor the thread had as its ideal one before: the first
IMP(kernel32, SetThreadIdealProcessor) { RET(0); }
// OpenFile(name, OFSTRUCT *, style): only OF_EXIST (0x4000) is answered; OFSTRUCT: cBytes, fFixedDisk, nErrCode, 2 reserved, szPathName
IMP(kernel32, OpenFile) {
  u64 of = ARG(1); u32 style = (u32)ARG(2), err = 0;
  if (!(style & 0x4000)) { rt_log("kernel32: OpenFile %s with style 0x%x: only OF_EXIST is answered", GSTR(ARG(0)), style); SET_LAST_ERROR(2); RET(0xFFFFFFFFu); return; }
  VFile *f = vfs_open(GSTR(ARG(0)), 0x80000000u, 3, &err);
  if (of) { memset((void *)GP(of), 0, 136); M8(of) = 136; M8(of + 1) = 1; strncpy(GSTR(of + 8), GSTR(ARG(0)), 127); M16(of + 2) = f ? 0 : 2; }
  if (!f) { SET_LAST_ERROR(2); RET(0xFFFFFFFFu); return; }
  vfs_close(f); RET(1);
}

// (a, b, c): a * b / c to the nearest whole number, halves away from zero; -1 for a division by 0 or a result that does not fit
IMP(kernel32, MulDiv) {
  s64 v = (s64)(s32)ARG(0) * (s32)ARG(1), d = (s32)ARG(2);
  if (!d) { RET(0xFFFFFFFFu); return; }
  if (d < 0) { v = -v; d = -d; }
  s64 r = (v < 0 ? v - d / 2 : v + d / 2) / d; RET(r != (s32)r ? 0xFFFFFFFFu : (u32)(s32)r);
}
