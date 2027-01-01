// SPDX-License-Identifier: GPL-2.0-or-later
// The process: image loading, the import table, guest calls, memory, threads and waits.
#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <unistd.h>
#include "rt.h"
#include "vfs.h"

int rt_trace;
u64 rt_peb;
Thread *rt_main_thread;

// ---- one processor ([quirks] one_processor, docs/spec/platforms/windows.md#the-processors) ----
// The app's code runs in the thread that has the turn. A thread gives it up for the time of each call into the runtime
// (call_other) and takes it again before it goes on, so that no thread waits for the turn with a lock of the runtime's
// held, and none has it while it waits for something else. What an app does between two calls is thus one step to its other
// threads, as good as always so on one processor: a lock made of a read and then a write (Thief Gold's heap has one)
// holds. While others wait, a thread takes its turn back for a millisecond in all, then it goes to who came first.
typedef struct Turn { struct Turn *next; pthread_cond_t cv; int given; } Turn;
enum { TURN_US = 1000 };
static pthread_mutex_t turn_lock = PTHREAD_MUTEX_INITIALIZER;
static Turn *turn_first, **turn_end = &turn_first;   // who waits, in order (turn_lock)
static int turn_taken; static u32 turn_waiting;
static u64 turn_since; static const void *turn_last;   // when the last one to have it began (written by who has the turn)
static __thread int turn_mine;
static u64 turn_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (u64)ts.tv_sec * 1000000 + (u64)ts.tv_nsec / 1000; }
static int turn_try(void) { int none = 0; return __atomic_compare_exchange_n(&turn_taken, &none, 1, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
static void turn_begins(void) { turn_mine = 1; if (__atomic_load_n(&turn_last, __ATOMIC_RELAXED) != &turn_mine) { __atomic_store_n(&turn_since, turn_now(), __ATOMIC_RELAXED); __atomic_store_n(&turn_last, &turn_mine, __ATOMIC_RELAXED); } }
static void turn_take(void) {
  if (!__atomic_load_n(&turn_waiting, __ATOMIC_SEQ_CST) || (__atomic_load_n(&turn_last, __ATOMIC_RELAXED) == &turn_mine && turn_now() - __atomic_load_n(&turn_since, __ATOMIC_RELAXED) < TURN_US))
    if (turn_try()) { turn_begins(); return; }
  Turn t = {.cv = PTHREAD_COND_INITIALIZER};
  pthread_mutex_lock(&turn_lock);
  *turn_end = &t; turn_end = &t.next; __atomic_add_fetch(&turn_waiting, 1, __ATOMIC_SEQ_CST);
  while (!t.given && !(turn_first == &t && turn_try())) pthread_cond_wait(&t.cv, &turn_lock);
  if (!(turn_first = t.next)) turn_end = &turn_first;   // (only the first is given it, and only the first tries)
  __atomic_sub_fetch(&turn_waiting, 1, __ATOMIC_SEQ_CST);
  turn_begins(); __atomic_store_n(&turn_since, turn_now(), __ATOMIC_RELAXED);
  pthread_mutex_unlock(&turn_lock);
}
static void turn_give(void) {
  turn_mine = 0;
  if (__atomic_load_n(&turn_waiting, __ATOMIC_SEQ_CST) && turn_now() - __atomic_load_n(&turn_since, __ATOMIC_RELAXED) >= TURN_US) {
    pthread_mutex_lock(&turn_lock); Turn *t = turn_first;
    if (t) { t->given = 1; pthread_cond_signal(&t->cv); }   // handed over: it stays taken
    pthread_mutex_unlock(&turn_lock); if (t) return;
  }
  __atomic_store_n(&turn_taken, 0, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(&turn_waiting, __ATOMIC_SEQ_CST)) { pthread_mutex_lock(&turn_lock); if (turn_first) pthread_cond_signal(&turn_first->cv); pthread_mutex_unlock(&turn_lock); }
}
int rt_turn_enter(void) { if (!rt_one_processor || turn_mine) return 0; turn_take(); return 1; }
void rt_turn_leave(int took) { if (took && turn_mine) turn_give(); }

// ---- guest calls ----
// The lifted function at a guest address (0: none there, an import for one), for a caller that calls it many times
void (*rt_lifted_at(u64 fn))(Cpu *) { int i = rt_fn_index(fn); return i >= 0 ? fn_ptrs[i] : 0; }
u64 rt_guest_call(Cpu *c, u64 fn, u64 a0, u64 a1, u64 a2, u64 a3) { return rt_guest_call_at(c, fn, rt_lifted_at(fn), a0, a1, a2, a3); }
// the same with the function already found (`at`, from rt_lifted_at; 0: rt_call finds it, an import or a fault)
u64 rt_guest_call_at(Cpu *c, u64 fn, void (*at)(Cpu *), u64 a0, u64 a1, u64 a2, u64 a3) {
#if GUEST_BITS == 32
  u32 sp = (u32)R[RSP];
  R[RSP] = (sp - 16) & ~3u;
  M32(R[RSP]) = (u32)a0; M32(R[RSP] + 4) = (u32)a1; M32(R[RSP] + 8) = (u32)a2; M32(R[RSP] + 12) = (u32)a3;
  PUSH32(0); // return address: nothing returns to it, the lifted callee returns to us
  int turn = rt_turn_enter();
  if (at) at(c); else rt_call(c, (u32)fn);
  rt_turn_leave(turn);
  R[RSP] = sp; // whoever was to remove the arguments
  return (u32)R[RAX];
#else
  u64 sp = R[RSP];
  R[RSP] = (R[RSP] - 32) & ~15ull; // shadow space, 16-byte aligned before the call
  R[RCX] = a0; R[RDX] = a1; R[8] = a2; R[9] = a3;
  PUSH64(0); // return address: nothing returns to it, the lifted callee returns to us
  if (at) at(c); else rt_call(c, fn);
  R[RSP] = sp;
  return R[RAX];
#endif
}

// ---- imports ----
typedef struct { const char *name; ImportFn fn; } ImportDef;
extern const ImportDef rt_import_table[]; extern const unsigned rt_import_table_count; // imports.gen.c
// Room for the image's imports and those GetProcAddress and COM add. Testing Chambers' image has 12,923; the
// tables held 8,192 until then, and the ones past the end wrote over the runtime's locks.
#define IMPORT_MAX 32768
static ImportFn import_fn[IMPORT_MAX];
static const char *import_name_of[IMPORT_MAX];
static unsigned import_total; // the image's imports, then GetProcAddress results
// 32-bit guests: the bytes of arguments each import removes from the stack when it returns (stdcall), 0 for
// cdecl, -1 when nothing says (calling it stops the run: a wrong guess would corrupt the caller's stack).
// From imports.gen.c (`pisco gen imports`), or the name's own decoration (`_Name@12`).
typedef struct { const char *name; int bytes; } StdcallDef;
extern const StdcallDef rt_stdcall_table[]; extern const unsigned rt_stdcall_table_count;
static short import_pop[IMPORT_MAX];
// ALIAS(...) in the runtime's sources (imports.gen.c): an import by ordinal or by a name that is no C identifier
typedef struct { const char *name, *target; int bytes; } AliasDef;
extern const AliasDef rt_alias_table[]; extern const unsigned rt_alias_table_count;
static const AliasDef *alias_of(const char *full) {
  for (unsigned k = 0; k < rt_alias_table_count; k++) if (!strcmp(rt_alias_table[k].name, full)) return &rt_alias_table[k];
  return 0;
}
// a DLL that forwards its functions to another one's: wsock32's are ws2_32's, by name and by ordinal; the ordinals
// are the same but for three that the two number differently (wsock32's 10, 11, 12: inet_addr, inet_ntoa,
// ioctlsocket; ws2_32's 11, 12, 10)
static const char *forwarded(const char *full, char *buf, size_t cap) {
  if (strncmp(full, "wsock32.dll!", 12)) return full;
  const char *n = full + 12;
  snprintf(buf, cap, "ws2_32.dll!%s", !strcmp(n, "#10") ? "#11" : !strcmp(n, "#11") ? "#12" : !strcmp(n, "#12") ? "#10" : n);
  return buf;
}
static int stdcall_bytes(const char *full) {
  char fw[200]; full = forwarded(full, fw, sizeof fw);
  const AliasDef *al = alias_of(full);
  if (al) { if (al->bytes >= 0) return al->bytes; full = al->target; }
  for (unsigned k = 0; k < rt_stdcall_table_count; k++) if (!strcmp(rt_stdcall_table[k].name, full)) return rt_stdcall_table[k].bytes;
  if (!strncmp(full, "psapi.dll!", 10)) { char k[200]; snprintf(k, sizeof k, "kernel32.dll!K32%s", full + 10); return stdcall_bytes(k); }   // (find_import)
  const char *at = strrchr(full, '@');
  if (at && at[1] >= '0' && at[1] <= '9') return atoi(at + 1);
  return -1;
}

static ImportFn find_exact(const char *full) {
  for (unsigned k = 0; k < rt_import_table_count; k++) if (!strcmp(rt_import_table[k].name, full)) return rt_import_table[k].fn;
  return 0;
}
// "dll!name". API sets resolve to the DLL behind them; ucrtbase falls back to msvcrt's functions, and
// kernelbase / ntdll to kernel32's.
static ImportFn find_import(const char *full) {
  char fw[200]; full = forwarded(full, fw, sizeof fw);
  ImportFn f = find_exact(full);
  if (f) return f;
  const AliasDef *al = alias_of(full);   // by ordinal, or by a C++ name (ALIAS in the runtime's sources)
  if (al) return find_exact(al->target);
  const char *bang = strchr(full, '!');
  if (!bang) return 0;
  char alt[200];
  const char *name = bang + 1;
  int crt = !strncmp(full, "api-ms-win-crt-", 15) || !strncmp(full, "ucrtbase.dll!", 13) || !strncmp(full, "vcruntime140.dll!", 17) || !strncmp(full, "msvcrt.dll!", 11);
  int core = !strncmp(full, "api-ms-win-core-", 16) || !strncmp(full, "kernelbase.dll!", 15) || !strncmp(full, "ntdll.dll!", 10) || !strncmp(full, "ext-ms-win-", 11);
  if (crt) {
    if (!strncmp(name, "_o_", 3)) name += 3;   // (api-ms-win-crt-private's names for ucrtbase's functions)
    snprintf(alt, sizeof alt, "ucrtbase.dll!%s", name); if ((f = find_exact(alt))) return f;
    snprintf(alt, sizeof alt, "msvcrt.dll!%s", name); if ((f = find_exact(alt))) return f;
  }
  if (core) { snprintf(alt, sizeof alt, "kernel32.dll!%s", name); if ((f = find_exact(alt))) return f; }
  if (!strncmp(full, "api-ms-win-core-com-", 20)) { snprintf(alt, sizeof alt, "ole32.dll!%s", name); if ((f = find_exact(alt))) return f; }
  if (!strncmp(full, "api-ms-win-eventing-", 20)) { snprintf(alt, sizeof alt, "advapi32.dll!%s", name); if ((f = find_exact(alt))) return f; }
  // psapi.dll's functions are kernel32's, named K32...
  if (!strncmp(full, "psapi.dll!", 10)) { snprintf(alt, sizeof alt, "kernel32.dll!K32%s", name); if ((f = find_exact(alt))) return f; }
  // vulkan-1.dll's functions are the runtime's IMP(vulkan_1, ...): a C name has no hyphen
  if (!strncmp(full, "vulkan-1.dll!", 13)) { snprintf(alt, sizeof alt, "vulkan_1.dll!%s", name); if ((f = find_exact(alt))) return f; }
  // the versions of the HLSL compiler's DLL have the same functions
  if (!strncmp(full, "d3dcompiler_4", 13)) { snprintf(alt, sizeof alt, "d3dcompiler_47.dll!%s", name); if ((f = find_exact(alt))) return f; }
  // the console's DLLs: kernelx is kernel32 with additions, xmem's functions are kernelx's
  if (!strncmp(full, "xmem.dll!", 9)) { snprintf(alt, sizeof alt, "kernelx.dll!%s", name); if ((f = find_exact(alt))) return f; }
  if (!strncmp(full, "kernelx.dll!", 12) || !strncmp(full, "xmem.dll!", 9) || strstr(full, "legacy.dll!")) {
    snprintf(alt, sizeof alt, "kernel32.dll!%s", name); if ((f = find_exact(alt))) return f;
    snprintf(alt, sizeof alt, "advapi32.dll!%s", name); if ((f = find_exact(alt))) return f;
  }
  if (!strncmp(full, "ext-ms-win-rtcore-ntuser", 24) || !strncmp(full, "ext-ms-win-ntuser", 17) || !strncmp(full, "minuser", 7)) { snprintf(alt, sizeof alt, "user32.dll!%s", name); if ((f = find_exact(alt))) return f; }
  if (!strncmp(full, "advapi32legacy.dll!", 19) || !strncmp(full, "api-ms-win-security", 19)) { snprintf(alt, sizeof alt, "advapi32.dll!%s", name); if ((f = find_exact(alt))) return f; }
#if GUEST_BITS == 32
  // a DLL that exports its stdcall functions under their decorated names (fmod.dll: `_FSOUND_Init@12`)
  const char *at = strrchr(name, '@');
  if (name[0] == '_' && at && at[1] >= '0' && at[1] <= '9') { snprintf(alt, sizeof alt, "%.*s!%.*s", (int)(bang - full), full, (int)(at - name - 1), name + 1); if ((f = find_exact(alt))) return f; }
#endif
  return 0;
}
// An import nothing implements: a stub that logs its first call and returns what the DLL's functions
// usually return (E_NOTIMPL for the console's HRESULT APIs, an error for Vulkan's, 0 otherwise), as XCL does.
// SW_STRICT=1 stops instead. A function of Steam's API always stops: for several of them 0 is a yes (SteamAPI_InitFlat:
// Steam started; UserHasLicenseForApp: the app is owned), and only the player's own Steam gives one (docs/spec/host.md#steam). By the functions' names too:
// the DLL may have another name
static int strict = -1;
static int steams(const char *full) { return !strncmp(full, "steam_api", 9) || strstr(full, "!SteamAPI_") || strstr(full, "!SteamInternal_") || strstr(full, "!SteamGameServer_"); }
static u32 stub_value(const char *full) {
  if (strstr(full, "X::#")) return 0; // a D3D12.X extension slot no one models: 0, as XCL answers them
  if (!strncmp(full, "vulkan-1.dll!", 13)) // VK_ERROR_INITIALIZATION_FAILED: a Vulkan command not implemented never says VK_SUCCESS;
    // but one that answers a VkBool32 or an address answers 0 (false, none)
    return strstr(full, "PresentationSupport") || strstr(full, "Address") ? 0 : 0xFFFFFFFDu;
  static const char *hresult[] = {"ole32.dll!IWbem", "ole32.dll!IEnumWbem", "ole32.dll!INetworkListManager", "xgameruntime.dll!", "d3d12_xs.dll!", "d3d12.dll!", "dxgi.dll!", "xaudio2_9.dll!", "d3d12_x.dll!", "xg_xs.dll!", "xg_x.dll!", "acphal.dll!", "xapu.dll!", "chad.dll!", "xcrdapi.dll!", "gameinput.dll!", "mfplat.dll!", "d3dcompiler_4", "xaudio2_9.dll!", "libhttpclient.dll!", "xcurl.dll!"};
  for (unsigned i = 0; i < sizeof hresult / sizeof hresult[0]; i++) if (!strncmp(full, hresult[i], strlen(hresult[i]))) return 0x80004001u;
  return 0;
}
static void canon(char *out, const char *dll, const char *name) {
  size_t n = 0;
  for (const char *p = dll; *p && n < 60; p++) out[n++] = (*p >= 'A' && *p <= 'Z') ? *p + 32 : *p;
  out[n] = 0;
  if (n < 4 || strcmp(out + n - 4, ".dll")) strcat(out, ".dll");
  strcat(out, "!"); strncat(out, name, 120);
}
static int dynamic_quiet;
static pthread_mutex_t import_lock = PTHREAD_MUTEX_INITIALIZER;   // the table grows when an app asks for a function by name
u64 rt_dynamic_import(const char *dll, const char *name) {
  char full[200]; canon(full, dll, name);
  ImportFn fn = find_import(full);
  if (!fn) { if (rt_trace && !dynamic_quiet) rt_log("GetProcAddress: %s not implemented", full); return 0; }
  pthread_mutex_lock(&import_lock);
  for (unsigned i = 0; i < import_total; i++) if (import_fn[i] == fn) { pthread_mutex_unlock(&import_lock); return import_base + 8ull * i; }
  if (import_total >= IMPORT_MAX) rt_fatal("more than %u imports", IMPORT_MAX);
  unsigned i = import_total++;
  import_fn[i] = fn; import_name_of[i] = strdup(full); import_pop[i] = (short)stdcall_bytes(full);
  pthread_mutex_unlock(&import_lock);
  return import_base + 8ull * i;
}
// An address that calls nothing: a call through it is reported under `full` (a vtable slot no one
// implements, "d3d12.dll!ID3D12Device16::CreateStateObject") and returns stub_value's answer.
u64 rt_stub_import(const char *full) {
  pthread_mutex_lock(&import_lock);
  for (unsigned i = 0; i < import_total; i++) if (!import_fn[i] && import_name_of[i] && !strcmp(import_name_of[i], full)) { pthread_mutex_unlock(&import_lock); return import_base + 8ull * i; }
  if (import_total >= IMPORT_MAX) rt_fatal("more than %u imports", IMPORT_MAX);
  unsigned i = import_total++;
  import_fn[i] = 0; import_name_of[i] = strdup(full); import_pop[i] = (short)stdcall_bytes(full);
  pthread_mutex_unlock(&import_lock);
  return import_base + 8ull * i;
}
// The same with a name that stays where it is (a constant), for a function (0: a stub) and the bytes it removes: nothing
// is taken from the app's heap, so an app's blocks lie as they would without it (rt/windows-x86/wmi.c)
u64 rt_kept_import(ImportFn fn, const char *full, int bytes) {
  pthread_mutex_lock(&import_lock);
  unsigned i = 0;
  while (i < import_total && !(fn ? import_fn[i] == fn : !import_fn[i] && import_name_of[i] && !strcmp(import_name_of[i], full))) i++;
  if (i == import_total) {
    if (import_total >= IMPORT_MAX) rt_fatal("more than %u imports", IMPORT_MAX);
    import_fn[i] = fn; import_name_of[i] = (char *)full; import_pop[i] = (short)bytes; import_total++;
  }
  pthread_mutex_unlock(&import_lock);
  return import_base + 8ull * i;
}
// The same for whoever builds a vtable and gives a missing method a named stub: nothing to report (rt/windows/com.c)
u64 rt_method_import(const char *dll, const char *name) { dynamic_quiet = 1; u64 a = rt_dynamic_import(dll, name); dynamic_quiet = 0; return a; }
// A COM method's argument bytes are known to whoever builds its vtable, not to an import library (rt/windows/com.c)
void rt_import_set_pop(u64 addr, int bytes) {
  if (addr >= import_base && addr < import_base + 8ull * import_total) import_pop[(addr - import_base) / 8] = (short)bytes;
}
u64 rt_com_vtable(const char *dll, const char *prefix, const char *const *names, unsigned n) {
  void *vt = calloc(n, PTR_SIZE);
  for (unsigned i = 0; i < n; i++) {
    char m[160]; snprintf(m, sizeof m, "%s%s", prefix, names[i] ? names[i] : "");
    u64 a = names[i] ? rt_dynamic_import(dll, m) : 0;
    if (!a) { char full[200]; snprintf(full, sizeof full, "%s.dll!%s#%u", dll, prefix, i); if (names[i]) snprintf(full, sizeof full, "%s.dll!%s", dll, m); a = rt_stub_import(full); }
    MP((uptr)vt + PTR_SIZE * i) = a;
  }
  return (uptr)vt;
}
const char *rt_import_name(u64 a) {
  if (a < import_base || a >= import_base + 8ull * import_total) return 0;
  return import_name_of[(a - import_base) / 8];
}

// SW_TRACE_DLL=a,b: the imports from those DLLs (by file name without ".dll") are traced as Wine's +snoop does
static int snooped(u32 i) {
  static signed char *mark; static u32 marked; static int ready;
  if (!ready) {
    ready = 1; const char *e = getenv("SW_TRACE_DLL");
    if (e && *e) {
      marked = import_total; mark = calloc(marked ? marked : 1, 1);
      for (u32 k = 0; k < import_total; k++) {
        const char *n = import_name_of[k], *bang = strchr(n, '!'); if (!bang) continue;
        size_t len = (size_t)(bang - n); if (len > 4 && !strncasecmp(bang - 4, ".dll", 4)) len -= 4;
        for (const char *p = e; *p;) { const char *q = strchr(p, ','); size_t l = q ? (size_t)(q - p) : strlen(p);
          if (l == len && !strncasecmp(p, n, l)) mark[k] = 1; p += l + (q != 0); }
      }
    }
  }
  return mark && i < marked && mark[i];
}
// SW_CALL_STATS=1: every import's calls counted; rt_call_stats_print writes those of some DLLs since it last did
static u32 *call_counts; // as many as import_fn has room for: dynamic imports (COM methods) are added as they are asked for
void rt_call_stats_print(const char *title, const char *dlls) { // dlls: "d3d12.dll,dxgi.dll"
  static u32 *last; if (!call_counts) return;
  if (!last) last = calloc(IMPORT_MAX, 4);
  size_t cap = 4096, n = 0; char *out = malloc(cap); out[0] = 0;
  for (u32 i = 0; i < import_total; i++) {
    u32 k = call_counts[i] - last[i]; last[i] = call_counts[i];
    const char *name = import_name_of[i], *bang = strchr(name, '!');
    if (!k || !bang) continue;
    char dll[64]; snprintf(dll, sizeof dll, "%.*s", (int)(bang - name), name);
    if (!strstr(dlls, dll)) continue;
    size_t need = n + strlen(bang) + 24; if (need > cap) { cap = need * 2; out = realloc(out, cap); }
    n += (size_t)sprintf(out + n, "%s%s x%u", n ? ", " : "", bang + 1, k);
  }
  rt_log("%s: %s", title, n ? out : "(no calls)"); free(out);
}
static __attribute__((noinline)) void call_other(Cpu *c, u64 t) {   // an import, or a function rt_calls does not hold
  if (t >= import_base && t < import_base + 8ull * import_total) {
    u32 i = (u32)((t - import_base) / 8);
#if GUEST_BITS == 32
    // the return address, and what a stdcall function removes
    if (import_pop[i] < 0 && !strncmp(import_name_of[i], "ucrtbase.dll!", 13)) import_pop[i] = 0;   // (the C runtime is cdecl: nothing to remove)
    if (import_pop[i] < 0) rt_fatal("no argument size is known for %s (called from 0x%llx): the stack cannot be cleaned", import_name_of[i], (u64)MP(R[RSP]));
    u32 pop = 4 + (u32)import_pop[i];
#else
    u32 pop = 8; // the return address the caller pushed
#endif
    if (!import_fn[i]) {
      if (strict < 0) { const char *e = getenv("SW_STRICT"); strict = e && *e == '1'; }
      if (strict || steams(import_name_of[i])) rt_fatal("import not implemented: %s (called from 0x%llx)", import_name_of[i], (u64)MP(R[RSP]));
      static u8 told[IMPORT_MAX];
      if (!told[i]) { told[i] = 1; rt_log("stub: %s (called from 0x%llx) returns 0x%x", import_name_of[i], (u64)MP(R[RSP]), stub_value(import_name_of[i])); }
      R[RAX] = stub_value(import_name_of[i]);
      R[RSP] += pop;
      return;
    }
    if (rt_trace > 1) rt_log("[%u] %s ret=%08llx", THREAD(c)->id, import_name_of[i], (u64)MP(R[RSP])); // as Wine's relay trace names the caller
    if (call_counts) __atomic_add_fetch(&call_counts[i], 1, __ATOMIC_RELAXED);
#if GUEST_BITS == 32
    if (rt_one_processor && turn_mine) turn_give();
    if (snooped(i)) {   // SW_TRACE_DLL: the call as Wine's +snoop prints it once it returns (the stack's words, the result)
      u32 n = (u32)import_pop[i] / 4, w[16], at = (u32)R[RSP], caller = M32(at);
      for (u32 k = 0; k < n && k < 16; k++) w[k] = M32(at + 4 + 4 * k);
      import_fn[i](c);
      char line[400]; int len = snprintf(line, sizeof line, "RET  %s(", strchr(import_name_of[i], '!') ? strchr(import_name_of[i], '!') + 1 : import_name_of[i]);
      for (u32 k = 0; k < n && k < 16 && len < 300; k++) len += snprintf(line + len, sizeof line - len, "%s%08x", k ? "," : "", w[k]);
      rt_log("snoop: %s) retval=%08x ret=%08x", line, (u32)R[RAX], caller);
      R[RSP] += pop; rt_turn_enter();
      return;
    }
#endif
    import_fn[i](c);
    R[RSP] += pop;
#if GUEST_BITS == 32
    rt_turn_enter();   // (also where it was not given up here: the code before it ran after an exception, which took it)
#endif
    return;
  }
  rt_dispatch(c, t);
}
// An indirect call or jump. Nearly all go where one went before: of the 876 million BioShock Remastered makes before
// its first frame, 98 % are found in rt_calls and the rest are imports. So it is looked at first, and here, not one
// function further on
void rt_call(Cpu *c, u64 t) { if (!rt_call_found(c, t)) call_other(c, t); }

// ---- threads on a virtual clock (docs/spec/sessions.md, Time) ----
// The frame thread is the last thread that presented a frame, and the app's first thread until one has. Its Sleep
// moves the clock at once (a frame limiter); another thread's waits for the clock to get there. A thread that blocks
// (a wait, a lock, a sleep) is counted; when every thread is counted, none can move the clock, so it moves to the
// earliest time a waiting thread wakes at, and again, until one goes on. A thread that calls Sleep(0) in a loop (64
// times since the clock last moved; the frame thread too) counts as waiting while it goes on: after each change of
// the others' waits it must sleep 0 twice more before the clock may move. Between the two it has looked again at
// what it spins for, after the last thing any other thread did, so a thread that found work and computes, or is
// about to find its flag set, is not taken for an idle one. Reads of the clock by another thread count for nothing
// (ezEngine's profiling reads it in every scope).
// If the frame thread waits and nothing changes for a second of the host's time (a thread spins on memory or on
// the clock, or computes without a wait), the clock moves to the earliest waker anyway, but for waits of an
// hour or more: the one case decided by the host's time.
static pthread_mutex_t vc_lock = PTHREAD_MUTEX_INITIALIZER;
static ClockWait *vc_waiters;              // every armed wait
static u32 vc_live = 1, vc_waiting;        // the app's threads (the first one included); those counted as waiting
static int vc_pending;                     // work the host will finish (rt_clock_host_pending)
static u64 vc_epoch, vc_moves;             // changes of all that; moves of the clock
static pthread_t vc_frame; static int vc_has_frame;
static int vc_armed;                       // waits armed: nothing to do without one
static __thread ClockWait vc_spin;         // this thread, while it counts as spinning
static __thread u64 vc_spin_moves; static __thread u32 vc_spins;
static int vc_readers;                     // another thread than the frame thread has read the clock since it moved
static pthread_mutex_t sleep_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sleep_cond = PTHREAD_COND_INITIALIZER;

int rt_clock_threads(void) { return rt_clock_virtual() && __atomic_load_n(&vc_has_frame, __ATOMIC_ACQUIRE); }
int rt_clock_other_thread(void) { return rt_clock_threads() && !pthread_equal(pthread_self(), vc_frame); }
static void vc_count(ClockWait *w) { w->released = 0; vc_waiting++; vc_epoch++; }
static void vc_uncount(ClockWait *w) { __atomic_store_n(&w->released, 1, __ATOMIC_RELEASE); vc_waiting--; vc_epoch++; }
static void vc_unlink(ClockWait *w) {   // vc_lock held
  if (!w->armed) return;
  for (ClockWait **p = &vc_waiters; *p; p = &(*p)->next) if (*p == w) { *p = w->next; break; }
  if (!w->released) vc_uncount(w);
  w->armed = 0; vc_armed--; vc_epoch++;
}
static void vc_arm_node(ClockWait *w, pthread_mutex_t *m, pthread_cond_t *cv, const void *key, u64 wake) {   // vc_lock held
  // 2: a far wait, of an hour or more, as one of 2^31 - 1 ms. It stands for ever, and is not what a thread that computes or
  // watches the clock is waiting for. Decided once for each end it has (a timer that is set again gives its waiter another);
  // some seconds under the hour, since the clock may have moved since the caller added it up
  int kind = w->armed && w->wake == wake ? w->armed : wake != CLOCK_NEVER && wake >= rt_clock_virtual_us() + 3590000000ull ? 2 : 1;
  w->m = m; w->cv = cv; w->key = key; w->wake = wake;
  if (!w->armed) { w->armed = kind; w->self = pthread_self(); w->next = vc_waiters; vc_waiters = w; vc_armed++; vc_count(w); return; }
  w->armed = kind;
  if (w->released) vc_count(w);
}
static void vc_arm(ClockWait *w, pthread_mutex_t *m, pthread_cond_t *cv, const void *key, u64 wake) { vc_unlink(&vc_spin); vc_arm_node(w, m, cv, key, wake); }
// every thread waits: the earliest time one wakes at, or 0 (vc_lock held). One that sleeps 0 in a loop may be watching the
// clock: beside a far wait it gets a millisecond at a time, one for each state of the waits (another thread may look again
// before the clock's move has changed that)
static u64 vc_next(void) {
  if (vc_waiting < vc_live || vc_pending) return 0;
  static u64 seen = ~0ull, step;
  u64 t = CLOCK_NEVER; int spins = 0, far = 0;
  for (ClockWait *w = vc_waiters; w; w = w->next) if (!w->released) {
    spins |= w->spin;
    if (w->spin && !(w->seen == vc_epoch && w->twice)) return 0;   // not twice since the last change: it may be at work
    if (w->wake < t) { t = w->wake; far = w->armed == 2; }
  }
  if (spins && far) {
    if (seen != vc_epoch) { seen = vc_epoch; step = rt_clock_virtual_us() + 1000; }
    return step < t ? step : t;
  }
  return t == CLOCK_NEVER ? 0 : t;
}
// the one decision by the host's time (vc_lock held): the frame thread waits (or there is none), someone sleeps
// (or reads the clock: then a millisecond), and nothing has changed for a second
static u64 vc_fallback(void) {
  static u64 seen = ~0ull, since;
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); u64 now = (u64)ts.tv_sec * 1000000 + (u64)ts.tv_nsec / 1000;
  if (vc_epoch != seen) { seen = vc_epoch; since = now; return 0; }
  if (now - since < 1000000) return 0;
  int frame_waits = !vc_has_frame; u64 t = CLOCK_NEVER;
  for (ClockWait *w = vc_waiters; w; w = w->next) if (!w->released) {
    if (w->wake < t && w->armed != 2) t = w->wake;   // (a far wait counts as none: a thread that computes is waited for, one that reads the clock gets its millisecond)
    if (vc_has_frame && !w->spin && pthread_equal(w->self, vc_frame)) frame_waits = 1;
  }
  if (t == CLOCK_NEVER && __atomic_load_n(&vc_readers, __ATOMIC_ACQUIRE)) t = rt_clock_virtual_us() + 1000;
  if (!frame_waits || t == CLOCK_NEVER) return 0;
  since = now;
  rt_log("virtual clock: the frame thread has waited a second of the host's time with nothing changing: the clock moves to %llu ms, the next sleeper's time (a run may differ from the next from here)", (unsigned long long)(t / 1000));
  return t;
}
// clock.c, after the clock moved: the waits it reached, and every spinning thread, are released and woken
void rt_clock_threads_moved(void) {
  if (__atomic_load_n(&vc_readers, __ATOMIC_ACQUIRE)) __atomic_store_n(&vc_readers, 0, __ATOMIC_RELEASE);
  if (!__atomic_load_n(&vc_armed, __ATOMIC_ACQUIRE)) { __atomic_add_fetch(&vc_moves, 1, __ATOMIC_RELEASE); return; }
  for (;;) {
    pthread_mutex_t *ms[32]; pthread_cond_t *cvs[32]; u32 k = 0; int more = 0;
    pthread_mutex_lock(&vc_lock);
    vc_moves++; vc_epoch++;
    u64 now = rt_clock_virtual_us();
    for (ClockWait *w = vc_waiters; w; w = w->next) {
      if (w->released || !(w->spin || w->wake <= now)) continue;
      u32 j = 0; while (j < k && cvs[j] != w->cv) j++;
      if (w->cv && j == k) { if (k == 32) { more = 1; continue; } ms[k] = w->m; cvs[k++] = w->cv; }
      vc_uncount(w);
    }
    pthread_mutex_unlock(&vc_lock);
    for (u32 j = 0; j < k; j++) { pthread_mutex_lock(ms[j]); pthread_cond_broadcast(cvs[j]); pthread_mutex_unlock(ms[j]); }
    if (!more) return;
  }
}
// clock.c: this thread presented a frame; it is the frame thread from now on
void rt_clock_threads_frame(void) {
  if (__atomic_load_n(&vc_has_frame, __ATOMIC_ACQUIRE) && pthread_equal(pthread_self(), vc_frame)) return;
  pthread_mutex_lock(&vc_lock);
  vc_unlink(&vc_spin);
  vc_frame = pthread_self(); __atomic_store_n(&vc_has_frame, 1, __ATOMIC_RELEASE); vc_epoch++;
  pthread_mutex_unlock(&vc_lock);
}
// with no lock of a wait held: every thread waits, so the clock moves to the next waker
static void vc_check(int fallback) {
  pthread_mutex_lock(&vc_lock);
  u64 t = vc_next(); if (!t && fallback) t = vc_fallback();
  pthread_mutex_unlock(&vc_lock);
  if (t) rt_clock_advance_to(t);
}
void rt_clock_spun(void) {
  sched_yield();
  if (!rt_clock_threads()) return;
  u64 moves = __atomic_load_n(&vc_moves, __ATOMIC_ACQUIRE);
  if (moves != vc_spin_moves) { vc_spin_moves = moves; vc_spins = 0; }
  if (vc_spins < 64 && ++vc_spins < 64) return;
  // counted from the 64th; and after every change of the others' waits (vc_epoch), seen by two more Sleep(0)
  if (vc_spin.armed && vc_spin.twice && !__atomic_load_n(&vc_spin.released, __ATOMIC_ACQUIRE) && vc_spin.seen == __atomic_load_n(&vc_epoch, __ATOMIC_ACQUIRE)) return;
  pthread_mutex_lock(&vc_lock);
  vc_spin.spin = 1; vc_arm_node(&vc_spin, 0, 0, 0, CLOCK_NEVER);
  int twice = vc_spin.twice = vc_spin.seen == vc_epoch; vc_spin.seen = vc_epoch;
  pthread_mutex_unlock(&vc_lock);
  if (twice) vc_check(0);
}
int rt_clock_threads_read(void) {
  if (!rt_clock_other_thread()) return 0;
  if (!__atomic_load_n(&vc_readers, __ATOMIC_ACQUIRE)) __atomic_store_n(&vc_readers, 1, __ATOMIC_RELEASE);
  return 1;
}
void rt_clock_wait(ClockWait *w, pthread_mutex_t *m, pthread_cond_t *cv, const void *key, u64 wake) {
  pthread_mutex_lock(&vc_lock);
  vc_arm(w, m, cv, key, wake);
  u64 t = vc_next(); int sliced = vc_has_frame || vc_pending;
  pthread_mutex_unlock(&vc_lock);
  if (t) { pthread_mutex_unlock(m); rt_clock_advance_to(t); pthread_mutex_lock(m); }
  if (__atomic_load_n(&w->released, __ATOMIC_ACQUIRE) || (wake != CLOCK_NEVER && rt_clock_virtual_us() >= wake)) return;
  if (!sliced) { pthread_cond_wait(cv, m); return; }
  struct timespec until; clock_gettime(CLOCK_REALTIME, &until); until.tv_nsec += 100000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
  if (pthread_cond_timedwait(cv, m, &until) == ETIMEDOUT) { pthread_mutex_unlock(m); vc_check(1); pthread_mutex_lock(m); }
}
void rt_clock_wait_end(ClockWait *w) {
  if (!w->armed) return;
  pthread_mutex_lock(&vc_lock); vc_unlink(w); pthread_mutex_unlock(&vc_lock);
}
void rt_clock_release(const void *key) {
  if (!__atomic_load_n(&vc_armed, __ATOMIC_ACQUIRE)) return;
  pthread_mutex_lock(&vc_lock);
  for (ClockWait *w = vc_waiters; w; w = w->next) if (w->key == key && !w->released) vc_uncount(w);
  pthread_mutex_unlock(&vc_lock);
}
// The thread that moves the clock may still be counted as waiting, and the move may call the app back on it (XAudio2 2.7's
// callbacks, inside the mix): it is at work then. Its wait, released, looks again after that and counts anew. Counted on, a
// lock the callback waits for would count it twice, and hide a thread that computes
void rt_clock_at_work(void) {
  if (!__atomic_load_n(&vc_armed, __ATOMIC_ACQUIRE)) return;
  pthread_mutex_lock(&vc_lock);
  for (ClockWait *w = vc_waiters; w; w = w->next) if (!w->released && pthread_equal(w->self, pthread_self())) vc_uncount(w);
  pthread_mutex_unlock(&vc_lock);
}
void rt_clock_host_pending(int d) {
  if (!rt_clock_virtual()) return;
  pthread_mutex_lock(&vc_lock); vc_pending += d; vc_epoch++; pthread_mutex_unlock(&vc_lock);
  if (d < 0) vc_check(0);
}
// A thread that asks the host in a loop whether its work is done (a query's GetData, Sleep(0) between) is not idle
// while the answer is no: the answer changes the state the spinning threads must have seen twice (rt_clock_spun)
void rt_clock_host_busy(void) {
  if (!rt_clock_virtual()) return;
  pthread_mutex_lock(&vc_lock); vc_epoch++; pthread_mutex_unlock(&vc_lock);
}
// Sleep on a virtual clock
void rt_clock_sleep(u64 us) {
  if (!us) { if (!rt_clock_other_thread()) rt_clock_advance(0); rt_clock_spun(); return; }
  if (!rt_clock_other_thread()) { rt_clock_advance(us); return; }
  u64 wake = rt_clock_virtual_us() + us; ClockWait w = {0};
  pthread_mutex_lock(&sleep_lock);
  while (rt_clock_virtual_us() < wake) rt_clock_wait(&w, &sleep_lock, &sleep_cond, &sleep_cond, wake);
  rt_clock_wait_end(&w);
  pthread_mutex_unlock(&sleep_lock);
}
// the app's first thread is the frame thread until a thread presents: a thread that sleeps in a loop while the app
// starts (Tracy's) does not move the clock
static void vc_first_thread(void) { if (rt_clock_virtual()) { vc_frame = pthread_self(); __atomic_store_n(&vc_has_frame, 1, __ATOMIC_RELEASE); } }
static void vc_thread_start(void) { if (rt_clock_virtual()) { pthread_mutex_lock(&vc_lock); vc_live++; vc_epoch++; pthread_mutex_unlock(&vc_lock); } }
// a thread ended (or never started): if it was the frame thread, the clock goes back to the first rule
static void vc_thread_end(int self) {
  if (!rt_clock_virtual()) return;
  pthread_mutex_lock(&vc_lock);
  if (self) { vc_unlink(&vc_spin); if (vc_has_frame && pthread_equal(pthread_self(), vc_frame)) __atomic_store_n(&vc_has_frame, 0, __ATOMIC_RELEASE); }
  vc_live--; vc_epoch++;
  pthread_mutex_unlock(&vc_lock);
  vc_check(0);
}

// ---- handles and waits ----
pthread_mutex_t rt_wait_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t rt_wait_cond = PTHREAD_COND_INITIALIZER;
static Object *handles[HANDLE_PLACES];
Object *rt_object_new(int type) { Object *o = calloc(1, sizeof *o); o->type = type; o->refs = 0; o->fd = -1; return o; }
u64 rt_handle_new(Object *o) {
  pthread_mutex_lock(&rt_wait_lock);
  for (unsigned i = 1; i < HANDLE_PLACES; i++) if (!handles[i]) { handles[i] = o; o->refs++; pthread_mutex_unlock(&rt_wait_lock); return 0x1000 + 4ull * i; }
  pthread_mutex_unlock(&rt_wait_lock);
  rt_fatal("out of handles");
}
Object *rt_handle_get(u64 h) {
  return rt_handle_never(h) ? 0 : handles[(h - 0x1000) / 4];
}
u32 rt_handle_count(void) { u32 n = 0; pthread_mutex_lock(&rt_wait_lock); for (unsigned i = 1; i < HANDLE_PLACES; i++) n += handles[i] != 0; pthread_mutex_unlock(&rt_wait_lock); return n; }   // the open ones (GetProcessHandleCount)
// rt/windows/ioport.c, in the bases that have completion ports (rt_wait_lock held)
__attribute__((weak)) void rt_port_closed(Object *port);
__attribute__((weak)) void rt_port_file_closed(Object *file);
__attribute__((weak)) void rt_port_held(Object *port, int held);
static void thread_unheld(Thread *t);
void rt_object_drop(Object *o) {   // (rt_wait_lock held)
  if (--o->refs) return;
  if (o->type == OBJ_THREAD) thread_unheld(o->thread);
  else { if (o->type == OBJ_FILE) { extern void rt_file_closed(Object *); rt_file_closed(o); if (rt_port_file_closed && o->fd != -2) rt_port_file_closed(o); }   // (-2: a folder's search, files.c)
    if (o->type == OBJ_MAPPING) rt_mapping_free(o); else if (o->type == OBJ_PORT) rt_port_closed(o); else free(o); }
}
void rt_handle_close(u64 h) {
  if (h < 0x1000) return;
  pthread_mutex_lock(&rt_wait_lock);
  u64 i = (h - 0x1000) / 4;
  if (i < HANDLE_PLACES && handles[i]) { Object *o = handles[i]; handles[i] = 0; rt_object_drop(o); }
  pthread_mutex_unlock(&rt_wait_lock);
}
// a handle's object, held for a call that may wait (a read): it lives until rt_object_release though another thread
// closes the handle meanwhile, and is closed then, as Windows keeps a file open for a read under way
Object *rt_handle_hold(u64 h) {
  pthread_mutex_lock(&rt_wait_lock);
  Object *o = rt_handle_get(h); if (o) o->refs++;
  pthread_mutex_unlock(&rt_wait_lock);
  return o;
}
void rt_object_release(Object *o) { pthread_mutex_lock(&rt_wait_lock); rt_object_drop(o); pthread_mutex_unlock(&rt_wait_lock); }
// The clock of the waitable timers: the virtual one, else the host's, as a Sleep's and a time-out's (a recipe's
// longest_frame does not hold it: a thread that waits for a timer goes on while the frames' clock stands)
static u64 timer_now_us(void) {
  if (rt_clock_virtual()) return rt_now_us();
  struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (u64)t.tv_sec * 1000000 + (u64)t.tv_nsec / 1000;
}
// a waitable timer whose time has come is signalled, and set again for its next period if it has one (the periods
// it missed are not counted: it is signalled once)
static void timer_due(Object *o) {
  u64 now = timer_now_us();
  if (!o->armed || now < o->due) return;
  o->signaled = 1;
  if (o->period) o->due += ((now - o->due) / o->period + 1) * o->period; else o->armed = 0;
}
static int ready(Object *o, Thread *me) {
  switch (o->type) {
  case OBJ_EVENT: case OBJ_THREAD: case OBJ_PROCESS: return o->signaled;
  case OBJ_TIMER: timer_due(o); return o->signaled;
  case OBJ_SEMAPHORE: return o->count > 0;
  case OBJ_PORT: return o->count > 0 || o->signaled;   // (signaled: closed, the waits on it are over)
  case OBJ_MUTEX: return !o->owner || o->owner == me;
  default: return 1;
  }
}
static void take(Object *o, Thread *me) {
  if ((o->type == OBJ_EVENT || o->type == OBJ_TIMER) && !o->manual) o->signaled = 0;
  else if (o->type == OBJ_SEMAPHORE || (o->type == OBJ_PORT && o->count > 0)) o->count--;
  else if (o->type == OBJ_MUTEX) { o->owner = me; o->recursion++; }
}
// the objects a wait is satisfied by, taken: the first one's index (0 for all of them), or -1
static int take_ready(Object *const *os, u32 n, int all, Thread *me) {
  if (all) {
    for (u32 i = 0; i < n; i++) if (!ready(os[i], me)) return -1;
    for (u32 i = 0; i < n; i++) take(os[i], me);
    return 0;
  }
  for (u32 i = 0; i < n; i++) if (ready(os[i], me)) { take(os[i], me); return (int)i; }
  return -1;
}
// The waits, in the order they began (rt_wait_lock), but a completion port's: the last one first, as Windows documents it for
// ports. As on Windows, whoever signals satisfies them: rt_signal takes the objects for each wait that can now end, before
// the signal's call returns. So a ResetEvent right after a SetEvent takes nothing back from a thread that waits (BioShock
// Remastered's main thread signals its file reader so), an auto-reset event goes to a thread that waited and not to a
// later one, and only the threads that go on are woken.
// On a virtual clock all are, on rt_wait_cond: the clock counts who waits by it (rt_clock_release).
typedef struct Waiter {
  struct Waiter *next, **link;      // the list; what points at this one
  Object *const *os; u32 n; int all; Thread *me;
  int got;                          // what rt_signal took for it (take_ready), or -1; WAIT_CALLS: calls were queued to its thread
  int alert;                        // an alertable wait: a call queued to its thread ends it (rt_calls_queue)
  pthread_cond_t cv;
} Waiter;
static Waiter *wait_first, **wait_end = &wait_first;
static void wait_leave(Waiter *w) { *w->link = w->next; if (w->next) w->next->link = w->link; else wait_end = w->link; }
void rt_signal(void) {
  int virt = rt_clock_virtual();
  for (Waiter *w = wait_first, *next; w; w = next) {
    next = w->next;
    if ((w->got = take_ready(w->os, w->n, w->all, w->me)) < 0) continue;
    wait_leave(w); if (!virt) pthread_cond_signal(&w->cv);
  }
  if (virt) { rt_clock_release(&rt_wait_cond); pthread_cond_broadcast(&rt_wait_cond); }
}
// the microseconds until the first of these timers that is set is due (at least 1), or 0 if none is (rt_wait_lock held)
static u64 timer_wait_us(Object *const *os, u32 n) {
  u64 now = timer_now_us(), us = 0;
  for (u32 i = 0; i < n; i++) if (os[i]->type == OBJ_TIMER && os[i]->armed) { u64 d = os[i]->due > now ? os[i]->due - now : 1; if (!us || d < us) us = d; }
  return us;
}
// a waitable timer set (signalled `in` us from now, then every `period` us if that is not 0) or cancelled (it stays
// signalled if its time had come): the waits on it look at it again
void rt_timer_set(Object *o, int arm, u64 in, u64 period) {
  pthread_mutex_lock(&rt_wait_lock);
  if (arm) { o->signaled = 0; o->armed = 1; o->due = timer_now_us() + in; o->period = period; } else { timer_due(o); o->armed = 0; }
  int virt = rt_clock_virtual();
  for (Waiter *w = wait_first; w && !virt; w = w->next)
    for (u32 i = 0; i < w->n; i++) if (w->os[i] == o) { pthread_cond_signal(&w->cv); break; }
  if (virt) { rt_clock_release(&rt_wait_cond); pthread_cond_broadcast(&rt_wait_cond); }
  pthread_mutex_unlock(&rt_wait_lock);
}
// The calls queued to a thread (QueueUserAPC), which it makes in its next alertable wait, before that wait looks at its
// objects, and as it starts: all of them, and those they queue. Under rt_wait_lock
enum { WAIT_CALLS = 0xC0 };         // WAIT_IO_COMPLETION
typedef struct Queued { struct Queued *next; Thread *t; u64 fn, arg; } Queued;
static Queued *queued, **queued_end = &queued;
static int calls_wait(Thread *t) { for (Queued *q = queued; q; q = q->next) if (q->t == t) return 1; return 0; }
int rt_calls_queue(Object *thread, u64 fn, u64 arg) { // 0: the thread has ended
  Queued *q = malloc(sizeof *q); *q = (Queued){.fn = fn, .arg = arg, .t = thread->thread};
  pthread_mutex_lock(&rt_wait_lock);
  if (thread->signaled) { pthread_mutex_unlock(&rt_wait_lock); free(q); return 0; }
  *queued_end = q; queued_end = &q->next;
  int virt = rt_clock_virtual();
  for (Waiter *w = wait_first; w; w = w->next) if (w->alert && w->me == q->t) { w->got = WAIT_CALLS; wait_leave(w); if (!virt) pthread_cond_signal(&w->cv); break; }
  if (virt) { rt_clock_release(&rt_wait_cond); pthread_cond_broadcast(&rt_wait_cond); }
  pthread_mutex_unlock(&rt_wait_lock);
  return 1;
}
static Queued *calls_take(Thread *t) {   // (rt_wait_lock held)
  for (Queued **p = &queued, *q; (q = *p); p = &q->next) if (q->t == t) { if (!(*p = q->next)) queued_end = p; return q; }
  return 0;
}
int rt_calls_run(Cpu *c) {   // how many it made
  int n = 0;
  for (;;) {
    if (!__atomic_load_n(&queued, __ATOMIC_ACQUIRE)) return n;
    pthread_mutex_lock(&rt_wait_lock); Queued *q = calls_take(THREAD(c)); pthread_mutex_unlock(&rt_wait_lock);
    if (!q) return n;
    u64 fn = q->fn, arg = q->arg; free(q); n++; rt_guest_call(c, fn, arg, 0, 0, 0);
  }
}
// WAIT_OBJECT_0 + i, WAIT_TIMEOUT (0x102) or WAIT_FAILED
// A virtual clock: the wait counts as one (rt_clock_wait). After the first frame a time-out is the clock's: the
// wait ends when the clock gets there, on any thread. Before it, the host's, as on the host's clock.
__attribute__((weak)) u64 rt_wait_device(Object *const *os, u32 n);   // wasapi.c, in the bases that have it
static u32 wait_for(Cpu *c, u32 n, const u64 *hs, int all, u32 ms, int alert);
u32 rt_wait(Cpu *c, u32 n, const u64 *hs, int all, u32 ms) { return wait_for(c, n, hs, all, ms, 0); }
u32 rt_wait_alertable(Cpu *c, u32 n, const u64 *hs, int all, u32 ms) {
  u32 r = wait_for(c, n, hs, all, ms, 1);
  if (r == WAIT_CALLS) rt_calls_run(c);
  return r;
}
static u32 wait_for(Cpu *c, u32 n, const u64 *hs, int all, u32 ms, int alert) {
  Thread *me = THREAD(c);
  Object *os[64];
  if (n == 0 || n > 64) return 0xFFFFFFFF;
  // before the clock and the lock, which every signal and every other wait needs: Rise of the Tomb Raider polls on no handle
  for (u32 i = 0; i < n; i++) if (hs[i] != PSEUDO_THREAD && rt_handle_never(hs[i])) { SET_LAST_ERROR(6); return 0xFFFFFFFF; }
  struct timespec until; int timed = ms != 0xFFFFFFFF, virt = rt_clock_virtual();
  u64 wake = CLOCK_NEVER; int clock_timed = timed && ms && rt_clock_threads();
  if (clock_timed) wake = rt_clock_virtual_us() + 1000ull * ms;
  else if (timed && ms) { clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; } }
  pthread_mutex_lock(&rt_wait_lock);
  for (u32 i = 0; i < n; i++) {
    os[i] = hs[i] == PSEUDO_THREAD ? me->handle : rt_handle_get(hs[i]);
    if (!os[i]) { pthread_mutex_unlock(&rt_wait_lock); SET_LAST_ERROR(6); return 0xFFFFFFFF; }
  }
  if (alert && calls_wait(me)) { pthread_mutex_unlock(&rt_wait_lock); return WAIT_CALLS; }
  int got = take_ready(os, n, all, me);
  if (got >= 0 || !ms) { pthread_mutex_unlock(&rt_wait_lock); return got >= 0 ? (u32)got : 0x102; }
  // the wait lets go of the lock from here on: it holds its objects, as rt_handle_hold does, so that a CloseHandle meanwhile
  // frees none. A completion port has a count of its own for this: the end of its last handle ends the waits on it
  for (u32 i = 0; i < n; i++) if (os[i]->type == OBJ_PORT) rt_port_held(os[i], 1); else os[i]->refs++;
  Waiter w = {.link = wait_end, .os = os, .n = n, .all = all, .me = me, .got = -1, .alert = alert, .cv = PTHREAD_COND_INITIALIZER};
  if (os[0]->type == OBJ_PORT) { w.link = &wait_first; w.next = wait_first; if (w.next) w.next->link = &w.next; else wait_end = &w.next; wait_first = &w; }
  else { *wait_end = &w; wait_end = &w.next; }
  ClockWait cw = {0}; int slept = 0, timers = 0;
  for (u32 i = 0; i < n; i++) if (os[i]->type == OBJ_TIMER) timers = 1;
  u64 began = timers ? timer_now_us() : 0;
  u64 limit = timers && timed && virt ? rt_clock_virtual_us() + 1000ull * ms : CLOCK_NEVER;   // the time-out, where the wait passes a timer's time itself
  while (w.got < 0) {
    // a waitable timer: no one signals it, its time does. A wait on one looks at it each time it wakes, and wakes when
    // the first set timer is due: on a virtual clock that time passes at once before the first frame and on the frame
    // thread, as a Sleep's does, and another thread waits for the clock to get there
    u64 tus = 0;
    if (timers) {
      if ((w.got = take_ready(os, n, all, me)) >= 0) { wait_leave(&w); break; }
      if ((tus = timer_wait_us(os, n)) && virt && !rt_clock_other_thread()) {
        u64 now = rt_clock_virtual_us(), left = limit > now ? limit - now : 0;
        if (!left) break;   // the time-out is before the timer
        pthread_mutex_unlock(&rt_wait_lock); rt_clock_advance(tus < left ? tus : left); pthread_mutex_lock(&rt_wait_lock); continue;
      }
    }
    // a virtual clock: a wait on a sound device's event lasts until the device's next period (wasapi.c). Before the
    // first frame, and on the frame thread, that time passes at once, as a Sleep's does; on another thread the
    // wait ends when the clock gets there
    u64 due = wake;
    if (rt_wait_device && virt) {
      pthread_mutex_unlock(&rt_wait_lock); u64 us = rt_wait_device(os, n), now = rt_clock_virtual_us();
      if (us && !rt_clock_other_thread()) { rt_clock_advance(us); pthread_mutex_lock(&rt_wait_lock); continue; }
      pthread_mutex_lock(&rt_wait_lock);
      if (us && now + us < due) due = now + us;
      if (w.got >= 0) break;   // a signal while the lock was let go
    }
    if (clock_timed && rt_clock_virtual_us() >= wake) break;
    if (tus && virt) { u64 t = rt_clock_virtual_us() + tus; if (t < due) due = t; }
    if (tus && !virt) {   // (the host's clock)
      struct timespec at; clock_gettime(CLOCK_REALTIME, &at); at.tv_sec += tus / 1000000; at.tv_nsec += (long)(tus % 1000000) * 1000; if (at.tv_nsec >= 1000000000) { at.tv_sec++; at.tv_nsec -= 1000000000; }
      int mine = !timed || at.tv_sec < until.tv_sec || (at.tv_sec == until.tv_sec && at.tv_nsec < until.tv_nsec);
      if (pthread_cond_timedwait(&w.cv, &rt_wait_lock, mine ? &at : &until) == ETIMEDOUT && !mine) { slept = w.got < 0; break; }
    } else if (timed && !clock_timed) {
      if (pthread_cond_timedwait(virt ? &rt_wait_cond : &w.cv, &rt_wait_lock, &until) == ETIMEDOUT) { slept = w.got < 0; break; }
    } else if (virt) rt_clock_wait(&cw, &rt_wait_lock, &rt_wait_cond, &rt_wait_cond, due);
    else pthread_cond_wait(&w.cv, &rt_wait_lock);
  }
  if ((got = w.got) < 0) wait_leave(&w);   // it gave up: a signal from now on is another wait's
  int by_timer = timers && got >= 0 && got < 64 && !all && os[got]->type == OBJ_TIMER;
  for (u32 i = 0; i < n; i++) if (os[i]->type == OBJ_PORT) rt_port_held(os[i], 0); else rt_object_drop(os[i]);
  rt_clock_wait_end(&cw);
  pthread_mutex_unlock(&rt_wait_lock);
  if (slept) rt_clock_slept(1000ull * ms);   // (a held clock: the frame thread's time-out passes)
  else if (by_timer) rt_clock_slept(timer_now_us() - began);   // (and so does its wait for a timer)
  return got >= 0 ? (u32)got : 0x102;
}

