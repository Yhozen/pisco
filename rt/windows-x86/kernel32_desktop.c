// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32 for Windows desktop apps: what an old program's own C runtime asks for when it starts (the
// system's version, start-up information, the environment, character tables of the ANSI code page) and the
// ANSI functions the core runtime does not have. The system we describe is Windows XP SP3 unless the registry names
// another (the version of Windows, below), Western European (code page 1252): what a 2005 app was written for.
#include <ctype.h>
#include <pthread.h>
#include "../rt.h"
#include "../vfs.h"
#include "../windows/ini.h"

// OpenThread(access, inherit, thread id): a handle of its own to a thread that runs, or that has ended and still has a
// handle. (The 64-bit runtime refuses it: rt/windows-x64/desktop.c)
IMP(kernel32, OpenThread) {
  Object *o = rt_thread_hold((u32)ARG(2));
  if (!o) { SET_LAST_ERROR(87); RET(0); return; }   // ERROR_INVALID_PARAMETER: no such thread
  u64 h = rt_handle_new(o); rt_object_release(o); RET(h);
}

// ---- the version of Windows ----
// The one the registry names, as on Windows itself, where HKLM\Software\Microsoft\Windows NT\CurrentVersion and
// GetVersionEx describe the same system: CurrentVersion ("5.1"), CurrentBuildNumber ("2600") and CSDVersion
// ("Service Pack 3"). The base's is Windows XP SP3; a recipe's [registry] names another for an app that asks for a
// later one (BioShock Remastered: Windows 7 SP1, 6.1.7601). A workstation, one user.
int rt_registry_value(const char *key, const char *name, char *text, size_t cap);   // rt/windows/registry.c
typedef struct { u32 major, minor, build, sp; char csd[64]; } WinVer;
static const WinVer *winver(void) {
  static WinVer v; static int done;
  if (!done) {
    static const char key[] = "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows NT\\CurrentVersion";
    char t[64];
    if (rt_registry_value(key, "CurrentVersion", t, sizeof t)) {
      char *dot = strchr(t, '.'); v.major = (u32)atoi(t); v.minor = dot ? (u32)atoi(dot + 1) : 0;
      if (rt_registry_value(key, "CurrentBuildNumber", t, sizeof t)) v.build = (u32)atoi(t);
      if (rt_registry_value(key, "CSDVersion", v.csd, sizeof v.csd)) v.sp = (u32)atoi(v.csd + strcspn(v.csd, "0123456789"));
    } else { v.major = 5; v.minor = 1; v.build = 2600; v.sp = 3; strcpy(v.csd, "Service Pack 3"); }   // (a module run without its base's registry)
    done = 1;
  }
  return &v;
}
u32 rt_windows_major(void) { return winver()->major; }   // (msvcrt.dll's _winmajor: msvcrt32.c)
// (OSVERSIONINFOA *, or OSVERSIONINFOEXA * by its size): 148 or 156 bytes
IMP(kernel32, GetVersionExA) {
  u64 p = ARG(0); u32 size = M32(p); const WinVer *v = winver();
  if (size < 148) { SET_LAST_ERROR(122); RET(0); return; }
  memset((void *)GP(p + 4), 0, size - 4);
  M32(p + 4) = v->major; M32(p + 8) = v->minor; M32(p + 12) = v->build; M32(p + 16) = 2; // VER_PLATFORM_WIN32_NT
  strcpy(GSTR(p + 20), v->csd);
  if (size >= 156) { M16(p + 148) = (u16)v->sp; M16(p + 152) = 0x100; M8(p + 154) = 1; } // the service pack, single-user terminal services, a workstation
  RET(1);
}
// (OSVERSIONINFOW *, or OSVERSIONINFOEXW *): 276 or 284 bytes, the service pack's name as UTF-16
IMP(kernel32, GetVersionExW) {
  u64 p = ARG(0); u32 size = M32(p); const WinVer *v = winver();
  if (size < 276) { SET_LAST_ERROR(122); RET(0); return; }
  memset((void *)GP(p + 4), 0, size - 4);
  M32(p + 4) = v->major; M32(p + 8) = v->minor; M32(p + 12) = v->build; M32(p + 16) = 2;
  for (u32 i = 0; v->csd[i]; i++) M16(p + 20 + 2 * i) = (u8)v->csd[i];
  if (size >= 284) { M16(p + 276) = (u16)v->sp; M16(p + 280) = 0x100; M8(p + 282) = 1; }
  RET(1);
}
// the major and minor versions in the low word, the build in the high one
IMP(kernel32, GetVersion) { const WinVer *v = winver(); RET(v->major | v->minor << 8 | v->build << 16); }
// VerSetConditionMask(ULONGLONG mask, DWORD type bit, BYTE condition): the condition in the type's three bits (the
// highest type given); the mask comes back in EDX:EAX
IMP(kernel32, VerSetConditionMask) {
  u64 mask = ARG(0) | ARG(1) << 32; u32 type = (u32)ARG(2); u64 cond = (u8)ARG(3) & 7;
  if (type && cond) { int k = 7; while (k > 0 && !(type & (1u << k))) k--; mask |= cond << (3 * k); }
  RET64(mask);
}
static int version_holds(u32 have, u32 want, u32 cond) { // VER_EQUAL 1, GREATER 2, GREATER_EQUAL 3, LESS 4, LESS_EQUAL 5
  switch (cond) { case 1: return have == want; case 2: return have > want; case 3: return have >= want; case 4: return have < want; case 5: return have <= want; default: return 0; }
}
// (OSVERSIONINFOEX *, type mask, ULONGLONG condition mask), the service pack's name chars bytes long, as the 64-bit
// runtime's (rt/windows-x64/desktop.c): the version is compared as one number (major, minor, service pack major and
// minor), its parts after the first that differs not looked at; the build, the platform and the product type each by
// its own condition; the suites all (VER_AND, 6) or any (VER_OR, 7). ERROR_OLD_WIN_VERSION (1150) when it does not hold
static void verify_version(Cpu *c, u32 chars) {
  u64 p = ARG(0), sp = p + 20 + chars, cm = ARG(2) | ARG(3) << 32; u32 tm = (u32)ARG(1); const WinVer *v = winver();
  if (!tm || !cm) { SET_LAST_ERROR(160); RET(0); return; }   // ERROR_BAD_ARGUMENTS
  const u32 have[8] = {v->minor, v->major, v->build, 2, 0, v->sp, 0x100, 1};   // the type bits' order: minor, major, build, platform, SP minor, SP major, suites, product type
  const u32 want[8] = {M32(p + 8), M32(p + 4), M32(p + 12), M32(p + 16), M16(sp + 2), M16(sp), M16(sp + 4), M8(sp + 6)};
  int ok = 1;
  static const int order[4] = {1, 0, 5, 4};
  for (int i = 0; i < 4 && ok; i++) {
    int k = order[i]; if (!(tm & (1u << k))) continue;
    u32 cond = (u32)(cm >> (3 * k)) & 7;
    ok = version_holds(have[k], want[k], cond);
    if (have[k] != want[k] && cond != 1) break;   // decided by this part
  }
  for (int k = 2; k < 8 && ok; k++) if ((k == 2 || k == 3 || k >= 6) && (tm & (1u << k))) {
    u32 cond = (u32)(cm >> (3 * k)) & 7;
    ok = k == 6 ? (cond == 6 ? (have[6] & want[6]) == want[6] : (have[6] & want[6]) != 0) : version_holds(have[k], want[k], cond);
  }
  if (!ok) SET_LAST_ERROR(1150);
  RET(ok);
}
IMP(kernel32, VerifyVersionInfoA) { verify_version(c, 128); }
IMP(kernel32, VerifyVersionInfoW) { verify_version(c, 256); }

