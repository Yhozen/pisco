// SPDX-License-Identifier: GPL-2.0-or-later
// A .NET Framework app on Mono (docs/dotnet.md): nothing of it is lifted. Its assemblies are read from the app's folder
// (/app, SW_EXE's name there), the framework's from the base's (/dotnet), and Mono's interpreter, built for WASI by
// Microsoft, runs them. What they P/Invoke is this runtime's (natives.gen.h).
//
// One thread. Mono's build for WASI has no threads, and the module is linked without them. A delegate's BeginInvoke,
// which .NET no longer has, runs the delegate to its end at once and gives back a finished IAsyncResult: one of the
// orders a thread pool may run it in.
#include "dotnet.h"
#include "../vfs.h"
#include "../mixer.h"
#include <time.h>
#include <mono/metadata/assembly.h>
#include <mono/metadata/appdomain.h>
#include <mono/metadata/class.h>
#include <mono/metadata/object.h>
#include <mono/metadata/threads.h>
#include <mono/metadata/loader.h>
#include <mono/metadata/debug-helpers.h>
#include <mono/metadata/mono-private-unstable.h>
#include <mono/utils/mono-logger.h>
#include <mono/utils/mono-dl-fallback.h>
#include <mono/jit/jit.h>
#include <mono/jit/mono-private-unstable.h>

const int vfs_writable_game = 1;   // (rt/vfs.c) an app writes into its own folder, and the host keeps it
int rt_trace;                      // SW_TRACE: what is said beyond the least
int mono_wasm_enable_gc = 1;       // (read by Mono's collector)

// ---- Mono's own entry points that its public headers leave out (driver.c of its WASI build uses the same) ----
typedef struct MonoInterpMethodArguments MonoInterpMethodArguments;
int mono_wasm_interp_method_args_get_iarg(MonoInterpMethodArguments *, int);
int64_t mono_wasm_interp_method_args_get_larg(MonoInterpMethodArguments *, int);
float mono_wasm_interp_method_args_get_farg(MonoInterpMethodArguments *, int);
double mono_wasm_interp_method_args_get_darg(MonoInterpMethodArguments *, int);
void *mono_wasm_interp_method_args_get_retval(MonoInterpMethodArguments *);
void mono_wasm_install_interp_to_native_callback(void *(*)(char *cookie));
void mono_wasm_install_get_native_to_interp_tramp(void *(*)(MonoMethod *, void *));
void mono_ee_interp_init(const char *);
void mono_marshal_ilgen_init(void);
void mono_method_builder_ilgen_init(void);
void mono_sgen_mono_ilgen_init(void);
void mono_icall_table_init(void);
void mono_trace_init(void);
int monoeg_g_setenv(const char *, const char *, int);
int32_t mini_parse_debug_option(const char *);

#define ARG_I(n) mono_wasm_interp_method_args_get_iarg(a, n)
#define ARG_L(n) mono_wasm_interp_method_args_get_larg(a, n)
#define ARG_F(n) mono_wasm_interp_method_args_get_farg(a, n)
#define ARG_D(n) mono_wasm_interp_method_args_get_darg(a, n)
#define RESULT(t) (*(t *)mono_wasm_interp_method_args_get_retval(a))
#include "natives.gen.h"

static void *cookie_thunk(char *cookie) {
  for (size_t i = 0; i < sizeof native_thunks / sizeof native_thunks[0]; i++) if (!strcmp(native_thunks[i].shape, cookie)) return native_thunks[i].thunk;
  rt_fatal("dotnet: no thunk for a native call of shape %s (tools/gen-dotnet-natives.mjs)", cookie);
}
// "libSystem.Native", "SDL2.dll", "opengl32" -> the table of that library
static void *dl_load(const char *name, int flags, char **err, void *user) {
  (void)flags; (void)err; (void)user;
  const char *base = strrchr(name, '/'); base = base ? base + 1 : name;
  size_t n = strlen(base); if (n > 4 && !strcasecmp(base + n - 4, ".dll")) n -= 4; else if (n > 3 && !strcmp(base + n - 3, ".so")) n -= 3;
  for (size_t i = 0; i < sizeof native_libraries / sizeof native_libraries[0]; i++)
    if (strlen(native_libraries[i].name) == n && !strncasecmp(native_libraries[i].name, base, n)) return (void *)&native_libraries[i];
  if (rt_trace) rt_log("dotnet: no library %s", name);
  return 0;
}
static void *dl_symbol(void *handle, const char *name, char **err, void *user) {
  (void)err; (void)user;
  const NativeLibrary *l = handle;
  for (const NativeFunction *f = l->functions; f->name; f++) if (!strcmp(f->name, name)) return f->fn;
  if (rt_trace) rt_log("dotnet: %s has no %s", l->name, name);
  return 0;
}
static void *native_to_interp(MonoMethod *m, void *extra) { (void)extra; rt_fatal("dotnet: native code would call back %s: not built", mono_method_full_name(m, 1)); }

