// SPDX-License-Identifier: GPL-2.0-or-later
// The app's file system. Console paths map to mounts:
//   G:\ GAME:\ D:\ C:\title\ and relative paths -> "game": the title's folder, read-only, read through the host;
//   S:\ -> "pls" (persistent local storage), T:\ -> "temp", any other drive -> "<letter>".
// The rest of C:\ is read through the host too when the app runs from an image: its file layers make the drive
// (web/image.mjs; C:\WINDOWS comes from the base). The title's folder is reached as C:\title.
// Writes go to an in-memory overlay (a copy of the file is made on first write); deletes leave a whiteout;
// listings merge the overlay with the folder. Nothing in the app's folder is ever changed.
// What persists (the host keeps it between runs, below): S:\ for every app; for a Windows desktop app
// (the desktop runtimes' glue.c set vfs_writable_game) also what it writes in its own folder, the top layer over its files
// (Narbacular Drop's system.opt), and under its user's folders, where a game keeps its saves and settings
// (user_folder below; not their Temp): the files it changed or made there, whole. A file it deletes there is gone from
// what is kept; a file of the image it deletes is not recorded, and is there again in the next run.
#include <ctype.h>
#include <stdint.h>
#include <time.h>
#include "rt.h"
#include "vfs.h"
static const char *static_mount(const char *d);

HOST("stat") s64 host_stat(const char *name, u32 len);                        // size, -1 missing, -2 directory
HOST("mtime") s64 host_mtime(const char *name, u32 len);                      // a file's time, seconds since 1970: 0 none (a folder, a file of no zip), -1 missing
HOST("list") u32 host_list(const char *name, u32 len, char *buf, u32 cap);   // "name\n" lines, directories end in '/'
// persistent local storage (S:\, mount "pls") and the rest of what persists (above) survive the app: the host
// keeps the files (OPFS in the browser, a folder in Node). It names them at the start, with their sizes; a kept
// file's bytes stay with the host and are read from it as the app reads them (store_read_at), and are copied into
// the app's memory only when the app opens the file for writing or renames it (store_read): a game's twenty saves
// are not in a 32-bit program's memory because they are listed. Every change is sent back: a file whole when it is
// closed or renamed, and at the process's end the ones still open.
HOST("store_info") s64 host_store_info(u32 index, char *name, u32 cap);          // size of stored file `index` and its path, -1 after the last
HOST("store_read") void host_store_read(u32 index, void *dst);
HOST("store_read_at") u32 host_store_read_at(u32 index, u64 offset, u32 len, void *dst);   // `len` bytes of stored file `index` from `offset`; how many there were
HOST("store_time") s64 host_store_time(u32 index);                               // when the host stored file `index`, milliseconds since 1970; 0 when it does not know
HOST("store_save") void host_store_save(const char *name, u32 len, const void *data, u32 n);
HOST("store_remove") void host_store_remove(const char *name, u32 len);

