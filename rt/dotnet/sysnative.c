// SPDX-License-Identifier: GPL-2.0-or-later
// libSystem.Native, what .NET's own libraries ask of a Unix (their pal_*.h say each function's contract): files on the
// app's file system (rt/vfs.c), the clock, memory, and monitors for a process of one thread. The error numbers are
// the ones .NET uses for every platform (Interop.Error), so converting them is nothing.
#include "dotnet.h"
#include "../vfs.h"
#include <time.h>
#include <unistd.h>

enum { E_ACCES = 0x10002, E_AGAIN = 0x10006, E_BADF = 0x10008, E_EXIST = 0x10014, E_INVAL = 0x1001C, E_IO = 0x1001D, E_ISDIR = 0x1001F, E_MFILE = 0x10021, E_NOENT = 0x1002D, E_NOTDIR = 0x10039, E_NOTEMPTY = 0x1003A, E_NOTSUP = 0x1003D };
static int last_error;
static int fail(int e) { last_error = e; return -1; }
static int of_win32(u32 e) {
  switch (e) { case 0: return 0; case 2: case 3: case 18: return E_NOENT; case 5: case 32: return E_ACCES; case 80: case 183: return E_EXIST; case 145: return E_NOTEMPTY; case 267: return E_NOTDIR; case 87: case 123: return E_INVAL; }
  return E_IO;
}
int dn_chdir(const char *path); const char *dn_cwd(void);

NATIVE(libSystem.Native, int, SystemNative_GetErrNo, (void)) { return last_error; }
NATIVE(libSystem.Native, void, SystemNative_SetErrNo, (int e)) { last_error = e; }
NATIVE(libSystem.Native, int, SystemNative_ConvertErrorPlatformToPal, (int e)) { return e; }
NATIVE(libSystem.Native, int, SystemNative_ConvertErrorPalToPlatform, (int e)) { return e; }
NATIVE(libSystem.Native, void *, SystemNative_StrErrorR, (int e, char *buf, int n)) { snprintf(buf, (size_t)n, "%s", e == E_NOENT ? "No such file or directory" : e == E_ACCES ? "Permission denied" : e == E_EXIST ? "File exists" : "Input/output error"); return buf; }

