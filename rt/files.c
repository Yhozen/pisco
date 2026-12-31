// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32's file functions over the app's file system (vfs.c), and the standard handles.
#include <ctype.h>
#include "rt.h"
#include "vfs.h"

int rt_file_write(int fd, const void *p, u32 n);
int rt_file_read(int fd, void *p, u32 n);
#define INVALID 0xFFFFFFFFFFFFFFFFull
#define ATTR_DIR 0x10
#define ATTR_NORMAL 0x80
static const u64 FT = 133000000000000000ull; // a fixed time for a folder, and a file with none of its own (vfs_time)

void rt_file_closed(Object *o) {
  if (!o->vf) return;
  if (o->delete_on_close) vfs_close_delete(o->vf); else vfs_close(o->vf);   // (deleted by its path, on whatever drive: vfs.c)
  o->vf = 0;
}
static char *name_w(u64 a) { return a ? rt_narrow(GWSTR(a)) : strdup(""); }
static Object *file_of(Cpu *c, u64 h) { Object *o = rt_handle_get(h); if (!o || o->type != OBJ_FILE) { SET_LAST_ERROR(6); return 0; } return o; }

// ---- standard handles ----
static u64 std_handle[3];
u64 rt_std_handle(int fd) {
  if (!std_handle[fd]) { Object *o = rt_object_new(OBJ_FILE); o->fd = fd; std_handle[fd] = rt_handle_new(o); }
  return std_handle[fd];
}
IMP(kernel32, GetStdHandle) { s32 n = (s32)ARG(0); int fd = n == -10 ? 0 : n == -11 ? 1 : n == -12 ? 2 : -1; RET(fd < 0 ? INVALID : rt_std_handle(fd)); }
IMP(kernel32, SetStdHandle) { RET(1); }
IMP(kernel32, GetConsoleOutputCP) { RET(65001); }
IMP(kernel32, WriteConsoleW) {
  wchar16 *w = malloc(2 * (ARG(2) + 1)); memcpy(w, GWSTR(ARG(1)), 2 * ARG(2)); w[ARG(2)] = 0;
  char *s = rt_narrow(w); Object *o = rt_handle_get(ARG(0)); rt_file_write(o && o->fd >= 0 ? o->fd : 1, s, (u32)strlen(s)); free(s); free(w);
  if (ARG(3)) M32(ARG(3)) = (u32)ARG(2);
  RET(1);
}
IMP(kernel32, WriteConsoleA) { Object *o = rt_handle_get(ARG(0)); rt_file_write(o && o->fd >= 0 ? o->fd : 1, GSTR(ARG(1)), (u32)ARG(2)); if (ARG(3)) M32(ARG(3)) = (u32)ARG(2); RET(1); }

