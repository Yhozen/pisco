// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32's functions for .ini files (GetPrivateProfileString and the like), for a guest of either width.
#include "ini.h"

// a name without a folder is in Windows' own, as documented
static char *ini_name(u64 file) {
  char *n = rt_narrow(GWSTR(file)); if (strpbrk(n, "\\/:")) return n;
  char *f = malloc(strlen(n) + 16); sprintf(f, "C:\\WINDOWS\\%s", n); free(n); return f;
}
// (section, name, default, buffer, characters, file): the characters copied, the zero at the end not counted (each name's in a
// list is). A value that does not fit is cut and size - 1; a list that does not fit ends in two zeros and is size - 2
IMP(kernel32, GetPrivateProfileStringW) {
  char *s = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : 0, *k = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0, *f = ARG(5) ? ini_name(ARG(5)) : strdup("C:\\WINDOWS\\win.ini");
  u64 out = ARG(3); u32 cap = (u32)ARG(4), n = 0; size_t used = 0; char *v = ini_value(f, s, k, &used);
  if (!out || !cap) { free(s); free(k); free(f); free(v); RET(0); return; }
  if (!s || !k) {
    for (size_t i = 0; i < used && n + 2 < cap;) { wchar16 w[1024]; u32 l = (u32)rt_widen(v + i, w, 1024); for (u32 j = 0; j <= l && n + 2 < cap; j++) M16(out + 2ull * n++) = w[j]; i += strlen(v + i) + 1; }
    M16(out + 2ull * n) = 0; if (n + 1 < cap) M16(out + 2ull * n + 2) = 0;
  } else {
    if (!v) { v = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : strdup(""); size_t l = strlen(v); while (l && v[l - 1] == ' ') v[--l] = 0; }
    wchar16 *w = malloc(2 * (strlen(v) + 1)); u32 l = (u32)rt_widen(v, w, strlen(v) + 1);
    n = l < cap ? l : cap - 1; memcpy((void *)GP(out), w, 2ull * n); M16(out + 2ull * n) = 0; free(w);
  }
  free(s); free(k); free(f); free(v); RET(n);
}
IMP(kernel32, GetPrivateProfileIntW) { // (section, name, default, file): decimal, or hexadecimal after 0x
  char *s = rt_narrow(GWSTR(ARG(0))), *k = rt_narrow(GWSTR(ARG(1))), *f = ini_name(ARG(3)), *v = ini_value(f, s, k, 0);
  RET(v ? (u32)strtoll(v, 0, !strncasecmp(v, "0x", 2) ? 16 : 10) : (u32)ARG(2)); free(s); free(k); free(f); free(v);
}
// (section, name or 0 for the whole section, value or 0 to take the name out, file): the file written again in UTF-8
IMP(kernel32, WritePrivateProfileStringW) {
  if (!ARG(0)) { RET(0); return; }   // (all 0: Windows 9x's "write the cache out")
  char *s = rt_narrow(GWSTR(ARG(0))), *k = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0, *v = k && ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0, *f = ini_name(ARG(3)), *t = ini_read(f);
  char *o = malloc(strlen(t) * 2 + strlen(s) + (k ? strlen(k) : 0) + (v ? strlen(v) : 0) + 32); size_t n = 0; int in = 0, done = !v; IniLine l;
#define PAIR() (n += (size_t)sprintf(o + n, "%s=%s\r\n", k, v), done = 1)
  for (const char *p = t; ini_line(p, &l); p = l.next) {
    const char *a, *b; size_t z;
    if (ini_section(&l, &a, &z)) { if (in && !done) PAIR(); in = same(a, z, s); if (in && !k) continue; }
    else if (in && !k) continue;
    else if (in && ini_pair(&l, &a, &z, &b) && same(a, z, k)) { if (!done) PAIR(); continue; }
    memcpy(o + n, l.at, (size_t)(l.end - l.at)); n += (size_t)(l.end - l.at); o[n++] = '\r'; o[n++] = '\n';
  }
  if (!done) { if (!in) n += (size_t)sprintf(o + n, "[%s]\r\n", s); PAIR(); }
#undef PAIR
  u32 e = 0; VFile *w = vfs_open(f, 0x40000000u, 2, &e); int ok = 0;
  if (w) { ok = !n || vfs_write(w, o, n) == (s64)n; e = 0; vfs_close(w); }
  if (!ok) SET_LAST_ERROR(e ? e : 112);
  free(s); free(k); free(v); free(f); free(t); free(o); RET(ok);
}