// ---- files ----
enum { FILES = 256 };
typedef struct { VFile *f; int used, append, dir, reading, lock; char path[1100]; } File;   // reading: opened to read and write, and so far only for reading (to_write)
static File files[FILES];
static File *file(intptr_t fd) { return fd >= 3 && fd < FILES && files[fd].used ? &files[fd] : 0; }
NATIVE(libSystem.Native, int, SystemNative_Open, (const char *path, int flags, int mode)) {
  (void)mode; dn_pump();
  char v[1200]; if (!dn_path(path, v, sizeof v)) return fail(E_NOENT);
  u32 there = vfs_stat(v, 0), acc = flags & 15, err = 0; int fd = 3;
  while (fd < FILES && files[fd].used) fd++;
  if (fd == FILES) return fail(E_MFILE);
  File *f = &files[fd];
  if (there == 2) { if (acc) return fail(E_ISDIR); *f = (File){.used = 1, .dir = 1}; snprintf(f->path, sizeof f->path, "%s", v); return fd; }
  if (!there && !(flags & 0x20)) return fail(E_NOENT);
  if (there && (flags & 0x60) == 0x60) return fail(E_EXIST);
  u32 disposition = !there ? 1 : flags & 0x80 ? 5 : 3;
  // .NET's File.Open(path, FileMode.Open) asks to write as well, and most who call it only read. A file opened for
  // writing is copied into memory, and sent back to the host whole when it is closed: that waits for the first write
  int reading = acc == 2 && disposition == 3; if (reading) acc = 0;
  VFile *h = vfs_open(v, acc == 0 ? 0x80000000u : acc == 1 ? 0x40000000u : 0xC0000000u, disposition, &err);
  if (!h) return fail(of_win32(err ? err : 2));
  *f = (File){.used = 1, .f = h, .reading = reading}; snprintf(f->path, sizeof f->path, "%s", v); last_error = 0;
  return fd;
}
static File *to_write(intptr_t fd) {
  File *f = file(fd); if (!f || !f->f || !f->reading) return f;
  u32 err = 0; VFile *w = vfs_open(f->path, 0xC0000000u, 3, &err); if (!w) return 0;
  *vfs_pos(w) = *vfs_pos(f->f); vfs_close(f->f); f->f = w; f->reading = 0; return f;
}
NATIVE(libSystem.Native, int, SystemNative_Close, (intptr_t fd)) { File *f = file(fd); if (!f) return fd < 3 ? 0 : fail(E_BADF); if (f->f) vfs_close(f->f); f->used = 0; f->f = 0; return 0; }
NATIVE(libSystem.Native, int, SystemNative_Read, (intptr_t fd, void *p, int n)) { File *f = file(fd); if (!f || !f->f) return fd == 0 ? 0 : fail(E_BADF); dn_pump(); return (int)vfs_read(f->f, p, (u64)n); }
NATIVE(libSystem.Native, int, SystemNative_Write, (intptr_t fd, const void *p, int n)) { if (fd == 1 || fd == 2) return (int)write((int)fd, p, (size_t)n); File *f = to_write(fd); return f && f->f ? (int)vfs_write(f->f, p, (u64)n) : fail(E_BADF); }
NATIVE(libSystem.Native, int, SystemNative_PRead, (intptr_t fd, void *p, int n, s64 at)) { File *f = file(fd); if (!f || !f->f) return fail(E_BADF); dn_pump(); return (int)vfs_read_at(f->f, (u64)at, p, (u64)n); }
NATIVE(libSystem.Native, int, SystemNative_PWrite, (intptr_t fd, const void *p, int n, s64 at)) { File *f = to_write(fd); return f && f->f ? (int)vfs_write_at(f->f, (u64)at, p, (u64)n) : fail(E_BADF); }
typedef struct { void *base; uptr n; } Vec;
NATIVE(libSystem.Native, s64, SystemNative_PReadV, (intptr_t fd, Vec *v, int n, s64 at)) { File *f = file(fd); if (!f || !f->f) return fail(E_BADF); s64 got = 0; for (int i = 0; i < n; i++) { s64 r = vfs_read_at(f->f, (u64)(at + got), v[i].base, v[i].n); if (r > 0) got += r; if (r < (s64)v[i].n) break; } return got; }
NATIVE(libSystem.Native, s64, SystemNative_PWriteV, (intptr_t fd, Vec *v, int n, s64 at)) { File *f = to_write(fd); if (!f || !f->f) return fail(E_BADF); s64 put = 0; for (int i = 0; i < n; i++) { s64 r = vfs_write_at(f->f, (u64)(at + put), v[i].base, v[i].n); if (r < 0) return put ? put : fail(E_IO); put += r; } return put; }
NATIVE(libSystem.Native, s64, SystemNative_LSeek, (intptr_t fd, s64 at, int whence)) {
  File *f = file(fd); if (!f || !f->f) return fail(E_BADF);
  s64 to = at + (whence == 1 ? (s64)*vfs_pos(f->f) : whence == 2 ? (s64)vfs_size(f->f) : 0);
  if (to < 0) return fail(E_INVAL);
  *vfs_pos(f->f) = (u64)to; return to;
}
NATIVE(libSystem.Native, int, SystemNative_FTruncate, (intptr_t fd, s64 size)) { File *f = to_write(fd); return f && f->f && vfs_truncate(f->f, (u64)size) ? 0 : fail(E_IO); }
NATIVE(libSystem.Native, int, SystemNative_FAllocate, (intptr_t fd, s64 at, s64 n)) { (void)fd; (void)at; (void)n; return 0; }
NATIVE(libSystem.Native, int, SystemNative_FSync, (intptr_t fd)) { (void)fd; return 0; }
// A file by its name as a number: .NET takes two paths with the same one (and device) for one file
static s64 file_id(const char *path) { char n[1200]; if (!vfs_path(path, n, sizeof n)) snprintf(n, sizeof n, "%s", path); u64 h = 14695981039346656037ull; for (char *p = n; *p; p++) h = (h ^ (u8)*p) * 1099511628211ull; return (s64)(h >> 1 | 1); }
// flock (1 shared, 2 for itself, 4 not to wait, 8 let go): how .NET keeps FileShare.None, and a copy of a file onto itself from emptying it
NATIVE(libSystem.Native, int, SystemNative_FLock, (intptr_t fd, int op)) {
  File *f = file(fd); if (!f) return fail(E_BADF); int how = op & 3; if (op & 8) { f->lock = 0; return 0; }
  s64 id = file_id(f->path); for (int i = 3; i < FILES; i++) if (&files[i] != f && files[i].used && files[i].lock && (how == 2 || files[i].lock == 2) && file_id(files[i].path) == id) return fail(E_AGAIN);
  f->lock = how; return 0;
}
NATIVE(libSystem.Native, int, SystemNative_LockFileRegion, (intptr_t fd, s64 at, s64 n, int type)) { (void)fd; (void)at; (void)n; (void)type; return 0; }
NATIVE(libSystem.Native, int, SystemNative_PosixFAdvise, (intptr_t fd, s64 at, s64 n, int advice)) { (void)fd; (void)at; (void)n; (void)advice; return 0; }
NATIVE(libSystem.Native, int, SystemNative_FChMod, (intptr_t fd, int mode)) { (void)fd; (void)mode; return 0; }
NATIVE(libSystem.Native, int, SystemNative_ChMod, (const char *path, int mode)) { (void)path; (void)mode; return 0; }
NATIVE(libSystem.Native, int, SystemNative_FUTimens, (intptr_t fd, void *times)) { (void)fd; (void)times; return 0; }
NATIVE(libSystem.Native, int, SystemNative_UTimensat, (const char *path, void *times)) { (void)path; (void)times; return 0; }
NATIVE(libSystem.Native, u32, SystemNative_GetFileSystemType, (intptr_t fd)) { (void)fd; return 0xEF53; }   // ext

