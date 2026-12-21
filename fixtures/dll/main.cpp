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
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentDirectoryA(unsigned long, char *);
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void *, char *, unsigned long);
extern "C" __declspec(dllimport) void *__stdcall CreateThread(void *, size_t, unsigned long(__stdcall *)(void *), void *, unsigned long, unsigned long *);
extern "C" __declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *, unsigned long);
extern "C" __declspec(dllimport) int lib_add(int, int);
extern "C" __declspec(dllimport) int lib_attach_count();
extern "C" __declspec(dllimport) int lib_tls_bump();
extern "C" __declspec(dllimport) void lib_throw(int);
extern "C" __declspec(dllimport) int later_value();
extern "C" __declspec(dllimport) int __stdcall VirtualProtect(void *, size_t, unsigned long, unsigned long *);
// The two forms of a call through an import slot, written by hand so that each call reads the slot: `call [slot]`, and
// MSVC's import thunk, `jmp [slot]`, which mingw does not make for a dllimport. The lifter makes both a call of the
// function the slot is bound to, while the slot holds its address (LF6)
#ifdef __x86_64__
#define SLOT(f) "__imp_" #f "(%rip)"
#define THROUGH(name, f) __asm__(".text\n.globl call_" #name "\ncall_" #name ":\n subq $40,%rsp\n callq *" SLOT(f) "\n addq $40,%rsp\n ret\n" \
  ".globl thunk_" #name "\nthunk_" #name ":\n jmpq *" SLOT(f) "\n" ".globl slot_" #name "\nslot_" #name ":\n leaq " SLOT(f) ",%rax\n ret\n")
#else
#define SLOT(f) "__imp__" #f
#define THROUGH(name, f) __asm__(".text\n.globl _call_" #name "\n_call_" #name ":\n pushl 8(%esp)\n pushl 8(%esp)\n calll *" SLOT(f) "\n addl $8,%esp\n ret\n" \
  ".globl _thunk_" #name "\n_thunk_" #name ":\n jmpl *" SLOT(f) "\n" ".globl _slot_" #name "\n_slot_" #name ":\n movl $" SLOT(f) ",%eax\n ret\n")