// ---- threads ----
static u32 next_tid = 1000;
static __thread Thread *current;
Cpu *rt_this_cpu(void) { return current ? &current->cpu : 0; }   // the calling thread's: for a caller that was handed none (mixer.h: a virtual clock)

// implicit TLS: each module with a TLS directory has an index; a thread's TLS array holds a copy of each template
static u64 new_teb(Thread *t) {
  u64 teb = rt_valloc(TEB_SIZE, 4096);
#ifdef TEB_SEH
  MP(teb + TEB_SEH) = 0xFFFFFFFFu;
#endif
  MP(teb + TEB_SELF) = teb;
  MP(teb + TEB_STACK_BASE) = t->stack_hi;
  MP(teb + TEB_STACK_LIMIT) = t->stack_lo;
  MP(teb + TEB_PID) = 4;
  MP(teb + TEB_TID) = t->id;
  MP(teb + TEB_PEB) = rt_peb;
  u64 array = rt_valloc(64 * 8, 64);
  for (unsigned k = 0; k < rt_module_count; k++) {
    u64 dir = rt_modules[k].tls_dir;
    if (!dir) continue;
    // IMAGE_TLS_DIRECTORY: start, end, the index's address, callbacks (pointers), then the zero fill's size
    u64 start = MP(dir), end = MP(dir + PTR_SIZE), zero = M32(dir + 4 * PTR_SIZE);
    u64 block = rt_valloc(end - start + zero + 64, 64);
    memcpy((void *)GP(block), (void *)GP(start), end - start);
    MP(array + PTR_SIZE * M32(MP(dir + 2 * PTR_SIZE))) = block;
  }
  MP(teb + TEB_TLS_POINTER) = array;
  return teb;
}

