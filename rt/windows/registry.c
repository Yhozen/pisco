// SPDX-License-Identifier: GPL-2.0-or-later
// The registry, for Windows desktop apps: made of the values an app is given, and what the app changes. What it is
// given comes from two places, read once at the first call: the table built into the module (rt_registry, recipe.gen.c: a recipe read
// by tools/build-app.sh), then the host's SW_REGISTRY, the registry of an app image (its config: the base's
// defaults and the recipe's [registry], web/image.mjs), whose values win. SW_REGISTRY is one value a line:
// "<full key path>\t<name>\tdword\t<number>" or "<full key path>\t<name>\tsz\t<text>".
// A key exists when a value is in it or below it; every other key is missing, as on a system where nothing was
// configured (D3DX looks for HKLM\Software\Microsoft\Direct3D and carries on without it); a key's subkeys are the
// keys of the values below it. What the app writes or deletes under HKEY_CURRENT_USER is kept between runs, with its
// saves (below: "what the app changed"); its writes elsewhere last for the run. Shared by the 32- and 64-bit runtimes: an
// HKEY is pointer-sized (a 64-bit app's roots are sign-extended, 0xFFFFFFFF80000002; their low 32 bits name them).
#include <strings.h>
#include <time.h>
#include "../rt.h"

typedef struct { char *key, *name, *string; u32 number; } Value;
static Value *values; static u32 nvalues;
static pthread_mutex_t reg_lock = PTHREAD_MUTEX_INITIALIZER;
static int ieq(const char *a, const char *b) { return !strcasecmp(a, b); }
static void add(const char *key, const char *name, const char *string, u32 number) {
  for (u32 i = 0; i < nvalues; i++) if (ieq(values[i].key, key) && ieq(values[i].name, name)) { free(values[i].string); values[i].string = string ? strdup(string) : 0; values[i].number = number; return; }
  values = realloc(values, sizeof *values * (nvalues + 1));
  values[nvalues++] = (Value){strdup(key), strdup(name), string ? strdup(string) : 0, number};
}
static int take_out(const char *key, const char *name) {   // whether there was such a value
  for (u32 i = 0; i < nvalues; i++) if (ieq(values[i].key, key) && ieq(values[i].name, name)) {
    free(values[i].key); free(values[i].name); free(values[i].string);
    memmove(values + i, values + i + 1, sizeof *values * (nvalues - i - 1)); nvalues--; return 1;
  }
  return 0;
}
static void load_kept(void);
static int loaded;
static void load(void) {
  if (loaded) return; loaded = 1;
  for (u32 i = 0; i < rt_registry_count; i++) add(rt_registry[i].key, rt_registry[i].name, rt_registry[i].string, rt_registry[i].number);
  const char *e = getenv("SW_REGISTRY"); if (!e) { load_kept(); return; }
  char *text = strdup(e);
  char *rest;
  for (char *line = strtok_r(text, "\n", &rest); line; line = strtok_r(0, "\n", &rest)) {
    char *f[4] = {line, 0, 0, 0};
    for (int k = 1; k < 4 && f[k - 1]; k++) { char *t = strchr(f[k - 1], '\t'); if (t) { *t = 0; f[k] = t + 1; } }
    if (!f[3]) { rt_log("registry: SW_REGISTRY line left out (not key, name, type, value): %s", line); continue; }
    if (!strcmp(f[2], "dword")) add(f[0], f[1], 0, (u32)strtoul(f[3], 0, 0));
    else if (!strcmp(f[2], "sz")) add(f[0], f[1], f[3], 0);
    else rt_log("registry: SW_REGISTRY type %s not known (dword, sz)", f[2]);
  }
  free(text);
  load_kept();
  if (rt_trace) rt_log("registry: %u values", nvalues);
}