typedef struct { int flags, mode; u32 uid, gid; s64 size, atime, atime_ns, mtime, mtime_ns, ctime, ctime_ns, birth, birth_ns, dev, rdev, ino; u32 user_flags; } FileStatus;
static void status(FileStatus *s, u32 kind, u64 size, u64 ft, s64 id) {
  memset(s, 0, sizeof *s); s->mode = kind == 2 ? 0040755 : 0100644; s->size = (s64)size; s->ino = id; s->flags = 1;   // (it has a birth time)
  s64 t = ft ? (s64)((ft - 116444736000000000ull) / 10000000) : 0; s->atime = s->mtime = s->ctime = s->birth = t;
}
static int stat_at(const char *path, FileStatus *s) {
  char v[1200]; u64 size = 0; if (!dn_path(path, v, sizeof v)) return fail(E_NOENT);
  u32 k = vfs_stat(v, &size); if (!k) return fail(E_NOENT);
  status(s, k, k == 1 ? size : 0, k == 1 ? vfs_time(v) : 0, file_id(v)); return 0;
}
NATIVE(libSystem.Native, int, SystemNative_Stat, (const char *path, FileStatus *s)) { return stat_at(path, s); }
NATIVE(libSystem.Native, int, SystemNative_LStat, (const char *path, FileStatus *s)) { return stat_at(path, s); }
NATIVE(libSystem.Native, int, SystemNative_FStat, (intptr_t fd, FileStatus *s)) {
  File *f = file(fd); if (!f) { if (fd >= 0 && fd < 3) { status(s, 1, 0, 0, 1 + fd); s->mode = 0020620; return 0; } return fail(E_BADF); }
  if (f->dir) status(s, 2, 0, 0, file_id(f->path)); else status(s, 1, vfs_size(f->f), vfs_mtime(f->f), file_id(f->path));
  return 0;
}
NATIVE(libSystem.Native, int, SystemNative_Access, (const char *path, int mode)) { FileStatus s; (void)mode; return stat_at(path, &s); }
NATIVE(libSystem.Native, int, SystemNative_ReadLink, (const char *path, char *buf, int n)) { FileStatus s; (void)buf; (void)n; return stat_at(path, &s) ? -1 : fail(E_INVAL); }
static int win32(u32 e) { return e ? fail(of_win32(e)) : 0; }
NATIVE(libSystem.Native, int, SystemNative_MkDir, (const char *path, int mode)) { char v[1200]; (void)mode; dn_path(path, v, sizeof v); return win32(vfs_mkdir(v)); }
NATIVE(libSystem.Native, int, SystemNative_RmDir, (const char *path)) { char v[1200]; dn_path(path, v, sizeof v); return win32(vfs_remove(v, 1)); }
NATIVE(libSystem.Native, int, SystemNative_Unlink, (const char *path)) { char v[1200]; dn_path(path, v, sizeof v); return win32(vfs_remove(v, 0)); }
NATIVE(libSystem.Native, int, SystemNative_Rename, (const char *from, const char *to)) { char a[1200], b[1200]; dn_path(from, a, sizeof a); dn_path(to, b, sizeof b); return win32(vfs_rename(a, b, 1)); }
NATIVE(libSystem.Native, int, SystemNative_CopyFile, (intptr_t from, intptr_t to, s64 size)) {
  (void)size; File *a = file(from), *b = file(to); if (!a || !b || !a->f || !b->f) return fail(E_BADF);
  static u8 buf[65536]; u64 at = 0; s64 n;
  while ((n = vfs_read_at(a->f, at, buf, sizeof buf)) > 0) { if (vfs_write_at(b->f, at, buf, (u64)n) != n) return fail(E_IO); at += (u64)n; }
  return 0;
}
NATIVE(libSystem.Native, int, SystemNative_Link, (const char *a, const char *b)) { (void)a; (void)b; return fail(E_NOTSUP); }
NATIVE(libSystem.Native, int, SystemNative_SymLink, (const char *a, const char *b)) { (void)a; (void)b; return fail(E_NOTSUP); }
NATIVE(libSystem.Native, int, SystemNative_CanGetHiddenFlag, (void)) { return 0; }
NATIVE(libSystem.Native, int, SystemNative_LChflagsCanSetHiddenFlag, (void)) { return 0; }
NATIVE(libSystem.Native, void *, SystemNative_GetCwd, (char *buf, int n)) { if ((size_t)n <= strlen(dn_cwd())) { fail(0x10044); return 0; } strcpy(buf, dn_cwd()); return buf; }
NATIVE(libSystem.Native, int, SystemNative_ChDir, (const char *path)) { return dn_chdir(path) ? 0 : fail(E_NOENT); }