// One heap: a private heap is the process heap under another handle (the handle is a block of its own)
IMP(kernel32, SetHandleCount) { RET(ARG(0)); }

// STARTUPINFOA: nothing inherited, no window placement asked for

static const char *const environment[] = {"ALLUSERSPROFILE=C:\\Documents and Settings\\All Users", "COMPUTERNAME=PISCO", "ComSpec=C:\\WINDOWS\\system32\\cmd.exe",
  "NUMBER_OF_PROCESSORS=1", "OS=Windows_NT", "Path=C:\\WINDOWS\\system32;C:\\WINDOWS", "SystemDrive=C:", "SystemRoot=C:\\WINDOWS", "TEMP=C:\\WINDOWS\\Temp",
  "TMP=C:\\WINDOWS\\Temp", "USERNAME=player", "USERPROFILE=C:\\Documents and Settings\\player", "windir=C:\\WINDOWS"};
#define ENV_COUNT (sizeof environment / sizeof environment[0])
IMP(kernel32, GetEnvironmentStringsW) {
  size_t n = 1; for (unsigned i = 0; i < ENV_COUNT; i++) n += strlen(environment[i]) + 1;
  wchar16 *w = malloc(2 * n), *o = w;
  for (unsigned i = 0; i < ENV_COUNT; i++) { for (const char *s = environment[i]; *s; s++) *o++ = (u8)*s; *o++ = 0; }
  *o = 0; RET((uptr)w);
}
IMP(kernel32, GetEnvironmentStrings) {
  size_t n = 1; for (unsigned i = 0; i < ENV_COUNT; i++) n += strlen(environment[i]) + 1;
  char *a = malloc(n), *o = a;
  for (unsigned i = 0; i < ENV_COUNT; i++) { strcpy(o, environment[i]); o += strlen(o) + 1; }
  *o = 0; RET((uptr)a);
}
IMP(kernel32, FreeEnvironmentStringsW) { free((void *)GP(ARG(0))); RET(1); }
IMP(kernel32, FreeEnvironmentStringsA) { free((void *)GP(ARG(0))); RET(1); }