// A value, for the runtime itself (the version of Windows a 32-bit app is told: rt/windows-x86/kernel32_desktop.c):
// 1 with its text in `text` (a number's as decimal digits), or 0 when the key has no such value. Before the app's
// own first registry call the value is read where the values come from, the last of its name, and nothing is
// loaded: a 32-bit app's blocks are malloc's, as the registry's are, and its C runtime asks for the version before
// its first block. Loading there moved every block of an app that reads the registry later (Tag draws in the order
// of its objects' addresses, and its recorded trace moved: docs/speed.md)
static int field_is(const char *s, const char *end, const char *want) { size_t n = strlen(want); return (size_t)(end - s) == n && !strncasecmp(s, want, n); }
typedef struct { const char *key, *name, *string; size_t nkey, nname, nstring; u32 number; } Given;   // (string 0: a number)
// the next of the values the app is given (*at: 0 at first), in the order load() adds them; 0 after the last. The
// lines of SW_REGISTRY are those load() takes; the others it reports
typedef struct { u32 i; const char *line; } GivenAt;
static int given_next(GivenAt *at, Given *g) {
  if (at->i < rt_registry_count) {
    u32 i = at->i++; const char *k = rt_registry[i].key, *n = rt_registry[i].name, *t = rt_registry[i].string;
    *g = (Given){k, n, t, strlen(k), strlen(n), t ? strlen(t) : 0, rt_registry[i].number};
    return 1;
  }
  if (at->i == rt_registry_count) { at->i++; at->line = getenv("SW_REGISTRY"); }
  while (at->line && *at->line) {
    const char *l = at->line, *end = strchr(l, '\n'); if (!end) end = l + strlen(l);
    at->line = *end ? end + 1 : end;
    const char *f[4] = {l, 0, 0, 0}; int k = 1;
    for (const char *t = l; t < end && k < 4; t++) if (*t == '\t') f[k++] = t + 1;
    if (k < 4) continue;
    *g = (Given){f[0], f[1], 0, (size_t)(f[1] - 1 - f[0]), (size_t)(f[2] - 1 - f[1]), 0, 0};
    if (field_is(f[2], f[3] - 1, "dword")) { g->number = (u32)strtoul(f[3], 0, 0); return 1; }
    if (field_is(f[2], f[3] - 1, "sz")) { g->string = f[3]; g->nstring = (size_t)(end - f[3]); return 1; }
  }
  return 0;
}
static int given(const char *key, const char *name, Given *found) {   // the last of that name, which wins
  Given g; GivenAt at = {0, 0}; int any = 0;
  while (given_next(&at, &g)) if (field_is(g.key, g.key + g.nkey, key) && field_is(g.name, g.name + g.nname, name)) { *found = g; any = 1; }
  return any;
}
int rt_registry_value(const char *key, const char *name, char *text, size_t cap) {
  int found = 0; Given g;
  pthread_mutex_lock(&reg_lock);
  if (loaded) {
    for (u32 i = 0; i < nvalues && !found; i++) if (ieq(values[i].key, key) && ieq(values[i].name, name)) {
      if (values[i].string) snprintf(text, cap, "%s", values[i].string); else snprintf(text, cap, "%u", values[i].number);
      found = 1;
    }
  } else if (given(key, name, &g)) {   // (what is kept is HKEY_CURRENT_USER's: nothing the runtime asks for)
    if (g.string) snprintf(text, cap, "%.*s", (int)g.nstring, g.string); else snprintf(text, cap, "%u", g.number);
    found = 1;
  }
  pthread_mutex_unlock(&reg_lock);
  return found;
}

