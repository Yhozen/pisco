// SPDX-License-Identifier: GPL-2.0-or-later
// The app's file system (vfs.c). Paths are guest paths (UTF-8); errors are Win32 error codes.
#pragma once
typedef struct VFile VFile;
VFile *vfs_open(const char *path, u32 access, u32 disposition, u32 *err); // *err may be 183 on success
void vfs_close(VFile *f);
// the file once more, to be read, with a position of its own: a mapping's, whose views read their parts as they are made. Until
// vfs_unmap the file is not removed or renamed onto (5) nor emptied or cut (1224) by its name, and is this one's still when it is renamed
VFile *vfs_map(VFile *f);
void vfs_unmap(VFile *m);
int vfs_mapped(VFile *f);
int vfs_is_dir(VFile *f);
s64 vfs_read(VFile *f, void *dst, u64 n);
s64 vfs_write(VFile *f, const void *src, u64 n);
// the same at a place of the caller's, whatever the file's position (which they leave after what they moved, as a read
// and a write do): one step, so two threads may read one file at places of their own. A write at VFS_END is at the end
// of the file. A write is -1 when there is no room for a file that long
#define VFS_END (~0ull)
s64 vfs_read_at(VFile *f, u64 at, void *dst, u64 n);
s64 vfs_write_at(VFile *f, u64 at, const void *src, u64 n);
u64 vfs_size(VFile *f);
u64 *vfs_pos(VFile *f);
int vfs_truncate(VFile *f, u64 size);   // 0, and the file as it was: no room for one that long
u64 vfs_mtime(VFile *f);                     // a FILETIME: the file's own (rt/vfs.c), or a fixed one
u64 vfs_time(const char *path);              // a file's FILETIME by name, or 0 when it has none (a folder, a file of no zip)
const char *vfs_file_path(VFile *f);
int vfs_app_path(VFile *f, char *out, size_t cap);   // its name in full as the app gave it ("C:\x\y"), without a "\\?\" before it; 0: not known (a 32-bit app's), or too long
u32 vfs_stat(const char *path, u64 *size);   // 0 nothing, 1 file, 2 directory
u32 vfs_mkdir(const char *path);
u32 vfs_chdir(const char *path);                      // the current folder, where relative names start
void vfs_cwd(char *out, size_t cap);                  // its name, as the app sees it ("C:\\title" at the start)
int vfs_full(const char *in, char *out, size_t cap);  // a name in full (GetFullPathName); 0: it does not fit
u32 vfs_remove(const char *path, int dir);            // a folder: not the current one (32), not one that holds something (145), not a drive's root (5)
u32 vfs_rename(const char *from, const char *to, int replace);   // a folder with what the app wrote below it; not with a file open below it, nor a drive's root (5)
u32 vfs_rename_open(VFile *f, const char *to, int replace);      // an open file by its handle, which is the renamed file's then
void vfs_close_delete(VFile *f);                      // closes a file that goes with its handle (delete on close)
u32 vfs_copy(const char *from, const char *to, int fail_if_exists);   // CopyFile: 0 or the error; not onto itself (32)
void vfs_list(const char *path, void (*cb)(void *ctx, const char *name, int dir, u64 size), void *ctx);
int vfs_path(const char *in, char *out, size_t cap);
const char *vfs_title_dir(void);   // the exe's folder on C: (SW_EXE), the title's folder by another name; or 0
