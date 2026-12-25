// SPDX-License-Identifier: GPL-2.0-or-later
// Structured exception handling for 32-bit Windows programs (docs/how-it-works.md, "Exceptions").
//
// A 32-bit image has no unwind tables. A function that handles exceptions pushes a registration (next, handler)
// and stores its address at fs:[0]; the chain of them is all the system knows. So the system's part is small, and
// it is what this file is, as ntdll does it: RaiseException builds the record and the context on the stack and
// calls each registration's handler(record, frame, context, dispatcher) until one answers that execution goes on,
// or unwinds; RtlUnwind calls the handlers from the head of the chain to a target frame with the unwinding flag
// and unlinks them, then returns to its caller. Each handler call is made behind a registration of the
// dispatcher's own, as on Windows, because the C runtimes count on finding it at fs:[0].
//
// What the handlers do is the language's. With Microsoft's C runtime lifted beside the app (msvcr110.dll: the
// handlers are its code) nothing more is needed here. For an app on the runtime's own msvcrt.dll the second half
// of this file is those handlers: _except_handler3 for C's __try, _local_unwind2, _global_unwind2, and
// __CxxFrameHandler with _CxxThrowException for MSVC's C++ (FH3). (_except_handler4_common, which an exe built by
// Visual C++ 2005 or later calls, is not here: nothing we can build calls it, so it could not be checked.)
//
// Leaving the host's call stack. A handler that catches ends by jumping into the function that catches, several
// guest frames up: to an __except block, or to the address a catch block returned. Such an address is a landing
// pad: the lifter finds them in the image's tables (crates/lifter/src/eh32.rs), the lifted function that holds one
// registers a landing while it runs (rt/cpu.h LANDING), and the pad's own entry in the table of functions is a
// stub that calls rt_land32 with an address inside the frame to resume in (ESP, already reset by the jump's
// code, or what the __except block is about to load into ESP). rt_land32 takes the innermost landing whose
// function was entered at or above that address and longjmps to it (and if that function does not hold the pad,
// the next one out does: rt_land_miss); the wasm frames in between are dropped, as the guest's are. A setjmp's
// return address is a pad as well, so the lifted C runtime's longjmp ends the same way.
#include <setjmp.h>
#include "../rt.h"

// EXCEPTION_RECORD: code, flags, a chained record, address, parameter count, 15 parameters
#define ER_CODE 0
#define ER_FLAGS 4
#define ER_ADDRESS 12
#define ER_NPARAMS 16
#define ER_INFO 20
#define ER_SIZE 80
// CONTEXT
#define CX_FLAGS 0x00
#define CX_FLOAT 0x1C
#define CX_SEGGS 0x8C
#define CX_EDI 0x9C
#define CX_ESI 0xA0
#define CX_EBX 0xA4
#define CX_EDX 0xA8
#define CX_ECX 0xAC
#define CX_EAX 0xB0
#define CX_EBP 0xB4
#define CX_EIP 0xB8
#define CX_SEGCS 0xBC
#define CX_EFLAGS 0xC0
#define CX_ESP 0xC4
#define CX_SEGSS 0xC8
#define CX_SIZE 0x2CC

#define EH_NONCONTINUABLE 1
#define EH_UNWINDING 2
#define EH_EXIT_UNWIND 4
#define EH_STACK_INVALID 8
#define EH_NESTED_CALL 0x10
#define CHAIN_END 0xFFFFFFFFu
#define CXX_CODE 0xE06D7363u

#define SEH_HEAD(c) M32(THREAD(c)->teb + TEB_SEH)
extern u64 rt_top_filter;   // kernel32.c: SetUnhandledExceptionFilter's

// ---- resuming in a lifted function further up (the lifter's stubs for landing pads) ----
__attribute__((noreturn)) void rt_land32(Cpu *c, u32 pad, u32 x) {
  Landing *l = c->landing;
  while (l && (u32)l->entry_rsp < x) l = l->prev;
  if (!l) rt_fatal("cannot resume at 0x%x: no lifted function with a landing has 0x%x in its frame", pad, x);
  if (rt_trace) rt_log("resume at 0x%x (frame entered at ESP 0x%x)", pad, (u32)l->entry_rsp);
  c->landing = l; l->resume = pad;
  rt_turn_enter(); longjmp(*(jmp_buf *)l->jb, 1);
}
// The body resumed in does not hold the pad (the default of its switch): the landing taken was a callee's. A callee
// entered after its caller dropped a call's arguments has its entry above the stack pointer the caller resumes
// with (`setjmp(buf)`, `add esp,8`, then `call f`: f is entered 4 above the setjmp's ESP). The next landing out.
__attribute__((noreturn)) void rt_land_miss(Cpu *c, u64 pad) {
  Landing *l = c->landing ? c->landing->prev : 0;
  if (!l) rt_fatal("cannot resume at 0x%llx: no lifted function on the stack holds that landing pad (ESP 0x%x)", pad, (u32)R[RSP]);
  if (rt_trace) rt_log("  0x%llx is not in that function: the next landing out (entered at ESP 0x%x)", pad, (u32)l->entry_rsp);
  c->landing = l; l->resume = pad;
  rt_turn_enter(); longjmp(*(jmp_buf *)l->jb, 1);
}