// ---- open, read, write ----
static u64 open_file(Cpu *c, const char *name, u32 access, u32 disposition, u32 flags) {
  u32 err;
  VFile *f = vfs_open(name, access, disposition, &err);
  if (!f) { SET_LAST_ERROR(err); if (rt_trace) rt_log("CreateFile %s: error %u", name, err); return INVALID; }
  if (vfs_is_dir(f) && !(flags & 0x02000000)) { vfs_close(f); SET_LAST_ERROR(5); return INVALID; } // FILE_FLAG_BACKUP_SEMANTICS
  Object *o = rt_object_new(OBJ_FILE); o->vf = f;
  o->delete_on_close = (flags & 0x04000000) != 0; // FILE_FLAG_DELETE_ON_CLOSE
  if (flags & 0x40000000) o->modes = FILE_OVERLAPPED;
  SET_LAST_ERROR(err);
  static int files = -1; if (files < 0) { const char *e = getenv("SW_FILES"); files = e && *e == '1'; }
  if (files) rt_log("file %s", name);   // SW_FILES=1: every file an app opens, to set against Wine's +file trace
  return rt_handle_new(o);
}
IMP(kernel32, CreateFileW) { char *n = name_w(ARG(0)); RET(open_file(c, n, (u32)ARG(1), (u32)ARG(4), (u32)ARG(5))); free(n); }
IMP(kernel32, CreateFileA) { RET(open_file(c, GSTR(ARG(0)), (u32)ARG(1), (u32)ARG(4), (u32)ARG(5))); }
IMP(kernel32, CreateFile2) { // (name, access, share, disposition, CREATEFILE2_EXTENDED_PARAMETERS*)
  u32 flags = ARG(4) ? M32(ARG(4) + 8) | M32(ARG(4) + 12) : 0;
  char *n = name_w(ARG(0)); RET(open_file(c, n, (u32)ARG(1), (u32)ARG(3), flags)); free(n);
}
// OVERLAPPED: Internal (the status), InternalHigh (the bytes), Offset, OffsetHigh, hEvent. The offset is where the
// read or write starts, whatever the file's own position, and in one step with it: two threads read one handle at
// offsets of their own. A write at an offset of all ones is at the end of the file, as Windows has it (VFS_END is that
// value). It has ended when the call returns, so the status, the bytes and the event say so at once, and the file's
// completion port has its packet: not for a call that failed, nor with bit 0 of the event's handle set.
// Another thread may read the status in a loop and, once it says that the call has ended, free the OVERLAPPED or use it
// again: so the bytes are there before the status, and after it nothing of the OVERLAPPED is touched. The event is held
// from the call's start, as Windows holds it: its handle may be closed meanwhile, and be another event's by the end
#define OV_OFFSET(ov) M64((ov) + 2 * PTR_SIZE)
__attribute__((weak)) void rt_port_file_done(Object *file, u64 ov, u32 bytes);   // rt/windows/ioport.c, in the bases that have it
static Object *overlapped_event(u64 ov) { u64 h = ov ? MP(ov + 2 * PTR_SIZE + 8) & ~1ull : 0; return h ? rt_handle_hold(h) : 0; }
static void overlapped_end(Object *o, u64 ov, Object *event, u32 status, u64 bytes) { // (lets go of the event)
  if (!ov) return;
  int packet = !status && !(MP(ov + 2 * PTR_SIZE + 8) & 1);
  MP(ov + PTR_SIZE) = bytes;
  __atomic_thread_fence(__ATOMIC_RELEASE);   // (and a plain store: an atomic one would trap where a program's OVERLAPPED is not aligned)
  MP(ov) = status;
  if (event) {
    pthread_mutex_lock(&rt_wait_lock); event->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock);
    rt_object_release(event);
  }
  if (packet && rt_port_file_done) rt_port_file_done(o, ov, (u32)bytes);
}
static void read_file(Cpu *c, Object *o) {
  if (!o->vf && o->fd == -3) { if (ARG(3)) M32(ARG(3)) = 0; SET_LAST_ERROR(536); RET(0); return; }   // a pipe with no client (rt/windows-x64/desktop.c): ERROR_PIPE_LISTENING
  Object *event = overlapped_event(ARG(4));
  s64 n = !o->vf ? rt_file_read(o->fd, (void *)GP(ARG(1)), (u32)ARG(2)) : ARG(4) ? vfs_read_at(o->vf, OV_OFFSET(ARG(4)), (void *)GP(ARG(1)), (u32)ARG(2)) : vfs_read(o->vf, (void *)GP(ARG(1)), (u32)ARG(2));
  if (ARG(3)) M32(ARG(3)) = n < 0 ? 0 : (u32)n;
  int eof = ARG(4) && o->vf && !n && (u32)ARG(2);   // with an OVERLAPPED the end of the file is an error
  overlapped_end(o, ARG(4), event, eof ? 0xC0000011u : n < 0 ? 0xC0000185u : 0, n < 0 ? 0 : (u64)n);   // STATUS_END_OF_FILE, STATUS_IO_DEVICE_ERROR
  if (eof) { SET_LAST_ERROR(38); RET(0); return; }   // ERROR_HANDLE_EOF
  RET(n >= 0);
}
static void write_file(Cpu *c, Object *o) {
  if (!o->vf && o->fd == -3) { if (ARG(3)) M32(ARG(3)) = 0; SET_LAST_ERROR(536); RET(0); return; }   // a pipe with no client (rt/windows-x64/desktop.c): ERROR_PIPE_LISTENING
  Object *event = overlapped_event(ARG(4));
  s64 n = !o->vf ? rt_file_write(o->fd, (void *)GP(ARG(1)), (u32)ARG(2)) : ARG(4) ? vfs_write_at(o->vf, OV_OFFSET(ARG(4)), (void *)GP(ARG(1)), (u32)ARG(2)) : vfs_write(o->vf, (void *)GP(ARG(1)), (u32)ARG(2));
  if (ARG(3)) M32(ARG(3)) = n < 0 ? 0 : (u32)n;
  overlapped_end(o, ARG(4), event, n < 0 ? 0xC000007Fu : 0, n < 0 ? 0 : (u64)n);   // STATUS_DISK_FULL
  if (n < 0 && o->vf) SET_LAST_ERROR(112);   // ERROR_DISK_FULL: no room for a file that long
  RET(n >= 0);
}
// (the file is held: another thread may close its handle while the host's read waits, or as soon as it sees the status)
static void on_file(Cpu *c, void (*call)(Cpu *, Object *)) {
  Object *o = rt_handle_hold(ARG(0));
  if (o && o->type == OBJ_FILE) call(c, o); else { SET_LAST_ERROR(6); RET(0); }
  if (o) rt_object_release(o);
}
IMP(kernel32, ReadFile) { on_file(c, read_file); }
IMP(kernel32, WriteFile) { on_file(c, write_file); }
IMP(kernel32, FlushFileBuffers) { RET(1); }
IMP(kernel32, GetFileType) { Object *o = rt_handle_get(ARG(0)); RET(!o || o->type != OBJ_FILE ? 0 : o->vf ? 1 : 2); }
static int seek(Object *o, s64 d, u32 how, u64 *out) {
  if (!o->vf) return 0;
  u64 *pos = vfs_pos(o->vf); s64 base = how == 0 ? 0 : how == 1 ? (s64)*pos : (s64)vfs_size(o->vf);
  if (base + d < 0) return 0;
  *pos = (u64)(base + d); if (out) *out = *pos; return 1;
}
IMP(kernel32, SetFilePointerEx) { // (file, 64-bit offset, &where it stands then or 0, from where)
  Object *o = file_of(c, ARG(0)); u64 np, to = AFTER64(2);
  if (!o || !seek(o, (s64)ARG64(1), (u32)AFTER64(3), &np)) { SET_LAST_ERROR(131); RET(0); return; }
  if (to) M64(to) = np;
  RET(1);
}
IMP(kernel32, SetFilePointer) {
  Object *o = file_of(c, ARG(0)); u64 np;
  s64 d = ARG(2) ? (s64)(((u64)M32(ARG(2)) << 32) | (u32)ARG(1)) : (s64)(s32)ARG(1);
  if (!o || !seek(o, d, (u32)ARG(3), &np)) { SET_LAST_ERROR(131); RET(0xFFFFFFFF); return; }
  if (ARG(2)) M32(ARG(2)) = (u32)(np >> 32);
  SET_LAST_ERROR(0); RET((u32)np);
}
IMP(kernel32, GetFileSizeEx) { Object *o = file_of(c, ARG(0)); if (!o || !o->vf) { RET(0); return; } M64(ARG(1)) = vfs_size(o->vf); RET(1); }
IMP(kernel32, GetFileSize) { Object *o = file_of(c, ARG(0)); u64 s = o && o->vf ? vfs_size(o->vf) : 0; if (ARG(1)) M32(ARG(1)) = (u32)(s >> 32); RET((u32)s); }
IMP(kernel32, SetEndOfFile) { Object *o = file_of(c, ARG(0)); if (!o || !o->vf) { RET(0); return; } if (!vfs_truncate(o->vf, *vfs_pos(o->vf))) { SET_LAST_ERROR(vfs_mapped(o->vf) ? 1224 : 112); RET(0); return; } RET(1); }   // ERROR_USER_MAPPED_FILE, ERROR_DISK_FULL
IMP(kernel32, SetFileTime) { RET(1); }
IMP(kernel32, GetFileTime) { // (file, &made, &read, &written): the one time the file system keeps
  Object *o = file_of(c, ARG(0)); if (!o) { RET(0); return; }
  u64 t = o->vf ? vfs_mtime(o->vf) : FT; for (int i = 1; i < 4; i++) if (ARG(i)) M64(ARG(i)) = t;
  RET(1);
}
static u32 attrs_of(Object *o) { return o->vf && vfs_is_dir(o->vf) ? ATTR_DIR : ATTR_NORMAL; }
IMP(kernel32, GetFileInformationByHandle) {
  Object *o = file_of(c, ARG(0)); if (!o) { RET(0); return; }
  u64 b = ARG(1), size = o->vf ? vfs_size(o->vf) : 0, t = o->vf ? vfs_mtime(o->vf) : FT;
  memset((void *)GP(b), 0, 52);
  M32(b) = attrs_of(o); M64(b + 4) = t; M64(b + 12) = t; M64(b + 20) = t; M32(b + 28) = 0x5345524Bu;
  M32(b + 32) = (u32)(size >> 32); M32(b + 36) = (u32)size; M32(b + 40) = 1;
  { u64 id = o->vf ? (u64)(uptr)o->vf : 0; M32(b + 44) = (u32)(id >> 32); M32(b + 48) = (u32)id; }   // the file index: high, low (an address past 4 GiB in wasm64)
  RET(1);
}
IMP(kernel32, GetFileInformationByHandleEx) {
  Object *o = file_of(c, ARG(0)); if (!o) { RET(0); return; }
  u32 cls = (u32)ARG(1); u64 b = ARG(2), size = o->vf ? vfs_size(o->vf) : 0, t = o->vf ? vfs_mtime(o->vf) : FT;
  switch (cls) {
  case 0: memset((void *)GP(b), 0, 40); M64(b) = t; M64(b + 8) = t; M64(b + 16) = t; M64(b + 24) = t; M32(b + 32) = attrs_of(o); RET(1); return;          // FileBasicInfo
  case 1: memset((void *)GP(b), 0, 24); M64(b) = (size + 4095) & ~4095ull; M64(b + 8) = size; M32(b + 16) = 1; M8(b + 21) = attrs_of(o) == ATTR_DIR; RET(1); return; // FileStandardInfo
  case 9: M32(b) = attrs_of(o); M32(b + 4) = 0; RET(1); return;                                                                                             // FileAttributeTagInfo
  default: SET_LAST_ERROR(87); RET(0);
  }
}
IMP(kernel32, SetFileInformationByHandle) {
  Object *o = file_of(c, ARG(0)); if (!o || !o->vf) { RET(0); return; }
  u32 cls = (u32)ARG(1); u64 b = ARG(2);
  switch (cls) {
  case 6: if (!vfs_truncate(o->vf, M64(b))) { SET_LAST_ERROR(vfs_mapped(o->vf) ? 1224 : 112); RET(0); return; } RET(1); return;                         // FileEndOfFileInfo
  case 5: RET(1); return;                                                        // FileAllocationInfo
  case 0: RET(1); return;                                                        // FileBasicInfo
  case 4: o->delete_on_close = M8(b) != 0; RET(1); return;                      // FileDispositionInfo
  case 21: o->delete_on_close = (M32(b) & 1) != 0; RET(1); return;              // FileDispositionInfoEx
  case 3: case 22: {                                                             // FileRenameInfo(Ex)
    // FILE_RENAME_INFO: the flags, a root folder's handle (not read), the name's size in bytes, the name: the size is
    // after two pointer-sized places (at 16 for a 64-bit program, at 8 for a 32-bit one). The file is renamed by its
    // path, on whatever drive (vfs.c)
    int replace = cls == 3 ? M8(b) != 0 : (M32(b) & 1) != 0;
    u64 at = b + 2 * PTR_SIZE; u32 len = M32(at) / 2; wchar16 *w = calloc(len + 1, 2); memcpy(w, (void *)GP(at + 4), 2ull * len);
    char *to = rt_narrow(w); free(w);
    u32 e = vfs_rename_open(o->vf, to, replace); free(to);
    if (e) { SET_LAST_ERROR(e); RET(0); } else RET(1);
    return;
  }
  default: SET_LAST_ERROR(87); RET(0);
  }
}