// kept: 1 + the index of the host's kept file whose bytes this file still is: they are with the host, not in `data`
// (`kept` is last, in the 4 bytes a 32-bit Node ended with unused: the runtime's blocks lie among a 32-bit app's, so a
// larger one moves the app's, and Tag's recorded trace depends on where its blocks are: rt/process.c)
typedef struct Node { char *path; int dir, gone; u8 *data; u64 size, cap; u64 mtime; struct Node *next; u32 kept; } Node;
#define BUCKETS 4096
static Node *nodes[BUCKETS];
static pthread_mutex_t vfs_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 hash(const char *s) { u32 h = 2166136261u; while (*s) h = (h ^ (u8)*s++) * 16777619u; return h % BUCKETS; }
static Node *node_raw(const char *p) { for (Node *n = nodes[hash(p)]; n; n = n->next) if (!strcmp(n->path, p)) return n; return 0; }
static Node *node_new(const char *p);
__attribute__((weak)) const int vfs_writable_game = 0;   // rt/windows-x86/glue.c and rt/windows-x64/glue.c: 1
// A Windows program's folders for its user, as the shell and the environment name them: C:\Documents and Settings
// (player, All Users) on base/windows-x86 (rt/windows-x86/shell32.c, kernel32_desktop.c), C:\Users and C:\ProgramData
// on base/windows-x64 (rt/windows-x64/desktop.c). A profile's Temp folder is not one: what is written there is for
// one run. (p is vfs_path's: lower case.)
static int user_folder(const char *p) {
  static const char *const roots[] = {"c/documents and settings/", "c/users/", "c/programdata/"};
  for (size_t i = 0; i < sizeof roots / sizeof roots[0]; i++)
    if (!strncmp(p, roots[i], strlen(roots[i]))) return !strstr(p, "/local settings/temp/") && !strstr(p, "/appdata/local/temp/");
  return 0;
}
static int persistent(const char *p) { return !strncmp(p, "pls/", 4) || (vfs_writable_game && (!strncmp(p, "game/", 5) || user_folder(p))); }
static int store_loaded;
static void store_load(void) {
  if (store_loaded) return;
  store_loaded = 1;
  char name[1024];
  for (u32 i = 0;; i++) {
    s64 size = host_store_info(i, name, sizeof name);
    if (size < 0) break;
    if (!persistent(name)) continue;
    for (char *sl = strchr(strchr(name, '/') + 1, '/'); sl; sl = strchr(sl + 1, '/')) { *sl = 0; Node *d = node_new(name); d->dir = 1; d->gone = 0; *sl = '/'; }
    Node *n = node_new(name); n->dir = 0; n->gone = 0; n->size = (u64)size; n->kept = i + 1;
    // its time: when the host stored it, which is when the app closed or renamed it (a game compares its settings
    // file's time with its defaults' and calls an older one out of date); a host that does not know gives the time of a
    // file of no time
    s64 ms = host_store_time(i); n->mtime = ms > 0 ? (u64)ms * 10000ull + 116444736000000000ull : 132000000000000000ull;
  }
}
// a kept file's bytes, copied into the app's memory: it is about to be written or renamed
static void in_memory(Node *n) {
  if (!n->kept) return;
  if (rt_trace) rt_log("vfs: %s is copied into memory (%llu bytes)", n->path, n->size);
  n->data = malloc((size_t)n->size + 1); n->cap = n->size + 1;
  if (n->size) host_store_read(n->kept - 1, n->data);
  n->kept = 0;
}
static Node *node(const char *p) { store_load(); return node_raw(p); }
static Node *node_new(const char *p) { Node *n = node_raw(p); if (n) return n; n = calloc(1, sizeof *n); n->path = strdup(p); u32 h = hash(p); n->next = nodes[h]; nodes[h] = n; return n; }
static u64 now_ft(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (u64)t.tv_sec * 10000000 + (u64)t.tv_nsec / 100 + 116444736000000000ull; }
static const char *game_rel(const char *p, char *buf, size_t cap);
// the time the host gives a file of the app's folder or the drive, as a FILETIME; 0 when it has none
static u64 host_ft(const char *p) {
  char gb[1100]; const char *g = game_rel(p, gb, sizeof gb); if (!g) return 0;
  s64 s = host_mtime(g, (u32)strlen(g));
  return s > 0 ? (u64)s * 10000000ull + 116444736000000000ull : 0;
}