// every thread there has been, by its id (OpenThread): a Thread and its object stay (but stack_again). The first 64 are
// listed in the runtime's own data: a block for the list, made with the main thread, moved every block of a 32-bit
// app after it (Tag's recorded trace differed, docs/speed.md)
static Thread *first_threads[64], **more_threads; static unsigned all_thread_count;
static Thread *thread_at(unsigned i) { return i < 64 ? first_threads[i] : more_threads[i - 64]; }
Thread *rt_thread_next(unsigned *i) {
  while (*i < all_thread_count) { Thread *t = thread_at((*i)++); if (!t->handle->signaled) return t; }
  return 0;
}
static Object *thread_object(u32 id) { for (unsigned i = 0; i < all_thread_count; i++) if (thread_at(i)->id == id) return thread_at(i)->handle; return 0; }   // (rt_wait_lock held)
// whether there is, or was, such a thread; whether it runs; a hold on one that runs or still has a handle (rt_object_release), or 0
int rt_thread_known(u32 id) { pthread_mutex_lock(&rt_wait_lock); int is = thread_object(id) != 0; pthread_mutex_unlock(&rt_wait_lock); return is; }
int rt_thread_runs(u32 id) { pthread_mutex_lock(&rt_wait_lock); Object *o = thread_object(id); int is = o && !o->signaled; pthread_mutex_unlock(&rt_wait_lock); return is; }
Object *rt_thread_hold(u32 id) {
  pthread_mutex_lock(&rt_wait_lock);
  Object *o = thread_object(id); if (o && o->signaled && !o->refs) o = 0; if (o) o->refs++;
  pthread_mutex_unlock(&rt_wait_lock);
  return o;
}
static void thread_free(Thread *t) {   // out of the list, and all that is its own but its stack (rt_wait_lock held)
  unsigned i = 0; while (thread_at(i) != t) i++;
  Thread *last = thread_at(--all_thread_count);
  if (i < 64) first_threads[i] = last; else more_threads[i - 64] = last;
  u64 array = MP(t->teb + TEB_TLS_POINTER);
  for (unsigned k = 0; k < rt_module_count; k++) if (rt_modules[k].tls_dir) rt_vfree(MP(array + PTR_SIZE * M32(MP(rt_modules[k].tls_dir + 2 * PTR_SIZE))));
  rt_vfree(array); rt_vfree(t->teb); free(t->name); free(t->handle); free(t);
}
#if GUEST_BITS == 32
// A 32-bit app's threads that have ended, the first first. Their stacks are blocks of the app's heap, so what becomes of them
// moves the blocks made later, and when a thread ends is chance: the last 32 are left alone, and an app that never has more
// keeps its layout (docs/memory.md). Past them a new thread takes the stack of the one that ended first, and the rest of that
// one is freed when no handle is left. (Strife starts a thread for each name it looks up, some fifteen a second: kept, their
// stacks filled its 4 GiB in minutes)
#define ENDED_KEPT 32
static Thread *ended_first, **ended_link = &ended_first; static u32 ended_count;   // (rt_wait_lock)
static void thread_ended(Thread *t) { t->exit_jmp = 0; *ended_link = t; ended_link = (Thread **)&t->exit_jmp; ended_count++; }
int rt_named_owned(const Thread *t);   // kernel32.c
static int owns_mutex(Thread *t) { if (rt_named_owned(t)) return 1; for (unsigned i = 1; i < HANDLE_PLACES; i++) if (handles[i] && handles[i]->type == OBJ_MUTEX && handles[i]->owner == t) return 1; return 0; }
static u64 stack_again(u64 size) {   // an ended thread's stack of that size, zeroed, or 0
  pthread_mutex_lock(&rt_wait_lock);
  Thread *t = ended_count > ENDED_KEPT ? ended_first : 0; u64 at = 0;
  if (t) {
    if (!(ended_first = t->exit_jmp)) ended_link = &ended_first;
    ended_count--; t->exit_jmp = 0; at = t->stack_lo;
    if (t->stack_hi - at != size) { rt_vfree(at); at = 0; }
    t->stack_lo = t->stack_hi = 0;
    if (!t->handle->refs && !owns_mutex(t)) thread_free(t);   // (else with its last handle: thread_unheld)
  }
  pthread_mutex_unlock(&rt_wait_lock);
  if (at) rt_zero_pages(at, (size + 4095) & ~4095ull);
  return at;
}
#endif
// the last handle of a thread is closed: what is left of one whose stack was taken goes too
static void thread_unheld(Thread *t) {
#if GUEST_BITS == 32
  if (t->handle->signaled && !t->stack_lo && !owns_mutex(t)) thread_free(t);
#else
  (void)t;
#endif
}
Thread *rt_thread_new(u64 stack_size) {
  Thread *t = aligned_alloc(64, sizeof(Thread));
  memset(t, 0, sizeof *t);
  if (stack_size < (1 << 20)) stack_size = 1 << 20;
#if GUEST_BITS == 32
  t->stack_lo = stack_again(stack_size);
#endif
  if (!t->stack_lo) t->stack_lo = rt_valloc(stack_size, 65536);
  t->stack_hi = t->stack_lo + stack_size;
  pthread_mutex_lock(&rt_wait_lock); t->id = next_tid += 4; pthread_mutex_unlock(&rt_wait_lock);
  t->teb = new_teb(t);
  t->cpu.gs_base = t->teb;
#if GUEST_BITS == 32
  t->cpu.fs_base = t->teb; // 32-bit code reaches the TEB through fs
#endif
  // what Windows gives a thread at either width: the x87's exceptions masked, 53-bit precision, round to nearest;
  // SSE's exceptions masked, round to nearest (a 64-bit thread's control word was 0: all unmasked, 24-bit)
  t->cpu.fcw = 0x027F;
  t->cpu.r[RSP] = t->stack_hi - 64;
  t->cpu.mxcsr = 0x1F80;
  t->handle = rt_object_new(OBJ_THREAD);
  t->handle->thread = t;
  pthread_mutex_lock(&rt_wait_lock);
  if (all_thread_count < 64) first_threads[all_thread_count] = t;
  else {
    if (all_thread_count % 64 == 0) more_threads = realloc(more_threads, all_thread_count * sizeof *more_threads);   // (64 more than are in it)
    more_threads[all_thread_count - 64] = t;
  }
  all_thread_count++;
  pthread_mutex_unlock(&rt_wait_lock);
  return t;
}
// A thread the host refused (the page: no worker is ready, docs/memory.md): none of its code ran and nobody knows it, so
// all of it goes back. An app that asks again until it gets one would fill its memory with the stacks otherwise
static void thread_undo(Thread *t) {
  u64 stack = t->stack_lo;
  pthread_mutex_lock(&rt_wait_lock); thread_free(t); pthread_mutex_unlock(&rt_wait_lock);
  rt_vfree(stack);
}

