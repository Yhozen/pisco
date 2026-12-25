// SPDX-License-Identifier: GPL-2.0-or-later
// .ini files, for the profile functions of kernel32 (rt/windows-x64/system.c, rt/windows-x86/kernel32_desktop.c):
// [section], name=value, ';' starts a comment line. Names compare without case; a value loses the blanks around it and
// one pair of quotes. The text is UTF-8, or UTF-16 with its mark, or the bytes of an ANSI app as they are.
#pragma once
#include <strings.h>
#include "../rt.h"
#include "../vfs.h"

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