// ---- folders ----
typedef struct { char *name; int name_len, type; } DirEntry;
typedef struct { DirEntry *e; int n, cap, at; } Dir;
static void dir_add(void *ctx, const char *name, int dir, u64 size) {
  (void)size; Dir *d = ctx; if (!strcmp(name, ".") || !strcmp(name, "..")) return;
  if (d->n == d->cap) d->e = realloc(d->e, (size_t)(d->cap = d->cap ? 2 * d->cap : 32) * sizeof *d->e);
  d->e[d->n++] = (DirEntry){strdup(name), (int)strlen(name), dir ? 4 : 8};
}
NATIVE(libSystem.Native, void *, SystemNative_OpenDir, (const char *path)) {
  char v[1200]; if (!dn_path(path, v, sizeof v)) { fail(E_NOENT); return 0; }
  u32 k = vfs_stat(v, 0); if (k != 2) { fail(k ? E_NOTDIR : E_NOENT); return 0; }
  Dir *d = calloc(1, sizeof *d); vfs_list(v, dir_add, d); return d;
}
NATIVE(libSystem.Native, int, SystemNative_GetReadDirRBufferSize, (void)) { return 0; }
NATIVE(libSystem.Native, int, SystemNative_ReadDirR, (Dir *d, void *buf, int n, DirEntry *out)) { (void)buf; (void)n; if (d->at >= d->n) { *out = (DirEntry){0}; return -1; } *out = d->e[d->at++]; return 0; }
NATIVE(libSystem.Native, int, SystemNative_CloseDir, (Dir *d)) { for (int i = 0; i < d->n; i++) free(d->e[i].name); free(d->e); free(d); return 0; }