// ---- the guest stack, for what the dispatcher keeps while guest code runs ----
static u32 galloc(Cpu *c, u32 n) { R[RSP] = (u32)(R[RSP] - n) & ~3u; memset((void *)GP(R[RSP]), 0, n); return (u32)R[RSP]; }
// A funclet (a filter, a __finally block, a catch block, an unwind action): called with EBP the function's
// frame and no argument, it returns in EAX. The other registers are the caller's again afterwards.
static u32 call_funclet(Cpu *c, u32 fn, u32 ebp, u32 ecx) {
  u64 save[8]; memcpy(save, c->r, sizeof save);
  R[RBP] = ebp; R[RCX] = ecx; R[RBX] = R[RDX] = R[RSI] = R[RDI] = 0;
  PUSH32(0);
  int turn = rt_turn_enter(); rt_call(c, fn); rt_turn_leave(turn);
  u32 r = (u32)R[RAX];
  memcpy(c->r, save, sizeof save);
  return r;
}

// ---- ntdll's ExecuteHandler: the handler runs behind a registration of the dispatcher's ----
// The registration is (next, protector, the frame being handled). If an exception is raised inside the handler and
// its dispatch gets here, the protector answers "nested exception" (or "collided unwind") with that frame.
IMP(ntdll, RtlpExceptionProtector) {   // (record, frame, context, dispatcher): cdecl
  if (M32(ARG(0) + ER_FLAGS) & (EH_UNWINDING | EH_EXIT_UNWIND)) { RET(1); return; }
  M32(ARG(3)) = M32(ARG(1) + 8); RET(2);   // ExceptionNestedException
}
IMP(ntdll, RtlpUnwindProtector) {
  if (!(M32(ARG(0) + ER_FLAGS) & (EH_UNWINDING | EH_EXIT_UNWIND))) { RET(1); return; }
  M32(ARG(3)) = M32(ARG(1) + 8); RET(3);   // ExceptionCollidedUnwind
}
void rt_import_set_pop(u64 addr, int bytes);
static u32 native_handler(const char *dll, const char *name) {
  u32 a = (u32)rt_dynamic_import(dll, name);
  if (!a) rt_fatal("%s!%s is not in the import table", dll, name);
  rt_import_set_pop(a, 0);
  return a;
}
static u32 execute_handler(Cpu *c, u32 rec, u32 frame, u32 ctx, u32 dc, u32 handler, int unwinding) {
  static u32 protector[2];
  if (!protector[unwinding]) protector[unwinding] = native_handler("ntdll.dll", unwinding ? "RtlpUnwindProtector" : "RtlpExceptionProtector");
  u64 save[8]; memcpy(save, c->r, sizeof save);
  u32 node = galloc(c, 12);
  M32(node) = SEH_HEAD(c); M32(node + 4) = protector[unwinding]; M32(node + 8) = frame;
  SEH_HEAD(c) = node;
  u32 args = galloc(c, 16);
  M32(args) = rec; M32(args + 4) = frame; M32(args + 8) = ctx; M32(args + 12) = dc;
  R[RBX] = R[RSI] = R[RDI] = 0;
  PUSH32(0);
  int turn = rt_turn_enter(); rt_call(c, handler); rt_turn_leave(turn);
  u32 r = (u32)R[RAX];
  SEH_HEAD(c) = M32(SEH_HEAD(c));   // (as ExecuteHandler: whatever is at the head is taken for its own)
  memcpy(c->r, save, sizeof save);
  return r;
}
static int frame_ok(Cpu *c, u32 reg) {
  u32 teb = (u32)THREAD(c)->teb;
  return !(reg & 3) && reg >= M32(teb + TEB_STACK_LIMIT) && reg + 8 <= M32(teb + TEB_STACK_BASE);
}