// ---- what the app changed (docs/spec/platforms/windows.md#the-registry) ----
// Kept: how HKEY_CURRENT_USER differs from what the app is given, found by comparing the two when it is saved. So a
// value has no mark of its own, and an app that changed nothing has the blocks it always had (above). One text file,
// saved whole by the way the app's own files go (rt/vfs.c rt_own_*): a line each,
//   set <key> <name> dword <number>  |  set <key> <name> sz <text>  |  deleted <key> <name>
// with tabs between, and a tab, line end or backslash in a field as \t \n \r \\ .
// When: a second after the last change, ten after the first at the latest; at RegFlushKey; at the process's end.
#define KEPT_FILE "registry/current-user.txt"
#define KEPT_HEAD "pisco registry 1\n"
s64 rt_own_find(const char *own, u32 *index); void rt_own_read(u32 index, void *dst);   // rt/vfs.c
void rt_own_save(const char *own, const void *data, u32 n); void rt_own_remove(const char *own);
static char kept_text[64 << 10];   // (not malloc's, whose blocks lie among a 32-bit app's; more than fits is)
static int kept_there, changed; static u64 changed_first, changed_last;   // (microseconds, change_clock's)
static int users(const char *path) { return !strncasecmp(path, "HKEY_CURRENT_USER\\", 18); }
typedef struct { char *to; size_t n, cap; } Out;
static void put(Out *o, char ch) { if (o->n < o->cap) o->to[o->n] = ch; o->n++; }
static void put_text(Out *o, const char *s) { while (*s) put(o, *s++); }
static void put_field(Out *o, const char *s, size_t n) {
  put(o, '\t');
  for (size_t i = 0; i < n; i++) { const char *e = s[i] == '\t' ? "\\t" : s[i] == '\n' ? "\\n" : s[i] == '\r' ? "\\r" : s[i] == '\\' ? "\\\\" : 0; if (e) put_text(o, e); else put(o, s[i]); }
}
static size_t kept_write(char *to, size_t cap) {   // (reg_lock held) how long the text is: 0 when nothing differs
  Out o = {to, 0, cap}; Given g; char number[16];
  put_text(&o, KEPT_HEAD); size_t head = o.n;
  for (u32 i = 0; i < nvalues; i++) {
    const Value *v = &values[i]; if (!users(v->key)) continue;
    if (given(v->key, v->name, &g) && (v->string ? g.string && strlen(v->string) == g.nstring && !memcmp(v->string, g.string, g.nstring) : !g.string && v->number == g.number)) continue;
    put_text(&o, "set"); put_field(&o, v->key, strlen(v->key)); put_field(&o, v->name, strlen(v->name));
    put_text(&o, v->string ? "\tsz" : "\tdword");
    if (!v->string) snprintf(number, sizeof number, "%u", v->number);
    const char *t = v->string ? v->string : number; put_field(&o, t, strlen(t)); put(&o, '\n');
  }
  for (GivenAt at = {0, 0}; given_next(&at, &g);) {
    if (g.nkey < 18 || strncasecmp(g.key, "HKEY_CURRENT_USER\\", 18)) continue;
    int there = 0;
    for (u32 i = 0; i < nvalues && !there; i++) there = field_is(g.key, g.key + g.nkey, values[i].key) && field_is(g.name, g.name + g.nname, values[i].name);
    if (!there) { put_text(&o, "deleted"); put_field(&o, g.key, g.nkey); put_field(&o, g.name, g.nname); put(&o, '\n'); }
  }
  return o.n == head ? 0 : o.n;
}
static void save(void) {   // (reg_lock held)
  if (!changed) return; changed = 0;
  size_t n = kept_write(kept_text, sizeof kept_text); char *t = kept_text;
  if (n > sizeof kept_text) { t = malloc(n); kept_write(t, n); }
  if (n) rt_own_save(KEPT_FILE, t, (u32)n); else if (kept_there) rt_own_remove(KEPT_FILE);
  kept_there = n != 0;
  if (rt_trace) rt_log("registry: what the app changed is kept (%u bytes)", (u32)n);
  if (t != kept_text) free(t);
}
static char *unfield(char *s) {   // a field's text in its place
  char *o = s;
  for (char *p = s; *p; p++) if (*p == '\\' && p[1]) { p++; *o++ = *p == 't' ? '\t' : *p == 'n' ? '\n' : *p == 'r' ? '\r' : *p; } else *o++ = *p;
  *o = 0; return s;
}
static void load_kept(void) {
  u32 index; s64 size = rt_own_find(KEPT_FILE, &index); if (size < 0) return;
  kept_there = 1;
  char *text = malloc((size_t)size + 1); if (size) rt_own_read(index, text); text[size] = 0;
  u32 n = 0; size_t head = strlen(KEPT_HEAD);
  if (strncmp(text, KEPT_HEAD, head)) rt_log("registry: %s is not one this runtime reads: left out", KEPT_FILE);
  else for (char *line = text + head, *next; *line; line = next) {
    next = strchr(line, '\n'); if (next) *next++ = 0; else next = line + strlen(line);
    char *f[5] = {line, 0, 0, 0, 0}; int k = 1;
    for (char *t = strchr(line, '\t'); t && k < 5; t = strchr(t + 1, '\t')) { *t = 0; f[k++] = t + 1; }
    for (int i = 1; i < k; i++) unfield(f[i]);
    if (k >= 3 && !users(f[1])) continue;
    if (k == 5 && !strcmp(f[0], "set")) { if (!strcmp(f[3], "sz")) add(f[1], f[2], f[4], 0); else add(f[1], f[2], 0, (u32)strtoul(f[4], 0, 10)); n++; }
    else if (k == 3 && !strcmp(f[0], "deleted")) { take_out(f[1], f[2]); n++; }
  }
  if (rt_trace) rt_log("registry: %u changes of earlier runs", n);
  free(text);
}
// Who saves it a second later: on the host's clock a thread of the runtime, started at the first change; on a virtual
// clock whoever moves it (rt/clock.c), so that a run does the same each time
#define SETTLED 1000000ull
#define AT_LATEST 10000000ull
static u64 change_clock(void) { if (rt_clock_virtual()) return rt_clock_virtual_us(); struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (u64)t.tv_sec * 1000000 + (u64)t.tv_nsec / 1000; }
static u64 due(void) { u64 a = changed_last + SETTLED, b = changed_first + AT_LATEST; return a < b ? a : b; }
static pthread_cond_t change_cond = PTHREAD_COND_INITIALIZER;
static void *keeper(void *arg) {
  (void)arg; pthread_mutex_lock(&reg_lock);
  for (;;) {
    if (!changed) { pthread_cond_wait(&change_cond, &reg_lock); continue; }
    u64 at = due(); if (change_clock() >= at) { save(); continue; }
    struct timespec t = {(time_t)(at / 1000000), (long)(at % 1000000) * 1000}; pthread_cond_timedwait(&change_cond, &reg_lock, &t);
  }
  return 0;
}
static void touched(const char *path) {   // (reg_lock held) the app changed something at this key
  if (!users(path)) return;
  changed_last = change_clock(); if (!changed) { changed = 1; changed_first = changed_last; }
  if (rt_clock_virtual()) return;
  static int started; if (started) { pthread_cond_signal(&change_cond); return; }
  started = 1; pthread_t t; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 128 << 10);
  if (pthread_create(&t, &a, keeper, 0)) rt_log("registry: no thread to keep it: kept at RegFlushKey and at the end"); else pthread_detach(t);
}
void rt_registry_clock_moved(void) {
  if (!__atomic_load_n(&changed, __ATOMIC_RELAXED)) return;
  pthread_mutex_lock(&reg_lock); if (changed && change_clock() >= due()) save(); pthread_mutex_unlock(&reg_lock);
}
void rt_registry_sync(void) { pthread_mutex_lock(&reg_lock); save(); pthread_mutex_unlock(&reg_lock); }   // the process's end (rt/core.c)