// ---- names ----
static void attr_data(u64 b, u32 kind, u64 size, u64 t) {
  if (!t) t = FT;
  memset((void *)GP(b), 0, 36); M32(b) = kind == 2 ? ATTR_DIR : ATTR_NORMAL;
  M64(b + 4) = t; M64(b + 12) = t; M64(b + 20) = t; M32(b + 28) = (u32)(size >> 32); M32(b + 32) = (u32)size;
}
static u32 attributes(Cpu *c, const char *n) { u64 s; u32 k = vfs_stat(n, &s); if (!k) { SET_LAST_ERROR(2); return 0xFFFFFFFF; } return k == 2 ? ATTR_DIR : ATTR_NORMAL; }
IMP(kernel32, GetFileAttributesW) { char *n = name_w(ARG(0)); RET(attributes(c, n)); free(n); }
IMP(kernel32, GetFileAttributesA) { RET(attributes(c, GSTR(ARG(0)))); }
IMP(kernel32, GetFileAttributesExW) {
  char *n = name_w(ARG(0)); u64 s = 0; u32 k = vfs_stat(n, &s); u64 t = k == 1 ? vfs_time(n) : 0; free(n);
  if (!k) { SET_LAST_ERROR(2); RET(0); return; }
  attr_data(ARG(2), k, s, t); RET(1);
}
IMP(kernel32, GetFileAttributesExA) { // (name, level, WIN32_FILE_ATTRIBUTE_DATA *)
  const char *n = GSTR(ARG(0)); u64 s = 0; u32 k = vfs_stat(n, &s); u64 t = k == 1 ? vfs_time(n) : 0;
  if (!k) { SET_LAST_ERROR(2); RET(0); return; }
  attr_data(ARG(2), k, s, t); RET(1);
}
// attributes are not kept (a file is normal, a folder a folder): accepted for a name that exists
IMP(kernel32, SetFileAttributesW) { RET(1); }
IMP(kernel32, SetFileAttributesA) { if (!vfs_stat(GSTR(ARG(0)), 0)) { SET_LAST_ERROR(2); RET(0); return; } RET(1); }
static void result(Cpu *c, u32 e) { if (e && e != 183) { SET_LAST_ERROR(e); RET(0); } else if (e == 183) { SET_LAST_ERROR(183); RET(0); } else RET(1); }
// LockFileEx(file, flags, reserved, bytes low, bytes high, OVERLAPPED *) and UnlockFileEx(file, reserved, low, high,
// OVERLAPPED *): granted at once. The app is the only process here, so no lock is ever held by another
IMP(kernel32, LockFileEx) { if (!rt_handle_get(ARG(0))) { SET_LAST_ERROR(6); RET(0); return; } RET(1); }
IMP(kernel32, UnlockFileEx) { if (!rt_handle_get(ARG(0))) { SET_LAST_ERROR(6); RET(0); return; } RET(1); }
IMP(kernel32, CreateDirectoryW) { char *n = name_w(ARG(0)); result(c, vfs_mkdir(n)); free(n); }
IMP(kernel32, CreateDirectoryA) { result(c, vfs_mkdir(GSTR(ARG(0)))); }
IMP(kernel32, RemoveDirectoryW) { char *n = name_w(ARG(0)); result(c, vfs_remove(n, 1)); free(n); }
IMP(kernel32, RemoveDirectoryA) { result(c, vfs_remove(GSTR(ARG(0)), 1)); }
IMP(kernel32, DeleteFileW) { char *n = name_w(ARG(0)); result(c, vfs_remove(n, 0)); free(n); }
IMP(kernel32, DeleteFileA) { result(c, vfs_remove(GSTR(ARG(0)), 0)); }
IMP(kernel32, MoveFileExW) { char *a = name_w(ARG(0)), *b = name_w(ARG(1)); result(c, vfs_rename(a, b, (ARG(2) & 1) != 0)); free(a); free(b); }
IMP(kernel32, MoveFileW) { char *a = name_w(ARG(0)), *b = name_w(ARG(1)); result(c, vfs_rename(a, b, 0)); free(a); free(b); }
IMP(kernel32, CopyFileW) { char *a = name_w(ARG(0)), *b = name_w(ARG(1)); result(c, vfs_copy(a, b, ARG(2) != 0)); free(a); free(b); }
IMP(kernel32, MoveFileExA) { result(c, vfs_rename(ARG(0) ? GSTR(ARG(0)) : "", ARG(1) ? GSTR(ARG(1)) : "", (ARG(2) & 1) != 0)); }
// A name made whole as Windows does it (vfs_full), for the runtime's own use (kernel32.c: the path a DLL was loaded
// by). 0 for a name that is empty or all spaces, or too long.
int rt_full_path(const char *n, char *out, size_t cap) { return n[strspn(n, " ")] && vfs_full(n, out, cap); }
// (name, characters, buffer, &file part): a relative name is under the current folder. The file part is the last
// part's address in the buffer, or 0 for a name that ends in a separator (Microsoft: "If lpBuffer refers to a directory
// and not a file, lpFilePart receives zero"; the name is not looked for, so a separator is all that says so). An
// empty name, or one of spaces alone, has no full name: 0, as Windows (ERROR_INVALID_NAME since Windows 7; not on
// Microsoft's page), and one longer than the runtime's 1100 bytes none either. The W form counts in UTF-16 units, the names being UTF-8 here
static u32 full_name(Cpu *c, const char *name, char *full, size_t cap) {
  u32 e = !name[strspn(name, " ")] ? 123 : vfs_full(name, full, cap) ? 0 : 206;   // ERROR_INVALID_NAME, ERROR_FILENAME_EXCED_RANGE
  if (e) SET_LAST_ERROR(e);
  return !e;
}
IMP(kernel32, GetFullPathNameW) {
  char *n = name_w(ARG(0)); char full[1100]; wchar16 w[1100]; int ok = (int)full_name(c, n, full, sizeof full); free(n);
  if (!ok) { RET(0); return; }
  u32 len = (u32)rt_widen(full, w, 1100), cap = (u32)ARG(1), part = len;
  if (len + 1 > cap) { RET(len + 1); return; }
  memcpy(GWSTR(ARG(2)), w, 2 * (len + 1));
  while (part && w[part - 1] != '\\') part--;
  if (ARG(3)) MP(ARG(3)) = part && part < len ? ARG(2) + 2ull * part : 0;
  RET(len);
}
// (name, long name, characters): there are no short names here, so a file or a folder that is there has the name it was
// asked by; one that is not is an error. Its length, or the characters it needs with the terminator
IMP(kernel32, GetLongPathNameW) {
  char *n = name_w(ARG(0)); u32 kind = *n ? vfs_stat(n, 0) : 0; free(n);
  if (!kind) { SET_LAST_ERROR(2); RET(0); return; }
  u32 len = (u32)rt_wcslen(GWSTR(ARG(0))); if (!ARG(1) || (u32)ARG(2) < len + 1) { RET(len + 1); return; }
  memmove(GWSTR(ARG(1)), GWSTR(ARG(0)), 2ull * (len + 1)); RET(len);
}
// (file, name, characters, flags): the name in full: after "\\?\" with VOLUME_NAME_DOS (0), without its drive with VOLUME_NAME_NONE (4). A
// volume's GUID (1) or its device (2) is not known: ERROR_PATH_NOT_FOUND
IMP(kernel32, GetFinalPathNameByHandleW) {
  Object *o = file_of(c, ARG(0)); char full[1100]; wchar16 w[1110]; u32 fl = (u32)ARG(3) & 7;
  if (!o) { RET(0); return; }
  if (!o->vf || (fl && fl != 4)) { SET_LAST_ERROR(o->vf ? 3 : 6); RET(0); return; }
  strcpy(full, "\\\\?\\"); if (!vfs_app_path(o->vf, full + 4, sizeof full - 4)) { SET_LAST_ERROR(206); RET(0); return; }
  u32 n = (u32)rt_widen(fl ? full + 6 : full, w, 1110); if (!ARG(1) || (u32)ARG(2) < n + 1) { RET(n + 1); return; }
  memcpy(GWSTR(ARG(1)), w, 2ull * (n + 1)); RET(n);
}
// (file, access, sharing, flags): another handle on the same file, with a position of its own
IMP(kernel32, ReOpenFile) {
  Object *o = file_of(c, ARG(0)); char full[1100];
  if (!o) { RET(INVALID); return; }
  if (!o->vf || !vfs_app_path(o->vf, full, sizeof full)) { SET_LAST_ERROR(6); RET(INVALID); return; }
  RET(open_file(c, full, (u32)ARG(1), 3, (u32)ARG(3)));
}
IMP(kernel32, GetFullPathNameA) {
  char full[1100]; if (!full_name(c, ARG(0) ? GSTR(ARG(0)) : "", full, sizeof full)) { RET(0); return; }
  u32 need = (u32)strlen(full) + 1;
  if ((u32)ARG(1) < need) { RET(need); return; }
  strcpy(GSTR(ARG(2)), full);
  if (ARG(3)) { char *s = strrchr(GSTR(ARG(2)), '\\'); MP(ARG(3)) = s && s[1] ? ARG(2) + (u64)(s + 1 - GSTR(ARG(2))) : 0; }
  RET(need - 1);
}
// (size, buffer): the length, or the size needed with the zero; in UTF-16 units
IMP(kernel32, GetCurrentDirectoryW) { char d[1024]; wchar16 w[1024]; vfs_cwd(d, sizeof d); u32 l = (u32)rt_widen(d, w, 1024); if (ARG(0) <= l) { RET(l + 1); return; } memcpy(GWSTR(ARG(1)), w, 2 * (l + 1)); RET(l); }
IMP(kernel32, GetCurrentDirectoryA) { char d[1024]; vfs_cwd(d, sizeof d); u32 l = (u32)strlen(d); if (ARG(0) <= l) { RET(l + 1); return; } memcpy(GSTR(ARG(1)), d, l + 1); RET(l); }
IMP(kernel32, SetCurrentDirectoryW) { char *n = name_w(ARG(0)); result(c, vfs_chdir(n)); free(n); }
IMP(kernel32, SetCurrentDirectoryA) { result(c, vfs_chdir(GSTR(ARG(0)))); }
IMP(kernel32, GetTempPathW) { const char *d = "T:\\"; u32 l = 3; if (ARG(0) <= l) { RET(l + 1); return; } for (u32 i = 0; i <= l; i++) GWSTR(ARG(1))[i] = (u8)d[i]; RET(l); }
IMP(kernel32, GetDiskFreeSpaceExW) { // (folder, &free for the caller, &total, &free)
  u64 total = 64ull << 30, avail = 48ull << 30;
  if (ARG(1)) M64(ARG(1)) = avail; if (ARG(2)) M64(ARG(2)) = total; if (ARG(3)) M64(ARG(3)) = avail; RET(1);
}
IMP(kernel32, GetDiskFreeSpaceW) {
  if (ARG(1)) M32(ARG(1)) = 8; if (ARG(2)) M32(ARG(2)) = 512; if (ARG(3)) M32(ARG(3)) = 12582912; if (ARG(4)) M32(ARG(4)) = 16777216; RET(1);
}
IMP(kernel32, GetVolumeInformationW) { if (ARG(4)) M32(ARG(4)) = 0x5345524Bu; if (ARG(5)) M32(ARG(5)) = 255; if (ARG(6)) M32(ARG(6)) = 0x3; RET(1); }