// ---- the context of a call into the runtime: the caller's registers once the call has returned ----
static void capture(Cpu *c, u32 ctx, u32 eip, u32 esp) {
  memset((void *)GP(ctx), 0, CX_SIZE);
  M32(ctx + CX_FLAGS) = 0x10007;   // CONTEXT_FULL: control, integer, segments
  M32(ctx + CX_SEGGS) = 0; M32(ctx + CX_SEGGS + 4) = 0x3B; M32(ctx + CX_SEGGS + 8) = 0x23; M32(ctx + CX_SEGGS + 12) = 0x23;
  M32(ctx + CX_EDI) = (u32)R[RDI]; M32(ctx + CX_ESI) = (u32)R[RSI]; M32(ctx + CX_EBX) = (u32)R[RBX]; M32(ctx + CX_EDX) = (u32)R[RDX];
  M32(ctx + CX_ECX) = (u32)R[RCX]; M32(ctx + CX_EAX) = (u32)R[RAX]; M32(ctx + CX_EBP) = (u32)R[RBP];
  M32(ctx + CX_EIP) = eip; M32(ctx + CX_SEGCS) = 0x1B; M32(ctx + CX_EFLAGS) = 0x202; M32(ctx + CX_ESP) = esp; M32(ctx + CX_SEGSS) = 0x23;
  M32(ctx + CX_FLOAT) = c->fcw | 0xFFFF0000u; M32(ctx + CX_FLOAT + 4) = c->fsw | 0xFFFF0000u;
}
// NtContinue, for a handler that answered "continue execution": the context's registers, and on from its EIP.
// `ret`, `pop`: the raise's own return address and the bytes rt_call removes when this import returns.
static void continue_at(Cpu *c, u32 ctx, u32 ret, u32 pop) {
  R[RDI] = M32(ctx + CX_EDI); R[RSI] = M32(ctx + CX_ESI); R[RBX] = M32(ctx + CX_EBX); R[RDX] = M32(ctx + CX_EDX);
  R[RCX] = M32(ctx + CX_ECX); R[RAX] = M32(ctx + CX_EAX); R[RBP] = M32(ctx + CX_EBP);
  u32 eip = M32(ctx + CX_EIP), esp = M32(ctx + CX_ESP);
  if (eip == ret) { R[RSP] = (u32)(esp - pop); return; }   // where the raise returns anyway
  // elsewhere: only a landing pad can be reached from here (its stub does not return)
  R[RSP] = esp;
  if (rt_trace) rt_log("an exception handler continues at 0x%x", eip);
  rt_turn_enter();   // (it does not come back here)
  if (rt_fn_index(eip) >= 0) rt_call(c, eip);
  rt_fatal("an exception handler continued at 0x%x, which is not where the exception was raised and not a landing pad the lifter found", eip);
}

// ---- what was raised, in words ----
static void describe(char *out, size_t cap, u32 rec) {
  u32 at = M32(rec + ER_ADDRESS);
  if (M32(rec + ER_CODE) != CXX_CODE || M32(rec + ER_NPARAMS) < 3) { snprintf(out, cap, "exception 0x%08x at 0x%x", M32(rec + ER_CODE), at); return; }
  // a C++ exception: the thrown type's decorated name, from the ThrowInfo's first catchable type
  u32 ti = M32(rec + ER_INFO + 8), cta = ti ? M32(ti + 12) : 0, ct = cta && M32(cta) ? M32(cta + 4) : 0, td = ct ? M32(ct + 4) : 0;
  if (!ti) snprintf(out, cap, "C++ `throw;` with no exception being handled, at 0x%x", at);
  else snprintf(out, cap, "C++ exception (%s) thrown at 0x%x", td ? GSTR(td + 8) : "?", at);
}