// TLS callbacks and DllMain of every module (DLLs first, the exe last; in reverse on detach)
// An on-demand module (MODULE_ON_DEMAND) is attached by LoadLibrary, not at start, and detached when FreeLibrary
// takes its last reference; loaded again, its sections are read again from its file, as Windows maps a DLL afresh.
// As Windows' loader counts them, each on-demand module that imports another holds one reference to it: loading
// the importer takes it, and the importer's detach gives it back, so a DLL only plugins import goes with the last of
// them (its static objects destroyed: ezEngine's subsystems of ezUtilities, which otherwise started again while the
// engine shut down and waited for ever for a resource).
static unsigned module_refs[256];
static unsigned char module_was_loaded[256];
int rt_module_loaded(const ModuleDef *m) { unsigned k = (unsigned)(m - rt_modules); return !(m->flags & MODULE_ON_DEMAND) || (k < 256 && module_refs[k]); }
static void attach_module(Thread *t, const ModuleDef *m, int reason) {
  if (!rt_module_loaded(m)) return;
  if (m->tls_dir) for (u64 cbs = MP(m->tls_dir + 3 * PTR_SIZE); cbs && MP(cbs); cbs += PTR_SIZE) rt_guest_call(&t->cpu, MP(cbs), m->base, (u64)reason, 0, 0);
  if (m->is_dll && m->entry && m->entry != m->base) rt_guest_call(&t->cpu, m->entry, m->base, (u64)reason, 0, 0);
}
// The order the modules start in: the DLLs from the last image to the first, each after the DLLs it imports from
// (as Windows' loader starts a DLL's imports before it: msvcp110.dll's start calls into msvcr110.dll, which the
// lifter found first), then the exe. Made once, when the first thread attaches.
static unsigned char attach_order[256]; static unsigned attach_count;
static void attach_after_imports(unsigned k, unsigned char *seen) {
  if (seen[k]) return;
  seen[k] = 1;
  const ModuleDef *m = &rt_modules[k];
  for (unsigned i = m->first_import; i < m->first_import + m->import_count; i++) {
    if (!import_targets[i]) continue;   // answered by the runtime
    const ModuleDef *d = rt_module_of(import_targets[i]);
    if (d && d != m) attach_after_imports((unsigned)(d - rt_modules), seen);
  }
  attach_order[attach_count++] = (unsigned char)k;
}
static void attach_order_make(void) {
  unsigned char seen[256] = {1};   // (the exe: last)
  for (unsigned k = rt_module_count; k-- > 1;) attach_after_imports(k, seen);
  attach_order[attach_count++] = 0;
}
void rt_thread_attach(Thread *t, int reason) {
  if (rt_module_count > 256) {   // (more images than the order's table holds: the last first, as they are listed)
    if (reason == 0 || reason == 3) { for (unsigned k = 0; k < rt_module_count; k++) attach_module(t, &rt_modules[k], reason); return; }
    for (unsigned k = rt_module_count; k-- > 1;) attach_module(t, &rt_modules[k], reason);
    attach_module(t, &rt_modules[0], reason);
    return;
  }
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, attach_order_make);
  if (reason == 0 || reason == 3) { for (unsigned k = attach_count; k-- > 0;) attach_module(t, &rt_modules[attach_order[k]], reason); return; }
  for (unsigned k = 0; k < attach_count; k++) attach_module(t, &rt_modules[attach_order[k]], reason);
}