// ---- the current folder: C:\title (the app's own) until the app changes it (SetCurrentDirectory, _chdir); relative
// names start there ----
static char cwd_name[1024] = "C:\\title", cwd_path[1024]; static int cwd_moved;   // as the app sees it; as vfs_path's; whether it was changed
static pthread_mutex_t cwd_lock = PTHREAD_MUTEX_INITIALIZER;
void vfs_cwd(char *out, size_t cap) { pthread_mutex_lock(&cwd_lock); snprintf(out, cap, "%s", cwd_name); pthread_mutex_unlock(&cwd_lock); }
// A name in full: a relative one from the current folder, one that starts with a separator from its drive, with
// "\\" between the parts and no "." or "..". Its letters' case stays. As in vfs_path, nothing is above C:\title there
void vfs_full(const char *in, char *out, size_t cap) {
  char tmp[2300], cwd[1024]; vfs_cwd(cwd, sizeof cwd);
  int unc = (in[0] == '\\' || in[0] == '/') && (in[1] == '\\' || in[1] == '/');
  const char *colon = strchr(in, ':'), *sep = strpbrk(in, "\\/");
  if (unc) { snprintf(out, cap, "%s", in); for (char *p = out; *p; p++) if (*p == '/') *p = '\\'; return; }
  int drive_only = colon == in + 1 && in[2] != '\\' && in[2] != '/';   // "C:name": from the drive's current folder, which only one drive has
  if (drive_only && tolower((u8)in[0]) == tolower((u8)cwd[0])) snprintf(tmp, sizeof tmp, "%s\\%s", cwd, in + 2);
  else if (colon && (!sep || colon < sep)) snprintf(tmp, sizeof tmp, "%s", in);
  else if (in[0] == '\\' || in[0] == '/') snprintf(tmp, sizeof tmp, "%.2s%s", cwd, in);
  else snprintf(tmp, sizeof tmp, "%s\\%s", cwd, in);
  char *s = strchr(tmp, ':') + 1; size_t n = (size_t)(s - tmp), drive;
  if (n >= cap) { if (cap) *out = 0; return; }
  memcpy(out, tmp, n); out[n] = 0; drive = n;
  size_t len = strlen(s); int folder = len && (s[len - 1] == '\\' || s[len - 1] == '/');   // (a separator at the end stays)
  while (*s) {
    while (*s == '\\' || *s == '/') s++;
    size_t l = strcspn(s, "\\/"); if (!l) break;
    if (l == 1 && s[0] == '.') {}
    else if (l == 2 && s[0] == '.' && s[1] == '.') { char *b = strrchr(out + drive, '\\'); if (b && strcasecmp(out, "C:\\title")) { *b = 0; n = (size_t)(b - out); } }
    else { if (n + 1 + l + 1 >= cap) break; out[n++] = '\\'; memcpy(out + n, s, l); n += l; out[n] = 0; }
    s += l;
  }
  if ((n == drive || folder) && n + 1 < cap) { out[n++] = '\\'; out[n] = 0; }
}