// ---- RtlDispatchException ----
// Returns when a handler answers "continue execution" (or the app's unhandled exception filter does).
static void dispatch(Cpu *c, u32 rec, u32 ctx) {
  u32 dc = galloc(c, 4), nested = 0;
  for (u32 reg = SEH_HEAD(c); reg != CHAIN_END; reg = M32(reg)) {
    if (!frame_ok(c, reg)) { M32(rec + ER_FLAGS) |= EH_STACK_INVALID; rt_log("exception dispatch: the registration 0x%x is not on the thread's stack", reg); break; }
    u32 handler = M32(reg + 4);
    if (rt_trace) rt_log("  dispatch: frame 0x%x handler 0x%x", reg, handler);
    u32 r = execute_handler(c, rec, reg, ctx, dc, handler, 0);
    if (nested == reg) { M32(rec + ER_FLAGS) &= ~EH_NESTED_CALL; nested = 0; }
    if (r == 0) {   // ExceptionContinueExecution
      if (M32(rec + ER_FLAGS) & EH_NONCONTINUABLE) rt_fatal("a handler continued the noncontinuable exception 0x%08x (STATUS_NONCONTINUABLE_EXCEPTION)", M32(rec + ER_CODE));
      return;
    }
    if (r == 2) { M32(rec + ER_FLAGS) |= EH_NESTED_CALL; if (M32(dc) > nested) nested = M32(dc); }   // ExceptionNestedException
    else if (r != 1) rt_fatal("an exception handler (0x%x) returned %u (STATUS_INVALID_DISPOSITION)", handler, r);
  }
  // No frame took it. On Windows the thread's first frame asks UnhandledExceptionFilter, which asks the filter the
  // app set (the C runtime's calls terminate() for a C++ exception), and the process ends.
  char what[200]; describe(what, sizeof what, rec);
  if (rt_top_filter) {
    rt_log("unhandled %s (thread %u): the app's unhandled exception filter is asked", what, THREAD(c)->id);
    u32 ptrs = galloc(c, 8); M32(ptrs) = rec; M32(ptrs + 4) = ctx;
    if ((s32)rt_guest_call(c, rt_top_filter, ptrs, 0, 0, 0) == -1) return;   // EXCEPTION_CONTINUE_EXECUTION
  }
  rt_fatal("unhandled %s (thread %u)", what, THREAD(c)->id);
}

// The record and the context go on the guest stack under the caller's arguments, as RaiseException's own frame
// holds them on Windows: a catch block runs on top of them, and they live until the stack is cut back.
static void raise_exception(Cpu *c, u32 code, u32 flags, u32 n, const u32 *info, u32 pop) {
  u32 sp = (u32)R[RSP], ret = M32(sp);
  u32 rec = galloc(c, ER_SIZE), ctx = galloc(c, CX_SIZE);
  M32(rec + ER_CODE) = code; M32(rec + ER_FLAGS) = flags & EH_NONCONTINUABLE; M32(rec + ER_ADDRESS) = ret;
  if (n > 15) n = 15;
  M32(rec + ER_NPARAMS) = n;
  for (u32 i = 0; i < n; i++) M32(rec + ER_INFO + 4 * i) = info[i];
  R[RSP] = sp; capture(c, ctx, ret, sp + pop); R[RSP] = ctx;
  if (rt_trace) { char what[200]; describe(what, sizeof what, rec); rt_log("raise: %s", what); }
  dispatch(c, rec, ctx);
  continue_at(c, ctx, ret, pop);
}
void rt_raise32(Cpu *c) {   // RaiseException(code, flags, count, arguments): stdcall
  u32 info[15], n = (u32)ARG(2) > 15 || !ARG(3) ? 0 : (u32)ARG(2);
  for (u32 i = 0; i < n; i++) info[i] = M32(ARG(3) + 4 * i);
  raise_exception(c, (u32)ARG(0), (u32)ARG(1), n, info, 4 + 16);
}
void rt_rtl_raise32(Cpu *c) {   // RtlRaiseException(record): the caller's record
  u32 sp = (u32)R[RSP], ret = M32(sp), rec = (u32)ARG(0);
  u32 ctx = galloc(c, CX_SIZE);
  R[RSP] = sp; capture(c, ctx, ret, sp + 8); R[RSP] = ctx;
  M32(rec + ER_ADDRESS) = ret;
  dispatch(c, rec, ctx);
  continue_at(c, ctx, ret, 8);
}