// There is no memory protection: any address that is not null can be read and written
IMP(kernel32, IsBadReadPtr) { RET(!ARG(0)); }
IMP(kernel32, IsBadWritePtr) { RET(!ARG(0)); }
IMP(kernel32, IsBadCodePtr) { RET(!ARG(0)); }

IMP(kernel32, InterlockedIncrement) { RET(__atomic_add_fetch((u32 *)GP(ARG(0)), 1, __ATOMIC_SEQ_CST)); }
IMP(kernel32, InterlockedDecrement) { RET(__atomic_sub_fetch((u32 *)GP(ARG(0)), 1, __ATOMIC_SEQ_CST)); }
IMP(kernel32, InterlockedExchange) { RET(__atomic_exchange_n((u32 *)GP(ARG(0)), (u32)ARG(1), __ATOMIC_SEQ_CST)); }
IMP(kernel32, InterlockedExchangeAdd) { RET(__atomic_fetch_add((u32 *)GP(ARG(0)), (u32)ARG(1), __ATOMIC_SEQ_CST)); }   // the value before

IMP(kernel32, GetConsoleCP) { RET(437); }

// ---- resources: the .rsrc of a lifted image, found through its PE header's data directory 2 ----
static u32 resource_dir(const ModuleDef *m, u32 *size) { // the directory's RVA, read from the image's file (its headers are not loaded)
  u8 h[1024];
  if (host_read_file(m->name, (u32)strlen(m->name), 0, sizeof h, (u64)(uptr)h) != sizeof h) return 0;
  u32 pe; memcpy(&pe, h + 0x3C, 4);
  if (pe > sizeof h - 0x100 || memcmp(h + pe, "PE\0\0", 4)) return 0;
  u32 rva; memcpy(&rva, h + pe + 24 + 96 + 8 * 2, 4); memcpy(size, h + pe + 24 + 96 + 8 * 2 + 4, 4);
  return rva;
}
// one level of the directory: the entry whose id (a number) or name (UTF-16, case-insensitive) matches `key`
static u32 resource_find(u64 root, u64 dir, u64 key, int wide) {
  u16 named = M16(dir + 12), ids = M16(dir + 14); u64 e = dir + 16;
  char want[128] = ""; u32 want_id = 0;
  if (key < 0x10000) want_id = (u32)key;
  else {
    if (wide) { const wchar16 *w = GWSTR(key); size_t i = 0; for (; w[i] && i < 127; i++) want[i] = (char)w[i]; want[i] = 0; }
    else snprintf(want, sizeof want, "%s", GSTR(key));
    if (want[0] == '#') { want_id = (u32)atoi(want + 1); want[0] = 0; }
  }
  for (u32 i = 0; i < (u32)named + ids; i++, e += 8) {
    u32 name = M32(e), off = M32(e + 4);
    if (i < named) {
      if (!want[0]) continue;
      u64 s = root + (name & 0x7FFFFFFF); u16 n = M16(s); if (strlen(want) != n) continue;
      int same = 1; for (u16 k = 0; k < n && same; k++) same = toupper((u8)want[k]) == toupper((int)(M16(s + 2 + 2 * k) & 0xFF));
      if (same) return off;
    } else if (!want[0] && name == want_id) return off;
  }
  return 0xFFFFFFFFu;
}
// FindResource(module, name, type): the data entry of the first language found
static u64 find_resource(Cpu *c, u64 module, u64 name, u64 type, int wide) {
  const ModuleDef *m = module ? rt_module_of(module) : &rt_modules[0];
  u32 size, rva = m ? resource_dir(m, &size) : 0;
  if (!rva) { SET_LAST_ERROR(1812); return 0; }   // ERROR_RESOURCE_DATA_NOT_FOUND
  u64 root = m->base + rva, at = root;
  u32 o = resource_find(root, at, type, wide); if (o == 0xFFFFFFFFu || !(o >> 31)) { SET_LAST_ERROR(1813); return 0; }   // ERROR_RESOURCE_TYPE_NOT_FOUND
  at = root + (o & 0x7FFFFFFF);
  o = resource_find(root, at, name, wide); if (o == 0xFFFFFFFFu || !(o >> 31)) { SET_LAST_ERROR(1814); return 0; }    // ERROR_RESOURCE_NAME_NOT_FOUND
  at = root + (o & 0x7FFFFFFF);
  if (M16(at + 12) + M16(at + 14) == 0) { SET_LAST_ERROR(1815); return 0; }
  o = M32(at + 16 + 4);                          // the first language
  if (o >> 31) { SET_LAST_ERROR(1815); return 0; }
  return root + o;                               // IMAGE_RESOURCE_DATA_ENTRY: data RVA, size, code page
}
IMP(kernel32, FindResourceA) { RET(find_resource(c, ARG(0), ARG(1), ARG(2), 0)); }
IMP(kernel32, FindResourceW) { RET(find_resource(c, ARG(0), ARG(1), ARG(2), 1)); }
IMP(kernel32, LoadResource) { const ModuleDef *m = ARG(0) ? rt_module_of(ARG(0)) : &rt_modules[0]; RET(m && ARG(1) ? m->base + M32(ARG(1)) : 0); }
IMP(kernel32, LockResource) { RET(ARG(0)); }
IMP(kernel32, SizeofResource) { RET(ARG(1) ? M32(ARG(1) + 4) : 0); }
IMP(kernel32, FreeResource) { RET(0); }

