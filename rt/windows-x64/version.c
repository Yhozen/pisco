// SPDX-License-Identifier: GPL-2.0-or-later
// version.dll: a file's version resource (VS_VERSIONINFO), read from the file through the app's drive, and the
// values in it. Rise of the Tomb Raider reads its own exe's at its start and stops without it. The sizes are
// Windows' (and Wine's): a version block is asked for at twice the resource's size and 4 bytes more, room Windows
// keeps for the ANSI functions' conversions, with "FE2X" after the resource.
#include "../rt.h"
#include "../vfs.h"

// The version resource of the PE file at `path` (a copy, *len bytes), or 0 with an error in *err: the file is not
// there (2, ERROR_FILE_NOT_FOUND), is not a PE image (1812, ERROR_RESOURCE_DATA_NOT_FOUND, as Wine answers), or has no
// version resource (1813, ERROR_RESOURCE_TYPE_NOT_FOUND)
static u8 *version_resource(const char *path, u32 *len, u32 *err) {
  VFile *f = vfs_open(path, 0x80000000u, 3, err);   // GENERIC_READ, OPEN_EXISTING
  if (!f) { if (!*err) *err = 2; return 0; }
  u8 *out = 0; u8 h[4096]; u64 size = vfs_size(f);
  *vfs_pos(f) = 0;
  s64 n = vfs_read(f, h, sizeof h); *err = 1812;
  u32 pe = n >= 0x40 ? *(u32 *)(h + 0x3C) : 0;
  if (n < 0x40 || h[0] != 'M' || h[1] != 'Z' || pe > (u64)n - 0x108 || memcmp(h + pe, "PE\0\0", 4)) goto done;
  u16 sections = *(u16 *)(h + pe + 6), opt = *(u16 *)(h + pe + 20), magic = *(u16 *)(h + pe + 24);
  u32 dir = pe + 24 + (magic == 0x20B ? 112 : 96) + 8 * 2;   // data directory 2: the resources
  u32 rsrc = *(u32 *)(h + dir), table = pe + 24 + opt;
  *err = 1813;   // ERROR_RESOURCE_TYPE_NOT_FOUND
  if (!rsrc || (u64)table + 40ull * sections > (u64)n) goto done;
  // an RVA's place in the file, by the section that holds it
  #define AT(rva, o) do { o = 0; for (u32 s_ = 0; s_ < sections; s_++) { const u8 *e_ = h + table + 40 * s_; u32 va_ = *(u32 *)(e_ + 12), raw_ = *(u32 *)(e_ + 16), ptr_ = *(u32 *)(e_ + 20); \
    if ((rva) >= va_ && (rva) < va_ + raw_) { o = (u64)ptr_ + ((rva) - va_); break; } } } while (0)
  u64 root; AT(rsrc, root);
  if (!root) goto done;
  // the directory's three levels: the type (16, RT_VERSION), its first name, that name's first language
  u64 at = root; u32 want = 16;
  for (int level = 0; level < 3; level++) {
    u8 d[16 + 8 * 64]; *vfs_pos(f) = at;
    if (vfs_read(f, d, sizeof d) < 16) goto done;
    u32 named = *(u16 *)(d + 12), ids = *(u16 *)(d + 14), entry = ~0u;
    for (u32 i = 0; i < named + ids && i < 64; i++) {
      u32 name = *(u32 *)(d + 16 + 8 * i);
      if (level == 0 ? (i >= named && name == want) : 1) { entry = *(u32 *)(d + 16 + 8 * i + 4); break; }
    }
    if (entry == ~0u) goto done;
    if (level < 2) { if (!(entry >> 31)) goto done; at = root + (entry & 0x7FFFFFFF); }
    else { if (entry >> 31) goto done; at = root + entry; }
  }
  u8 data[16]; *vfs_pos(f) = at;
  if (vfs_read(f, data, sizeof data) < 8) goto done;
  u32 rva = *(u32 *)data, bytes = *(u32 *)(data + 4); u64 off; AT(rva, off);
  #undef AT
  if (!off || !bytes || off + bytes > size) goto done;
  out = malloc(bytes); *vfs_pos(f) = off;
  if (vfs_read(f, out, bytes) != (s64)bytes) { free(out); out = 0; goto done; }
  *len = bytes; *err = 0;