void rt_thread_exit(Cpu *c, u32 code) {
  Thread *t = THREAD(c);
  t->exit_code = code;
  if (!t->exit_jmp) rt_fatal("thread %u exits with no frame to unwind to", t->id);
  longjmp(*(jmp_buf *)t->exit_jmp, 1);
}

static void run_guest(Thread *t, u64 fn, u64 arg) {
  jmp_buf jb;
  t->exit_jmp = &jb;
  if (!setjmp(jb)) {
    rt_thread_attach(t, 2); // DLL_THREAD_ATTACH
    rt_calls_run(&t->cpu);
    t->exit_code = (u32)rt_guest_call(&t->cpu, fn, arg, 0, 0, 0);
  }
  t->exit_jmp = 0;
}

typedef struct { Thread *t; Object *resume; } Start;
static void *thread_main(void *p) {
  Start *s = p; Thread *t = s->t;
  current = t;
  if (s->resume) { u64 h = rt_handle_new(s->resume); rt_wait(&t->cpu, 1, &h, 0, 0xFFFFFFFF); rt_handle_close(h); }
  free(s);
  if (t->native) { jmp_buf jb; t->exit_jmp = &jb; if (!setjmp(jb)) t->native(&t->cpu, t->native_arg); t->exit_jmp = 0; }
  else {
    if (rt_trace) rt_log("thread %u starts at 0x%llx", t->id, (unsigned long long)t->start);
    run_guest(t, t->start, t->param);
    if (rt_trace) rt_log("thread %u ends, code %u", t->id, t->exit_code);
  }
#if GUEST_BITS == 64
  // No guest code runs on its stack from here on, however it ended (its function returned, ExitThread): the range goes
  // back, as a region does, before anyone who waits for the thread is told, and is zeroed when it is taken again. The
  // TEB, the object and the exit code stay: they are what a handle or another thread may still read. A 32-bit app's
  // stack waits for a later thread (stack_again)
  rt_vfree(t->stack_lo); t->stack_lo = t->stack_hi = 0;
#endif
  rt_clock_thread_ends();   // (a held clock: the frame thread's end)
  pthread_mutex_lock(&rt_wait_lock);
  u64 tls = MP(t->teb + TEB_TLS_MORE), fls = MP(t->teb + TEB_FLS_MORE);   // its blocks of slots, if it made them (kernel32.c)
  MP(t->teb + TEB_TLS_MORE) = MP(t->teb + TEB_FLS_MORE) = 0;
  pthread_mutex_unlock(&rt_wait_lock);
  if (tls) rt_vfree(tls);
  if (fls) rt_vfree(fls);
  pthread_mutex_lock(&rt_wait_lock);
  t->handle->signaled = 1;
  for (Queued *q; queued && (q = calls_take(t));) free(q);   // (nobody makes them now)
  rt_signal();
#if GUEST_BITS == 32
  thread_ended(t);   // (the last this thread does with it)
#endif
  pthread_mutex_unlock(&rt_wait_lock);
  vc_thread_end(1);
  return 0;
}

