// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32's functions for .ini files (GetPrivateProfileString and the like), for a guest of either width.
#include "../rt.h"
#include "../vfs.h"

// ---- .ini files: [section], name=value, ';' starts a comment line. Names compare without case; a value loses the
// blanks around it and one pair of quotes. A name without a folder is in Windows' own, as documented. The text is
// UTF-8, or UTF-16 with its mark ----
static char *ini_name(u64 file) {
  char *n = rt_narrow(GWSTR(file)); if (strpbrk(n, "\\/:")) return n;
  char *f = malloc(strlen(n) + 16); sprintf(f, "C:\\WINDOWS\\%s", n); free(n); return f;
}
static char *ini_read(const char *name) {   // the whole file as text, or an empty one
  u32 e; VFile *f = vfs_open(name, 0x80000000u, 3, &e); if (!f || vfs_is_dir(f)) { if (f) vfs_close(f); return calloc(1, 1); }
  u64 n = vfs_size(f); u8 *b = calloc(1, n + 4); s64 got = vfs_read(f, b, n); vfs_close(f); if (got < 0) got = 0;
  memset(b + got, 0, (size_t)(n - (u64)got));
  if (got >= 2 && b[0] == 0xFF && b[1] == 0xFE) { char *t = rt_narrow((const wchar16 *)(b + 2)); free(b); return t; }
  if (got >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) memmove(b, b + 3, (size_t)got - 2);
  return (char *)b;
}
typedef struct { const char *at, *end, *next; } IniLine;   // a line without the blanks around it
static int ini_line(const char *t, IniLine *l) {
  if (!*t) return 0;
  const char *e = t + strcspn(t, "\r\n"); l->next = e + (*e == '\r' && e[1] == '\n' ? 2 : *e != 0);   // (an empty line is one too: it is written back)
  while (t < e && (*t == ' ' || *t == '\t')) t++;
  while (e > t && (e[-1] == ' ' || e[-1] == '\t')) e--;
  l->at = t; l->end = e; return 1;
}
static int ini_section(const IniLine *l, const char **a, size_t *n) {
  if (l->at == l->end || *l->at != '[') return 0;
  const char *e = memchr(l->at, ']', (size_t)(l->end - l->at)); if (!e) e = l->end;
  *a = l->at + 1; *n = (size_t)(e - *a); return 1;
}
static int same(const char *a, size_t n, const char *b) { return strlen(b) == n && !strncasecmp(a, b, n); }
static int ini_pair(const IniLine *l, const char **name, size_t *n, const char **value) {
  const char *q = memchr(l->at, '=', (size_t)(l->end - l->at)); if (!q || *l->at == ';') return 0;
  const char *e = q; while (e > l->at && (e[-1] == ' ' || e[-1] == '\t')) e--;
  *name = l->at; *n = (size_t)(e - l->at); q++; while (q < l->end && (*q == ' ' || *q == '\t')) q++; *value = q; return 1;
}
// the value of a name in a section, malloc'd, or 0; with no name every name of the section, with no section every section,
// each with its zero, `*list` their length in all
static char *ini_value(const char *file, const char *section, const char *name, size_t *list) {
  char *t = ini_read(file), *r = 0; size_t used = 0; int in = 0; IniLine l;
  if (!section || !name) r = calloc(1, strlen(t) + 2);
  for (const char *p = t; ini_line(p, &l); p = l.next) {
    const char *a, *v; size_t n;
    if (ini_section(&l, &a, &n)) { if (!section) { memcpy(r + used, a, n); used += n + 1; } in = section && same(a, n, section); continue; }
    if (!in || !ini_pair(&l, &a, &n, &v)) continue;
    if (!name) { memcpy(r + used, a, n); used += n + 1; continue; }
    if (!same(a, n, name)) continue;
    size_t k = (size_t)(l.end - v); if (k >= 2 && (*v == '"' || *v == '\'') && v[k - 1] == *v) { v++; k -= 2; }
    r = calloc(1, k + 1); memcpy(r, v, k); break;
  }
  if (list) *list = used;
  free(t); return r;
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
