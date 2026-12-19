// SPDX-License-Identifier: GPL-2.0-or-later
// eh.exe: C++ exceptions as Visual C++ builds them for 32-bit Windows. `throw` is _CxxThrowException, which raises
// the exception 0xE06D7363; each function with a try block or a destructor to run registers a handler at fs:[0] that
// jumps to __CxxFrameHandler3 with the function's tables; a catch block is a function of its own that returns where
// to go on. With an argument: one way to end (see start). The expected output is in expected-eh.txt.
#include "eh.h"
#define NOINLINE __attribute__((noinline))

struct Noisy {
  const char *name;
  explicit Noisy(const char *n) : name(n) { printf("  + %s\n", name); }
  ~Noisy() { printf("  - %s\n", name); }
};
// says when it is made, copied and destroyed: the thrown object is 1, a copy of n is n + 100
struct Value {
  int id;
  explicit Value(int i) : id(i) { printf("  Value %d made\n", id); }
  Value(const Value &o) : id(o.id + 100) { printf("  Value %d copied from %d\n", id, o.id); }
  ~Value() { printf("  Value %d destroyed\n", id); }
};
struct Base { int b; explicit Base(int v) : b(v) {} virtual ~Base() {} virtual const char *who() const { return "Base"; } };
struct Other { int o; explicit Other(int v) : o(v) {} virtual ~Other() {} virtual int other() const { return o; } };
struct Derived : Base, Other { int d; Derived() : Base(1), Other(2), d(3) {} const char *who() const override { return "Derived"; } };
struct Root { int r; Root() : r(7) {} Root(const Root &o) : r(o.r + 1) {} virtual ~Root() {} };
struct Left : virtual Root { int l; Left() : l(8) {} };
struct Right : virtual Root { int g; Right() : g(9) {} };
struct Diamond : Left, Right { int d; Diamond() : d(10) {} };
struct MyError : std::exception {
  int code;
  explicit MyError(int c) : code(c) {}
  const char *what() const throw() override { return "my error"; }
};
struct Worse : MyError { Worse() : MyError(99) {} const char *what() const throw() override { return "worse"; } };

static NOINLINE void throw_int(int v) { throw v; }
static NOINLINE void throw_value(int id) { throw Value(id); }

