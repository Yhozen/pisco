// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32 as an Unreal Engine 5 program asks it between its first initialiser and its first frame: what the process
// is (its name, its memory, its handles, no job), the machine (one NUMA node, mains power, enough memory), the console it
// does not have, .ini files, and resources read from an image. tests/run.sh unreal64 checks each.
#include <strings.h>
#include "rt.h"
#include "vfs.h"

static void put_wide(u64 to, const char *s, u32 max) { u32 i = 0; for (; s[i] && i + 1 < max; i++) M16(to + 2 * i) = (u8)s[i]; M16(to + 2 * i) = 0; }
static int bad(Cpu *c, u32 e) { SET_LAST_ERROR(e); return 0; }
static int this_process(u64 h) { if (h == PSEUDO_PROCESS) return 1; Object *o = rt_handle_get(h); return o && o->type == OBJ_PROCESS; }

// ---- the process: in no job, alone ----
IMP(kernel32, GetProcessId) { RET(this_process(ARG(0)) ? 4 : bad(c, 6)); }   // (GetCurrentProcessId's)
IMP(kernel32, IsProcessInJob) { if (!this_process(ARG(0)) || !ARG(2)) { RET(bad(c, ARG(2) ? 6 : 87)); return; } M32(ARG(2)) = 0; RET(1); }   // (process, job or 0, &answer)
// (job or 0, class, buffer, size, &size): 0 means the job the process is in: there is none, ERROR_ACCESS_DENIED as Windows
// says; and no job can be made (desktop.c), so any other handle is none
IMP(kernel32, QueryInformationJobObject) { RET(bad(c, ARG(0) ? 6 : 5)); }
// (process, PROCESS_MEMORY_COUNTERS (72 bytes) or its _EX form (80), size): what the images, the heap, the committed pages
// and the file mappings hold now, and the most of that a caller was ever told. No page faults are counted and no quotas kept
IMP(kernel32, K32GetProcessMemoryInfo) {
  u64 p = ARG(1); u32 size = (u32)ARG(2);
  if (!this_process(ARG(0))) { RET(bad(c, 6)); return; }
  if (!p || size < 72) { RET(bad(c, p ? 122 : 87)); return; }
  static u64 most; RtMemCensus m; rt_memory_census(&m); u64 now = m.heap + m.committed + m.mapped; for (unsigned i = 0; i < rt_module_count; i++) now += rt_modules[i].size;
  u64 top = __atomic_load_n(&most, __ATOMIC_RELAXED);
  while (now > top && !__atomic_compare_exchange_n(&most, &top, now, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
  if (now > top) top = now;
  memset((void *)GP(p), 0, size >= 80 ? 80 : 72); M32(p) = size >= 80 ? 80 : 72;
  M64(p + 8) = top; M64(p + 16) = now;          // PeakWorkingSetSize, WorkingSetSize
  M64(p + 56) = now; M64(p + 64) = top;         // PagefileUsage, PeakPagefileUsage
  if (size >= 80) M64(p + 72) = now;            // PrivateUsage
  RET(1);
}
u32 rt_handle_count(void);   // process.c
IMP(kernel32, GetProcessHandleCount) { if (!this_process(ARG(0)) || !ARG(1)) { RET(bad(c, ARG(1) ? 6 : 87)); return; } M32(ARG(1)) = rt_handle_count(); RET(1); }
// (process, modules, bytes, &needed, LIST_MODULES_*): there are only 64-bit ones, so a list of 32-bit ones is empty
void imp_kernel32_K32EnumProcessModules(Cpu *c);
IMP(kernel32, K32EnumProcessModulesEx) {
  if ((u32)ARG(4) == 1) { if (ARG(3)) M32(ARG(3)) = 0; RET(1); return; }   // LIST_MODULES_32BIT
  imp_kernel32_K32EnumProcessModules(c);
}
// the snapshot of the processes is never made (CreateToolhelp32Snapshot): no list to walk
IMP(kernel32, Process32FirstW) { RET(bad(c, 6)); }
IMP(kernel32, Process32NextW) { RET(bad(c, 6)); }
IMP(kernel32, CreateProcessA) { rt_log("kernel32: CreateProcess \"%s\": other programs are not started", ARG(1) ? GSTR(ARG(1)) : ARG(0) ? GSTR(ARG(0)) : ""); SET_LAST_ERROR(2); RET(0); }
IMP(kernel32, DebugBreak) { rt_fatal("DebugBreak() called from 0x%llx: no debugger is here to take it", (unsigned long long)MP(R[RSP])); }
// (mode, &old or 0): the thread's error mode: no critical-error box is shown here in any mode
static __thread u32 thread_error_mode;
IMP(kernel32, SetThreadErrorMode) { u32 old = thread_error_mode; if ((u32)ARG(0) & ~0x8003u) { RET(bad(c, 87)); return; } thread_error_mode = (u32)ARG(0); if (ARG(1)) M32(ARG(1)) = old; RET(1); }
// The folder the app adds to a DLL's search (SetDllDirectory): kept and told again. The DLLs an app can load are the ones lifted with it, found
// by their names, so no folder is searched
static char dll_dir[1024]; static pthread_mutex_t dll_dir_lock = PTHREAD_MUTEX_INITIALIZER;
IMP(kernel32, SetDllDirectoryW) {
  char *n = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : strdup("");
  if (strlen(n) >= sizeof dll_dir || strchr(n, ';')) { free(n); RET(bad(c, 87)); return; }
  pthread_mutex_lock(&dll_dir_lock); strcpy(dll_dir, n); pthread_mutex_unlock(&dll_dir_lock); free(n); RET(1);
}
IMP(kernel32, GetDllDirectoryW) {   // (characters, buffer): its length, or the characters it needs with the terminator
  wchar16 w[1024]; pthread_mutex_lock(&dll_dir_lock); u32 n = (u32)rt_widen(dll_dir, w, 1024); pthread_mutex_unlock(&dll_dir_lock);
  if ((u32)ARG(0) < n + 1 || !ARG(1)) { RET(n + 1); return; }
  memcpy((void *)GP(ARG(1)), w, 2ull * (n + 1)); SET_LAST_ERROR(0); RET(n);
}

// ---- the machine: one NUMA node with every processor, mains power and no battery, and memory to spare ----
IMP(kernel32, GetNumaHighestNodeNumber) { if (!ARG(0)) { RET(bad(c, 87)); return; } M32(ARG(0)) = 0; RET(1); }
IMP(kernel32, GetNumaNodeProcessorMask) { // (node: a byte, &mask)
  if ((u8)ARG(0) || !ARG(1)) { RET(bad(c, 87)); return; }
  M64(ARG(1)) = (1ull << (u32)rt_processors) - 1; RET(1);
}
IMP(kernel32, GetNumaNodeProcessorMaskEx) { // (node, GROUP_AFFINITY *: the mask, the group (+8))
  if ((u16)ARG(0) || !ARG(1)) { RET(bad(c, 87)); return; }
  M64(ARG(1)) = (1ull << (u32)rt_processors) - 1; M64(ARG(1) + 8) = 0; RET(1);
}
IMP(kernel32, GetNumaProcessorNode) { // (processor, &node): 0xFF for one there is not
  if (!ARG(1)) { RET(bad(c, 87)); return; }
  int there = (u8)ARG(0) < (u32)rt_processors; M8(ARG(1)) = there ? 0 : 0xFF; RET(there ? 1 : bad(c, 87));
}
IMP(kernel32, GetThreadIdealProcessorEx) { if (!ARG(1)) { RET(bad(c, 87)); return; } M32(ARG(1)) = 0; RET(1); }   // (thread, PROCESSOR_NUMBER *): the first (SetThreadIdealProcessor)
// SYSTEM_POWER_STATUS: on mains (1), no battery (128), its charge and its times unknown (255, -1)
IMP(kernel32, GetSystemPowerStatus) { u64 p = ARG(0); if (!p) { RET(bad(c, 87)); return; } M8(p) = 1; M8(p + 1) = 128; M8(p + 2) = 255; M8(p + 3) = 0; M32(p + 4) = M32(p + 8) = 0xFFFFFFFFu; RET(1); }
// (LowMemoryResourceNotification 0 or High 1): an object that is signalled while memory is short, or while there is plenty.
// GlobalMemoryStatusEx tells of 6 GB free, always: the high one is signalled, the low one never
IMP(kernel32, CreateMemoryResourceNotification) {
  if ((u32)ARG(0) > 1) { RET(bad(c, 87)); return; }
  Object *o = rt_object_new(OBJ_EVENT); o->manual = 1; o->signaled = (u32)ARG(0) == 1; RET(rt_handle_new(o));
}
IMP(kernel32, QueryMemoryResourceNotification) { // (handle, &whether it is so)
  Object *o = rt_handle_get(ARG(0)); if (!o || o->type != OBJ_EVENT || !ARG(1)) { RET(bad(c, ARG(1) ? 6 : 87)); return; }
  M32(ARG(1)) = o->signaled != 0; RET(1);
}
IMP(kernel32, QueryUnbiasedInterruptTime) { if (!ARG(0)) { RET(0); return; } M64(ARG(0)) = rt_uptime_us() * 10; RET(1); }   // 100 ns since the start; the computer never sleeps

// ---- the console: the process has none and none can be made; what it writes to a standard handle goes to the log ----
IMP(kernel32, GetConsoleWindow) { RET(0); }
IMP(kernel32, AllocConsole) { static int told; if (!told++) rt_log("kernel32: AllocConsole: there is no console window here"); RET(bad(c, 5)); }
IMP(kernel32, FreeConsole) { RET(bad(c, 87)); }
IMP(kernel32, GetConsoleScreenBufferInfo) { RET(bad(c, 6)); }
IMP(kernel32, SetConsoleMode) { RET(bad(c, 6)); }
IMP(kernel32, SetConsoleScreenBufferSize) { RET(bad(c, 6)); }
IMP(kernel32, SetConsoleWindowInfo) { RET(bad(c, 6)); }
IMP(kernel32, SetConsoleTitleW) { RET(bad(c, 6)); }
IMP(kernel32, ReadConsoleA) { RET(bad(c, 6)); }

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
  const char *e = t + strcspn(t, "\r\n"); l->next = e + strspn(e, "\r\n");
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
// (section, name, default, buffer, characters, file): the characters copied. One that does not fit is cut and size - 1; a
// list that does not fit ends in two zeros and is size - 2
IMP(kernel32, GetPrivateProfileStringW) {
  char *s = ARG(0) ? rt_narrow(GWSTR(ARG(0))) : 0, *k = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0, *f = ARG(5) ? ini_name(ARG(5)) : strdup("C:\\WINDOWS\\win.ini");
  u64 out = ARG(3); u32 cap = (u32)ARG(4), n = 0; size_t used = 0; char *v = ini_value(f, s, k, &used);
  if (!out || !cap) { free(s); free(k); free(f); free(v); RET(0); return; }
  if (!s || !k) {
    for (size_t i = 0; i < used && n + 2 < cap;) { wchar16 w[1024]; u32 l = (u32)rt_widen(v + i, w, 1024); for (u32 j = 0; j <= l && n + 2 < cap; j++) M16(out + 2ull * n++) = w[j]; i += strlen(v + i) + 1; }
    M16(out + 2ull * n) = 0; if (n + 1 < cap) M16(out + 2ull * n + 2) = 0;
    if (n && !M16(out + 2ull * n - 2) && used) n--;   // (the last name's zero is not counted)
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

// ---- names of files ----
static u32 temp_file_name(const char *path, const char *prefix, u32 unique, char *out) {   // as the 32-bit runtime's
  static u32 seq; u32 u = unique & 0xFFFF;
  do { if (!unique) u = __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED) & 0xFFFF; if (!u) continue; snprintf(out, 260, "%s%s%.3s%X.tmp", path, *path && path[strlen(path) - 1] != '\\' ? "\\" : "", prefix, u); } while (!unique && (!u || vfs_stat(out, 0)));
  if (!unique) { u32 e; VFile *f = vfs_open(out, 0x40000000u, 1, &e); if (!f) return 0; vfs_close(f); }   // made, empty
  return u;
}
IMP(kernel32, GetTempFileNameA) { // (folder, prefix, number or 0 for a new file, name): the number
  char out[260]; if (vfs_stat(GSTR(ARG(0)), 0) != 2) { RET(bad(c, 267)); return; }   // ERROR_DIRECTORY
  u32 u = temp_file_name(GSTR(ARG(0)), ARG(1) ? GSTR(ARG(1)) : "", (u32)ARG(2), out); if (u) strcpy(GSTR(ARG(3)), out); RET(u ? u : (u32)bad(c, 5));
}
IMP(kernel32, GetTempFileNameW) {
  char *p = rt_narrow(GWSTR(ARG(0))), *x = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup(""), out[260];
  if (vfs_stat(p, 0) != 2) { free(p); free(x); RET(bad(c, 267)); return; }
  u32 u = temp_file_name(p, x, (u32)ARG(2), out); free(p); free(x);
  if (u) rt_widen(out, GWSTR(ARG(3)), 260);
  RET(u ? u : (u32)bad(c, 5));
}