// ---- paths: /app is the app's folder, /dotnet the framework's ----
static char cwd[1024] = "/app";
int dn_path(const char *path, char *out, size_t cap) {
  char full[2048];
  if (path[0] == '/') snprintf(full, sizeof full, "%s", path); else snprintf(full, sizeof full, "%s/%s", cwd, path);
  // (a name of Windows' in the app's data: "assets\x")
  const char *rest = !strncmp(full, "/app", 4) && (!full[4] || full[4] == '/') ? full + 4 : 0;
  int n = rest ? snprintf(out, cap, "C:\\title%s", rest) : snprintf(out, cap, "C:%s", full);
  for (char *p = out; *p; p++) if (*p == '/') *p = '\\';
  return n > 0 && (size_t)n < cap;
}
const char *dn_cwd(void) { return cwd; }
int dn_chdir(const char *path) {
  char full[1024], v[1200];
  if (path[0] == '/') snprintf(full, sizeof full, "%s", path); else snprintf(full, sizeof full, "%s/%s", cwd, path);
  size_t n = strlen(full); while (n > 1 && full[n - 1] == '/') full[--n] = 0;
  if (!dn_path(full, v, sizeof v) || vfs_stat(v, 0) != 2) return 0;
  strcpy(cwd, full); return 1;
}

// ---- assemblies ----
static void *read_whole(const char *path, u32 *size) {
  char v[1200]; u32 err = 0; if (!dn_path(path, v, sizeof v) || vfs_stat(v, 0) != 1) return 0;
  VFile *f = vfs_open(v, 0x80000000u, 3, &err); if (!f) return 0;
  u32 n = (u32)vfs_size(f); u8 *p = malloc(n ? n : 1);
  if (vfs_read(f, p, n) != n) { free(p); p = 0; }
  vfs_close(f); *size = n; return p;
}
static MonoAssembly *load_file(const char *path) {
  u32 n = 0; void *p = read_whole(path, &n); if (!p) return 0;
  MonoImageOpenStatus st = MONO_IMAGE_OK;
  MonoImage *im = mono_image_open_from_data_with_name(p, n, 0, &st, 0, path);   // (the bytes stay Mono's to read)
  if (!im || st != MONO_IMAGE_OK) { rt_log("dotnet: %s is not an assembly (%d)", path, (int)st); return 0; }
  MonoAssembly *as = mono_assembly_load_from(im, path, &st);
  if (rt_trace) rt_log("dotnet: %s, %u bytes%s", path, n, as ? "" : ": not loaded");
  return as;
}
static MonoAssembly *preload(MonoAssemblyName *an, char **paths, void *user) {
  (void)paths; (void)user;
  const char *name = mono_assembly_name_get_name(an); char path[600];
  static const char *const where[] = {"/dotnet/%s.dll", "/app/%s.dll", "/app/%s.exe", "/dotnet/standin/%s.dll"};
  for (int i = 0; i < 4; i++) { snprintf(path, sizeof path, where[i], name); MonoAssembly *as = load_file(path); if (as) return as; }
  rt_log("dotnet: no assembly %s", name);
  return 0;
}
static void trace_logger(const char *domain, const char *level, const char *message, mono_bool fatal, void *user) {
  (void)domain; (void)user;
  if (fatal) rt_fatal("mono %s: %s", level, message);
  rt_log("mono %s: %s", level, message);
}