// ---- RtlUnwind ----
// Calls the handler of every registration from the head of the chain to `target` (not its own) with the unwinding
// flag, unlinking each, and leaves `target` at the head. The caller goes on: RtlUnwind returns on x86.
void rt_seh32_unwind(Cpu *c, u32 target, u32 rec, u32 from) {
  u32 sp = (u32)R[RSP];
  if (!rec) { rec = galloc(c, ER_SIZE); M32(rec + ER_CODE) = 0xC0000027u; M32(rec + ER_ADDRESS) = from; }   // STATUS_UNWIND
  M32(rec + ER_FLAGS) |= EH_UNWINDING | (target ? 0 : EH_EXIT_UNWIND);
  u32 ctx = galloc(c, CX_SIZE), dc = galloc(c, 4);
  capture(c, ctx, from, sp);
  for (u32 reg = SEH_HEAD(c); reg != CHAIN_END;) {
    if (reg == target) { R[RSP] = sp; return; }
    if (target && target < reg) rt_fatal("RtlUnwind: the target frame 0x%x is below the frame 0x%x (STATUS_INVALID_UNWIND_TARGET)", target, reg);
    if (!frame_ok(c, reg)) rt_fatal("RtlUnwind: the registration 0x%x is not on the thread's stack (STATUS_BAD_STACK)", reg);
    if (rt_trace) rt_log("  unwind: frame 0x%x handler 0x%x (target 0x%x)", reg, M32(reg + 4), target);
    u32 r = execute_handler(c, rec, reg, ctx, dc, M32(reg + 4), 1);
    if (r == 3) reg = M32(dc);   // ExceptionCollidedUnwind: on from the frame the other unwind had reached
    else if (r != 1) rt_fatal("an exception handler (0x%x) returned %u while unwinding (STATUS_INVALID_DISPOSITION)", M32(reg + 4), r);
    u32 next = M32(reg);
    SEH_HEAD(c) = next; reg = next;
  }
  if (target && target != CHAIN_END) rt_fatal("RtlUnwind: the target frame 0x%x is not in the thread's chain", target);
  R[RSP] = sp;
}
void rt_unwind32(Cpu *c) {   // RtlUnwind(TargetFrame, TargetIp, ExceptionRecord, ReturnValue): stdcall
  u32 value = (u32)ARG(3);
  rt_seh32_unwind(c, (u32)ARG(0), (u32)ARG(2), M32(R[RSP]));
  RET(value);
}

// =====================================================================================================
// The runtime's own msvcrt.dll: C's __try (the scope tables of _except_handler3)
// =====================================================================================================
// A function with __try keeps, below its EBP: the registration at EBP-16 (next, handler, scope table, try level),
// the exception pointers at EBP-20 and the saved ESP at EBP-24. A scope record is (enclosing level, filter,
// handler): with a filter the handler is the __except block, without one a __finally block.

// _local_unwind2: runs the __finally blocks from the frame's current level down to `stop` (not its own; -1: all).
// While one runs, a registration of this function's is at the head of the chain: _abnormal_termination looks for it.
#define NO_LEVEL 0xFFFFFFFFu
IMP(msvcrt, _unwind_handler) {   // (record, frame, context, dispatcher): an unwind that meets a local unwind under way
  if (!(M32(ARG(0) + ER_FLAGS) & (EH_UNWINDING | EH_EXIT_UNWIND))) { RET(1); return; }
  M32(ARG(3)) = M32(ARG(1) + 12); RET(3);   // collided: on from the frame being unwound
}
static u32 unwind_handler_addr;
static void local_unwind(Cpu *c, u32 frame, u32 stop, u32 ebp) {
  if (!unwind_handler_addr) unwind_handler_addr = native_handler("msvcrt.dll", "_unwind_handler");
  u32 sp = (u32)R[RSP], table = M32(frame + 8), node = galloc(c, 16);
  M32(node) = SEH_HEAD(c); M32(node + 4) = unwind_handler_addr; M32(node + 12) = frame;
  SEH_HEAD(c) = node;
  for (;;) {
    u32 level = M32(frame + 12);
    if (level == NO_LEVEL || (stop != NO_LEVEL && level <= stop)) break;
    u32 r = table + 12 * level, enclosing = M32(r), filter = M32(r + 4), handler = M32(r + 8);
    M32(frame + 12) = enclosing; M32(node + 8) = enclosing;
    if (!filter) call_funclet(c, handler, ebp, 0);
  }
  SEH_HEAD(c) = M32(node);
  R[RSP] = sp;
}
IMP(msvcrt, _local_unwind2) { local_unwind(c, (u32)ARG(0), (u32)ARG(1), (u32)R[RBP]); }   // (frame, level): cdecl
// (jmp_buf): what a function with __try gives _setjmp3 for longjmp to call: its __finally blocks above the setjmp
IMP(msvcrt, _seh_longjmp_unwind) { u32 b = (u32)ARG(0); local_unwind(c, M32(b + 24), M32(b + 28), M32(b)); }
IMP(msvcrt, _global_unwind2) { rt_seh32_unwind(c, (u32)ARG(0), 0, M32(R[RSP])); }   // (frame): cdecl
IMP(msvcrt, _abnormal_termination) {
  u32 head = SEH_HEAD(c);
  RET(head != CHAIN_END && unwind_handler_addr && M32(head + 4) == unwind_handler_addr && M32(head + 8) == M32(M32(head + 12) + 12));
}
// _except_handler3(record, frame, context, dispatcher), cdecl: the handler of a function with __try
IMP(msvcrt, _except_handler3) {
  u32 rec = (u32)ARG(0), frame = (u32)ARG(1), ctx = (u32)ARG(2), table = M32(frame + 8), ebp = frame + 16;
  if (M32(rec + ER_FLAGS) & (EH_UNWINDING | EH_EXIT_UNWIND)) { local_unwind(c, frame, NO_LEVEL, ebp); RET(1); return; }
  u32 sp = (u32)R[RSP], ptrs = galloc(c, 8);
  M32(ptrs) = rec; M32(ptrs + 4) = ctx; M32(frame - 4) = ptrs;   // GetExceptionInformation()
  for (u32 level = M32(frame + 12); level != NO_LEVEL; level = M32(table + 12 * level)) {
    u32 r = table + 12 * level, filter = M32(r + 4), handler = M32(r + 8);
    if (!filter) continue;
    s32 f = (s32)call_funclet(c, filter, ebp, 0);
    if (f < 0) { R[RSP] = sp; RET(0); return; }   // EXCEPTION_CONTINUE_EXECUTION
    if (!f) continue;                             // EXCEPTION_CONTINUE_SEARCH
    // EXCEPTION_EXECUTE_HANDLER: the frames below are unwound, then this one's inner __finally blocks, and the
    // __except block runs in the function's frame (it loads ESP itself)
    rt_seh32_unwind(c, frame, 0, M32(sp));
    local_unwind(c, frame, level, ebp);
    M32(frame + 12) = M32(r);
    R[RBP] = ebp; R[RAX] = R[RBX] = R[RCX] = R[RDX] = R[RSI] = R[RDI] = 0;
    rt_turn_enter(); rt_call(c, handler);
    rt_fatal("the __except block at 0x%x is not a landing pad the lifter found", handler);
  }
  R[RSP] = sp; RET(1);
}