// ---- paths: "mount/a/b", lower case, '/' separated, no "." or ".." ----
int vfs_path(const char *in, char *out, size_t cap) {
  char tmp[1024]; size_t n = 0;
  const char *p = in;
  const char *mount = "game";
  if (!strncmp(p, "\\\\?\\", 4) || !strncmp(p, "\\\\.\\", 4)) p += 4;
  const char *colon = strchr(p, ':'), *sep = strpbrk(p, "\\/");
  if (colon == p + 1 && (p[0] == 'C' || p[0] == 'c') && p[2] != '\\' && p[2] != '/' && (cwd_name[0] == 'C' || cwd_name[0] == 'c')) { p += 2; colon = 0; }   // "C:name": from the current folder
  if (colon && (!sep || colon < sep) && colon - p <= 8) {
    size_t dl = (size_t)(colon - p);
    char d[16]; for (size_t i = 0; i < dl; i++) d[i] = (char)tolower((u8)p[i]); d[dl] = 0;
    p = colon + 1;
    if (!strcmp(d, "g") || !strcmp(d, "game") || !strcmp(d, "d")) mount = "game";
    else if (!strcmp(d, "s")) mount = "pls";
    else if (!strcmp(d, "t")) mount = "temp";
    else if (!strcmp(d, "c") && (p[0] == '\\' || p[0] == '/') && !strncasecmp(p + 1, "title", 5) && (!p[6] || p[6] == '\\' || p[6] == '/')) { p += 6; mount = "game"; }
    else mount = dl == 1 ? static_mount(d) : "game";
    n = (size_t)snprintf(tmp, sizeof tmp, "%s", mount);
  } else if (__atomic_load_n(&cwd_moved, __ATOMIC_ACQUIRE) && *p != '\\' && *p != '/') {
    pthread_mutex_lock(&cwd_lock); n = (size_t)snprintf(tmp, sizeof tmp, "%s", cwd_path); pthread_mutex_unlock(&cwd_lock);
  } else n = (size_t)snprintf(tmp, sizeof tmp, "%s", mount);
  // components
  const char *s = p;
  while (*s) {
    while (*s == '\\' || *s == '/') s++;
    if (!*s) break;
    const char *e = s; while (*e && *e != '\\' && *e != '/') e++;
    size_t l = (size_t)(e - s);
    if (l == 1 && s[0] == '.') { s = e; continue; }
    if (l == 2 && s[0] == '.' && s[1] == '.') { char *slash = strrchr(tmp, '/'); if (slash) { *slash = 0; n = (size_t)(slash - tmp); } s = e; continue; }
    if (n + 1 + l >= sizeof tmp) return 0;
    tmp[n++] = '/';
    for (size_t i = 0; i < l; i++) tmp[n++] = (char)tolower((u8)s[i]);
    // trailing dots and spaces are dropped, as Windows does
    while (n > 0 && (tmp[n - 1] == '.' || tmp[n - 1] == ' ') && tmp[n - 2] != '/') n--;
    tmp[n] = 0;
    s = e;
  }
  // a Windows app from an image (SW_EXE, its exe's path on C:): its folder there is the title's folder, by either name
  const char *td = vfs_title_dir();
  if (td && !strncmp(tmp, "c/", 2)) { size_t tl = strlen(td); if (!strncmp(tmp + 2, td, tl) && (!tmp[2 + tl] || tmp[2 + tl] == '/')) { memmove(tmp + 4, tmp + 2 + tl, n - 2 - tl + 1); memcpy(tmp, "game", 4); n = n - 2 - tl + 4; } }
  if (n >= cap) return 0;
  memcpy(out, tmp, n + 1);
  return 1;
}
// The folder of a Windows app's exe on C: (SW_EXE 'C:\ezEngine\Bin\x.exe' -> "ezengine/bin"), or 0: lower case, as vfs_path's
const char *vfs_title_dir(void) {
  static char dir[512]; static int done;
  if (!done) {
    const char *e = getenv("SW_EXE"); const char *slash = e ? strrchr(e, '\\') : 0;
    if (e && (e[0] == 'C' || e[0] == 'c') && e[1] == ':' && e[2] == '\\' && slash > e + 2 && (size_t)(slash - e) < sizeof dir) {
      size_t k = 0; for (const char *q = e + 3; q < slash; q++) dir[k++] = *q == '\\' ? '/' : (char)tolower((u8)*q); dir[k] = 0;
    }
    done = 1;
  }
  return dir[0] ? dir : 0;
}
static const char *static_mount(const char *d) {
  static char names[26][4];
  int k = d[0] - 'a'; if (k < 0 || k >= 26) k = 25;
  names[k][0] = (char)('a' + k); names[k][1] = 0;
  return names[k];
}
// what the host is asked for: a path in the app's folder ("game/a/b" -> "a/b"), or on the C: drive of an app image
// ("c/windows/win.ini" -> "c:/windows/win.ini": the image's file layers, web/image.mjs; a host with no image has no
// such files). Other mounts are the overlay's alone. `buf` holds the name when it has to be made.
static const char *game_rel(const char *p, char *buf, size_t cap) {
  if (!strncmp(p, "game/", 5)) return p + 5;
  if (!strcmp(p, "game")) return "";
  if (p[0] == 'c' && (!p[1] || p[1] == '/')) { snprintf(buf, cap, "c:%s", p + 1); return buf; }
  return 0;
}

// what is at p: 0 nothing, 1 file, 2 directory; *size for files
static int kind(const char *p, u64 *size) {
  Node *n = node(p);
  if (n) { if (n->gone) return 0; if (size) *size = n->size; return n->dir ? 2 : 1; }
  if (!strchr(p, '/')) return 2; // a mount root
  char gb[1100]; const char *g = game_rel(p, gb, sizeof gb);
  if (g) { s64 s = host_stat(g, (u32)strlen(g)); if (s == -2) return 2; if (s >= 0) { if (size) *size = (u64)s; return 1; } }
  return 0;
}
static int parent_exists(const char *p) {
  char d[1024]; snprintf(d, sizeof d, "%s", p);
  char *slash = strrchr(d, '/'); if (!slash) return 1;
  *slash = 0; return kind(d, 0) == 2;
}
// the overlay copy of a file, made from the folder's file on first write
static Node *writable(const char *p) {
  Node *n = node(p);
  if (n && !n->gone && !n->dir) { in_memory(n); return n; }
  u64 size = 0; int k = n && n->gone ? 0 : kind(p, &size);
  n = node_new(p); n->gone = 0; n->dir = 0; n->mtime = now_ft();
  if (k == 1) {
    u64 t = host_ft(p); if (t) n->mtime = t;   // a copy keeps the file's time until it is written
    char gb[1100]; const char *g = game_rel(p, gb, sizeof gb);
    n->data = malloc(size + 1); n->cap = size + 1; n->size = size;
    if (size) host_read_file(g, (u32)strlen(g), 0, size, (u64)(uptr)n->data);
  }
  return n;
}