// ---- 1: an int. The handlers of a try block are tried in order; the type must be the same ----
static NOINLINE void t_int() {
  printf("1 an int\n");
  try { throw_int(42); printf("  not reached\n"); }
  catch (char) { printf("  not reached\n"); }
  catch (unsigned) { printf("  not reached\n"); }
  catch (int e) { printf("  caught int %d\n", e); }
  catch (...) { printf("  not reached\n"); }
  try { throw "text"; } catch (const char *s) { printf("  caught \"%s\"\n", s); }
}
// ---- 2: a class by value (the catch copies it; the copy goes at the end of the block, then the thrown object)
// and by reference (no copy) ----
static NOINLINE void t_class() {
  printf("2 a class\n");
  try { throw_value(1); } catch (Value v) { printf("  caught by value: %d\n", v.id); }
  try { throw_value(2); } catch (Value &v) { printf("  caught by reference: %d\n", v.id); v.id = 3; }
  try { throw_value(4); } catch (const Value &v) { printf("  caught by const reference: %d\n", v.id); }
}
// ---- 3: base classes: the pointer is adjusted to the base, also to a virtual one ----
static NOINLINE void t_bases() {
  printf("3 base classes\n");
  try { throw Derived(); } catch (Other &o) { printf("  caught Other&: %d\n", o.other()); }
  try { throw Derived(); } catch (Base &b) { printf("  caught Base&: %s %d\n", b.who(), b.b); }
  try { throw Derived(); } catch (Base b) { printf("  caught Base: %s %d\n", b.who(), b.b); }
  Derived d;
  try { throw &d; } catch (Other *o) { printf("  caught Other*: %d, %s\n", o->o, (void *)o == (void *)&d ? "not adjusted" : "adjusted"); }
  try { throw Diamond(); } catch (Root &r) { printf("  caught Root&: %d\n", r.r); }
  try { throw Diamond(); } catch (Right r) { printf("  caught Right: %d %d\n", r.g, r.r); }
}
// ---- 4: catch (...) and throw; the same object goes on, to the handler further out ----
static NOINLINE void rethrows() {
  try { throw_value(5); }
  catch (...) { printf("  caught by catch (...), thrown again\n"); throw; }
}
static NOINLINE void t_rethrow() {
  printf("4 catch (...) and throw;\n");
  try { rethrows(); } catch (Value &v) { printf("  caught again: %d\n", v.id); }
  try { try { throw_int(6); } catch (int &e) { e++; throw; } } catch (int e) { printf("  caught again: %d\n", e); }
}
// ---- 5: several frames: the destructors run innermost first, before the catch block ----
static NOINLINE void frame(int n) {
  static const char *const names[] = {"c", "b", "a"};
  Noisy x(names[n]);
  if (n) frame(n - 1); else throw_int(7);
  printf("  not reached\n");
}
static NOINLINE void t_frames() {
  printf("5 several frames\n");
  try { Noisy y("in the try block"); frame(2); } catch (int e) { printf("  caught int %d\n", e); }
}
// ---- 6: in a catch block: a throw from a call, a try block, a new exception that leaves the block (the one
// being handled is destroyed on the way) ----
static NOINLINE void t_in_catch() {
  printf("6 in a catch block\n");
  try { throw_value(10); }
  catch (Value &v) {
    Noisy n("in the catch block");
    try { throw_int(v.id + 1); } catch (int e) { printf("  caught int %d in the catch block\n", e); }
    try { try { throw_value(20); } catch (Value &w) { printf("  caught %d in the catch block\n", w.id); throw; } }
    catch (Value &w) { printf("  caught %d again in the catch block\n", w.id); }
    printf("  the catch block goes on: %d\n", v.id);
  }
  try {
    try { throw_value(30); }
    catch (Value &v) { Noisy n("in the catch block"); printf("  caught %d, throws an int\n", v.id); throw_int(31); }
  } catch (int e) { printf("  caught int %d\n", e); }
}
// ---- 7: through code that is not the program's: qsort calls back, the exception leaves through it ----
static int calls;
static int __cdecl compare(const void *a, const void *b) {
  if (++calls == 3) throw Value(40);
  return *(const int *)a - *(const int *)b;
}
static NOINLINE void t_callback() {
  printf("7 through qsort\n");
  int v[8] = {5, 3, 8, 1, 9, 2, 7, 4};
  try { Noisy n("around qsort"); qsort(v, 8, sizeof v[0], compare); printf("  not reached\n"); }
  catch (Value &e) { printf("  caught %d after %d calls\n", e.id, calls); }
}
// ---- 8: std::exception and classes made from it ----
static NOINLINE void t_std() {
  printf("8 std::exception\n");
  try { throw MyError(5); } catch (const std::exception &e) { printf("  caught std::exception&: %s\n", e.what()); }
  try { throw Worse(); } catch (const MyError &e) { printf("  caught MyError&: %s %d\n", e.what(), e.code); }
  try { throw Worse(); } catch (std::exception e) { printf("  caught std::exception: %s\n", e.what()); }
  const char *text = "a text";
  try { throw std::exception(text); } catch (const std::exception &e) { printf("  caught std::exception&: %s\n", e.what()); }
  try { throw MyError(6); } catch (const Worse &) { printf("  not reached\n"); } catch (const MyError &e) { printf("  caught MyError&: %d\n", e.code); }
}
// ---- 9: a catch block that returns, one in a loop, locals after a catch ----
static NOINLINE int returns_from_catch(int v) {
  try { if (v) throw_int(v); return 0; } catch (int e) { return e * 2; }
}
static NOINLINE void t_flow() {
  printf("9 where it goes on\n");
  printf("  %d %d\n", returns_from_catch(0), returns_from_catch(21));
  int sum = 0, caught = 0;
  for (int i = 0; i < 10; i++) {
    try { if (i & 1) throw_int(i); sum += i; } catch (int e) { caught += e; continue; }
    sum += 100;
  }
  printf("  sum %d caught %d\n", sum, caught);
}
// ---- 10: a thread throws and catches ----
static DWORD __stdcall thread(void *p) {
  int got = 0;
  try { Noisy n("in the thread"); throw_int(*(int *)p); } catch (int e) { got = e; }
  return (DWORD)got + 1;
}
static NOINLINE void t_thread() {
  printf("10 a thread\n");
  int v = 50; DWORD id = 0;
  void *h = CreateThread(0, 0, thread, &v, 0, &id);
  WaitForSingleObject(h, 0xFFFFFFFF);
  CloseHandle(h);
  try { throw_int(v + 1); } catch (int e) { printf("  the thread is done, the first thread caught int %d\n", e); }
}
// ---- 11: many, to see that neither stack grows ----
struct Quiet { int *n; explicit Quiet(int *p) : n(p) {} ~Quiet() { ++*n; } };
static NOINLINE void quiet_throw(int *n, int v) { Quiet q(n); throw_int(v); }
static NOINLINE void t_many() {
  int caught = 0, destroyed = 0;
  for (int i = 0; i < 20000; i++) {
    try { quiet_throw(&destroyed, i); } catch (int e) { caught += e == i; }
  }
  printf("11 many: %d caught, %d destroyed\n", caught, destroyed);
}

#ifdef CRT_EXCEPTION
// the C++ library DLL beside the C runtime's (msvcp110.dll): its code throws, through the C runtime DLL's
// _CxxThrowException, and the program catches
namespace std { __declspec(dllimport) void __cdecl _Xout_of_range(const char *); __declspec(dllimport) void __cdecl _Xbad_alloc(); }
static NOINLINE void t_library() {
  try { Noisy n("around the call"); std::_Xout_of_range("out of range, says the library"); printf("  not reached\n"); }
  catch (const std::exception &e) { printf("  caught std::exception&: %s\n", e.what()); }
  try { std::_Xbad_alloc(); } catch (const std::exception &e) { printf("  caught std::exception&: %s\n", e.what()); }
}
#endif

extern "C" void start() {
  const char *cmd = GetCommandLineA();
#ifdef CRT_EXCEPTION
  if (strstr(cmd, " library")) {
    printf("thrown by the C++ library DLL\n");
    t_library();
    printf("done\n"); exit(0);
  }
#endif
  if (strstr(cmd, " unhandled")) {   // no handler: the process ends, the runtime says what was thrown
    printf("throwing with no handler\n");
    throw_value(60);
    printf("not reached\n"); exit(0);
  }
  if (strstr(cmd, " rethrow")) {   // throw; with nothing being handled: terminate()
    printf("throwing again with nothing thrown\n");
    try { throw; } catch (...) { printf("not reached\n"); }
    printf("not reached\n"); exit(0);
  }
  t_int();
  t_class();
  t_bases();
  t_rethrow();
  t_frames();
  t_in_catch();
  t_callback();
  t_std();
  t_flow();
  t_thread();
  t_many();
  printf("done\n");
  exit(0);
}