// keys: the predefined roots, and the handles RegOpenKey hands out (their full paths)
static const char *root_name(u32 h) {
  switch (h) { case 0x80000000u: return "HKEY_CLASSES_ROOT"; case 0x80000001u: return "HKEY_CURRENT_USER"; case 0x80000002u: return "HKEY_LOCAL_MACHINE";
               case 0x80000003u: return "HKEY_USERS"; case 0x80000005u: return "HKEY_CURRENT_CONFIG"; default: return 0; }
}
#define KEY_BASE 0x1000u
static char **keys; static u32 nkeys;
static const char *key_path(u32 h) { const char *r = root_name(h); if (r) return r; h -= KEY_BASE; return h % 4 == 0 && h / 4 < nkeys ? keys[h / 4] : 0; }
static int key_exists(const char *path) {
  size_t l = strlen(path);
  if (!strchr(path, '\\')) return 1;   // a root
  for (u32 i = 0; i < nvalues; i++) if (!strncasecmp(values[i].key, path, l) && (!values[i].key[l] || values[i].key[l] == '\\')) return 1;
  return 0;
}
// RegOpenKey(Ex)A: 0 and a handle in *out, or ERROR_FILE_NOT_FOUND (2) / ERROR_INVALID_HANDLE (6)
static u32 open_key(u32 parent, const char *sub, u64 out) {
  pthread_mutex_lock(&reg_lock); load();
  const char *base = key_path(parent); u32 err = 0;
  char path[1024];
  if (!base) err = 6;
  else {
    const char *s = sub ? sub : ""; while (*s == '\\') s++;
    snprintf(path, sizeof path, *s ? "%s\\%s" : "%s", base, s);
    size_t l = strlen(path); while (l && path[l - 1] == '\\') path[--l] = 0;
    if (!key_exists(path)) err = 2;
  }
  if (err) { if (rt_trace) rt_log("registry: no key %s", base ? path : "(bad handle)"); if (out) MP(out) = 0; pthread_mutex_unlock(&reg_lock); return err; }
  u32 k = 0; while (k < nkeys && keys[k]) k++;
  if (k == nkeys) { keys = realloc(keys, sizeof *keys * (nkeys + 1)); nkeys++; }
  keys[k] = strdup(path);
  if (rt_trace) rt_log("registry: open %s", path);
  if (out) MP(out) = KEY_BASE + 4 * k;
  pthread_mutex_unlock(&reg_lock);
  return 0;
}
IMP(advapi32, RegOpenKeyA) { RET(open_key((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : 0, ARG(2))); }
IMP(advapi32, RegOpenKeyExA) { RET(open_key((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : 0, ARG(4))); }
IMP(advapi32, RegOpenKeyExW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0; RET(open_key((u32)ARG(0), n, ARG(4))); free(n); }
// RegQueryValueExA(key, name, reserved, type*, data*, size*): REG_SZ 1, REG_DWORD 4; ERROR_MORE_DATA 234
// (the W form: the name and a string's data in UTF-16, its size in bytes with the terminator)
static u32 query_path(const char *path, const char *name, u64 type, u64 data, u64 size, int wide);
static u32 query_value(u32 key, const char *name, u64 type, u64 data, u64 size, int wide) {
  pthread_mutex_lock(&reg_lock); load();
  u32 err = query_path(key_path(key), name, type, data, size, wide);
  pthread_mutex_unlock(&reg_lock);
  return err;
}
static u32 query_path(const char *path, const char *name, u64 type, u64 data, u64 size, int wide) {   // (reg_lock held)
  u32 err = 2;
  Value *v = 0;
  for (u32 i = 0; path && i < nvalues && !v; i++) if (ieq(values[i].key, path) && ieq(values[i].name, name)) v = &values[i];
  if (!path) err = 6;
  else if (v) {
    u32 n = v->string ? ((u32)strlen(v->string) + 1) * (wide ? 2 : 1) : 4, have = size ? M32(size) : 0;
    if (type) M32(type) = v->string ? 1 : 4;
    if (data && n > have) err = 234;
    else {
      if (data && v->string && wide) { wchar16 *w = rt_widen_guest(v->string); memcpy((void *)GP(data), w, n); free(w); }
      else if (data) { if (v->string) memcpy((void *)GP(data), v->string, n); else M32(data) = v->number; }
      err = 0;
    }
    if (size) M32(size) = n;
    if (rt_trace) { if (v->string) rt_log("registry: %s\\%s = \"%s\"", path, name, v->string); else rt_log("registry: %s\\%s = %u", path, name, v->number); }
  } else if (rt_trace) rt_log("registry: no value %s\\%s", path, name);
  return err;
}
IMP(advapi32, RegQueryValueExA) { RET(query_value((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "", ARG(3), ARG(4), ARG(5), 0)); }
// a value by its key's full path, for shlwapi's functions (rt/windows-x64/desktop.c): as RegQueryValueExA answers,
// and ERROR_FILE_NOT_FOUND with *key_found 0 when the key is not there
u32 rt_registry_query(const char *path, const char *name, u64 type, u64 data, u64 size, int *key_found) {
  pthread_mutex_lock(&reg_lock); load();
  u32 err = 2; *key_found = key_exists(path);
  if (*key_found) err = query_path(path, name, type, data, size, 0);
  else if (rt_trace) rt_log("registry: no key %s", path);
  pthread_mutex_unlock(&reg_lock);
  return err;
}
IMP(advapi32, RegQueryValueExW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup(""); RET(query_value((u32)ARG(0), n, ARG(3), ARG(4), ARG(5), 1)); free(n); }
IMP(advapi32, RegCloseKey) {
  u32 h = (u32)ARG(0);
  pthread_mutex_lock(&reg_lock);
  if (!root_name(h) && h >= KEY_BASE && (h - KEY_BASE) % 4 == 0 && (h - KEY_BASE) / 4 < nkeys) { free(keys[(h - KEY_BASE) / 4]); keys[(h - KEY_BASE) / 4] = 0; }
  pthread_mutex_unlock(&reg_lock);
  RET(0);
}
// The subkeys of a key: the next part of the key of every value below it, each once, in the order Windows lists
// them (by name, case aside). The names are malloc'd, and so is the list.
static int by_name(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static u32 subkeys(const char *path, char ***out) {
  size_t l = strlen(path); char **names = 0; u32 n = 0;
  for (u32 i = 0; i < nvalues; i++) {
    const char *k = values[i].key;
    if (strncasecmp(k, path, l) || k[l] != '\\' || !k[l + 1]) continue;
    const char *s = k + l + 1, *e = strchr(s, '\\'); size_t m = e ? (size_t)(e - s) : strlen(s);
    u32 j = 0; while (j < n && !(strlen(names[j]) == m && !strncasecmp(names[j], s, m))) j++;
    if (j < n) continue;
    names = realloc(names, sizeof *names * (n + 1)); names[n++] = strndup(s, m);
  }
  if (n) qsort(names, n, sizeof *names, by_name);
  *out = names; return n;
}
static void subkeys_free(char **names, u32 n) { for (u32 i = 0; i < n; i++) free(names[i]); free(names); }
// The index-th subkey's name into (name, capacity in characters with the zero), *len its length without the zero.
// ERROR_NO_MORE_ITEMS (259) past the last, ERROR_MORE_DATA (234) when it does not fit
static u32 enum_key(u32 key, u32 index, u64 name, u32 cap, u32 *len) {
  pthread_mutex_lock(&reg_lock); load();
  const char *path = key_path(key); u32 err = 6;
  if (path) {
    char **names; u32 n = subkeys(path, &names);
    if (index >= n) err = 259;
    else { u32 m = (u32)strlen(names[index]); if (m + 1 > cap) err = 234; else { memcpy(GSTR(name), names[index], m + 1); *len = m; err = 0; } }
    subkeys_free(names, n);
  }
  pthread_mutex_unlock(&reg_lock);
  return err;
}
IMP(advapi32, RegEnumKeyA) { u32 len; RET(enum_key((u32)ARG(0), (u32)ARG(1), ARG(2), (u32)ARG(3), &len)); }   // (key, index, name, characters)
// (key, index, name, &characters, reserved, class, &class characters, &last write time): no class, no time
IMP(advapi32, RegEnumKeyExA) {
  u64 cch = ARG(3), cls = ARG(5), cch_cls = ARG(6), t = ARG(7); u32 len = 0;
  u32 err = enum_key((u32)ARG(0), (u32)ARG(1), ARG(2), cch ? M32(cch) : 0, &len);
  if (!err) { M32(cch) = len; if (cls && cch_cls && M32(cch_cls)) M8(cls) = 0; if (cch_cls) M32(cch_cls) = 0; if (t) M64(t) = 0; }
  RET(err);
}
// the value that says a key was made and holds nothing (docs/spec/platforms/windows.md, the registry): none of the app's
static int made_empty(const Value *v) { return !*v->name && !v->string && !v->number; }
// (key, index, name, &characters, reserved, &type, data, &bytes): the key's own values in the order they were given.
// ERROR_NO_MORE_ITEMS (259) past the last, ERROR_MORE_DATA (234) for a buffer too small: the name's room counts its zero
IMP(advapi32, RegEnumValueW) {
  u32 at = (u32)ARG(1), err = 259; u64 name = ARG(2), cch = ARG(3);
  if (!name || !cch) { RET(87); return; }
  pthread_mutex_lock(&reg_lock); load();
  const char *path = key_path((u32)ARG(0)); if (!path) err = 6;
  for (u32 i = 0; path && i < nvalues; i++) {
    if (!ieq(values[i].key, path) || made_empty(&values[i]) || at--) continue;
    wchar16 *w = malloc(2 * (strlen(values[i].name) + 1)); u32 n = (u32)rt_widen(values[i].name, w, strlen(values[i].name) + 1);
    if (M32(cch) < n + 1) err = 234;
    else { memcpy((void *)GP(name), w, 2ull * (n + 1)); M32(cch) = n; err = query_path(path, values[i].name, ARG(5), ARG(6), ARG(7), 1); }
    free(w); break;
  }
  pthread_mutex_unlock(&reg_lock);
  RET(err);
}
// (key, class, &class characters, reserved, &subkeys, &longest subkey, &longest class, &values, &longest value
// name, &longest value, &security descriptor bytes, &last write time): names in characters without the zero, the
// longest value in bytes
IMP(advapi32, RegQueryInfoKeyA) {
  pthread_mutex_lock(&reg_lock); load();
  const char *path = key_path((u32)ARG(0));
  if (!path) { pthread_mutex_unlock(&reg_lock); RET(6); return; }
  char **names; u32 n = subkeys(path, &names), longest = 0, nv = 0, vname = 0, vdata = 0;
  for (u32 i = 0; i < n; i++) if (strlen(names[i]) > longest) longest = (u32)strlen(names[i]);
  subkeys_free(names, n);
  for (u32 i = 0; i < nvalues; i++) if (ieq(values[i].key, path) && !made_empty(&values[i])) {
    u32 ln = (u32)strlen(values[i].name), ld = values[i].string ? (u32)strlen(values[i].string) + 1 : 4;
    nv++; if (ln > vname) vname = ln; if (ld > vdata) vdata = ld;
  }
  pthread_mutex_unlock(&reg_lock);
  if (ARG(1) && ARG(2) && M32(ARG(2))) M8(ARG(1)) = 0;
  if (ARG(2)) M32(ARG(2)) = 0;
  u64 out[] = {ARG(4), ARG(5), ARG(6), ARG(7), ARG(8), ARG(9), ARG(10)}; u32 val[] = {n, longest, 0, nv, vname, vdata, 0};
  for (int i = 0; i < 7; i++) if (out[i]) M32(out[i]) = val[i];
  if (ARG(11)) M64(ARG(11)) = 0;
  RET(0);
}

// Writes: the app reads back what it wrote, as it would; under HKEY_CURRENT_USER the next run does too (above)
// (key, subkey, &out, &disposition or 0): the key is made if missing; the disposition REG_CREATED_NEW_KEY (1) or
// REG_OPENED_EXISTING_KEY (2)
static u32 create_key(u32 key, const char *sub, u64 out, u64 disposition) {
  pthread_mutex_lock(&reg_lock); load();
  const char *base = key_path(key);
  if (!base) { pthread_mutex_unlock(&reg_lock); return 6; }
  while (*sub == '\\') sub++;
  char path[1024]; snprintf(path, sizeof path, *sub ? "%s\\%s" : "%s", base, sub);
  int had = key_exists(path);
  if (!had) { add(path, "", 0, 0); touched(path); }   // a key with its (default) value: it exists from now on
  pthread_mutex_unlock(&reg_lock);
  if (disposition) M32(disposition) = had ? 2 : 1;
  return open_key(key, sub, out);
}
IMP(advapi32, RegCreateKeyA) { RET(create_key((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "", ARG(2), 0)); }
// RegCreateKeyExA(key, subkey, reserved, class, options, access, security, &out, &disposition): the class, options,
// access and security change nothing here
IMP(advapi32, RegCreateKeyExA) { RET(create_key((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "", ARG(7), ARG(8))); }
IMP(advapi32, RegCreateKeyExW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup(""); RET(create_key((u32)ARG(0), n, ARG(7), ARG(8))); free(n); }
// (key, name, type, data; the text of a string): REG_SZ 1, REG_EXPAND_SZ 2, REG_DWORD 4
static u32 set_value(u32 key, const char *name, u32 type, const char *text, u64 data) {
  pthread_mutex_lock(&reg_lock); load();
  const char *path = key_path(key); u32 err = 0;
  if (!path) err = 6;
  else if (type == 1 || type == 2) { add(path, name, text, 0); touched(path); }
  else if (type == 4) { add(path, name, 0, M32(data)); touched(path); }
  else if (rt_trace) rt_log("registry: %s\\%s of type %u not kept", path, name, type);
  if (!err && rt_trace) rt_log("registry: set %s\\%s", path, name);
  pthread_mutex_unlock(&reg_lock); return err;
}
IMP(advapi32, RegSetValueExA) { // (key, name, reserved, type, data, size)
  u32 type = (u32)ARG(3); RET(set_value((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "", type, type == 1 || type == 2 ? GSTR(ARG(4)) : 0, ARG(4)));
}
IMP(advapi32, RegSetValueExW) {
  u32 type = (u32)ARG(3); char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup(""), *t = type == 1 || type == 2 ? rt_narrow(GWSTR(ARG(4))) : 0;
  RET(set_value((u32)ARG(0), n, type, t, ARG(4))); free(n); free(t);
}
// (key, name): the value goes, its key stays, as on Windows (here by its default value, when nothing else is left)
static u32 delete_value(u32 key, const char *name) {
  pthread_mutex_lock(&reg_lock); load();
  const char *path = key_path(key); u32 err = !path ? 6 : take_out(path, name) ? 0 : 2;
  if (!err) { if (!key_exists(path)) add(path, "", 0, 0); touched(path); }
  if (rt_trace && path) rt_log("registry: %s %s\\%s", err ? "no value to delete" : "deleted", path, name);
  pthread_mutex_unlock(&reg_lock); return err;
}
IMP(advapi32, RegDeleteValueA) { RET(delete_value((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "")); }
IMP(advapi32, RegDeleteValueW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup(""); RET(delete_value((u32)ARG(0), n)); free(n); }
// (key, subkey): the subkey goes with its values; ERROR_ACCESS_DENIED (5) while it has subkeys of its own
static u32 delete_key(u32 key, const char *sub) {
  pthread_mutex_lock(&reg_lock); load();
  const char *base = key_path(key); u32 err = 6;
  while (*sub == '\\') sub++;
  if (base) {
    char path[1024]; snprintf(path, sizeof path, *sub ? "%s\\%s" : "%s", base, sub);
    char **names; u32 n = subkeys(path, &names); subkeys_free(names, n);
    err = n || !strchr(path, '\\') ? 5 : key_exists(path) ? 0 : 2;
    if (!err) { for (u32 i = nvalues; i-- > 0;) if (ieq(values[i].key, path)) take_out(path, values[i].name); touched(path); }
    // (the key above stays when this was all there was in it)
    if (!err) { *strrchr(path, '\\') = 0; if (!key_exists(path)) add(path, "", 0, 0); }
    if (rt_trace) rt_log("registry: %s key %s\\%s", err ? "not deleted:" : "deleted", base, sub);
  }
  pthread_mutex_unlock(&reg_lock); return err;
}
IMP(advapi32, RegDeleteKeyA) { RET(delete_key((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "")); }
IMP(advapi32, RegDeleteKeyW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup(""); RET(delete_key((u32)ARG(0), n)); free(n); }
IMP(advapi32, RegFlushKey) {   // what the app changed is kept before this returns to it
  pthread_mutex_lock(&reg_lock); load();
  u32 err = key_path((u32)ARG(0)) ? 0 : 6; if (!err) save();
  pthread_mutex_unlock(&reg_lock); RET(err);
}
// (key, subkey, type, text, its length): the (default) value of the subkey, made if missing, always a string
// (REG_SZ 1); another type is ERROR_INVALID_PARAMETER
IMP(advapi32, RegSetValueA) {
  if ((u32)ARG(2) != 1) { RET(87); return; }
  pthread_mutex_lock(&reg_lock); load();
  const char *base = key_path((u32)ARG(0)), *sub = ARG(1) ? GSTR(ARG(1)) : ""; while (*sub == '\\') sub++;
  if (base) { char path[1024]; snprintf(path, sizeof path, *sub ? "%s\\%s" : "%s", base, sub); add(path, "", ARG(3) ? GSTR(ARG(3)) : "", 0); touched(path); }
  pthread_mutex_unlock(&reg_lock); RET(base ? 0 : 6);
}