// ---- directory listings: FindFirstFile / FindNextFile ----
typedef struct { char name[260]; int dir; u64 size, time; } Entry;   // time: a FILETIME, 0 none
typedef struct { Entry *e; int n, cap, at; char pattern[260]; } Find;
static int wild(const char *p, const char *s) {
  if (!*p) return !*s;
  if (*p == '*') { for (; ; s++) { if (wild(p + 1, s)) return 1; if (!*s) return 0; } }
  if (!*s) return 0;
  return (*p == '?' || tolower((u8)*p) == tolower((u8)*s)) && wild(p + 1, s + 1);
}
static void collect(void *ctx, const char *name, int dir, u64 size) {
  Find *f = ctx;
  if (!wild(f->pattern, name)) return;
  if (f->n == f->cap) { f->cap = f->cap ? f->cap * 2 : 32; f->e = realloc(f->e, sizeof(Entry) * (size_t)f->cap); }
  snprintf(f->e[f->n].name, 260, "%s", name); f->e[f->n].dir = dir; f->e[f->n].size = size; f->e[f->n].time = 0; f->n++;
}
static void fill(u64 b, const Entry *e) {
  memset((void *)GP(b), 0, 592);
  u64 t = e->time ? e->time : FT;
  M32(b) = e->dir ? ATTR_DIR : ATTR_NORMAL; M64(b + 4) = t; M64(b + 12) = t; M64(b + 20) = t;
  M32(b + 28) = (u32)(e->size >> 32); M32(b + 32) = (u32)e->size;
  wchar16 w[260]; size_t l = rt_widen(e->name, w, 260); if (l > 259) l = 259;   // cFileName: the name as UTF-16, as it was given
  memcpy((void *)GP(b + 44), w, 2 * l);
}
static u64 find_first(Cpu *c, const char *spec, u64 out) {
  char dir[1100]; snprintf(dir, sizeof dir, "%s", spec);
  char *sep = strrchr(dir, '\\'); char *sep2 = strrchr(dir, '/'); if (sep2 > sep) sep = sep2;
  Find *f = calloc(1, sizeof *f);
  if (sep) { snprintf(f->pattern, sizeof f->pattern, "%s", sep + 1); sep[1] = 0; } else { snprintf(f->pattern, sizeof f->pattern, "%s", dir); dir[0] = 0; }
  if (!strcmp(f->pattern, "*") || !strcmp(f->pattern, "*.*")) {
    strcpy(f->pattern, "*");
    if (vfs_stat(dir[0] ? dir : ".", 0) != 2) { free(f); SET_LAST_ERROR(3); return INVALID; }
    collect(f, ".", 1, 0); collect(f, "..", 1, 0);
  }
  vfs_list(dir[0] ? dir : ".", collect, f);
  // the folder an app is in is a mount: no listing of the folder above holds it, and an app may look for its own
  // (Thief Gold does for each folder of its resource path)
  if (!f->n && f->pattern[0] && !strpbrk(f->pattern, "*?:") && vfs_stat(spec, 0) == 2) collect(f, f->pattern, 1, 0);
  if (!f->n) { free(f->e); free(f); SET_LAST_ERROR(2); return INVALID; }
  // each file's own time (ezEngine's shader cache compares its sources' times with those it was built with)
  for (int i = 0; i < f->n; i++) if (!f->e[i].dir) { char full[1400]; snprintf(full, sizeof full, "%s%s", dir, f->e[i].name); f->e[i].time = vfs_time(full); }
  fill(out, &f->e[0]); f->at = 1;
  Object *o = rt_object_new(OBJ_FILE); o->fd = -2; o->vf = 0; o->view = (u64)(uptr)f;
  return rt_handle_new(o);
}
IMP(kernel32, FindFirstFileExW) { char *n = name_w(ARG(0)); RET(find_first(c, n, ARG(2))); free(n); }
IMP(kernel32, FindFirstFileW) { char *n = name_w(ARG(0)); RET(find_first(c, n, ARG(1))); free(n); }
IMP(kernel32, FindNextFileW) {
  Object *o = rt_handle_get(ARG(0)); Find *f = o ? (Find *)GP(o->view) : 0;
  if (!f || f->at >= f->n) { SET_LAST_ERROR(18); RET(0); return; } // ERROR_NO_MORE_FILES
  fill(ARG(1), &f->e[f->at++]); RET(1);
}
// the ANSI forms: WIN32_FIND_DATAA has the same head, then the name as bytes at +44
static void fill_a(u64 b, const Entry *e) {
  memset((void *)GP(b), 0, 320);
  u64 t = e->time ? e->time : FT;
  M32(b) = e->dir ? ATTR_DIR : ATTR_NORMAL; M64(b + 4) = t; M64(b + 12) = t; M64(b + 20) = t;
  M32(b + 28) = (u32)(e->size >> 32); M32(b + 32) = (u32)e->size;
  strncpy(GSTR(b + 44), e->name, 259);
}
static void find_first_a(Cpu *c, u64 name, u64 out) {
  u64 tmp = (uptr)malloc(592);
  u64 h = find_first(c, GSTR(name), tmp);
  if (h != INVALID) { Object *o = rt_handle_get(h); Find *f = (Find *)GP(o->view); fill_a(out, &f->e[f->at - 1]); }
  free((void *)GP(tmp)); RET(h);
}
IMP(kernel32, FindFirstFileA) { find_first_a(c, ARG(0), ARG(1)); }
// (name, info level, data, search op, filter, flags): the standard level's data; folders are not filtered apart
IMP(kernel32, FindFirstFileExA) { find_first_a(c, ARG(0), ARG(2)); }
IMP(kernel32, FindNextFileA) {
  Object *o = rt_handle_get(ARG(0)); Find *f = o ? (Find *)GP(o->view) : 0;
  if (!f || f->at >= f->n) { SET_LAST_ERROR(18); RET(0); return; } // ERROR_NO_MORE_FILES
  fill_a(ARG(1), &f->e[f->at++]); RET(1);
}
IMP(kernel32, FindClose) { Object *o = rt_handle_get(ARG(0)); if (o && o->view) { Find *f = (Find *)GP(o->view); free(f->e); free(f); o->view = 0; } rt_handle_close(ARG(0)); RET(1); }