done:
  vfs_close(f);
  return out;
}
static char *path_of(u64 w) { return w ? rt_narrow(GWSTR(w)) : strdup(""); }

// (file name, DWORD *handle): the size a version block of it needs, or 0 with the error
IMP(version, GetFileVersionInfoSizeW) {
  char *p = path_of(ARG(0)); u32 len = 0, err = 0; u8 *r = version_resource(p, &len, &err); free(p);
  if (ARG(1)) M32(ARG(1)) = 0;
  if (!r) { SET_LAST_ERROR(err); RET(0); return; }
  free(r); SET_LAST_ERROR(0); RET(len * 2 + 4);
}
// (file name, handle (ignored), bytes, block): the resource as it is, as much of it as there is room for, and "FE2X"
// after its block (at its wLength) where there is room
IMP(version, GetFileVersionInfoW) {
  char *p = path_of(ARG(0)); u32 len = 0, err = 0, room = (u32)ARG(2); u8 *r = version_resource(p, &len, &err); free(p);
  if (!r) { SET_LAST_ERROR(err); RET(0); return; }
  u32 n = len < room ? len : room, used = len >= 2 ? r[0] | r[1] << 8 : 0;
  memcpy((void *)GP(ARG(3)), r, n);
  if (used >= 2 && room > used) memcpy((void *)GP(ARG(3) + used), "FE2X", room - used < 4 ? room - used : 4);
  free(r); SET_LAST_ERROR(0); RET(1);
}
static int key_is(u64 key, const wchar16 *want, size_t n) {   // a node's key against one part of a path, case aside
  for (size_t i = 0; i < n; i++) {
    u32 a = M16(key + 2 * i), b = want[i];
    if (a >= 'a' && a <= 'z') a -= 32;
    if (b >= 'a' && b <= 'z') b -= 32;
    if (a != b) return 0;
  }
  return M16(key + 2 * n) == 0;
}
// (block, sub-block, void **value, UINT *length): "\" is the root's VS_FIXEDFILEINFO; any other path names the nodes
// under it ("\VarFileInfo\Translation", "\StringFileInfo\040904b0\ProductName"), whose value is given with the
// length the resource gives it: a string's in characters, a binary value's in bytes. FALSE when a part is not there
IMP(version, VerQueryValueW) {
  u64 node = ARG(0); const wchar16 *path = GWSTR(ARG(1));
  for (;;) {
    while (*path == '\\') path++;
    if (!*path) break;
    size_t n = 0; while (path[n] && path[n] != '\\') n++;
    u64 end = node + M16(node), child = (node + 6 + 2 * (rt_wcslen(GWSTR(node + 6)) + 1) + 3) & ~3ull;
    u32 vlen = M16(node + 2), text = M16(node + 4) == 1;
    child = (child + (text ? 2ull * vlen : vlen) + 3) & ~3ull;   // past the node's value: its children
    u64 found = 0;
    while (child + 6 < end && M16(child)) {
      if (key_is(child + 6, path, n)) { found = child; break; }
      child = (child + M16(child) + 3) & ~3ull;
    }
    if (!found) { if (ARG(3)) M32(ARG(3)) = 0; RET(0); return; }
    node = found; path += n;
  }
  u64 value = (node + 6 + 2 * (rt_wcslen(GWSTR(node + 6)) + 1) + 3) & ~3ull;
  if (ARG(2)) MP(ARG(2)) = value;
  if (ARG(3)) M32(ARG(3)) = M16(node + 2);
  RET(1);
}