// CreateThread / _beginthreadex. `suspended`: the caller resumes it with ResumeThread.
static Object *resume_events[65536];
u64 rt_create_thread(Cpu *c, u64 stack, u64 start, u64 param, int suspended, u32 *tid) {
  Thread *t = rt_thread_new(stack ? stack : image_stack_reserve);
  t->start = start; t->param = param;
  Start *s = calloc(1, sizeof *s); s->t = t;
  if (suspended) { s->resume = rt_object_new(OBJ_EVENT); s->resume->manual = 1; resume_events[t->id & 0xFFFF] = s->resume; }
  if (tid) *tid = t->id;
  u64 h = rt_handle_new(t->handle);
  pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 1 << 20);
  pthread_t pt; vc_thread_start();
  if (pthread_create(&pt, &a, thread_main, s)) {
    vc_thread_end(0); rt_handle_close(h); if (suspended) { resume_events[t->id & 0xFFFF] = 0; free(s->resume); }
    free(s); thread_undo(t); return 0;
  }
  pthread_detach(pt);
  return h;
}
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg) {
  Thread *t = rt_thread_new(1 << 20);
  t->native = fn; t->native_arg = arg;
  Start *s = calloc(1, sizeof *s); s->t = t;
  pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 1 << 20);
  pthread_t pt; vc_thread_start();
  if (pthread_create(&pt, &a, thread_main, s)) { vc_thread_end(0); free(s); thread_undo(t); return 0; }
  pthread_detach(pt);
  return t->id;
}
int rt_resume_thread(u64 h) {
  Object *o = rt_handle_get(h);
  if (!o || o->type != OBJ_THREAD) return -1;
  Object *e = resume_events[o->thread->id & 0xFFFF];
  if (!e) return 0;
  pthread_mutex_lock(&rt_wait_lock); e->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock);
  resume_events[o->thread->id & 0xFFFF] = 0;
  return 1;
}