// ---- BeginInvoke and EndInvoke: Mono's generated stubs call these two by the runtime's table of helpers ----
extern u32 mono_jit_icall_info[];
void mono_delegate_begin_invoke(void), mono_delegate_end_invoke(void);   // (only their addresses are used)
static MonoObject *begin_invoke(MonoObject *del, void **params) {
  static uint32_t finished;   // Task.CompletedTask, an IAsyncResult whose handle is signalled: by its handle, as the collector moves it
  MonoClass *k = mono_object_get_class(del);
  MonoMethod *inv = mono_get_delegate_invoke(k);
  uint32_t n = mono_signature_get_param_count(mono_method_signature(inv));
  // (mono_runtime_invoke takes a value's address and a reference itself; the stub gives the address of either)
  void *args[16]; void *it = 0; MonoType *t; uint32_t i = 0;
  while ((t = mono_signature_get_params(mono_method_signature(inv), &it)) && i < n && i < 16) {
    int ref = !mono_type_is_byref(t) && mono_type_is_reference(t);
    args[i] = ref ? *(void **)params[i] : params[i]; i++;
  }
  MonoObject *exc = 0;
  mono_runtime_invoke(inv, del, args, &exc);
  if (exc) {   // (on a thread pool it would come out of EndInvoke, which the caller may never call)
    MonoObject *e2 = 0; MonoString *s = mono_object_to_string(exc, &e2);
    char *u = s && !e2 ? mono_string_to_utf8(s) : 0; rt_log("dotnet: an exception in a BeginInvoke call: %.800s", u ? u : "?"); if (u) mono_free(u);
  }
  if (!finished) {
    MonoClass *task = mono_class_from_name(mono_get_corlib(), "System.Threading.Tasks", "Task");
    MonoMethod *get = mono_class_get_method_from_name(task, "get_CompletedTask", 0);
    finished = mono_gchandle_new(mono_runtime_invoke(get, 0, 0, 0), 0);
  }
  return mono_gchandle_get_target(finished);
}
static MonoObject *end_invoke(MonoObject *del, void **params) { (void)del; (void)params; return 0; }
static void patch_icalls(void) {
  // the table is an array of MonoJitICallInfo, 8,512 bytes of it in 8.0.34, with the helpers' addresses in it (once as
  // the helper, once more as its own wrapper for one that has none)
  int begin = 0, end = 0;
  for (u32 i = 0; i < 8512 / 4; i++) {
    if (mono_jit_icall_info[i] == (u32)(uptr)mono_delegate_begin_invoke) { mono_jit_icall_info[i] = (u32)(uptr)begin_invoke; begin++; }
    else if (mono_jit_icall_info[i] == (u32)(uptr)mono_delegate_end_invoke) { mono_jit_icall_info[i] = (u32)(uptr)end_invoke; end++; }
  }
  if (!begin || !end) rt_fatal("dotnet: Mono's table of helpers has no BeginInvoke");
}
const int mixer_no_thread = 1;
void dn_pump(void) { static double last; double now = host_now_us(); if (now - last > 4000) { last = now; mixer_pump(); } }
void dn_sleep(int ms) {
  dn_pump(); if (rt_clock_virtual()) { rt_clock_advance((u64)(ms > 0 ? ms : 0) * 1000); return; }
  // (in parts: the mixer is fed 75 ms ahead)
  double end = host_now_us() + ms * 1000.0, left;
  while ((left = end - host_now_us()) > 0) { struct timespec ts = {0, (long)((left < 20000 ? left : 20000) * 1000)}; nanosleep(&ts, 0); dn_pump(); }
}
static void thread_sleep(int32_t ms, mono_bool alertable) { (void)alertable; dn_sleep(ms); }   // Thread.Sleep

// Environment.Exit ends in libc's exit, not in rt_exit_process: files still open are kept all the same
void vfs_sync_open(void);
static void at_exit(void) { void (*hook)(void) = rt_exit_hook; rt_exit_hook = 0; if (hook) hook(); vfs_sync_open(); }

