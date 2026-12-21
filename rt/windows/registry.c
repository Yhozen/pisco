// SPDX-License-Identifier: GPL-2.0-or-later
// The registry, for Windows desktop apps: read-only, made of the values an app is given. They come from two
// places, read once at the first call: the table built into the module (rt_registry, recipe.gen.c: a recipe read
// by tools/build-app.sh), then the host's SW_REGISTRY, the registry of an app image (its config: the base's
// defaults and the recipe's [registry], web/image.mjs), whose values win. SW_REGISTRY is one value a line:
// "<full key path>\t<name>\tdword\t<number>" or "<full key path>\t<name>\tsz\t<text>".
// A key exists when a value is in it or below it; every other key is missing, as on a system where nothing was
// configured (D3DX looks for HKLM\Software\Microsoft\Direct3D and carries on without it); a key's subkeys are the
// keys of the values below it. Writes are kept for the run, not on disk. Shared by the 32- and 64-bit runtimes: an
// HKEY is pointer-sized (a 64-bit app's roots are sign-extended, 0xFFFFFFFF80000002; their low 32 bits name them).
#include <strings.h>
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
static int loaded;
static void load(void) {
  if (loaded) return; loaded = 1;
  for (u32 i = 0; i < rt_registry_count; i++) add(rt_registry[i].key, rt_registry[i].name, rt_registry[i].string, rt_registry[i].number);
  const char *e = getenv("SW_REGISTRY"); if (!e) return;
  char *text = strdup(e);
  for (char *line = strtok(text, "\n"); line; line = strtok(0, "\n")) {
    char *f[4] = {line, 0, 0, 0};
    for (int k = 1; k < 4 && f[k - 1]; k++) { char *t = strchr(f[k - 1], '\t'); if (t) { *t = 0; f[k] = t + 1; } }
    if (!f[3]) { rt_log("registry: SW_REGISTRY line left out (not key, name, type, value): %s", line); continue; }
    if (!strcmp(f[2], "dword")) add(f[0], f[1], 0, (u32)strtoul(f[3], 0, 0));
    else if (!strcmp(f[2], "sz")) add(f[0], f[1], f[3], 0);
    else rt_log("registry: SW_REGISTRY type %s not known (dword, sz)", f[2]);
  }
  free(text);
  if (rt_trace) rt_log("registry: %u values", nvalues);
}

// A value, for the runtime itself (the version of Windows a 32-bit app is told: rt/windows-x86/kernel32_desktop.c):
// 1 with its text in `text` (a number's as decimal digits), or 0 when the key has no such value. Before the app's
// own first registry call the value is read where the values come from, the last of its name, and nothing is
// loaded: a 32-bit app's blocks are malloc's, as the registry's are, and its C runtime asks for the version before
// its first block. Loading there moved every block of an app that reads the registry later (Tag draws in the order
// of its objects' addresses, and its recorded trace moved: docs/speed.md)
static int field_is(const char *s, const char *end, const char *want) { size_t n = strlen(want); return (size_t)(end - s) == n && !strncasecmp(s, want, n); }
int rt_registry_value(const char *key, const char *name, char *text, size_t cap) {
  int found = 0;
  pthread_mutex_lock(&reg_lock);
  if (loaded) {
    for (u32 i = 0; i < nvalues && !found; i++) if (ieq(values[i].key, key) && ieq(values[i].name, name)) {
      if (values[i].string) snprintf(text, cap, "%s", values[i].string); else snprintf(text, cap, "%u", values[i].number);
      found = 1;
    }
  } else {
    for (u32 i = 0; i < rt_registry_count; i++) if (ieq(rt_registry[i].key, key) && ieq(rt_registry[i].name, name)) {
      if (rt_registry[i].string) snprintf(text, cap, "%s", rt_registry[i].string); else snprintf(text, cap, "%u", rt_registry[i].number);
      found = 1;
    }
    for (const char *l = getenv("SW_REGISTRY"); l && *l;) {   // (the lines load() takes; the others it reports)
      const char *end = strchr(l, '\n'); if (!end) end = l + strlen(l);
      const char *f[4] = {l, 0, 0, 0}; int k = 1;
      for (const char *t = l; t < end && k < 4; t++) if (*t == '\t') f[k++] = t + 1;
      if (k == 4 && field_is(f[0], f[1] - 1, key) && field_is(f[1], f[2] - 1, name)) {
        if (field_is(f[2], f[3] - 1, "dword")) { snprintf(text, cap, "%u", (u32)strtoul(f[3], 0, 0)); found = 1; }
        else if (field_is(f[2], f[3] - 1, "sz")) { snprintf(text, cap, "%.*s", (int)(end - f[3]), f[3]); found = 1; }
      }
      l = *end ? end + 1 : end;
    }
  }
  pthread_mutex_unlock(&reg_lock);
  return found;
}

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
  for (u32 i = 0; i < nvalues; i++) if (ieq(values[i].key, path)) {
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

// Writes: kept in this run's registry (not on disk), so the app reads back what it wrote, as it would
// (key, subkey, &out, &disposition or 0): the key is made if missing; the disposition REG_CREATED_NEW_KEY (1) or
// REG_OPENED_EXISTING_KEY (2)
static u32 create_key(u32 key, const char *sub, u64 out, u64 disposition) {
  pthread_mutex_lock(&reg_lock); load();
  const char *base = key_path(key);
  if (!base) { pthread_mutex_unlock(&reg_lock); return 6; }
  while (*sub == '\\') sub++;
  char path[1024]; snprintf(path, sizeof path, *sub ? "%s\\%s" : "%s", base, sub);
  int had = key_exists(path);
  if (!had) add(path, "", 0, 0);   // a key with its (default) value: it exists from now on
  pthread_mutex_unlock(&reg_lock);
  if (disposition) M32(disposition) = had ? 2 : 1;
  return open_key(key, sub, out);
}
IMP(advapi32, RegCreateKeyA) { RET(create_key((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "", ARG(2), 0)); }
// RegCreateKeyExA(key, subkey, reserved, class, options, access, security, &out, &disposition): the class, options,
// access and security change nothing here
IMP(advapi32, RegCreateKeyExA) { RET(create_key((u32)ARG(0), ARG(1) ? GSTR(ARG(1)) : "", ARG(7), ARG(8))); }
IMP(advapi32, RegSetValueExA) { // (key, name, reserved, type, data, size): REG_SZ 1, REG_EXPAND_SZ 2, REG_DWORD 4
  pthread_mutex_lock(&reg_lock); load();
  const char *path = key_path((u32)ARG(0)), *name = ARG(1) ? GSTR(ARG(1)) : ""; u32 type = (u32)ARG(3), err = 0;
  if (!path) err = 6;
  else if (type == 1 || type == 2) add(path, name, GSTR(ARG(4)), 0);
  else if (type == 4) add(path, name, 0, M32(ARG(4)));
  else if (rt_trace) rt_log("registry: %s\\%s of type %u not kept", path, name, type);
  if (!err && rt_trace) rt_log("registry: set %s\\%s", path, name);
  pthread_mutex_unlock(&reg_lock); RET(err);
}