// ---- the process ----
const ModuleDef *rt_module_of(u64 a) {
  for (unsigned k = 0; k < rt_module_count; k++) if (a >= rt_modules[k].base && a < rt_modules[k].base + rt_modules[k].size) return &rt_modules[k];
  return 0;
}
const ModuleDef *rt_module_named(const char *name) {
  const char *slash = strrchr(name, '\\'); if (slash) name = slash + 1;
  slash = strrchr(name, '/'); if (slash) name = slash + 1;
  size_t n = strlen(name);
  for (unsigned k = 0; k < rt_module_count; k++) {
    const char *m = rt_modules[k].name, *ms = strrchr(m, '/'); if (ms) m = ms + 1;   // a DLL from C:\WINDOWS\system32: "c:/WINDOWS/system32/x.dll"
    size_t mn = strlen(m);
    if (!strcasecmp(m, name)) return &rt_modules[k];
    if (mn == n + 4 && !strncasecmp(m, name, n) && !strcasecmp(m + n, ".dll")) return &rt_modules[k];
  }
  return 0;
}
u64 rt_module_export(const ModuleDef *m, const char *name) {
  if (!m->exports) return 0;
  u64 d = m->exports, b = m->base;
  u32 nnames = M32(d + 24), funcs = M32(d + 28), names = M32(d + 32), ords = M32(d + 36), ord_base = M32(d + 16);
  u32 idx = 0xFFFFFFFF;
  if ((uptr)name < 0x10000) idx = (u32)(uptr)name - ord_base;
  else for (u32 i = 0; i < nnames; i++) if (!strcmp(GSTR(b + M32(b + names + 4ull * i)), name)) { idx = M16(b + ords + 2ull * i); break; }
  if (idx >= M32(d + 20)) return 0;
  return b + M32(b + funcs + 4ull * idx);
}

// Windows' loader fills in the stack-protection cookie an image names in its load configuration directory, so
// the image's own start-up code finds it set and does not make one from the clock, the thread id and the
// performance counter. We do the same, with a fixed value: runs stay the same from one to the next.
static void set_security_cookie(const ModuleDef *m) {
  u8 h[1024];
  if (host_read_file(m->name, (u32)strlen(m->name), 0, sizeof h, (u64)(uptr)h) != sizeof h) return;
  u32 pe; memcpy(&pe, h + 0x3C, 4);
  if (pe > sizeof h - 0x100 || memcmp(h + pe, "PE\0\0", 4)) return;
  u16 magic; memcpy(&magic, h + pe + 24, 2);
  if (magic != 0x10B) return; // PE32 only
  u32 rva, size; memcpy(&rva, h + pe + 24 + 96 + 8 * 10, 4); memcpy(&size, h + pe + 24 + 96 + 8 * 10 + 4, 4);
  if (!rva || size < 64) return;
  u32 cookie = M32(m->base + rva + 60); // IMAGE_LOAD_CONFIG_DIRECTORY32.SecurityCookie: the variable's address
  if (cookie >= m->base && cookie < m->base + m->size) M32(cookie) = 0x5EC0C1E5u;
}