// ---- files ----
// ahead: the part of a kept file last asked from the host for this handle (kept_read): `len` bytes from `at`. The
// pointer is where a 32-bit VFile had 4 bytes unused, for the reason a Node's `kept` is last
#define KEPT_AHEAD 65536u
typedef struct { u64 at; u32 len; u8 bytes[KEPT_AHEAD]; } Ahead;
struct VFile { char path[1024]; int write; Ahead *ahead; u64 pos; VFile *next_open, *prev_open; };
_Static_assert(sizeof(void *) != 4 || (sizeof(Node) == 48 && sizeof(VFile) == 1048), "a 32-bit app's blocks would move");
// the files open for writing: the process's end saves them as their closing would (Windows writes what was written)
static VFile *open_writes;
VFile *vfs_open(const char *guest, u32 access, u32 disposition, u32 *err) {
  char p[1024]; if (!vfs_path(guest, p, sizeof p)) { *err = 3; return 0; }
  pthread_mutex_lock(&vfs_lock);
  u64 size = 0; int k = kind(p, &size);
  int write = (access & 0x40000000u) || (access & 0x10000000u) || (access & 2) || (access & 4); // GENERIC_WRITE / ALL, FILE_WRITE_DATA / APPEND
  *err = 0;
  // CREATE_NEW 1, CREATE_ALWAYS 2, OPEN_EXISTING 3, OPEN_ALWAYS 4, TRUNCATE_EXISTING 5
  if (k == 2 && disposition != 3 && disposition != 4) { *err = 5; pthread_mutex_unlock(&vfs_lock); return 0; }
  if (disposition == 1 && k) { *err = 80; pthread_mutex_unlock(&vfs_lock); return 0; }
  if ((disposition == 3 || disposition == 5) && !k) { *err = parent_exists(p) ? 2 : 3; pthread_mutex_unlock(&vfs_lock); return 0; }
  if (!k && !parent_exists(p)) { *err = 3; pthread_mutex_unlock(&vfs_lock); return 0; }
  if (k == 1 && (disposition == 2 || disposition == 4)) *err = 183; // ERROR_ALREADY_EXISTS (success)
  if (!k || disposition == 2 || disposition == 5 || (write && k == 1)) {
    if (disposition == 2 || disposition == 5) { Node *was = node(p); if (was && was->kept) { was->kept = 0; was->size = 0; } }   // (emptied: its kept bytes are not read)
    Node *n = writable(p);
    if (disposition == 2 || disposition == 5) { n->size = 0; n->mtime = now_ft(); }
  }
  pthread_mutex_unlock(&vfs_lock);
  VFile *f = calloc(1, sizeof *f); snprintf(f->path, sizeof f->path, "%s", p); f->write = write;
  if (write) { pthread_mutex_lock(&vfs_lock); f->next_open = open_writes; if (open_writes) open_writes->prev_open = f; open_writes = f; pthread_mutex_unlock(&vfs_lock); }
  return f;
}
int vfs_is_dir(VFile *f) { pthread_mutex_lock(&vfs_lock); int k = kind(f->path, 0); pthread_mutex_unlock(&vfs_lock); return k == 2; }
void vfs_close(VFile *f) {
  if (f->write) {
    pthread_mutex_lock(&vfs_lock);
    if (f->prev_open) f->prev_open->next_open = f->next_open; else open_writes = f->next_open;
    if (f->next_open) f->next_open->prev_open = f->prev_open;
    Node *n = persistent(f->path) ? node(f->path) : 0; if (n && !n->gone && !n->dir) host_store_save(f->path, (u32)strlen(f->path), n->data, (u32)n->size);
    pthread_mutex_unlock(&vfs_lock);
  }
  free(f->ahead); free(f);
}
// A file the runtime itself keeps with the app's, by the same calls (the registry: rt/windows/registry.c). Its name's
// first part is no mount a path of the app's leads to (persistent), so the app has no such file. rt_own_find: its
// size, or -1 without one; `index` is for rt_own_read, which copies it whole. No memory is taken here
s64 rt_own_find(const char *own, u32 *index) {
  char name[1024];
  for (u32 i = 0;; i++) {
    name[0] = 0; s64 size = host_store_info(i, name, sizeof name);
    if (size < 0) return -1;
    if (!strcmp(name, own)) { *index = i; return size; }
  }
}
void rt_own_read(u32 index, void *dst) { host_store_read(index, dst); }
void rt_own_save(const char *own, const void *data, u32 n) { host_store_save(own, (u32)strlen(own), data, n); }
void rt_own_remove(const char *own) { host_store_remove(own, (u32)strlen(own)); }
// at the process's end (rt/core.c): what is still open for writing is saved
void vfs_sync_open(void) {
  pthread_mutex_lock(&vfs_lock);
  for (VFile *f = open_writes; f; f = f->next_open) { Node *n = persistent(f->path) ? node(f->path) : 0; if (n && !n->gone && !n->dir) host_store_save(f->path, (u32)strlen(f->path), n->data, (u32)n->size); }
  pthread_mutex_unlock(&vfs_lock);
}
// `want` bytes of a kept file at the handle's place (they are there: the caller has cut `want` to the file's size).
// A program that reads a file a few bytes at a time would ask the host for each piece: the host is asked for 64 KiB
// at once, kept with the handle until it is closed, and small reads are copied from that. A kept file's bytes do
// not change while it is kept, so what was read ahead stays true. How many bytes there were.
static u64 kept_read(VFile *f, Node *nd, u8 *dst, u64 want) {
  u64 at = 0;
  while (at < want) {
    u64 pos = f->pos + at, left = want - at;
    Ahead *h = f->ahead;
    if (h && pos >= h->at && pos < h->at + h->len) {
      u64 k = h->at + h->len - pos; if (k > left) k = left;
      memcpy(dst + at, h->bytes + (pos - h->at), (size_t)k); at += k; continue;
    }
    if (left >= KEPT_AHEAD) {   // a large read goes straight to where it is wanted
      u32 ask = left > 0x40000000u ? 0x40000000u : (u32)left, had = host_store_read_at(nd->kept - 1, pos, ask, dst + at);
      at += had; if (had < ask) break;
      continue;
    }
    if (!h) h = f->ahead = malloc(sizeof *h);
    u64 rest = nd->size - pos;
    h->at = pos; h->len = host_store_read_at(nd->kept - 1, pos, rest > KEPT_AHEAD ? KEPT_AHEAD : (u32)rest, h->bytes);
    if (!h->len) break;   // (the host has less of the file than it said)
  }
  return at;
}
// `at`: where it starts, whatever the file's position (null: at the position), in one step with the read itself
static s64 read_from(VFile *f, const u64 *at, void *dst, u64 n) {
  pthread_mutex_lock(&vfs_lock);
  if (at) f->pos = *at;
  Node *nd = node(f->path); s64 got = 0; u64 from = f->pos;
  if (nd && !nd->gone) {
    if (f->pos < nd->size) {
      got = (s64)((nd->size - f->pos) < n ? nd->size - f->pos : n);
      if (!nd->kept) memcpy(dst, nd->data + f->pos, (size_t)got);
      else got = (s64)kept_read(f, nd, dst, (u64)got);
    }
  }
  else { char gb[1100]; const char *g = game_rel(f->path, gb, sizeof gb); if (g) got = host_read_file(g, (u32)strlen(g), f->pos, n, (u64)(uptr)dst); }
  f->pos += (u64)got;
  pthread_mutex_unlock(&vfs_lock);
  if ((u64)got < n && rt_trace) rt_log("vfs: read of %llu at %llu from %s gave %lld (%s)", n, from, f->path, got, nd ? "overlay" : "host");
  return got;
}
s64 vfs_read(VFile *f, void *dst, u64 n) { return read_from(f, 0, dst, n); }
s64 vfs_read_at(VFile *f, u64 at, void *dst, u64 n) { return read_from(f, &at, dst, n); }
// the same for a write. -1, and nothing written: the file would be longer than a block of memory can be
static s64 write_from(VFile *f, const u64 *at, const void *src, u64 n) {
  pthread_mutex_lock(&vfs_lock);
  Node *nd = writable(f->path); s64 did = -1;
  if (at) f->pos = *at == VFS_END ? nd->size : *at;
  u64 end = f->pos + n;
  if (end >= f->pos && end <= SIZE_MAX / 2) {
    if (end > nd->cap) { u8 *p = realloc(nd->data, (size_t)(end * 2)); if (p) { nd->data = p; nd->cap = end * 2; } }
    if (end <= nd->cap) {
      if (f->pos > nd->size) memset(nd->data + nd->size, 0, f->pos - nd->size);
      memcpy(nd->data + f->pos, src, n);
      f->pos = end; if (end > nd->size) nd->size = end;
      nd->mtime = now_ft(); did = (s64)n;
    }
  }
  pthread_mutex_unlock(&vfs_lock);
  return did;
}
s64 vfs_write(VFile *f, const void *src, u64 n) { return write_from(f, 0, src, n); }
s64 vfs_write_at(VFile *f, u64 at, const void *src, u64 n) { return write_from(f, &at, src, n); }
u64 vfs_size(VFile *f) { u64 s = 0; pthread_mutex_lock(&vfs_lock); kind(f->path, &s); pthread_mutex_unlock(&vfs_lock); return s; }
u64 *vfs_pos(VFile *f) { return &f->pos; }
const char *vfs_file_path(VFile *f) { return f->path; }
int vfs_truncate(VFile *f, u64 size) {
  pthread_mutex_lock(&vfs_lock);
  Node *nd = writable(f->path); int done = size <= nd->cap;
  if (!done && size <= SIZE_MAX / 2) { u8 *p = realloc(nd->data, (size_t)size); if (p) { nd->data = p; nd->cap = size; done = 1; } }
  if (done) { if (size > nd->size) memset(nd->data + nd->size, 0, size - nd->size); nd->size = size; }
  pthread_mutex_unlock(&vfs_lock);
  return done;
}
// a file's time: the overlay's when the app wrote it, else the host's (a zip's files have theirs), else a fixed one
u64 vfs_mtime(VFile *f) {
  pthread_mutex_lock(&vfs_lock);
  Node *n = node(f->path); u64 t = n && !n->gone ? n->mtime : host_ft(f->path);
  pthread_mutex_unlock(&vfs_lock);
  return t ? t : 132000000000000000ull;
}
u64 vfs_time(const char *guest) {
  char p[1024]; if (!vfs_path(guest, p, sizeof p)) return 0;
  pthread_mutex_lock(&vfs_lock);
  Node *n = node(p); u64 t = n ? (n->gone || n->dir ? 0 : n->mtime) : host_ft(p);
  pthread_mutex_unlock(&vfs_lock);
  return t;
}