// ---- paths ----
static const char temp_dir[] = "C:\\WINDOWS\\Temp\\";
IMP(kernel32, GetTempPathA) { u32 n = (u32)ARG(0), need = (u32)sizeof temp_dir; if (n < need) { RET(need); return; } memcpy(GSTR(ARG(1)), temp_dir, need); RET(need - 1); }
static u32 temp_file_name(const char *path, const char *prefix, u32 unique, char *out) {
  static u32 seq; u32 u = unique ? unique : ++seq;
  snprintf(out, 260, "%s%s%.3s%X.tmp", path, *path && path[strlen(path) - 1] != '\\' ? "\\" : "", prefix, u & 0xFFFF);
  if (!unique) { u32 e; VFile *f = vfs_open(out, 0x40000000u, 2, &e); if (f) vfs_close(f); }   // created empty, as Windows does
  return u & 0xFFFF;
}
IMP(kernel32, GetTempFileNameA) { char out[300]; u32 u = temp_file_name(GSTR(ARG(0)), ARG(1) ? GSTR(ARG(1)) : "", (u32)ARG(2), out); strcpy(GSTR(ARG(3)), out); RET(u); }
IMP(kernel32, GetTempFileNameW) {
  char *p = rt_narrow(GWSTR(ARG(0))), *x = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup(""), out[300];
  u32 u = temp_file_name(p, x, (u32)ARG(2), out); free(p); free(x);
  size_t i = 0; for (; out[i]; i++) M16(ARG(3) + 2 * i) = (u8)out[i]; M16(ARG(3) + 2 * i) = 0;
  RET(u);
}
IMP(kernel32, MoveFileA) { u32 e = vfs_rename(GSTR(ARG(0)), GSTR(ARG(1)), 0); if (e) SET_LAST_ERROR(e); RET(e == 0); }

// ---- memory, strings, atomics ----
IMP(kernel32, GlobalMemoryStatus) { // MEMORYSTATUS: a 2 GB machine with most of it free
  u64 p = ARG(0); M32(p) = 32; M32(p + 4) = 25;
  M32(p + 8) = 0x7FFFFFFFu; M32(p + 12) = 0x60000000u; M32(p + 16) = 0x7FFFFFFFu; M32(p + 20) = 0x70000000u; M32(p + 24) = 0x7FFE0000u; M32(p + 28) = 0x70000000u;
}
// MEMORYSTATUSEX: the same machine as GlobalMemoryStatus's, in 64-bit fields (Prey's start reports it)
IMP(kernel32, GlobalMemoryStatusEx) {
  u64 p = ARG(0); if (M32(p) != 64) { SET_LAST_ERROR(87); RET(0); return; }
  M32(p + 4) = 25; M64(p + 8) = 0x7FFFFFFFu; M64(p + 16) = 0x60000000u; M64(p + 24) = 0xFFFFFFFFu; M64(p + 32) = 0xE0000000u;
  M64(p + 40) = 0x7FFE0000u; M64(p + 48) = 0x70000000u; M64(p + 56) = 0;
  RET(1);
}
// the working set's bounds: Windows takes them as a hint; there is no paging here
IMP(kernel32, SetProcessWorkingSetSize) { RET(1); }
IMP(kernel32, InterlockedCompareExchange) { u32 want = (u32)ARG(2); __atomic_compare_exchange_n((u32 *)GP(ARG(0)), &want, (u32)ARG(1), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); RET(want); }
IMP(kernel32, IsDBCSLeadByte) { RET(0); }

// ---- the environment's variables: the table above, then what the app sets ----
static char *set_names[32], *set_values[32]; static unsigned set_count;
static const char *env_get(const char *name) {
  for (unsigned i = 0; i < set_count; i++) if (!strcasecmp(set_names[i], name)) return set_values[i];
  size_t l = strlen(name);
  for (unsigned i = 0; i < ENV_COUNT; i++) if (!strncasecmp(environment[i], name, l) && environment[i][l] == '=') return environment[i] + l + 1;
  return 0;
}
IMP(kernel32, GetEnvironmentVariableA) { // (name, buffer, size): the length without the zero, or the size needed with it
  const char *v = env_get(GSTR(ARG(0)));
  if (!v) { SET_LAST_ERROR(203); RET(0); return; }   // ERROR_ENVVAR_NOT_FOUND
  u32 n = (u32)strlen(v), cap = (u32)ARG(2);
  if (n + 1 > cap) { RET(n + 1); return; }
  memcpy(GSTR(ARG(1)), v, n + 1); RET(n);
}
static void env_set(const char *name, const char *value) {
  unsigned i = 0; while (i < set_count && strcasecmp(set_names[i], name)) i++;
  if (i == set_count) { if (set_count == 32) return; set_names[set_count++] = strdup(name); } else free(set_values[i]);
  set_values[i] = strdup(value ? value : "");
}
IMP(kernel32, SetEnvironmentVariableA) { env_set(GSTR(ARG(0)), ARG(1) ? GSTR(ARG(1)) : 0); RET(1); }
IMP(kernel32, SetEnvironmentVariableW) { char *n = rt_narrow(GWSTR(ARG(0))), *v = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0; env_set(n, v); free(n); free(v); RET(1); }