int main(int argc, char **argv) {
  atexit(at_exit);
  const char *exe = getenv("SW_EXE"), *slash = exe ? strrchr(exe, '\\') : 0;
  const char *tr = getenv("SW_TRACE"); rt_trace = tr ? atoi(tr) : 0;
  if (!exe) rt_fatal("dotnet: SW_EXE does not say which assembly to run");
  char path[600]; snprintf(path, sizeof path, "/app/%s", slash ? slash + 1 : exe);
  static const char *keys[] = {"APP_CONTEXT_BASE_DIRECTORY", "RUNTIME_IDENTIFIER"}, *values[] = {"/app/", "wasi-wasm"};
  monoeg_g_setenv("DOTNET_SYSTEM_GLOBALIZATION_INVARIANT", "1", 1);   // (no ICU data: every culture is the invariant one)
  const char *log = getenv("SW_MONO_LOG"); if (log) { monoeg_g_setenv("MONO_LOG_LEVEL", log, 1); }
  monovm_initialize(2, keys, values);
  mini_parse_debug_option("top-runtime-invoke-unhandled");
  mono_dl_fallback_register(dl_load, dl_symbol, 0, 0);
  mono_wasm_install_get_native_to_interp_tramp(native_to_interp);
  mono_wasm_install_interp_to_native_callback(cookie_thunk);
  mono_jit_set_aot_mode(MONO_AOT_MODE_INTERP_ONLY);
  mono_icall_table_init(); mono_ee_interp_init(""); mono_marshal_ilgen_init(); mono_method_builder_ilgen_init(); mono_sgen_mono_ilgen_init();
  mono_trace_init(); mono_trace_set_log_handler(trace_logger, 0);
  mono_install_assembly_preload_hook(preload, 0);
  u64 t0 = (u64)host_now_us();
  MonoDomain *domain = mono_jit_init_version("mono", 0);
  mono_thread_set_main(mono_thread_current());
  mono_add_internal_call("System.Threading.Thread::SleepInternal", thread_sleep);
  patch_icalls();
  if (rt_trace) rt_log("dotnet: Mono started in %llu ms", ((u64)host_now_us() - t0) / 1000);
  MonoAssembly *as = load_file(path); if (!as) rt_fatal("dotnet: %s: no such assembly", path);
  uint32_t entry = mono_image_get_entry_point(mono_assembly_get_image(as)); if (!entry) rt_fatal("dotnet: %s has no entry point", path);
  mono_domain_ensure_entry_assembly(domain, as);
  MonoMethod *m = mono_get_method(mono_assembly_get_image(as), entry, 0);
  char **args = calloc((size_t)argc + 2, sizeof *args); args[0] = path; for (int i = 1; i < argc; i++) args[i] = argv[i];   // (Main's come after the first)
  MonoObject *exc = 0; int code = mono_runtime_run_main(m, argc < 1 ? 1 : argc, args, &exc);
  if (exc) { MonoObject *e2 = 0; MonoString *s = mono_object_to_string(exc, &e2); rt_log("dotnet: unhandled exception: %s", s && !e2 ? mono_string_to_utf8(s) : "?"); code = 134; }
  rt_exit_process((u32)code);
}

// ---- what the WASI build of Mono leaves to its host, and the threads this module has none of ----
int mono_thread_state_init_from_handle(void *tctx, void *info, void *sigctx) { (void)tctx; (void)info; (void)sigctx; return 0; }
void mono_runtime_setup_stat_profiler(void) {}
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg) { (void)fn; (void)arg; rt_fatal("dotnet: a thread of the runtime was started: there are none"); }
// The files Mono itself would open are none of the app's: the hosts give no WASI files (docs/spec/host.md). The calls
// libc has for them and no host answers are answered here, by the names libc imports them by (8: no such descriptor,
// 44: no such file, 70: not a file with a position)
int32_t __imported_wasi_snapshot_preview1_fd_filestat_set_size(int32_t fd, int64_t n) { (void)fd; (void)n; return 8; }
int32_t __imported_wasi_snapshot_preview1_fd_pread(int32_t fd, int32_t iov, int32_t n, int64_t at, int32_t out) { (void)fd; (void)iov; (void)n; (void)at; (void)out; return 8; }
int32_t __imported_wasi_snapshot_preview1_fd_tell(int32_t fd, int32_t out) { (void)fd; (void)out; return 70; }
int32_t __imported_wasi_snapshot_preview1_path_readlink(int32_t fd, int32_t path, int32_t n, int32_t buf, int32_t cap, int32_t out) { (void)fd; (void)path; (void)n; (void)buf; (void)cap; (void)out; return 44; }
int32_t __imported_wasi_snapshot_preview1_path_unlink_file(int32_t fd, int32_t path, int32_t n) { (void)fd; (void)path; (void)n; return 44; }