// ---- memory, the environment, the machine ----
NATIVE(libSystem.Native, void *, SystemNative_Malloc, (uptr n)) { return malloc(n); }
NATIVE(libSystem.Native, void *, SystemNative_Calloc, (uptr n, uptr size)) { return calloc(n, size); }
NATIVE(libSystem.Native, void *, SystemNative_Realloc, (void *p, uptr n)) { return realloc(p, n); }
NATIVE(libSystem.Native, void, SystemNative_Free, (void *p)) { free(p); }
NATIVE(libSystem.Native, void *, SystemNative_AlignedAlloc, (uptr align, uptr n)) { return aligned_alloc(align, (n + align - 1) & ~(align - 1)); }
NATIVE(libSystem.Native, void, SystemNative_AlignedFree, (void *p)) { free(p); }
NATIVE(libSystem.Native, void *, SystemNative_GetEnv, (const char *name)) { return getenv(name); }
extern char **environ;
NATIVE(libSystem.Native, void *, SystemNative_GetEnviron, (void)) { return environ; }
NATIVE(libSystem.Native, void, SystemNative_FreeEnviron, (void *e)) { (void)e; }
NATIVE(libSystem.Native, s64, SystemNative_SysConf, (int name)) { return name == 1 ? 100 : name == 2 ? 65536 : 1; }   // clock ticks, the page, processors
NATIVE(libSystem.Native, int, SystemNative_SchedGetCpu, (void)) { return -1; }   // not known: with a number .NET times how long asking takes, which never ends on a virtual clock
NATIVE(libSystem.Native, void, SystemNative_GetNonCryptographicallySecureRandomBytes, (u8 *p, int n)) {
  // (a virtual clock's run is the same every time: the seeds are too)
  if (!rt_clock_virtual()) { arc4random_buf(p, (size_t)n); return; }
  static u64 x = 0x9E3779B97F4A7C15ull; for (int i = 0; i < n; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; p[i] = (u8)(x >> 32); }
}
NATIVE(libSystem.Native, void, SystemNative_Log, (const u8 *p, int n)) { write(2, p, (size_t)n); }
NATIVE(libSystem.Native, void, SystemNative_LogError, (const u8 *p, int n)) { write(2, p, (size_t)n); }
NATIVE(libSystem.Native, void, SystemNative_SysLog, (int priority, const char *format, const char *text)) { (void)priority; (void)format; rt_log("dotnet: %s", text); }
NATIVE(libSystem.Native, void *, SystemNative_GetTimeZoneData, (const char *name, int *n)) { (void)name; *n = 0; return 0; }   // (UTC)
NATIVE(libSystem.Native, void *, SystemNative_GetDefaultSearchOrderPseudoHandle, (void)) { return 0; }

// ---- the clock ----
NATIVE(libSystem.Native, u64, SystemNative_GetTimestamp, (void)) { rt_clock_polled(); return rt_uptime_us() * 1000; }   // nanoseconds
NATIVE(libSystem.Native, s64, SystemNative_GetSystemTimeAsTicks, (void)) { return (s64)rt_now_us() * 10; }           // 100 ns since 1970

// ---- monitors: with one thread, taking one always succeeds, and a wait can end only by its time ----
NATIVE(libSystem.Native, void *, SystemNative_LowLevelMonitor_Create, (void)) { return malloc(4); }
NATIVE(libSystem.Native, void, SystemNative_LowLevelMonitor_Destroy, (void *m)) { free(m); }
NATIVE(libSystem.Native, void, SystemNative_LowLevelMonitor_Acquire, (void *m)) { (void)m; }
NATIVE(libSystem.Native, void, SystemNative_LowLevelMonitor_Release, (void *m)) { (void)m; }
NATIVE(libSystem.Native, void, SystemNative_LowLevelMonitor_Signal_Release, (void *m)) { (void)m; }
NATIVE(libSystem.Native, void, SystemNative_LowLevelMonitor_Wait, (void *m)) { (void)m; rt_fatal("dotnet: the app's only thread waits for another one"); }
NATIVE(libSystem.Native, int, SystemNative_LowLevelMonitor_TimedWait, (void *m, int ms)) { (void)m; dn_pump(); if (rt_clock_virtual()) rt_clock_advance((u64)ms * 1000); else { struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000}; nanosleep(&ts, 0); } return 0; }

// ---- the network: there is none. A socket cannot be made, and the app hears so as it would on a computer without one ----
NATIVE(libSystem.Native, int, SystemNative_Socket, (int family, int type, int protocol, intptr_t *out)) { (void)family; (void)type; (void)protocol; *out = -1; return 0x10005; }
NATIVE(libSystem.Native, int, SystemNative_Poll, (void *events, u32 n, int ms, u32 *triggered)) { (void)events; (void)n; (void)ms; *triggered = 0; return 0; }