// ---- folders and drives: the system's are C:\WINDOWS's (the current folder: rt/files.c) ----
static u32 copy_out(Cpu *c, const char *s, u64 buf, u32 cap) { u32 n = (u32)strlen(s); if (n + 1 > cap) return n + 1; memcpy(GSTR(buf), s, n + 1); return n; }
IMP(kernel32, GetSystemDirectoryA) { RET(copy_out(c, "C:\\WINDOWS\\system32", ARG(0), (u32)ARG(1))); }
IMP(kernel32, GetWindowsDirectoryA) { RET(copy_out(c, "C:\\WINDOWS", ARG(0), (u32)ARG(1))); }
// the wide forms: the length without the zero, or the size needed with it when the buffer is too small
static u32 copy_out_w(const char *s, u64 buf, u32 cap) {
  u32 n = (u32)strlen(s); if (!buf || cap < n + 1) return n + 1;
  for (u32 i = 0; i <= n; i++) M16(buf + 2 * i) = (u8)s[i];
  return n;
}
IMP(kernel32, GetSystemDirectoryW) { RET(copy_out_w("C:\\WINDOWS\\system32", ARG(0), (u32)ARG(1))); }
IMP(kernel32, GetWindowsDirectoryW) { RET(copy_out_w("C:\\WINDOWS", ARG(0), (u32)ARG(1))); }
IMP(kernel32, GetDriveTypeA) { // DRIVE_FIXED for C:, DRIVE_NO_ROOT_DIR for the others
  const char *p = ARG(0) ? GSTR(ARG(0)) : "C:"; RET((p[0] == 'C' || p[0] == 'c') ? 3 : 1);
}
// (characters, buffer): the drives' roots, each with its zero, and one more zero: there is C:. The length without the
// last zero, or the size needed with it
IMP(kernel32, GetLogicalDrives) { RET(4); }   // a bit a drive: C: alone
IMP(kernel32, GetLogicalDriveStringsA) { static const char d[] = "C:\\\0"; if ((u32)ARG(0) < sizeof d) { RET(sizeof d); return; } memcpy(GSTR(ARG(1)), d, sizeof d); RET(sizeof d - 1); }
// (root, name, its size, &serial number, &longest file name, &flags, file system, its size): C:, a volume with no
// name, the serial number the wide form gives (rt/files.c), NTFS that keeps names' case. No other drive is there
IMP(kernel32, GetVolumeInformationA) {
  const char *p = ARG(0) ? GSTR(ARG(0)) : "C:\\";
  if (p[0] != 'C' && p[0] != 'c') { SET_LAST_ERROR(3); RET(0); return; }   // ERROR_PATH_NOT_FOUND
  if (ARG(1) && ARG(2)) M8(ARG(1)) = 0;
  if (ARG(3)) M32(ARG(3)) = 0x5345524Bu; if (ARG(4)) M32(ARG(4)) = 255; if (ARG(5)) M32(ARG(5)) = 0x3;
  if (ARG(6)) { if ((u32)ARG(7) < 5) { SET_LAST_ERROR(24); RET(0); return; } memcpy(GSTR(ARG(6)), "NTFS", 5); }   // ERROR_BAD_LENGTH
  RET(1);
}
IMP(kernel32, GetDiskFreeSpaceA) { // (root, sectors per cluster, bytes per sector, free clusters, clusters): 2 GB free of 4
  if (ARG(1)) M32(ARG(1)) = 8; if (ARG(2)) M32(ARG(2)) = 512; if (ARG(3)) M32(ARG(3)) = 524288; if (ARG(4)) M32(ARG(4)) = 1048576; RET(1);
}
IMP(kernel32, GetDiskFreeSpaceExA) { // (root, &free for the caller, &total, &free): the same 2 GB free of 4
  u64 total = 4ull << 30, avail = 2ull << 30;
  if (ARG(1)) M64(ARG(1)) = avail; if (ARG(2)) M64(ARG(2)) = total; if (ARG(3)) M64(ARG(3)) = avail; RET(1);
}
IMP(kernel32, GetProfileStringA) { // win.ini has nothing: the default (app, key, default, buffer, size)
  const char *d = ARG(2) ? GSTR(ARG(2)) : ""; u32 cap = (u32)ARG(4), n = (u32)strlen(d);
  if (!cap) { RET(0); return; } if (n >= cap) n = cap - 1;
  memcpy(GSTR(ARG(3)), d, n); GSTR(ARG(3))[n] = 0; RET(n);
}
// (section, name, default, buffer, size, file): the characters copied; with no name, the section's names, with no section
// every section's, each with its zero and one more at the end
static char *profile_file(u64 file) {
  const char *n = file ? GSTR(file) : "win.ini"; if (strpbrk(n, "\\/:")) return strdup(n);
  char *f = malloc(strlen(n) + 16); sprintf(f, "C:\\WINDOWS\\%s", n); return f;
}
IMP(kernel32, GetPrivateProfileStringA) {
  const char *s = ARG(0) ? GSTR(ARG(0)) : 0, *k = ARG(1) ? GSTR(ARG(1)) : 0; char *f = profile_file(ARG(5)), *to = GSTR(ARG(3)); u32 cap = (u32)ARG(4), n;
  size_t used = 0; char *v = ini_value(f, s, k, &used); free(f);
  if (!ARG(3) || !cap) { free(v); RET(0); return; }
  if (!s || !k) {
    int cut = used + 1 > cap; n = cut ? (cap > 2 ? cap - 2 : 0) : (u32)used; memcpy(to, v, n); to[n] = 0; if (n + 1 < cap) to[n + 1] = 0;
  } else {
    if (!v) { v = strdup(ARG(2) ? GSTR(ARG(2)) : ""); size_t l = strlen(v); while (l && v[l - 1] == ' ') v[--l] = 0; }
    n = (u32)strlen(v); if (n >= cap) n = cap - 1; memcpy(to, v, n); to[n] = 0;
  }
  free(v); RET(n);
}
IMP(kernel32, GetPrivateProfileIntA) { // (section, name, default, file): decimal, or hexadecimal after 0x
  char *f = profile_file(ARG(3)), *v = ini_value(f, GSTR(ARG(0)), GSTR(ARG(1)), 0);
  RET(v ? (u32)strtoll(v, 0, !strncasecmp(v, "0x", 2) ? 16 : 10) : (u32)ARG(2)); free(f); free(v);
}
IMP(kernel32, HeapCompact) { RET(256u << 20); }   // (heap, flags): the largest free block; there is nothing to join
IMP(kernel32, DebugBreak) { rt_fatal("DebugBreak() called from 0x%x: no debugger is here to take it", M32(R[RSP])); }
// there is no console: what is asked of one fails (ERROR_INVALID_HANDLE)
IMP(kernel32, ReadConsoleInputA) { SET_LAST_ERROR(6); if (ARG(3)) M32(ARG(3)) = 0; RET(0); }
IMP(kernel32, FileTimeToDosDateTime) { // (FILETIME *, date *, time *): from 1980, in steps of two seconds
  u64 s = M64(ARG(0)) / 10000000, days = s / 86400, t = s % 86400, z = days + 584694, era, doe, yoe, doy, mp;   // days since 1601-01-01, then civil from days (March-based years)
  era = z / 146097; doe = z - era * 146097; yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; doy = doe - (365 * yoe + yoe / 4 - yoe / 100); mp = (5 * doy + 2) / 153;
  u32 day = (u32)(doy - (153 * mp + 2) / 5 + 1), month = (u32)(mp < 10 ? mp + 3 : mp - 9), year = (u32)(yoe + era * 400 + (month <= 2));
  if (year < 1980 || year > 2107) { SET_LAST_ERROR(87); RET(0); return; }
  M16(ARG(1)) = (u16)((year - 1980) << 9 | month << 5 | day); M16(ARG(2)) = (u16)(t / 3600 << 11 | t / 60 % 60 << 5 | t % 60 / 2); RET(1);
}
IMP(kernel32, CopyFileA) { u32 e = vfs_copy(GSTR(ARG(0)), GSTR(ARG(1)), ARG(2) != 0); if (e) SET_LAST_ERROR(e); RET(e == 0); }   // (from, to, fail if it exists)
IMP(kernel32, SetErrorMode) { static u32 mode; u32 old = mode; mode = (u32)ARG(0); RET(old); }
IMP(kernel32, SetConsoleCtrlHandler) { RET(1); }
IMP(kernel32, lstrcatW) { u64 d = ARG(0), s = ARG(1); u16 ch; if (!d || !s) { RET(0); return; } while (M16(d)) d += 2; do { ch = M16(s); M16(d) = ch; d += 2; s += 2; } while (ch); RET(ARG(0)); }
IMP(kernel32, lstrcatA) { strcat(GSTR(ARG(0)), GSTR(ARG(1))); RET(ARG(0)); }
IMP(kernel32, lstrcpyA) { char *to = GSTR(ARG(0)); const char *from = GSTR(ARG(1)); memmove(to, from, strlen(from) + 1); RET(ARG(0)); }
IMP(kernel32, GetSystemDefaultLCID) { RET(0x0409); }   // as the language (GetSystemDefaultLangID)
// (heap, class, information, its size): the low-fragmentation heap (class 0) and an end at corruption (1) are taken;
// there is one heap here, and neither changes it
IMP(kernel32, HeapSetInformation) { if ((u32)ARG(1) > 1) { SET_LAST_ERROR(87); RET(0); return; } RET(1); }
// (thread, exit code): a thread ends itself this way, and one that has ended stays ended. Another one that runs cannot
// be stopped from outside (a thread here is a worker, which may hold a lock of the runtime): said, and refused
IMP(kernel32, TerminateThread) {
  Object *o = ARG(0) == PSEUDO_THREAD ? THREAD(c)->handle : rt_handle_get(ARG(0));
  if (!o || o->type != OBJ_THREAD) { SET_LAST_ERROR(6); RET(0); return; }
  if (o == THREAD(c)->handle) rt_thread_exit(c, (u32)ARG(1));
  if (o->signaled) { RET(1); return; }
  rt_log("kernel32: TerminateThread of a running thread: refused"); SET_LAST_ERROR(5); RET(0);
}
// Other programs are not started: an app that starts one (a settings program, a web page) is told it was not found
IMP(kernel32, WinExec) { rt_log("kernel32: WinExec \"%s\": other programs are not started", GSTR(ARG(0))); RET(2); }
// ---- a program beside the exe, started (docs/spec/platforms/windows.md#a-program-beside-the-exe) ----
// The host starts it when a module was made of it (<name>.exe.wasm beside it: web/run-node.mjs), with a memory of its own.
// A thread here waits for its end and signals the process's handle, so the waits of the rest of the runtime serve it
__attribute__((import_module("host"), import_name("proc_spawn"))) int host_proc_spawn(const char *name, u32 nlen, const char *env, u32 elen);
__attribute__((import_module("host"), import_name("proc_join"))) u32 host_proc_join(int pid);
extern pthread_mutex_t rt_wait_lock;
void rt_signal(void);
void rt_object_drop(Object *o);
static void *join_child(void *arg) {
  Object *o = arg; u32 code = host_proc_join((int)(o->key / 4));
  pthread_mutex_lock(&rt_wait_lock); o->count = code; o->signaled = 1; rt_signal(); rt_object_drop(o); pthread_mutex_unlock(&rt_wait_lock);
  return 0;
}
// `app` and `line` as CreateProcess has them (UTF-8; either may be 0). Returns 0 and fills `pi`, or Windows' error
static u32 start_program(const char *app, const char *line, const char *cwd, u32 flags, u64 env, u64 pi) {
  char first[600] = "", path[1024], folder[1100] = "";
  if (!app && line) {   // the program is the line's first word, between quotes or up to a space
    const char *s = line + (line[0] == '"'), *e = strchr(s, line[0] == '"' ? '"' : ' ');
    snprintf(first, sizeof first, "%.*s", e ? (int)(e - s) : (int)strlen(s), s); app = first;
  }
  if (!app || !*app) return 87;
  if (!vfs_path(app, path, sizeof path)) return 2;
  const char *name = !strncmp(path, "game/", 5) ? path + 5 : 0; u64 size;
  if (!name || strchr(name, '/') || vfs_stat(app, &size) != 1) return 2;   // (only a program in the exe's folder)
  if (flags & ~0x08000400u) return 50;   // (CREATE_NO_WINDOW and CREATE_UNICODE_ENVIRONMENT change nothing here)
  if (env) return 50;
  if (cwd) { if (vfs_stat(cwd, &size) != 2 || !vfs_full(cwd, folder, sizeof folder)) return 267; }   // ERROR_DIRECTORY
  else vfs_cwd(folder, sizeof folder);
  // its settings, a line each: its command line and its folder (SW_PID, which is its own, the host adds)
  size_t n = strlen(line ? line : app) + strlen(folder) + 64; char *set = malloc(n);
  int len = snprintf(set, n, "SW_CMDLINE=%s%c", line ? line : app, 0);
  len += snprintf(set + len, n - len, "SW_CWD=%s", folder);
  int pid = host_proc_spawn(name, (u32)strlen(name), set, (u32)len);
  free(set);
  if (pid < 0) return -pid;
  Object *o = rt_object_new(OBJ_PROCESS); o->key = 4u * pid;
  u64 process = rt_handle_new(o), thread = rt_handle_new(o);   // (the first thread's handle waits as the process's does)
  pthread_mutex_lock(&rt_wait_lock); o->refs++; pthread_mutex_unlock(&rt_wait_lock);
  pthread_t t; if (pthread_create(&t, 0, join_child, o)) rt_fatal("no thread to wait for the program");
  pthread_detach(t);
  M32(pi) = (u32)process; M32(pi + 4) = (u32)thread; M32(pi + 8) = (u32)o->key; M32(pi + 12) = (u32)o->key + 1;
  return 0;
}
static void create_process(Cpu *c, const char *app, const char *line, const char *cwd) {
  u32 error = start_program(app, line, cwd, (u32)ARG(5), ARG(6), ARG(9));
  if (!error) { RET(1); return; }
  rt_log("kernel32: CreateProcess \"%s\": not started (error %u): only a program beside the exe that has a module is", line ? line : app ? app : "", error);
  SET_LAST_ERROR(error); RET(0);
}
IMP(kernel32, CreateProcessA) { create_process(c, ARG(0) ? GSTR(ARG(0)) : 0, ARG(1) ? GSTR(ARG(1)) : 0, ARG(7) ? GSTR(ARG(7)) : 0); }
IMP(kernel32, CreateProcessW) {
  char *app = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : 0, *line = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0, *cwd = ARG(7) ? rt_narrow(GWSTR(ARG(7))) : 0;
  create_process(c, app, line, cwd); free(app); free(line); free(cwd);
}
IMP(kernel32, GetExitCodeProcess) { // (process, &code): STILL_ACTIVE for this one and for a program that runs
  Object *o = rt_handle_get(ARG(0));
  if (ARG(0) != PSEUDO_PROCESS && (!o || o->type != OBJ_PROCESS)) { SET_LAST_ERROR(6); RET(0); return; }
  M32(ARG(1)) = ARG(0) != PSEUDO_PROCESS && o->signaled ? (u32)o->count : 259; RET(1);
}
IMP(kernel32, AttachConsole) { SET_LAST_ERROR(6); RET(0); }     // there is no parent console
IMP(kernel32, SetConsoleMode) { SET_LAST_ERROR(6); RET(0); }    // and no console: what a program writes goes to the log
IMP(kernel32, SetConsoleTextAttribute) { SET_LAST_ERROR(6); RET(0); }
// (SYSTEM_POWER_STATUS *): mains power, no battery, nothing known of how long one would last
IMP(kernel32, GetSystemPowerStatus) {
  u64 p = ARG(0); if (!p) { SET_LAST_ERROR(87); RET(0); return; }
  M8(p) = 1; M8(p + 1) = 128; M8(p + 2) = 255; M8(p + 3) = 0; M32(p + 4) = M32(p + 8) = 0xFFFFFFFFu; RET(1);
}
IMP(shell32, ShellExecuteA) { rt_log("shell32: ShellExecute %s \"%s\": other programs are not started", ARG(1) ? GSTR(ARG(1)) : "open", ARG(2) ? GSTR(ARG(2)) : ""); RET(2); }
// (process, PROCESS_MEMORY_COUNTERS (40 bytes) or its _EX form (44), size): what the heap, the committed pages, the file
// mappings and the images hold now, and the most of that a caller was ever told. No page faults counted, no quotas kept
IMP(kernel32, K32GetProcessMemoryInfo) {
  u64 p = ARG(1); u32 size = (u32)ARG(2);
  Object *o = ARG(0) == PSEUDO_PROCESS ? 0 : rt_handle_get(ARG(0)); if (ARG(0) != PSEUDO_PROCESS && (!o || o->type != OBJ_PROCESS)) { SET_LAST_ERROR(6); RET(0); return; }   // ERROR_INVALID_HANDLE
  if (!p || size < 40) { SET_LAST_ERROR(p ? 122 : 87); RET(0); return; }
  static u32 most; RtMemCensus m; rt_memory_census(&m); u64 sum = m.heap + m.committed + m.mapped; for (unsigned i = 0; i < rt_module_count; i++) sum += rt_modules[i].size;
  u32 now = sum > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)sum, top = __atomic_load_n(&most, __ATOMIC_RELAXED);
  while (now > top && !__atomic_compare_exchange_n(&most, &top, now, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
  if (now > top) top = now;
  memset((void *)GP(p), 0, size >= 44 ? 44 : 40); M32(p) = size >= 44 ? 44 : 40;
  M32(p + 8) = top; M32(p + 12) = now;     // PeakWorkingSetSize, WorkingSetSize
  M32(p + 32) = now; M32(p + 36) = top;    // PagefileUsage, PeakPagefileUsage
  if (size >= 44) M32(p + 40) = now;       // PrivateUsage
  RET(1);
}
IMP(kernel32, K32EnumProcesses) {   // (process ids, bytes, &bytes used): this one, which is all there is to see (GetCurrentProcessId's)
  if (!ARG(0) || !ARG(2)) { SET_LAST_ERROR(87); RET(0); return; }
  u32 n = (u32)ARG(1) >= 4 ? 4 : 0; if (n) M32(ARG(0)) = 4; M32(ARG(2)) = n; RET(1);
}
IMP(kernel32, FatalAppExitA) { rt_fatal("FatalAppExit: %s", ARG(1) ? GSTR(ARG(1)) : ""); }
// ---- named pipes: there is no other process to talk to, so none is made ----
// (name, open mode, pipe mode, instances, out size, in size, timeout, security): INVALID_HANDLE_VALUE, ERROR_NOT_SUPPORTED
IMP(kernel32, CreateNamedPipeA) { SET_LAST_ERROR(50); RET(0xFFFFFFFFu); }
