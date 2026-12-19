// SPDX-License-Identifier: GPL-2.0-or-later
// seh.exe: structured exception handling as a 32-bit Windows program sees it. Registrations at fs:[0] made by hand,
// __try with __except and __finally (clang's code for them calls _except_handler3, as MSVC's), setjmp and longjmp.
// With an argument: one way to end (see main). The expected output is in expected-seh.txt; where each line comes
// from is said at the test.
#include "win.h"

static void *fs0(void) { void *p; __asm__ volatile("movl %%fs:0, %0" : "=r"(p)); return p; }
static void set_fs0(void *p) { __asm__ volatile("movl %0, %%fs:0" : : "r"(p)); }
typedef int (__cdecl *Handler)(EXCEPTION_RECORD *, void *frame, CONTEXT *, void *dispatcher);
typedef struct Registration { struct Registration *next; Handler handler; int tag; } Registration;
#define NOINLINE __attribute__((noinline))
static NOINLINE void raise(DWORD code, DWORD a, DWORD b) { DWORD args[2] = {a, b}; RaiseException(code, 0, 2, args); }

// ---- 1: a handler registered by hand answers "continue execution": RaiseException returns ----
static int seen;
static int __cdecl h_continue(EXCEPTION_RECORD *r, void *frame, CONTEXT *ctx, void *dc) {
  (void)dc;
  if (r->ExceptionFlags & 6) return 1;
  printf("  handler %d: code %08lx flags %lx, %lu parameters (%lu, %lu), context %s\n", ((Registration *)frame)->tag, r->ExceptionCode,
         r->ExceptionFlags, r->NumberParameters, r->ExceptionInformation[0], r->ExceptionInformation[1],
         ctx->ContextFlags & 0x10000 && ctx->Esp > (DWORD)&r ? "of the caller" : "odd");
  seen++;
  return 0;   // ExceptionContinueExecution
}
static int __cdecl h_search(EXCEPTION_RECORD *r, void *frame, CONTEXT *ctx, void *dc) {
  (void)ctx; (void)dc;
  if (r->ExceptionFlags & 6) { printf("  handler %d: unwinding\n", ((Registration *)frame)->tag); return 1; }
  printf("  handler %d: not mine\n", ((Registration *)frame)->tag);
  return 1;   // ExceptionContinueSearch
}
// (a registration lives in the frame of the function that makes it: the chain goes up the stack)
static NOINLINE void with_handler(Handler h, int tag, DWORD code, DWORD a, DWORD b) {
  Registration r = {fs0(), h, tag};
  set_fs0(&r);
  raise(code, a, b);
  set_fs0(r.next);
}
static NOINLINE void t_hand(void) {
  printf("1 a handler by hand\n");
  with_handler(h_continue, 1, 0xE0000001, 11, 22);
  printf("  after the raise (%d)\n", seen);
  Registration outer = {fs0(), h_continue, 1};
  set_fs0(&outer);
  with_handler(h_search, 2, 0xE0000002, 33, 44);   // the innermost is asked first
  printf("  after the raise (%d)\n", seen);
  set_fs0(outer.next);
}

// ---- 2: an exception raised in a handler. Its dispatch meets the dispatcher's own registration first, which
// answers "nested exception": the handlers up to the one that was running are called with the nested flag (0x10) ----
static int depth;
static int __cdecl h_nested(EXCEPTION_RECORD *r, void *frame, CONTEXT *ctx, void *dc) {
  (void)ctx; (void)dc;
  if (r->ExceptionFlags & 6) return 1;
  printf("  handler %d: code %08lx flags %lx\n", ((Registration *)frame)->tag, r->ExceptionCode, r->ExceptionFlags);
  if (r->ExceptionCode == 0xE0000003 && !depth++) { raise(0xE0000004, 0, 0); printf("  handler %d: the second raise returned\n", ((Registration *)frame)->tag); }
  return ((Registration *)frame)->tag == 4 ? 1 : 0;
}
static NOINLINE void t_nested(void) {
  printf("2 a raise inside a handler\n");
  Registration outer = {fs0(), h_nested, 3};
  set_fs0(&outer);
  with_handler(h_nested, 4, 0xE0000003, 0, 0);
  printf("  after the raise\n");
  set_fs0(outer.next);
}

// ---- 3: __try and __except ----
static int filter(DWORD code, EXCEPTION_POINTERS *p, int answer) {
  printf("  filter: code %08lx (%08lx), %lu parameters, answers %d\n", code, p->ExceptionRecord->ExceptionCode, p->ExceptionRecord->NumberParameters, answer);
  return answer;
}
static volatile int fixed;
static int fix(void) { fixed = 1; return EXCEPTION_CONTINUE_EXECUTION; }
static NOINLINE void t_except(void) {
  printf("3 __try and __except\n");
  __try { raise(0xE0000010, 1, 2); printf("  not reached\n"); }
  __except (EXCEPTION_EXECUTE_HANDLER) { printf("  except: code %08lx\n", _exception_code()); }
  __try { raise(0xE0000011, 1, 2); printf("  not reached\n"); }
  __except (filter(_exception_code(), (EXCEPTION_POINTERS *)_exception_info(), EXCEPTION_EXECUTE_HANDLER)) { printf("  except\n"); }
  __try { raise(0xE0000012, 1, 2); printf("  the raise returned (%d)\n", fixed); }
  __except (fix()) { printf("  not reached\n"); }
  __try {
    __try { raise(0xE0000013, 1, 2); }
    __except (filter(_exception_code(), (EXCEPTION_POINTERS *)_exception_info(), EXCEPTION_CONTINUE_SEARCH)) { printf("  not reached\n"); }
  } __except (_exception_code() == 0xE0000013) { printf("  the outer except\n"); }
  __try {
    __try { raise(0xE0000014, 0, 0); }
    __except (1) { printf("  except, and raises\n"); raise(0xE0000015, 0, 0); }
  } __except (1) { printf("  the outer except: code %08lx\n", _exception_code()); }
}