// The image's headers at its base, as Windows maps them (code reads them: MSVC 8's C runtime looks at its own exe's
// sections before it starts floating point, _IsNonwritableInCurrentImage), with the base the image has here
static void map_headers(const ModuleDef *m) {
  u64 first = m->base + m->size;
  for (unsigned i = 0; i < m->section_count; i++) if (m->sections[i].va < first) first = m->sections[i].va;
  u64 n = first > m->base ? first - m->base : 0; if (n > 0x1000) n = 0x1000;
  if (n < 0x200 || host_read_file(m->name, (u32)strlen(m->name), 0, (u32)n, m->base) != n) return;
  u32 pe = M32(m->base + 0x3C);
  if (pe > n - 0x80 || M32(m->base + pe) != 0x4550) return;
  if (M16(m->base + pe + 24) == 0x10B) M32(m->base + pe + 24 + 28) = (u32)m->base; else M64(m->base + pe + 24 + 24) = m->base;   // ImageBase
}
static void map_module(unsigned k) {
  const ModuleDef *m = &rt_modules[k];
  map_headers(m);
  for (unsigned i = 0; i < m->section_count; i++) {
    u64 va = m->sections[i].va, n = m->sections[i].len;
    if (n && host_read_file(m->name, (u32)strlen(m->name), m->sections[i].off, n, va) != n) rt_fatal("cannot read section %u of %s", i, m->name);
    if (m->sections[i].vsize > n) memset((void *)GP(va + n), 0, m->sections[i].vsize - n);   // the zero fill (again, on a reload)
  }
  for (unsigned i = 0; i < m->reloc_count; i++) MP(m->relocs[i]) += m->base - m->file_base;
#if GUEST_BITS == 32
  set_security_cookie(m);
#endif
  if (m->tls_dir) M32(MP(m->tls_dir + 2 * PTR_SIZE)) = k; // the module's TLS index
}
// The on-demand modules m imports, each once (its import names are "dll!function", a DLL's many times)
static unsigned module_deps(const ModuleDef *m, const ModuleDef **out) {
  unsigned char seen[256] = {0}; unsigned n = 0;
  for (unsigned i = m->first_import; i < m->first_import + m->import_count; i++) {
    char dll[64]; const char *bang = strchr(import_names[i], '!');
    size_t len = bang ? (size_t)(bang - import_names[i]) : 0; if (!len || len >= sizeof dll) continue;
    memcpy(dll, import_names[i], len); dll[len] = 0;
    const ModuleDef *d = rt_module_named(dll); unsigned j = d ? (unsigned)(d - rt_modules) : 256;
    if (d && d != m && (d->flags & MODULE_ON_DEMAND) && j < 256 && !seen[j]) { seen[j] = 1; out[n++] = d; }
  }
  return n;
}
// The import slots of a module, written once its sections are read: they hold names in the file
static void bind_imports(const ModuleDef *m) {
  for (unsigned i = m->first_import; i < m->first_import + m->import_count; i++) {
    u64 at = import_targets[i] ? import_targets[i] : rt_data_import(import_names[i]);   // a DLL we lifted, or a variable
    MP(import_slots[i]) = at ? at : import_base + 8ull * i;
  }
}
#if GUEST_BITS == 32
// ---- the loader's list (spike, SW_PEB_LDR=1) ----
// A program may find a function without asking: it walks PEB->Ldr to a DLL's image and reads its export table.
// The system DLLs here are images of headers and an export table alone; each export's address is the runtime's
// import of that name (an RVA that wraps past 2^32). The structures are those of winternl.h.
static u32 cmp_base;
static int by_name(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static u32 fake_image(const char *dll) {
  size_t len = strlen(dll); const char **names = malloc(sizeof *names * rt_import_table_count); unsigned n = 0; size_t text = len + 1;
  for (unsigned k = 0; k < rt_import_table_count; k++) {
    const char *f = rt_import_table[k].name;
    if (!strncmp(f, dll, len) && f[len] == '!' && f[len + 1] != '#') { names[n++] = f + len + 1; text += strlen(f + len + 1) + 1; }
  }
  qsort(names, n, sizeof *names, by_name);
  u32 size = (u32)((0x1000 + 40 + 10 * n + text + 0xFFFF) & ~0xFFFFu), base = (u32)rt_valloc(size, 65536);
  M16(base) = 0x5A4D; M32(base + 0x3C) = 0x80;
  u32 pe = base + 0x80; M32(pe) = 0x4550; M16(pe + 4) = 0x14C; M16(pe + 20) = 0xE0; M16(pe + 22) = 0x2102;
  u32 o = pe + 24; M16(o) = 0x10B; M32(o + 28) = base; M32(o + 32) = 0x1000; M32(o + 56) = size; M32(o + 60) = 0x1000; M32(o + 92) = 16;
  u32 ex = 0x1000, funcs = ex + 40, ptrs = funcs + 4 * n, ords = ptrs + 4 * n, str = ords + 2 * n;
  M32(o + 96) = ex; M32(o + 100) = str + (u32)text - ex;
  memcpy((void *)GP(base + str), dll, len + 1); M32(base + ex + 12) = str; str += (u32)len + 1;
  M32(base + ex + 16) = 1; M32(base + ex + 20) = n; M32(base + ex + 24) = n; M32(base + ex + 28) = funcs; M32(base + ex + 32) = ptrs; M32(base + ex + 36) = ords;
  for (unsigned i = 0; i < n; i++) {
    M32(base + funcs + 4 * i) = (u32)rt_dynamic_import(dll, names[i]) - base; M32(base + ptrs + 4 * i) = str; M16(base + ords + 2 * i) = (u16)i;
    size_t l = strlen(names[i]) + 1; memcpy((void *)GP(base + str), names[i], l); str += (u32)l;
  }
  free(names); return base;
}
static void link_in(u32 head, u32 node) { u32 last = M32(head + 4); M32(node) = head; M32(node + 4) = last; M32(last) = node; M32(head + 4) = node; }
static u32 wide_of(const char *s, u32 us) {   // a UNICODE_STRING at us
  u32 n = (u32)strlen(s), p = (u32)rt_valloc(2 * n + 2, 8);
  for (u32 i = 0; i <= n; i++) M16(p + 2 * i) = (u8)s[i];
  M16(us) = (u16)(2 * n); M16(us + 2) = (u16)(2 * n + 2); M32(us + 4) = p; return p;
}
static void ldr_init(void) {
  const char *e = getenv("SW_PEB_LDR"); if (!e || *e != '1') return;
  u32 ldr = (u32)rt_valloc(0x100, 16); M32((u32)rt_peb + 0x0C) = ldr; M32(ldr) = 0x30; M8(ldr + 4) = 1;
  for (u32 h = ldr + 0x0C; h <= ldr + 0x1C; h += 8) M32(h) = M32(h + 4) = h;
  static const char *dlls[] = {0, "ntdll.dll", "kernel32.dll", "kernelbase.dll", "user32.dll", "advapi32.dll"};
  for (unsigned k = 0; k < sizeof dlls / sizeof dlls[0]; k++) {
    u32 base = dlls[k] ? fake_image(dlls[k]) : (u32)image_base, pe = base + M32(base + 0x3C), en = (u32)rt_valloc(0x80, 16);
    M32(en + 0x18) = base; M32(en + 0x1C) = dlls[k] ? 0 : base + M32(pe + 24 + 16); M32(en + 0x20) = M32(pe + 24 + 56);
    char full[80]; const char *name = dlls[k] ? dlls[k] : "GTAIV.exe"; snprintf(full, sizeof full, "C:\\%s%s", dlls[k] ? "Windows\\System32\\" : "Game\\", name);
    wide_of(full, en + 0x24); wide_of(name, en + 0x2C); M16(en + 0x38) = 0xFFFF;
    link_in(ldr + 0x0C, en); link_in(ldr + 0x14, en + 8); if (dlls[k]) link_in(ldr + 0x1C, en + 0x10);
    if (rt_trace) rt_log("ldr: %s at 0x%x", name, base);
  }
}
#endif
u64 rt_module_load(Cpu *c, const ModuleDef *m) {
  unsigned k = (unsigned)(m - rt_modules);
  if (!(m->flags & MODULE_ON_DEMAND) || k >= 256) return m->base;
  if (module_refs[k]++) return m->base;
  if (module_was_loaded[k]) { map_module(k); bind_imports(m); }   // loaded before and freed since: its data as the file has it
  module_was_loaded[k] = 1;
  // the on-demand DLLs it imports first, as Windows' loader does: one reference each
  const ModuleDef *d[256]; unsigned nd = module_deps(m, d);
  for (unsigned i = 0; i < nd; i++) rt_module_load(c, d[i]);
  if (rt_trace) rt_log("load %s at 0x%llx", m->name, m->base);
  attach_module(THREAD(c), m, 1);   // DLL_PROCESS_ATTACH
  return m->base;
}
int rt_module_free(Cpu *c, const ModuleDef *m) {
  unsigned k = (unsigned)(m - rt_modules);
  if (!(m->flags & MODULE_ON_DEMAND) || k >= 256 || !module_refs[k]) return 1;
  if (module_refs[k] > 1) { module_refs[k]--; return 1; }
  attach_module(THREAD(c), m, 0); if (rt_trace) rt_log("free %s", m->name);   // DLL_PROCESS_DETACH
  module_refs[k] = 0;
  // then the references it held to the DLLs it imports
  const ModuleDef *d[256]; unsigned nd = module_deps(m, d);
  for (unsigned i = 0; i < nd; i++) rt_module_free(c, d[i]);
  return 1;
}
static void load_modules(void) {
  for (unsigned k = 0; k < rt_module_count; k++) map_module(k);
  unsigned missing = 0;
  if (import_count > IMPORT_MAX) rt_fatal("the image has %u imports; the runtime has room for %u", import_count, IMPORT_MAX);
  for (unsigned i = 0; i < import_count; i++) {
    import_name_of[i] = import_names[i];
    if (import_targets[i] || rt_data_import(import_names[i])) continue;
    import_fn[i] = find_import(import_names[i]);
    import_pop[i] = (short)stdcall_bytes(import_names[i]);
    if (!import_fn[i]) missing++;
  }
  for (unsigned k = 0; k < rt_module_count; k++) bind_imports(&rt_modules[k]);
  import_total = import_count;
  { const char *e = getenv("SW_CALL_STATS"); if (e && *e == '1') call_counts = calloc(IMPORT_MAX, 4); }
  if (missing && rt_trace) {
    rt_log("%u of %u imports are not implemented:", missing, import_count);
    for (unsigned i = 0; i < import_count; i++) if (!import_targets[i] && !import_fn[i] && !rt_data_import(import_names[i])) rt_log("  %s", import_names[i]);
  }
}

#if GUEST_BITS == 32
// The C library's sbrk, which malloc grows its heap with (memory.grow, 64 KiB pages), but for images that are linked
// high: BioShock Remastered's exe is at 0x10900000, so 257 MiB between the runtime's stack and the images would hold
// nothing, out of the 4 GiB a module has. malloc gets that range first, when the memory the program starts with is
// full, and then new memory. It takes a range that does not follow its last one as a segment of its own; it may ask
// for the rest of a request in a second call and expects that to follow the first, so once a request did not fit, the
// range is left for good. (An exe at 0x400000 starts where the runtime's stack ends: no such range, and the heap's
// addresses are the library's.)
#include <errno.h>
u32 rt_low_heap[3];   // where that range starts, how far malloc took it, its end (rt_memory_report)
void *sbrk(intptr_t n) {   // under malloc's lock
  static u32 at, end; static int looked;
  if (!n) return (void *)(uptr)rt_memory_end();
  if (n < 0 || n & 0xFFFF) abort();   // (as the library's)
  if (!looked) {
    extern char __global_base, __stack_high;
    u64 low = ~0ull, top = 0; looked = 1;
    for (unsigned k = 0; k < rt_module_count; k++) { const ModuleDef *m = &rt_modules[k]; if (m->base < low) low = m->base; if (m->base + m->size > top) top = m->base + m->size; }
    if (rt_module_count && top <= (u64)(uptr)&__global_base) { at = ((u32)(uptr)&__stack_high + 0xFFFF) & ~0xFFFFu; end = (u32)low & ~0xFFFFu; }
    if (at < end) { rt_low_heap[0] = rt_low_heap[1] = at; rt_low_heap[2] = end; }
  }
  if (at < end) {
    if ((u32)n <= end - at) { u32 p = at; rt_low_heap[1] = at += (u32)n; return (void *)(uptr)p; }
    at = end;
  }
  u64 p = rt_memory_take((u64)n, 65536, 0);
  if (!p) { errno = ENOMEM; return (void *)-1; }
  return (void *)(uptr)p;
}
#endif
extern void rt_crt_init(void);
extern const char *rt_command_line;
int main(int argc, char **argv) {
  // the app's command line: the program name, then the arguments the host was given
  { size_t n = 16; for (int i = 1; i < argc; i++) n += 2 * strlen(argv[i]) + 3;
    // (the program's path: where the image put it, SW_EXE, or the title's folder)
    const char *exe = getenv("SW_EXE"); char *cl = malloc(n + 600);
    if (exe && exe[0] && exe[1] == ':' && strlen(exe) < 500) snprintf(cl, 600, "\"%s\"", exe); else snprintf(cl, 300, "\"C:\\title\\%s\"", rt_modules[0].name);
    // (as Windows programs read it back, CommandLineToArgvW's rules: an argument with a space or none at all between
    // quotes; a quote of its own as \", the backslashes before it, or before the closing quote, doubled)
    char *o = cl + strlen(cl);
    for (int i = 1; i < argc; i++) {
      int quoted = !argv[i][0] || strpbrk(argv[i], " \t") != 0; size_t back = 0;
      *o++ = ' '; if (quoted) *o++ = '"';
      for (const char *a = argv[i]; *a; a++) {
        if (*a == '"') { for (size_t k = 0; k < back + 1; k++) *o++ = '\\'; }
        back = *a == '\\' ? back + 1 : 0; *o++ = *a;
      }
      if (quoted) { while (back--) *o++ = '\\'; *o++ = '"'; }
    }
    *o = 0;
    rt_command_line = cl; }
  const char *tr = getenv("SW_TRACE");
  rt_trace = tr ? atoi(tr) : 0;
#if GUEST_BITS == 32
  // A 32-bit app's memory is malloc's (HeapAlloc, VirtualAlloc), so the addresses of its blocks are the guest's. They
  // start at a 1 MiB boundary, wherever the blocks before end (the runtime's data, then the environment, which the
  // first getenv copies, and the command line): else a string added to the runtime, or an SW_ variable, moves every
  // block, and an app whose work depends on its addresses does other work (Tag: a few texture AddRef and Release calls
  // more or fewer a checkpoint of its recorded trace, docs/speed.md). The pad is never freed
  { static void *volatile pad; pad = malloc(1); u64 at = (u64)(uptr)pad, to = (at + 64 + 0xFFFFF) & ~0xFFFFFull; free(pad);
    pad = malloc(to - at - 32); }
#endif
  // the image sits at a fixed guest address: make linear memory reach past it first
  u64 top = 0;
  for (unsigned k = 0; k < rt_module_count; k++) if (rt_modules[k].base + rt_modules[k].size > top) top = rt_modules[k].base + rt_modules[k].size;
  top = (top + 0xFFFF) & ~0xFFFFull;
  u64 have = rt_memory_end();
  // Two layouts (tools/build-app.sh picks). An image that must load low (32-bit apps: 0x400000, often with
  // no relocations) sits in a gap the link left for it, between the runtime's stack and its data; nothing of
  // the runtime reaches it. Otherwise the images are above the runtime and its heap has to jump over them.
  extern char __global_base, __stack_high;
  u64 low = top;
  for (unsigned k = 0; k < rt_module_count; k++) if (rt_modules[k].base < low) low = rt_modules[k].base;
  if (top <= (u64)(uptr)&__global_base) {
    if (low < (u64)(uptr)&__stack_high) rt_fatal("the image at 0x%llx overlaps the runtime's stack (it ends at 0x%llx)", low, (u64)(uptr)&__stack_high);
  } else {
    if (have > image_base) rt_fatal("the runtime's heap (0x%llx) already reaches the image base 0x%llx", have, image_base);
    if (!rt_memory_past(top)) rt_fatal("cannot grow memory to 0x%llx", top);
  }
  rt_crt_init(); // before the imports are bound: data imports point into it
  // the current folder at the start, where the host says one (SW_CWD, a folder of C:; else C:\title: vfs.c)
  { const char *d = getenv("SW_CWD"); if (d && d[0] && vfs_chdir(d)) rt_log("SW_CWD=%s: no folder of the app's drive", d); }
  load_modules();
#if GUEST_BITS == 32
  { // an exe marked IMAGE_FILE_LARGE_ADDRESS_AWARE takes addresses above 2 GiB, as it does on 64-bit Windows
    extern u64 rt_valloc_limit;   // core.c
    u32 pe = M32(image_base + 0x3C);
    if (pe && pe < 0x1000 && M32(image_base + pe) == 0x4550 && (M16(image_base + pe + 22) & 0x20)) rt_valloc_limit = 0x100000000ull; }
#endif
  rt_peb = rt_valloc(0x1000, 4096);
  MP(rt_peb + PEB_IMAGE_BASE) = image_base;
#if GUEST_BITS == 32
  ldr_init();
#endif
  { extern __attribute__((weak)) void rt_peb_version(u64 peb); if (rt_peb_version) rt_peb_version(rt_peb); }   // the system's version, where a runtime says one (rt/windows-x64/desktop.c)
  Thread *t = rt_main_thread = rt_thread_new(image_stack_reserve);
  current = t;
  vc_first_thread();
  rt_thread_attach(t, 1); // DLL_PROCESS_ATTACH
  jmp_buf jb; t->exit_jmp = &jb;
  if (!setjmp(jb)) {
    Cpu *c = &t->cpu;
#if GUEST_BITS == 32
    PUSH32(0);
#else
    PUSH64(0);
#endif
    rt_turn_enter();
    rt_call(c, rt_modules[0].entry);
    t->exit_code = (u32)R[RAX];
  }
  extern void rt_exit_process(u32 code);
  rt_exit_process(t->exit_code);
  return 0;
}