// =====================================================================================================
// The runtime's own msvcrt.dll: MSVC's C++ exceptions (FH3)
// =====================================================================================================
// A function's registration is (next, handler, state) at EBP-12, with the saved ESP under it at EBP-16. The handler
// is a thunk that loads the function's FuncInfo into EAX and jumps to __CxxFrameHandler. FuncInfo: magic, state
// count, unwind map (to state, action), try block count, try blocks (low, high, catch high, catch count, handlers),
// ...; a handler is (adjectives, type, catch object's offset from EBP, catch block). A throw is RaiseException(
// 0xE06D7363, noncontinuable, {0x19930520, object, ThrowInfo}); ThrowInfo: attributes, destructor, forward
// compatibility handler, catchable types (count, then each: properties, type, this displacement (member, vbtable,
// vbase), size, copy constructor). A type's decorated name is 8 bytes into its descriptor.
#define FI_MAXSTATE 4
#define FI_UNWIND 8
#define FI_NTRY 12
#define FI_TRY 16
#define FI_FLAGS 32
static int is_cxx(u32 rec) { return M32(rec + ER_CODE) == CXX_CODE && M32(rec + ER_NPARAMS) == 3 && M32(rec + ER_INFO) - 0x19930520u <= 2; }
static u32 adjust_this(u32 obj, u32 pmd) {
  u32 p = obj + M32(pmd);
  s32 pdisp = (s32)M32(pmd + 4);
  if (pdisp >= 0) p += (u32)pdisp + M32(M32(obj + (u32)pdisp) + M32(pmd + 8));
  return p;
}
// thiscall: `this` in ECX, the arguments on the stack, removed by the callee
static void call_this(Cpu *c, u32 fn, u32 self, int n, u32 a0, u32 a1) {
  u64 save[8]; memcpy(save, c->r, sizeof save);
  if (n > 1) PUSH32(a1);
  if (n > 0) PUSH32(a0);
  PUSH32(0);
  R[RCX] = self;
  int turn = rt_turn_enter(); rt_call(c, fn); rt_turn_leave(turn);
  memcpy(c->r, save, sizeof save);
}
// The catch blocks under way are found in the chain itself: each runs behind a registration of the handler's own,
// (next, guard, record, frame, FuncInfo, try block, context, saved ESP). Nothing is kept outside the guest stack,
// so frames dropped by an unwind or a longjmp leave nothing behind.
#define G_REC 8
#define G_FRAME 12
#define G_INFO 16
#define G_TRY 20
#define G_CTX 24
#define G_ESP 28
#define G_SIZE 32
static u32 guard_addr;
static u32 catch_under_way(Cpu *c, u32 from) {   // the innermost catch block's guard from `from` up the chain
  for (u32 reg = from; reg != CHAIN_END && frame_ok(c, reg); reg = M32(reg)) if (M32(reg + 4) == guard_addr) return reg;
  return 0;
}
// the thrown object's destructor, unless a catch block further out still holds the same exception (it was rethrown)
static void destroy_exception(Cpu *c, u32 rec, u32 guard) {
  if (!is_cxx(rec)) return;
  for (u32 g = catch_under_way(c, M32(guard)); g; g = catch_under_way(c, M32(g))) if (M32(g + G_REC) == rec) return;
  u32 obj = M32(rec + ER_INFO + 4), ti = M32(rec + ER_INFO + 8), dtor = ti ? M32(ti + 4) : 0;
  if (obj && dtor) call_this(c, dtor, obj, 0, 0, 0);
}
static void frame_unwind(Cpu *c, u32 frame, u32 fi, s32 target) {
  s32 state = (s32)M32(frame + 8), max = (s32)M32(fi + FI_MAXSTATE);
  while (state != target && state >= 0 && state < max) {
    u32 e = M32(fi + FI_UNWIND) + 8 * (u32)state, action = M32(e + 4);
    state = (s32)M32(e);
    M32(frame + 8) = (u32)state;
    if (action) call_funclet(c, action, frame + 12, 0);
  }
}
static int type_matches(u32 h, u32 ct, u32 ti) {
  u32 want = M32(h + 4);
  if (!want || !M8(want + 8)) return 1;   // catch (...)
  u32 have = M32(ct + 4);
  if (want != have && strcmp(GSTR(want + 8), GSTR(have + 8))) return 0;
  u32 adj = M32(h), attr = M32(ti);
  if ((M32(ct) & 2) && !(adj & 8)) return 0;   // a type caught by reference only
  return !((attr & 1) && !(adj & 1)) && !((attr & 4) && !(adj & 4)) && !((attr & 2) && !(adj & 2));   // const, unaligned, volatile
}
static void copy_exception(Cpu *c, u32 frame, u32 h, u32 ct, u32 obj) {
  u32 want = M32(h + 4);
  s32 disp = (s32)M32(h + 8);
  if (!want || !M8(want + 8) || !disp) return;   // nothing is declared to hold it
  u32 dst = frame + 12 + (u32)disp, pmd = ct + 8, size = M32(ct + 20), copy = M32(ct + 24);
  if (M32(h) & 8) M32(dst) = adjust_this(obj, pmd);                         // by reference
  else if (M32(ct) & 1) { memmove((void *)GP(dst), (void *)GP(obj), size); if (size == 4 && M32(dst)) M32(dst) = adjust_this(M32(dst), pmd); }   // a scalar; a pointer is adjusted
  else if (!copy) memmove((void *)GP(dst), (void *)GP(adjust_this(obj, pmd)), size);
  else if (M32(ct) & 4) call_this(c, copy, dst, 2, adjust_this(obj, pmd), 1);   // a class with virtual bases: the most derived flag
  else call_this(c, copy, dst, 1, adjust_this(obj, pmd), 0);
}
// Catches: unwinds to the frame (or to the guard of the catch block the try is in), destroys the try's locals,
// runs the catch block behind a guard, and goes on where it says.
static void catch_it(Cpu *c, u32 rec, u32 ctx, u32 frame, u32 fi, u32 try_, u32 h, u32 ct, u32 outer) {
  u32 obj = M32(rec + ER_INFO + 4);
  if (ct) copy_exception(c, frame, h, ct, obj);
  rt_seh32_unwind(c, outer ? outer : frame, rec, M32(R[RSP]));
  M32(rec + ER_FLAGS) &= ~EH_UNWINDING;   // (it may be thrown again)
  frame_unwind(c, frame, fi, (s32)M32(try_));
  M32(frame + 8) = M32(try_ + 4) + 1;
  u32 g = galloc(c, G_SIZE);
  M32(g) = SEH_HEAD(c); M32(g + 4) = guard_addr; M32(g + G_REC) = rec; M32(g + G_FRAME) = frame; M32(g + G_INFO) = fi; M32(g + G_TRY) = try_;
  M32(g + G_CTX) = ctx; M32(g + G_ESP) = M32(frame - 4);
  SEH_HEAD(c) = g;
  if (rt_trace) rt_log("catch: the block at 0x%x of the frame 0x%x", M32(h + 12), frame);
  u32 go = call_funclet(c, M32(h + 12), frame + 12, 0);
  SEH_HEAD(c) = M32(g);
  M32(frame - 4) = M32(g + G_ESP);
  destroy_exception(c, rec, g);
  R[RSP] = M32(frame - 4); R[RBP] = frame + 12;
  rt_turn_enter(); rt_call(c, go);
  rt_fatal("the catch block at 0x%x returned 0x%x, which is not a landing pad the lifter found", M32(h + 12), go);
}
// `outer`: the guard of a catch block under way in this frame (only the try blocks inside that block are looked
// at, and a catch unwinds to the guard); 0: the frame's own handler
static u32 frame_handler(Cpu *c, u32 rec, u32 frame, u32 ctx, u32 fi, u32 outer) {
  u32 flags = M32(rec + ER_FLAGS), magic = M32(fi) & 0x1FFFFFFFu;
  int cxx = is_cxx(rec);
  // built to catch C++ exceptions only (/EHs): another exception passes, and its unwind runs no destructor
  if (M32(rec + ER_CODE) != CXX_CODE && M32(rec + ER_CODE) != 0x80000026u && magic >= 0x19930522u && (M32(fi + FI_FLAGS) & 1)) return 1;
  if (flags & (EH_UNWINDING | EH_EXIT_UNWIND)) {
    if (M32(fi + FI_MAXSTATE) && !outer) frame_unwind(c, frame, fi, -1);
    return 1;
  }
  u32 ntry = M32(fi + FI_NTRY);
  if (!ntry) return 1;
  if (cxx && !M32(rec + ER_INFO + 4) && !M32(rec + ER_INFO + 8)) {   // `throw;`: the exception of the innermost catch block
    u32 g = catch_under_way(c, SEH_HEAD(c));
    if (!g) return 1;   // none: no frame takes it, and the process ends
    rec = M32(g + G_REC); ctx = M32(g + G_CTX); cxx = is_cxx(rec);
  }
  s32 state = (s32)M32(frame + 8);
  u32 ti = cxx ? M32(rec + ER_INFO + 8) : 0, cta = ti ? M32(ti + 12) : 0;
  for (u32 k = 0; k < ntry; k++) {
    u32 t = M32(fi + FI_TRY) + 20 * k;
    if (state < (s32)M32(t) || state > (s32)M32(t + 4)) continue;
    if (outer && !((s32)M32(t) > (s32)M32(M32(outer + G_TRY) + 4) && (s32)M32(t + 4) <= (s32)M32(M32(outer + G_TRY) + 8))) continue;
    for (u32 j = 0; j < M32(t + 12); j++) {
      u32 h = M32(t + 16) + 16 * j;
      if (!cxx) { if (!M32(h + 4) || !M8(M32(h + 4) + 8)) catch_it(c, rec, ctx, frame, fi, t, h, 0, outer); continue; }   // catch (...) takes anything
      for (u32 n = 0; cta && n < M32(cta); n++) {
        u32 ct = M32(cta + 4 + 4 * n);
        if (type_matches(h, ct, ti)) catch_it(c, rec, ctx, frame, fi, t, h, ct, outer);
      }
    }
  }
  return 1;
}
// __CxxFrameHandler(record, frame, context, dispatcher), cdecl, the FuncInfo in EAX
IMP(msvcrt, __CxxFrameHandler) {
  if (!guard_addr) guard_addr = native_handler("msvcrt.dll", "_CatchGuardHandler");
  RET(frame_handler(c, (u32)ARG(0), (u32)ARG(1), (u32)ARG(2), (u32)R[RAX], 0));
}
IMP(msvcrt, __CxxFrameHandler2) { imp_msvcrt___CxxFrameHandler(c); }
IMP(msvcrt, __CxxFrameHandler3) { imp_msvcrt___CxxFrameHandler(c); }
// the registration a catch block runs behind. An exception raised in the block is offered to the try blocks inside
// it; an unwind through it means the block was left by an exception (or a longjmp): the frame's saved ESP goes
// back, and the exception the block was handling is destroyed unless it is the one going by (`throw;`).
IMP(msvcrt, _CatchGuardHandler) {
  u32 rec = (u32)ARG(0), g = (u32)ARG(1), ctx = (u32)ARG(2);
  if (M32(rec + ER_FLAGS) & (EH_UNWINDING | EH_EXIT_UNWIND)) {
    M32(M32(g + G_FRAME) - 4) = M32(g + G_ESP);
    if (rec != M32(g + G_REC)) destroy_exception(c, M32(g + G_REC), g);
    RET(1); return;
  }
  RET(frame_handler(c, rec, M32(g + G_FRAME), ctx, M32(g + G_INFO), g));
}
IMP(msvcrt, _CxxThrowException) {   // (object, ThrowInfo): stdcall
  u32 info[3] = {0x19930520u, (u32)ARG(0), (u32)ARG(1)};
  if (info[2] && (M32(info[2]) & 8)) info[0] = 0x01994000u;   // a pure (managed) type
  raise_exception(c, CXX_CODE, EH_NONCONTINUABLE, 3, info, 4 + 8);
}