// ---- the C runtime's: _findfirst64i32(spec, info), _findnext64i32(handle, info), _findclose(handle) ----
// _finddata64i32_t: attrib (_A_NORMAL 0, _A_SUBDIR 0x10), the times of its making, last use and last write as time_t at
// +8, +16 and +24, its size in 32 bits at +32, its name at +36 (260). -1 and ENOENT when there is none (left)
static void fill_c(u64 b, const Entry *e) {
  u64 t = ((e->time ? e->time : FT) - 116444736000000000ull) / 10000000;
  memset((void *)GP(b), 0, 36 + 260);
  M32(b) = e->dir ? ATTR_DIR : 0; M64(b + 8) = t; M64(b + 16) = t; M64(b + 24) = t; M32(b + 32) = (u32)e->size;
  strncpy(GSTR(b + 36), e->name, 259);
}
IMP(msvcrt, _findfirst64i32) {
  void *w = malloc(592); u64 h = find_first(c, GSTR(ARG(0)), (uptr)w); free(w);
  if (h == INVALID) { M32(THREAD(c)->teb + TEB_ERRNO) = 2; RET(-1); return; }
  Find *f = (Find *)GP(rt_handle_get(h)->view); fill_c(ARG(1), &f->e[0]); RET(h);
}
IMP(msvcrt, _findnext64i32) {
  Object *o = rt_handle_get(ARG(0)); Find *f = o ? (Find *)GP(o->view) : 0;
  if (!f || f->at >= f->n) { M32(THREAD(c)->teb + TEB_ERRNO) = f ? 2 : 22; RET(-1); return; }
  fill_c(ARG(1), &f->e[f->at++]); RET(0);
}
IMP(msvcrt, _findclose) {
  Object *o = rt_handle_get(ARG(0));
  if (!o || !o->view) { M32(THREAD(c)->teb + TEB_ERRNO) = 22; RET(-1); return; }
  Find *f = (Find *)GP(o->view); free(f->e); free(f); o->view = 0; rt_handle_close(ARG(0)); RET(0);
}