// ---- names ----
u32 vfs_stat(const char *guest, u64 *size) {
  char p[1024]; if (!vfs_path(guest, p, sizeof p)) return 0;
  pthread_mutex_lock(&vfs_lock); int k = kind(p, size); pthread_mutex_unlock(&vfs_lock);
  return (u32)k;
}
// SetCurrentDirectory: 0, or ERROR_FILE_NOT_FOUND (2) for a folder that is not there, ERROR_DIRECTORY (267) for a file
u32 vfs_chdir(const char *guest) {
  char p[1024], full[1024]; if (!*guest || !vfs_path(guest, p, sizeof p)) return 2;
  pthread_mutex_lock(&vfs_lock); int k = kind(p, 0); pthread_mutex_unlock(&vfs_lock);
  if (k != 2) return k ? 267 : 2;
  vfs_full(guest, full, sizeof full); size_t n = strlen(full);
  if (n > 3 && full[n - 1] == '\\') full[n - 1] = 0;
  pthread_mutex_lock(&cwd_lock); snprintf(cwd_name, sizeof cwd_name, "%s", full); snprintf(cwd_path, sizeof cwd_path, "%s", p); pthread_mutex_unlock(&cwd_lock);
  __atomic_store_n(&cwd_moved, 1, __ATOMIC_RELEASE);
  if (rt_trace) rt_log("vfs: the current folder is %s", full);
  return 0;
}
u32 vfs_mkdir(const char *guest) {
  char p[1024]; if (!vfs_path(guest, p, sizeof p)) return 3;
  pthread_mutex_lock(&vfs_lock);
  u32 e = 0;
  if (kind(p, 0)) e = 183; else if (!parent_exists(p)) e = 3;
  else { Node *n = node_new(p); n->gone = 0; n->dir = 1; n->mtime = now_ft(); }
  pthread_mutex_unlock(&vfs_lock);
  return e;
}
u32 vfs_remove(const char *guest, int dir) {
  char p[1024]; if (!vfs_path(guest, p, sizeof p)) return 3;
  pthread_mutex_lock(&vfs_lock);
  int k = kind(p, 0); u32 e = 0;
  if (!k) e = 2; else if ((k == 2) != dir) e = dir ? 267 : 5;
  else { Node *n = node_new(p); n->gone = 1; n->size = 0; n->kept = 0; if (persistent(p) && !dir) host_store_remove(p, (u32)strlen(p)); }
  pthread_mutex_unlock(&vfs_lock);
  return e;
}
u32 vfs_rename(const char *from_g, const char *to_g, int replace) {
  char a[1024], b[1024]; if (!vfs_path(from_g, a, sizeof a) || !vfs_path(to_g, b, sizeof b)) return 3;
  pthread_mutex_lock(&vfs_lock);
  u64 size; int ka = kind(a, &size), kb = kind(b, 0); u32 e = 0;
  if (!ka) e = 2; else if (kb && !replace) e = 183; else if (!parent_exists(b)) e = 3;
  else if (ka == 2) { Node *n = node_new(b); n->gone = 0; n->dir = 1; Node *o = node_new(a); o->gone = 1; }
  else {
    Node *src = writable(a);
    Node *dst = node_new(b); free(dst->data); dst->kept = 0;
    dst->data = src->data; dst->size = src->size; dst->cap = src->cap; dst->dir = 0; dst->gone = 0; dst->mtime = src->mtime;
    src->data = 0; src->size = src->cap = 0; src->gone = 1;
    if (persistent(a)) host_store_remove(a, (u32)strlen(a));
    if (persistent(b)) host_store_save(b, (u32)strlen(b), dst->data, (u32)dst->size);
  }
  pthread_mutex_unlock(&vfs_lock);
  return e;
}
// a directory's entries: the folder's merged with the overlay; `cb` gets each name and whether it is a directory
void vfs_list(const char *guest, void (*cb)(void *, const char *, int, u64), void *ctx) {
  char p[1024]; if (!vfs_path(guest, p, sizeof p)) return;
  pthread_mutex_lock(&vfs_lock);
  store_load();
  size_t pl = strlen(p);
  char **seen = 0; int nseen = 0;
  // overlay entries directly below p
  for (int b = 0; b < BUCKETS; b++) for (Node *n = nodes[b]; n; n = n->next) {
    if (strncmp(n->path, p, pl) || n->path[pl] != '/' || strchr(n->path + pl + 1, '/')) continue;
    seen = realloc(seen, sizeof(char *) * (size_t)(nseen + 1)); seen[nseen++] = n->path + pl + 1;
    if (!n->gone) cb(ctx, n->path + pl + 1, n->dir, n->size);
  }
  char gb[1100]; const char *g = game_rel(p, gb, sizeof gb);
  if (g) {
    u32 need = host_list(g, (u32)strlen(g), 0, 0);
    if (need) {
      char *buf = malloc(need + 1); host_list(g, (u32)strlen(g), buf, need); buf[need] = 0;
      char *rest;   // (strtok_r: strtok keeps its place for the whole process, and other threads read text too)
      for (char *line = strtok_r(buf, "\n", &rest); line; line = strtok_r(0, "\n", &rest)) {
        size_t l = strlen(line); int dir = l && line[l - 1] == '/'; if (dir) line[--l] = 0;
        char low[512]; snprintf(low, sizeof low, "%s", line); for (char *q = low; *q; q++) *q = (char)tolower((u8)*q);
        int dup = 0; for (int i = 0; i < nseen && !dup; i++) dup = !strcmp(seen[i], low);
        if (dup) continue;
        char full[1024]; snprintf(full, sizeof full, "%s/%s", g, line);
        s64 s = dir ? 0 : host_stat(full, (u32)strlen(full));
        cb(ctx, line, dir, s > 0 ? (u64)s : 0);
      }
      free(buf);
    }
  }
  free(seen);
  pthread_mutex_unlock(&vfs_lock);
}
