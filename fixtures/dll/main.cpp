// SPDX-License-Identifier: GPL-2.0-or-later
// The app: imports gamelib.dll statically and finds it again by name.
#include <stdexcept>
#include <cstring>
extern "C" __declspec(dllimport) void *__stdcall GetStdHandle(unsigned long);
extern "C" __declspec(dllimport) int __stdcall WriteFile(void *, const void *, unsigned long, unsigned long *, void *);
extern "C" __declspec(dllimport) void *__stdcall LoadLibraryA(const char *);
extern "C" __declspec(dllimport) void *__stdcall GetProcAddress(void *, const char *);
extern "C" __declspec(dllimport) void *__stdcall GetModuleHandleA(const char *);
extern "C" __declspec(dllimport) int __stdcall FreeLibrary(void *);
extern "C" __declspec(dllimport) void *__stdcall CreateThread(void *, size_t, unsigned long(__stdcall *)(void *), void *, unsigned long, unsigned long *);
extern "C" __declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *, unsigned long);
extern "C" __declspec(dllimport) int lib_add(int, int);
extern "C" __declspec(dllimport) int lib_attach_count();
extern "C" __declspec(dllimport) int lib_tls_bump();
extern "C" __declspec(dllimport) void lib_throw(int);
#ifdef __x86_64__
// MSVC's import thunk, which mingw does not make for a dllimport: `jmp [__imp_lib_add]`. The lifter makes the jump
// through a slot it bound itself a jump to the function (LF6, as the calls above)
__asm__(".text\n.globl thunk_add\nthunk_add:\n jmpq *__imp_lib_add(%rip)\n");
extern "C" int thunk_add(int, int);
#endif
static void out(const char *s) { unsigned long w; WriteFile(GetStdHandle((unsigned long)-11), s, (unsigned long)strlen(s), &w, nullptr); }
static int fails;
static void check(const char *name, bool ok) { out(ok ? "[PASS] " : "[FAIL] "); out(name); out("\n"); fails += !ok; }
static int thread_tls;
static unsigned long __stdcall worker(void *) { thread_tls = lib_tls_bump() * 1000 + lib_tls_bump(); return 0; }
int main() {
  check("a static import from the game's DLL (DllMain ran first)", lib_add(2, 3) == 6);
#ifdef __x86_64__
  check("an import thunk (a jump through the import slot) into the DLL", thunk_add(20, 1) == 22);
#endif
  void *h = LoadLibraryA("gamelib.dll");
  check("LoadLibrary returns the module that is already loaded", h && h == GetModuleHandleA("gamelib"));
  auto add = (int (*)(int, int))GetProcAddress(h, "lib_add");
  check("GetProcAddress finds the export", add && add(40, 1) == 42);
  check("thread_local in the DLL, main thread", lib_tls_bump() == 101 && lib_tls_bump() == 102);
  void *t = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
  WaitForSingleObject(t, 0xFFFFFFFF);
  check("thread_local in the DLL, new thread starts from the template", thread_tls == 101102);
  check("DllMain got DLL_THREAD_ATTACH", lib_attach_count() == 11);
  const char *what = "";
  try { lib_throw(7); } catch (const std::exception &e) { what = e.what(); }
  check("an exception thrown in the DLL, caught in the exe", strcmp(what, "seven") == 0);
#ifdef __x86_64__
  // a plugin loaded on demand, and the DLL only it imports (helper.dll): each importer holds a reference to what it
  // imports, so the plugin's last FreeLibrary frees both, as Windows' loader does
  void *p = LoadLibraryA("plugin.dll");
  auto value = p ? (int (*)())GetProcAddress(p, "plugin_value") : nullptr;
  check("LoadLibrary of a plugin loads the DLL it imports", p && GetModuleHandleA("helper.dll") && value && value() == 42);
  void *p2 = LoadLibraryA("plugin.dll"); FreeLibrary(p2);
  check("FreeLibrary of one of two references keeps the plugin and its DLL", GetModuleHandleA("plugin.dll") && GetModuleHandleA("helper.dll"));
  FreeLibrary(p);
  check("the plugin's last FreeLibrary frees it and the DLL only it imported", !GetModuleHandleA("plugin.dll") && !GetModuleHandleA("helper.dll"));
#endif
  return fails;
}