// ---- ntdll's file calls (Rust's standard library uses them for synchronous I/O) ----
// (FileHandle, Event, ApcRoutine, ApcContext, IoStatusBlock*, Buffer, Length, ByteOffset*, Key)
static void io_status(u64 iosb, u32 status, u64 n) { if (iosb) { M64(iosb) = status; M64(iosb + 8) = n; } }
// NtWriteFile's ByteOffset is where the write starts, in one step with it, and the file's position is after what was
// written then: a refused write leaves the position where it was (vfs_write_at). Microsoft's page for ZwWriteFile: a
// high part of -1 with a low part of FILE_WRITE_TO_END_OF_FILE (all ones: VFS_END is that value) starts "at the
// current end of file", and with FILE_USE_FILE_POINTER_POSITION (all ones but the last bit), as with no ByteOffset,
// "the current file position offset" is used
#define NT_USE_POSITION 0xFFFFFFFFFFFFFFFEull
IMP(ntdll, NtWriteFile) {
  Object *o = rt_handle_get(ARG(0)); u64 buf = M64(R[RSP] + 0x30), len = (u32)M64(R[RSP] + 0x38), off = M64(R[RSP] + 0x40), iosb = ARG(4);
  if (!o || o->type != OBJ_FILE) { RET(0xC0000008u); return; } // STATUS_INVALID_HANDLE
  u64 at = off ? M64(off) : NT_USE_POSITION;
  s64 n = !o->vf ? rt_file_write(o->fd, (void *)GP(buf), (u32)len) : at == NT_USE_POSITION ? vfs_write(o->vf, (void *)GP(buf), len) : vfs_write_at(o->vf, at, (void *)GP(buf), len);
  if (n < 0 && o->vf) { io_status(iosb, 0xC000007Fu, 0); RET(0xC000007Fu); return; }   // STATUS_DISK_FULL: no room for a file that long
  io_status(iosb, 0, n < 0 ? 0 : (u64)n); RET(0);
}
// NtReadFile's ByteOffset likewise: the read starts there in one step with it, as another thread may read the same handle
// meanwhile. The file is held, as ReadFile's is
IMP(ntdll, NtReadFile) {
  Object *o = rt_handle_hold(ARG(0)); u64 buf = M64(R[RSP] + 0x30), len = (u32)M64(R[RSP] + 0x38), off = M64(R[RSP] + 0x40), iosb = ARG(4);
  if (!o || o->type != OBJ_FILE) { if (o) rt_object_release(o); RET(0xC0000008u); return; }
  u64 at = off ? M64(off) : NT_USE_POSITION;
  s64 n = !o->vf ? rt_file_read(o->fd, (void *)GP(buf), (u32)len) : at == NT_USE_POSITION ? vfs_read(o->vf, (void *)GP(buf), len) : vfs_read_at(o->vf, at, (void *)GP(buf), len);
  rt_object_release(o);
  if (n <= 0 && len) { io_status(iosb, 0xC0000011u, 0); RET(0xC0000011u); return; } // STATUS_END_OF_FILE
  io_status(iosb, 0, (u64)n); RET(0);
}
// ntdll's calls that libuv looks up when it starts, and stops the program without. Nothing here has more to say than kernel32's
// functions do: STATUS_NOT_IMPLEMENTED, which libuv gives its caller as an error of that one call
static void nt_unanswered(Cpu *c, const char *name) { if (rt_trace) rt_log("ntdll: %s is not answered here", name); RET(0xC0000002u); }
IMP(ntdll, NtDeviceIoControlFile) { nt_unanswered(c, "NtDeviceIoControlFile"); }
IMP(ntdll, NtQueryInformationFile) { nt_unanswered(c, "NtQueryInformationFile"); }
IMP(ntdll, NtSetInformationFile) { nt_unanswered(c, "NtSetInformationFile"); }
IMP(ntdll, NtQueryVolumeInformationFile) { nt_unanswered(c, "NtQueryVolumeInformationFile"); }
IMP(ntdll, NtQueryDirectoryFile) { nt_unanswered(c, "NtQueryDirectoryFile"); }
IMP(ntdll, NtQuerySystemInformation) { nt_unanswered(c, "NtQuerySystemInformation"); }
IMP(ntdll, RtlNtStatusToDosError) { u32 s = (u32)ARG(0); RET(s == 0 ? 0 : s == 0xC0000002u ? 1 : s == 0xC0000011u ? 38 : s == 0xC0000034u ? 2 : s == 0xC0000008u ? 6 : 317); }