#endif
THROUGH(add, lib_add); THROUGH(mul, lib_mul); THROUGH(sub, lib_sub); THROUGH(numbered, lib_numbered);
typedef int Two(int, int);
extern "C" Two call_add, thunk_add, call_mul, thunk_mul, call_sub, thunk_sub, call_numbered, thunk_numbered;
extern "C" Two **slot_mul(), **slot_sub();
static int mine(int a, int b) { return 1000 * a + b; }   // what the app puts in a slot
static Two *patch(Two **slot, Two *to) {   // as a hook does it: the page made writable, the pointer changed
  unsigned long old; VirtualProtect(slot, sizeof *slot, 4, &old); Two *was = *slot; *slot = to; VirtualProtect(slot, sizeof *slot, old, &old); return was;
}
static void out(const char *s) { unsigned long w; WriteFile(GetStdHandle((unsigned long)-11), s, (unsigned long)strlen(s), &w, nullptr); }
static int fails;
static void check(const char *name, bool ok) { out(ok ? "[PASS] " : "[FAIL] "); out(name); out("\n"); fails += !ok; }
static int thread_tls;
static unsigned long __stdcall worker(void *) { thread_tls = lib_tls_bump() * 1000 + lib_tls_bump(); return 0; }
int main() {
  check("a static import from the game's DLL (DllMain ran first)", lib_add(2, 3) == 6);
  check("a call through the slot, and an import thunk (a jump through it) into the DLL", call_add(30, 1) == 32 && thunk_add(20, 1) == 22);
  Two *was = patch(slot_mul(), mine);
  check("a slot the app changes before its first call calls what it holds", call_mul(6, 7) == 6007 && thunk_mul(6, 7) == 6007);
  patch(slot_mul(), was);
  check("the slot given its first value back calls the DLL", call_mul(6, 7) == 42 && thunk_mul(6, 7) == 42);
  int n = 0; for (int i = 0; i < 5000; i++) n += call_sub(i, 1) + thunk_sub(1, i);
  was = patch(slot_sub(), mine);
  check("a slot changed after 10,000 calls calls what it holds from the next one on", n == 0 && call_sub(6, 7) == 6007 && thunk_sub(6, 7) == 6007);
  patch(slot_sub(), was);
  check("and the DLL again once it is changed back", call_sub(6, 7) == -1 && thunk_sub(6, 7) == -1);
  check("a function imported by its ordinal", call_numbered(1, 0) == 78 && thunk_numbered(2, 0) == 79);
  void *h = LoadLibraryA("gamelib.dll");
  check("LoadLibrary returns the module that is already loaded", h && h == GetModuleHandleA("gamelib"));
  auto add = (int (*)(int, int))GetProcAddress(h, "lib_add");
  check("GetProcAddress finds the export", add && add(40, 1) == 42);
  auto numbered = (int (*)(int))GetProcAddress(h, (const char *)77);
  check("GetProcAddress finds an export by its ordinal", numbered && numbered(3) == 80);
  check("thread_local in the DLL, main thread", lib_tls_bump() == 101 && lib_tls_bump() == 102);
  void *t = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
  WaitForSingleObject(t, 0xFFFFFFFF);
  check("thread_local in the DLL, new thread starts from the template", thread_tls == 101102);
  check("DllMain got DLL_THREAD_ATTACH", lib_attach_count() == 11);
  // a plugin loaded on demand, and the DLL only it imports (helper.dll): each importer holds a reference to what it
  // imports, so the plugin's last FreeLibrary frees both, as Windows' loader does
  void *p = LoadLibraryA("plugin.dll");
  auto value = p ? (int (*)())GetProcAddress(p, "plugin_value") : nullptr;
  check("LoadLibrary of a plugin loads the DLL it imports", p && GetModuleHandleA("helper.dll") && value && value() == 42);
  void *p2 = LoadLibraryA("plugin.dll"); FreeLibrary(p2);
  check("FreeLibrary of one of two references keeps the plugin and its DLL", GetModuleHandleA("plugin.dll") && GetModuleHandleA("helper.dll"));
  FreeLibrary(p);
  check("the plugin's last FreeLibrary frees it and the DLL only it imported", !GetModuleHandleA("plugin.dll") && !GetModuleHandleA("helper.dll"));
  p = LoadLibraryA("plugin.dll"); value = p ? (int (*)())GetProcAddress(p, "plugin_value") : nullptr;
  auto count = p ? (int (*)())GetProcAddress(p, "plugin_count") : nullptr;
  check("the plugin loaded again calls the DLL it imports", value && value() == 42);
  bool fresh = count && count() == 1 && count() == 2; FreeLibrary(p);
  p = LoadLibraryA("plugin.dll"); count = p ? (int (*)())GetProcAddress(p, "plugin_count") : nullptr;
  check("and has its data from its file each time", fresh && count && count() == 1);
  // a module's file name is the path the call that loaded it gave (an engine compares the two), already in its DllMain,
  // with the ".dll" a name without one gets; a later call with another spelling returns the same module and changes nothing
  char asked[300], got[300]; FreeLibrary(p); bool whole = true;
  unsigned dir = GetCurrentDirectoryA(sizeof asked - 16, asked);
  static const char *const names[] = {"\\PLUGIN.DLL", "\\plugin"};
  for (const char *name : names) {
    strcpy(asked + dir, name); got[0] = 0;
    p = LoadLibraryA(asked); void *again = LoadLibraryA("plugin.dll"); FreeLibrary(again);
    if (!strchr(name, '.')) strcat(asked, ".dll");
    GetModuleFileNameA(p, got, sizeof got);
    auto path = p ? (const char *(*)())GetProcAddress(p, "plugin_path") : nullptr;
    whole = whole && p && again == p && strcmp(got, asked) == 0 && path && strcmp(path(), got) == 0; FreeLibrary(p);
  }
  check("a DLL loaded by a whole path has that path as its file name, in its DllMain too", whole);
  check("a DLL loaded by its first call (--delayload)", !GetModuleHandleA("later.dll") && later_value() == 501 && GetModuleHandleA("later.dll") && later_value() == 502);
  const char *what = "";
  try { lib_throw(7); } catch (const std::exception &e) { what = e.what(); }
  check("an exception thrown in the DLL, caught in the exe", strcmp(what, "seven") == 0);
  return fails;
}