// ---- 4: __finally. The filters run first, up the stack; then the __finally blocks, innermost first; then the
// __except block ----
static NOINLINE void deep(int n) {
  __try {
    if (n) deep(n - 1); else raise(0xE0000020, 0, 0);
    printf("  not reached\n");
  } __finally { printf("  finally %d (abnormal %d)\n", n, _abnormal_termination()); }
}
static NOINLINE int leaves(void) {
  int n = 0;
  __try { n = 1; } __finally { printf("  finally, no exception (abnormal %d)\n", _abnormal_termination()); n += 10; }
  return n;
}
static NOINLINE void t_finally(void) {
  printf("4 __finally\n");
  printf("  %d\n", leaves());
  __try {
    __try { deep(2); }
    __finally { printf("  finally of the function that catches\n"); }
  } __except (printf("  filter\n"), 1) { printf("  except\n"); }
}

// ---- 5: setjmp and longjmp ----
static jmp_buf jb;
static NOINLINE void jump_deep(int n) {
  char pad[64]; pad[0] = (char)n; (void)pad;
  if (n) jump_deep(n - 1); else longjmp(jb, 7);
  printf("  not reached %d\n", pad[0]);
}
static NOINLINE void jump_finally(void) {
  __try { longjmp(jb, 9); } __finally { printf("  finally, run by longjmp\n"); }
}
// (a function that catches, between the setjmp and the longjmp: an unwind is no exception, its filter is not asked)
static NOINLINE void jump_guarded(void) {
  __try { longjmp(jb, 11); } __except (printf("  not reached\n"), 1) { printf("  not reached\n"); }
}
static NOINLINE void jump_registered(void) { Registration r = {fs0(), h_search, 5}; set_fs0(&r); longjmp(jb, 1); }
static NOINLINE void t_jump(void) {
  printf("5 setjmp and longjmp\n");
  volatile int tries = 0;
  int v = setjmp(jb);
  printf("  setjmp returns %d\n", v);
  if (!v) jump_deep(5);
  if (tries++ < 2) longjmp(jb, 0);   // (0 arrives as 1)
  v = setjmp(jb);
  if (!v) jump_finally();
  printf("  setjmp returns %d\n", v);
  v = setjmp(jb);
  if (!v) jump_guarded();
  printf("  setjmp returns %d\n", v);
  // a registration made after the setjmp is gone after the longjmp
  void *head = fs0();
  if (!setjmp(jb)) jump_registered();
  printf("  the chain is %s\n", fs0() == head ? "as it was" : "not as it was");
}

// ---- 6: many, to see that neither stack grows ----
static NOINLINE int many(void) {
  int caught = 0;
  for (int i = 0; i < 20000; i++) {
    __try { __try { raise(0xE0000030, (DWORD)i, 0); } __finally { caught += 2; } }
    __except (1) { caught++; }
  }
  for (int i = 0; i < 20000; i++) if (setjmp(jb)) caught++; else jump_deep(3);
  return caught;
}

static long __stdcall top_filter(EXCEPTION_POINTERS *p) {
  printf("  the top filter: code %08lx\n", p->ExceptionRecord->ExceptionCode);
  return EXCEPTION_CONTINUE_EXECUTION;
}
static int __cdecl h_bad(EXCEPTION_RECORD *r, void *frame, CONTEXT *ctx, void *dc) { (void)r; (void)frame; (void)ctx; (void)dc; return 0; }
void start(void) {
  const char *cmd = GetCommandLineA();
  if (strstr(cmd, " unhandled")) {   // no handler: the process ends, the runtime says what was raised
    printf("raising with no handler\n");
    raise(0xE0000042, 0, 0);
    printf("not reached\n"); exit(0);
  }
  if (strstr(cmd, " filter")) {   // no handler, but an unhandled exception filter that continues
    SetUnhandledExceptionFilter(top_filter);
    printf("raising with a top filter\n");
    raise(0xE0000043, 0, 0);
    printf("  the raise returned\n"); exit(0);
  }
  if (strstr(cmd, " noncontinuable")) {   // a handler may not continue a noncontinuable exception
    Registration r = {fs0(), h_bad, 0};
    set_fs0(&r);
    printf("raising what cannot be continued\n");
    RaiseException(0xE0000044, EXCEPTION_NONCONTINUABLE, 0, 0);
    printf("not reached\n"); exit(0);
  }
  t_hand();
  t_nested();
  t_except();
  t_finally();
  t_jump();
  printf("6 many: %d\n", many());
  printf("done\n");
  exit(0);
}
