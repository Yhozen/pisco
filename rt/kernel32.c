// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32.dll (and the ntdll functions it forwards) for lifted apps.
#include <sched.h>
#include <time.h>
#include <unistd.h>
#include "rt.h"
#include "vfs.h"

u64 rt_create_thread(Cpu *c, u64 stack, u64 start, u64 param, int suspended, u32 *tid);
int rt_resume_thread(u64 h);
void rt_exit_process(u32 code);
int rt_file_write(int fd, const void *p, u32 n);
int rt_file_read(int fd, void *p, u32 n);
extern const char *rt_command_line;

// ---- process and threads ----
IMP(kernel32, ExitProcess) { rt_exit_process((u32)ARG(0)); }
IMP(kernel32, TerminateProcess) { rt_exit_process((u32)ARG(1)); }
IMP(kernel32, GetCurrentProcess) { RET(PSEUDO_PROCESS); }
IMP(kernel32, GetCurrentProcessId) { RET(4); }
IMP(kernel32, GetCurrentThread) { RET(PSEUDO_THREAD); }
IMP(kernel32, GetCurrentThreadId) { RET(THREAD(c)->id); }
IMP(kernel32, OpenProcess) { SET_LAST_ERROR(5); RET(0); }
IMP(kernel32, CreateThread) {
  u32 tid = 0;
  u64 h = rt_create_thread(c, ARG(1), ARG(2), ARG(3), (ARG(4) & 4) != 0, &tid);
  if (ARG(5)) M32(ARG(5)) = tid;
  RET(h);
}
IMP(kernel32, ExitThread) { rt_thread_exit(c, (u32)ARG(0)); }
IMP(kernel32, ResumeThread) { RET(rt_resume_thread(ARG(0)) < 0 ? 0xFFFFFFFF : 1); }
IMP(kernel32, SuspendThread) { SET_LAST_ERROR(50); RET(0xFFFFFFFF); }
IMP(kernel32, GetThreadContext) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, SetThreadContext) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, GetExitCodeThread) {
  Object *o = rt_handle_get(ARG(0));
  if (!o || o->type != OBJ_THREAD) { RET(0); return; }
  M32(ARG(1)) = o->signaled ? o->thread->exit_code : 259; // STILL_ACTIVE
  RET(1);
}
IMP(kernel32, GetThreadPriority) { RET(0); }
IMP(kernel32, SetThreadPriority) { RET(1); }
// (process, class): the class is taken and changes nothing, as a thread's priority (the host schedules the threads);
// a value that is not one of the six classes nor a background mode is ERROR_INVALID_PARAMETER
IMP(kernel32, SetPriorityClass) {
  switch ((u32)ARG(1)) {
  case 0x20: case 0x40: case 0x80: case 0x100: case 0x4000: case 0x8000: case 0x100000: case 0x200000: RET(1); return;
  default: SET_LAST_ERROR(87); RET(0);
  }
}
IMP(kernel32, SetThreadGroupAffinity) { if (ARG(2)) memset((void *)GP(ARG(2)), 0, 16); RET(1); }
// The processors Windows reports are the recipe's (cpu.processors; one when it says nothing), whatever the host has:
// an app's threads run where the host puts them. BioShock Remastered starts its task threads only on more than one,
// and waits for them for ever on one.
#define PROCESSORS ((u32)rt_processors)
IMP(kernel32, GetProcessAffinityMask) { u64 m = (1ull << PROCESSORS) - 1; if (ARG(1)) MP(ARG(1)) = m; if (ARG(2)) MP(ARG(2)) = m; RET(1); }
IMP(kernel32, SetProcessAffinityMask) { RET(1); }
// (thread, mask): the mask before, which is the process's (threads run where the host puts them); a mask with no
// processor of the process's is ERROR_INVALID_PARAMETER
IMP(kernel32, SetThreadAffinityMask) {
  u64 m = (1ull << PROCESSORS) - 1;
  if (!(ARG(1) & m)) { SET_LAST_ERROR(87); RET(0); return; }
  RET(m);
}
IMP(kernel32, GetProcessGroupAffinity) { u64 n = ARG(1); if (n && M16(n) >= 1) { M16(n) = 1; if (ARG(2)) M16(ARG(2)) = 0; RET(1); } else { if (n) M16(n) = 1; SET_LAST_ERROR(122); RET(0); } }
IMP(kernel32, GetActiveProcessorCount) { RET(PROCESSORS); }
IMP(kernel32, GetActiveProcessorGroupCount) { RET(1); }
// What the processors are to each other: each is a core of its own (no two are threads of one), all of them one package,
// one NUMA node and one group, with the caches of the processor CPUID names (core.c rt_cpuid: family 6, model 158): the
// first level's and the second's are each core's, the third is shared. A program counts its cores by this (Unreal Engine
// 5 does) and starts its threads by the count. `at` 0: only the size
enum { REL_CORE, REL_NUMA, REL_CACHE, REL_PACKAGE, REL_GROUP, REL_ALL = 0xFFFF };
typedef struct { u8 level, ways; u32 size, type; int shared; } ProcCache;   // type: 1 instructions, 2 data, 0 both
static const ProcCache proc_caches[4] = {{1, 8, 32 << 10, 2, 0}, {1, 8, 32 << 10, 1, 0}, {2, 4, 256 << 10, 0, 0}, {3, 16, 12 << 20, 0, 1}};
static u32 proc_record(u64 at, u32 rel, u64 mask, const ProcCache *k) {   // a SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX
  u32 masks = rel == REL_CACHE ? 40 : 32, size = masks + (rel == REL_GROUP ? 40 + PTR_SIZE : PTR_SIZE + 8);
  if (!at) return size;
  memset((void *)GP(at), 0, size); M32(at) = rel; M32(at + 4) = size;
  if (rel == REL_GROUP) { M16(at + 8) = M16(at + 10) = 1; M8(at + 32) = M8(at + 33) = (u8)PROCESSORS; MP(at + 72) = mask; return size; }   // (one group, with its PROCESSOR_GROUP_INFO)
  if (rel == REL_CACHE) { M8(at + 8) = k->level; M8(at + 9) = k->ways; M16(at + 10) = 64; M32(at + 12) = k->size; M32(at + 16) = k->type; }
  M16(at + masks - 2) = 1; MP(at + masks) = mask;   // GroupCount, and a GROUP_AFFINITY in group 0
  return size;
}
static u32 proc_entry(u64 at, u32 rel, u64 mask, const ProcCache *k) {    // a SYSTEM_LOGICAL_PROCESSOR_INFORMATION
  u32 size = 2 * PTR_SIZE + 16; u64 u = at + 2 * PTR_SIZE;
  if (!at || rel == REL_GROUP) return rel == REL_GROUP ? 0 : size;        // (which knows no groups)
  memset((void *)GP(at), 0, size); MP(at) = mask; M32(at + PTR_SIZE) = rel;
  if (rel == REL_CACHE) { M8(u) = k->level; M8(u + 1) = k->ways; M16(u + 2) = 64; M32(u + 4) = k->size; M32(u + 8) = k->type; }
  return size;
}
static void proc_relations(Cpu *c, u32 want, u64 buf, u64 len, u32 (*put)(u64, u32, u64, const ProcCache *)) {
  u64 all = PROCESSORS >= 64 ? ~0ull : (1ull << PROCESSORS) - 1; u32 need = 0;
  if (!len || (want > REL_GROUP && want != REL_ALL)) { SET_LAST_ERROR(87); RET(0); return; }   // (a die, a module: a later Windows' kinds)
  for (int write = 0; write < 2; write++) {
    u32 n = 0;
    #define PUT(rel, mask, k) do { if (want == (rel) || want == REL_ALL) n += put(write ? buf + n : 0, rel, mask, k); } while (0)
    for (u32 i = 0; i < PROCESSORS; i++) {
      PUT(REL_CORE, 1ull << i, 0);
      for (int k = 0; k < 4; k++) if (!proc_caches[k].shared) PUT(REL_CACHE, 1ull << i, &proc_caches[k]);
    }
    for (int k = 0; k < 4; k++) if (proc_caches[k].shared) PUT(REL_CACHE, all, &proc_caches[k]);
    PUT(REL_PACKAGE, all, 0); PUT(REL_NUMA, all, 0); PUT(REL_GROUP, all, 0);
    #undef PUT
    if (write) break;
    need = n;
    if (!buf || M32(len) < need) { M32(len) = need; SET_LAST_ERROR(122); RET(0); return; }   // ERROR_INSUFFICIENT_BUFFER
  }
  M32(len) = need; RET(1);
}
IMP(kernel32, GetLogicalProcessorInformationEx) { proc_relations(c, (u32)ARG(0), ARG(1), ARG(2), proc_record); }   // (relationship, buffer, length)
IMP(kernel32, GetLogicalProcessorInformation) { proc_relations(c, REL_ALL, ARG(0), ARG(1), proc_entry); }          // (buffer, length)
IMP(kernel32, GetNumaProcessorNodeEx) { if (ARG(1)) M16(ARG(1)) = 0; RET(1); }
IMP(kernel32, GetLargePageMinimum) { RET(0); }
IMP(kernel32, SwitchToThread) { if (rt_clock_virtual()) rt_clock_spun(); else sched_yield(); RET(1); }
IMP(kernel32, Sleep) {
  u32 ms = (u32)ARG(0);
  if (rt_clock_virtual()) { rt_clock_sleep(1000ull * ms); return; } // a virtual clock (SW_CLOCK): process.c
  if (!ms) { sched_yield(); return; }
  struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000};
  nanosleep(&ts, 0);
  rt_clock_slept(1000ull * ms);   // (a held clock: what the frame thread sleeps passes)
}
// (ms, alertable): an alertable sleep makes the calls queued to the thread and ends (WAIT_IO_COMPLETION, 0xC0): those there
// already, or, on the host's clock or for ever, the ones that come meanwhile
IMP(kernel32, SleepEx) {
  if (!(u32)ARG(1)) { imp_kernel32_Sleep(c); RET(0); return; }
  u32 ms = (u32)ARG(0);
  if (rt_calls_run(c)) { RET(0xC0); return; }
  if (!ms || (rt_clock_virtual() && ms != 0xFFFFFFFFu)) { imp_kernel32_Sleep(c); RET(rt_calls_run(c) ? 0xC0 : 0); return; }
  u64 never = rt_handle_new(rt_object_new(OBJ_EVENT)); u32 r = rt_wait_alertable(c, 1, &never, 0, ms); rt_handle_close(never);
  RET(r == 0xC0 ? r : 0);
}
IMP(kernel32, QueueUserAPC) {   // (function, thread, argument)
  Object *o = ARG(1) == PSEUDO_THREAD ? THREAD(c)->handle : rt_handle_get(ARG(1));
  if (!o || o->type != OBJ_THREAD) { SET_LAST_ERROR(6); RET(0); return; }
  int ok = rt_calls_queue(o, ARG(0), ARG(2)); if (!ok) SET_LAST_ERROR(31);   // ERROR_GEN_FAILURE
  RET(ok);
}
// SYSTEM_INFO: 48 bytes for a 64-bit guest, 36 for a 32-bit one (whose pointers and mask are 4 bytes: writing the
// 64-bit layout into a 32-bit caller's frame overwrote its saved EBP)
IMP(kernel32, GetSystemInfo) {
  u64 p = ARG(0); u32 cpus = PROCESSORS;
#if GUEST_BITS == 32
  memset((void *)GP(p), 0, 36);
  M16(p) = 0; M32(p + 4) = 4096; M32(p + 8) = 0x10000; M32(p + 12) = 0x7FFEFFFF;   // PROCESSOR_ARCHITECTURE_INTEL
  M32(p + 16) = cpus >= 32 ? 0xFFFFFFFFu : (1u << cpus) - 1; M32(p + 20) = cpus;
  M32(p + 24) = 586; M32(p + 28) = 65536; M16(p + 32) = 6;                         // PROCESSOR_INTEL_PENTIUM, level 6
#else
  memset((void *)GP(p), 0, 48);
  M16(p) = 9; M32(p + 4) = 4096; M64(p + 8) = 0x10000; M64(p + 16) = 0x7FFFFFFEFFFF;
  M64(p + 24) = (1ull << cpus) - 1; M32(p + 32) = cpus;
  M32(p + 36) = 8664; M32(p + 40) = 65536; M16(p + 44) = 6;
#endif
}
// PF_* numbers: 3 MMX, 6 XMMI, 10 XMMI64, 13 SSE3, 36 SSSE3, 37 SSE4_1, 38 SSE4_2, 39 AVX
IMP(kernel32, IsProcessorFeaturePresent) { // PF_*: 2 CMPXCHG8B, 3 MMX, 6 SSE, 8 RDTSC, 10 SSE2, 12 NX, 13 SSE3, 14 CMPXCHG16B, 36 SSSE3, 37 SSE4.1, 38 SSE4.2
  u32 f = (u32)ARG(0); unsigned have = rt_cpu_features;
  RET(f == 2 ? !!(have & CPU_CX8) : f == 3 ? !!(have & CPU_MMX) : f == 6 ? !!(have & CPU_SSE) : f == 8 ? !!(have & CPU_TSC) : f == 10 ? !!(have & CPU_SSE2) : f == 12 ? 1
    : f == 13 ? !!(have & CPU_SSE3) : f == 14 ? !!(have & CPU_CX16) : f == 36 ? !!(have & CPU_SSSE3) : f == 37 ? !!(have & CPU_SSE41) : f == 38 ? !!(have & CPU_SSE42) : 0);
}

// ---- errors ----
IMP(kernel32, GetLastError) { RET(M32(THREAD(c)->teb + TEB_LAST_ERROR)); }
IMP(kernel32, SetLastError) { SET_LAST_ERROR((u32)ARG(0)); }
IMP(kernel32, FormatMessageA) { SET_LAST_ERROR(317); RET(0); }
IMP(kernel32, FormatMessageW) { SET_LAST_ERROR(317); RET(0); }
// the filter asked when no frame takes an exception: kept, and called by a 32-bit app's dispatch (rt/windows-x86/seh32.c)
u64 rt_top_filter;
IMP(kernel32, SetUnhandledExceptionFilter) { u64 old = rt_top_filter; rt_top_filter = ARG(0); RET(old); }
IMP(kernel32, OutputDebugStringA) { rt_log("debug: %s", GSTR(ARG(0))); }
IMP(kernel32, OutputDebugStringW) { char *s = rt_narrow(GWSTR(ARG(0))); rt_log("debug: %s", s); free(s); }
IMP(kernel32, IsDebuggerPresent) { RET(0); }
IMP(kernel32, CheckRemoteDebuggerPresent) { if (!ARG(0) || !ARG(1)) { SET_LAST_ERROR(87); RET(0); return; } M32(ARG(1)) = 0; RET(1); } // (process, BOOL *)
// (RUNTIME_FUNCTION *, count, base): a table of unwind entries for code the app made or a MinGW image's own; the
// lifted code's exceptions are dispatched from the tables the lifter read, so the call only has to succeed (64-bit
// Windows' function; defined for both widths, as the table of imports by name lists it for both)
IMP(kernel32, RtlAddFunctionTable) { RET(1); }
// The last of an exception's handlers: on Windows the process ends (or a debugger is asked); here the run stops
// with what was raised, where.
IMP(kernel32, UnhandledExceptionFilter) { // (EXCEPTION_POINTERS*)
  u64 ep = ARG(0), rec = ep ? MP(ep) : 0;
  rt_fatal("unhandled exception 0x%08x at 0x%llx", rec ? M32(rec) : 0, rec ? (u64)MP(rec + (GUEST_BITS == 32 ? 12 : 16)) : 0);
}
IMP(kernel32, AreFileApisANSI) { RET(1); }
IMP(kernel32, GetNativeSystemInfo) { imp_kernel32_GetSystemInfo(c); }
IMP(kernel32, GetCurrentProcessorNumber) { RET(0); }
IMP(kernel32, FlushProcessWriteBuffers) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }

// ---- TLS ----
// As on Windows: 64 slots in the TEB (TlsSlots: a program's own code may read them there, through gs or fs) and 1,024
// more in a block of the thread's, made when the thread first sets one of them (TlsExpansionSlots points at it). A slot
// set free is 0 in every thread, so what is allocated there next starts at 0. rt_wait_lock guards the list of threads,
// which slots are taken, and the blocks' coming and going; a slot's value is its thread's own.
#define TLS_SLOTS (64 + 1024)
static u8 tls_used[TLS_SLOTS];
// where thread t keeps slot i of a table that starts in its TEB at `first` and goes on, after 64, in the block `more`
// points at; `count` slots in all. No block yet: 0, or with `make` a new one (0 when there is no memory for it)
static u64 slot_at(Thread *t, u32 i, u32 first, u32 more, u32 count, int make) {
  if (i < 64) return t->teb + first + PTR_SIZE * i;
  u64 block = MP(t->teb + more);
  if (!block && make && (block = rt_valloc((u64)(count - 64) * PTR_SIZE, 4096))) {   // (zeroed; only the thread itself makes it)
    pthread_mutex_lock(&rt_wait_lock); MP(t->teb + more) = block; pthread_mutex_unlock(&rt_wait_lock);
  }
  return block ? block + PTR_SIZE * (i - 64) : 0;
}
#define TLS_AT(t, i, make) slot_at(t, i, TEB_TLS_SLOTS, TEB_TLS_MORE, TLS_SLOTS, make)
IMP(kernel32, TlsAlloc) {
  pthread_mutex_lock(&rt_wait_lock);
  u32 i = 0; while (i < TLS_SLOTS && tls_used[i]) i++;
  if (i < TLS_SLOTS) { tls_used[i] = 1; u64 at = TLS_AT(THREAD(c), i, 0); if (at) MP(at) = 0; }   // (set by this thread while it was free: Windows clears that too)
  pthread_mutex_unlock(&rt_wait_lock);
  if (i < TLS_SLOTS) { RET(i); return; }
  static int told; if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) rt_log("TlsAlloc: refused, all %d slots are taken", TLS_SLOTS);
  SET_LAST_ERROR(259); RET(0xFFFFFFFF);   // ERROR_NO_MORE_ITEMS
}
IMP(kernel32, TlsFree) {
  u32 i = (u32)ARG(0);
  pthread_mutex_lock(&rt_wait_lock);
  int ok = i < TLS_SLOTS && tls_used[i];
  if (ok) { tls_used[i] = 0; Thread *t; for (unsigned k = 0; (t = rt_thread_next(&k));) { u64 at = TLS_AT(t, i, 0); if (at) MP(at) = 0; } }
  pthread_mutex_unlock(&rt_wait_lock);
  if (!ok) SET_LAST_ERROR(87);
  RET(ok);
}
IMP(kernel32, TlsGetValue) {
  u32 i = (u32)ARG(0); u64 at = i < TLS_SLOTS ? TLS_AT(THREAD(c), i, 0) : 0;
  SET_LAST_ERROR(i < TLS_SLOTS ? 0 : 87); RET(at ? MP(at) : 0);
}
IMP(kernel32, TlsSetValue) {
  u32 i = (u32)ARG(0); u64 at = i < TLS_SLOTS ? TLS_AT(THREAD(c), i, 1) : 0;
  if (at) MP(at) = ARG(1); else SET_LAST_ERROR(i < TLS_SLOTS ? 8 : 87);
  RET(at != 0);
}

// ---- handles and waits ----
IMP(kernel32, CloseHandle) { rt_handle_close(ARG(0)); RET(1); }
IMP(kernel32, DuplicateHandle) {
  u64 h = ARG(1);
  Object *o = h == PSEUDO_THREAD ? THREAD(c)->handle : rt_handle_get(h);
  if (!o) { SET_LAST_ERROR(6); RET(0); return; }
  if (ARG(3)) MP(ARG(3)) = rt_handle_new(o);
  if (ARG(6) & 1) rt_handle_close(h); // DUPLICATE_CLOSE_SOURCE
  RET(1);
}
static Object *named_list[256]; static int named_count;
static Object *named_at(int type, const char *name) { for (int i = 0; i < named_count; i++) if (named_list[i]->type == type && !strcmp(named_list[i]->name, name)) return named_list[i]; return 0; }   // (with rt_wait_lock)
static Object *named_find(int type, const char *name) { pthread_mutex_lock(&rt_wait_lock); Object *o = named_at(type, name); pthread_mutex_unlock(&rt_wait_lock); return o; }
static Object *named(int type, const char *name, int *existed) {
  *existed = 0;
  if (!name || !*name) return rt_object_new(type);
  pthread_mutex_lock(&rt_wait_lock);
  Object *o = named_at(type, name);
  if (o) { *existed = 1; pthread_mutex_unlock(&rt_wait_lock); return o; }
  o = rt_object_new(type); strncpy(o->name, name, 63);
  if (named_count < 256) { named_list[named_count++] = o; o->refs++; }
  pthread_mutex_unlock(&rt_wait_lock);
  return o;
}
int rt_named_owned(const Thread *t) { for (int i = 0; i < named_count; i++) if (named_list[i]->type == OBJ_MUTEX && named_list[i]->owner == t) return 1; return 0; }   // a mutex with a name outlives its handles (rt_wait_lock held)
static void create_event(Cpu *c, const char *name) {
  int ex; Object *o = named(OBJ_EVENT, name, &ex);
  if (!ex) { o->manual = ARG(1) != 0; o->signaled = ARG(2) != 0; }
  SET_LAST_ERROR(ex ? 183 : 0);
  RET(rt_handle_new(o));
}
IMP(kernel32, CreateEventA) { create_event(c, ARG(3) ? GSTR(ARG(3)) : 0); }
IMP(kernel32, CreateEventW) { char *n = ARG(3) ? rt_narrow(GWSTR(ARG(3))) : 0; create_event(c, n); free(n); }
IMP(kernel32, CreateEventExW) { // (attributes, name, flags: 1 manual reset, 2 initially set, access)
  char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0; u32 fl = (u32)ARG(2); int ex; Object *o = named(OBJ_EVENT, n, &ex);
  if (!ex) { o->manual = fl & 1; o->signaled = (fl & 2) != 0; }
  SET_LAST_ERROR(ex ? 183 : 0); free(n); RET(rt_handle_new(o));
}
IMP(kernel32, CreateEventExA) { u32 fl = (u32)ARG(2); int ex; Object *o = named(OBJ_EVENT, ARG(1) ? GSTR(ARG(1)) : 0, &ex); if (!ex) { o->manual = fl & 1; o->signaled = (fl & 2) != 0; } SET_LAST_ERROR(ex ? 183 : 0); RET(rt_handle_new(o)); }
IMP(kernel32, GetLocaleInfoEx) { // (locale name, type, buffer, size): the invariant "C" answers the C++ runtime asks for
  // LOCALE_RETURN_NUMBER of the user's nation (LOCALE_IGEOID: the United States, 244): a DWORD in the buffer, two characters
  if (((u32)ARG(1) & 0x2000FFFFu) == 0x2000005Bu) {
    u32 n = (u32)ARG(3);
    if (!n) { RET(2); return; }
    if (n < 2) { SET_LAST_ERROR(122); RET(0); return; }
    M32(ARG(2)) = 244; RET(2); return;
  }
  u32 type = (u32)ARG(1) & 0xFFFF, n = (u32)ARG(3); const char *v = type == 0x0E ? "." : type == 0x0F ? "," : type == 0x10 ? "3;0" : type == 0x1004 ? "1252" : type == 0x0B ? "1252" : "";
  size_t k = strlen(v) + 1; if (!n) { RET(k); return; } if (n < k) { SET_LAST_ERROR(122); RET(0); return; }
  for (size_t i = 0; i < k; i++) M16(ARG(2) + 2 * i) = (u8)v[i]; RET(k);
}
// These take a handle's object with rt_wait_lock held and let go of it only when they are done with the object: another
// thread's CloseHandle, which needs the lock too, frees it before or after, never between. A number that can be no handle
// (rt_handle_never) has no object, and fails without the lock
IMP(kernel32, SetEvent) {
  if (rt_handle_never(ARG(0))) { RET(0); return; }
  pthread_mutex_lock(&rt_wait_lock); Object *o = rt_handle_get(ARG(0));
  if (o) { o->signaled = 1; rt_signal(); }
  pthread_mutex_unlock(&rt_wait_lock); RET(o != 0);
}
IMP(kernel32, ResetEvent) {
  if (rt_handle_never(ARG(0))) { RET(0); return; }
  pthread_mutex_lock(&rt_wait_lock); Object *o = rt_handle_get(ARG(0));
  if (o) o->signaled = 0;
  pthread_mutex_unlock(&rt_wait_lock); RET(o != 0);
}
IMP(kernel32, PulseEvent) {   // the threads that wait now, and nobody after them
  if (rt_handle_never(ARG(0))) { RET(0); return; }
  pthread_mutex_lock(&rt_wait_lock); Object *o = rt_handle_get(ARG(0));
  if (o) { o->signaled = 1; rt_signal(); o->signaled = 0; }
  pthread_mutex_unlock(&rt_wait_lock); RET(o != 0);
}
// (a maximum below 1, or a first count below 0 or over the maximum: ERROR_INVALID_PARAMETER and no semaphore, as on
// Windows. Rise of the Tomb Raider asks for a maximum of -1: its wait on no handle then fails at once, and it polls)
static void create_semaphore(Cpu *c, const char *name) {
  if ((s32)ARG(2) <= 0 || (s32)ARG(1) < 0 || (s32)ARG(1) > (s32)ARG(2)) { SET_LAST_ERROR(87); RET(0); return; }
  int ex; Object *o = named(OBJ_SEMAPHORE, name, &ex);
  if (!ex) { o->count = (s32)ARG(1); o->max = (s32)ARG(2); }
  SET_LAST_ERROR(ex ? 183 : 0);
  RET(rt_handle_new(o));
}
IMP(kernel32, CreateSemaphoreA) { create_semaphore(c, ARG(3) ? GSTR(ARG(3)) : 0); }
IMP(kernel32, CreateSemaphoreW) { char *n = ARG(3) ? rt_narrow(GWSTR(ARG(3))) : 0; create_semaphore(c, n); free(n); }
IMP(kernel32, CreateSemaphoreExA) { create_semaphore(c, ARG(3) ? GSTR(ARG(3)) : 0); }
IMP(kernel32, CreateSemaphoreExW) { char *n = ARG(3) ? rt_narrow(GWSTR(ARG(3))) : 0; create_semaphore(c, n); free(n); } // (attributes, count, max, name, flags, access)
IMP(kernel32, ReleaseSemaphore) {
  s32 n = (s32)ARG(1);
  if (rt_handle_never(ARG(0))) { SET_LAST_ERROR(6); RET(0); return; }
  pthread_mutex_lock(&rt_wait_lock); Object *o = rt_handle_get(ARG(0));
  if (!o || o->type != OBJ_SEMAPHORE) { pthread_mutex_unlock(&rt_wait_lock); SET_LAST_ERROR(6); RET(0); return; }
  if (o->count + n > o->max) { pthread_mutex_unlock(&rt_wait_lock); SET_LAST_ERROR(298); RET(0); return; }
  if (ARG(2)) M32(ARG(2)) = (u32)o->count;
  o->count += n; rt_signal(); pthread_mutex_unlock(&rt_wait_lock);
  RET(1);
}
static void create_mutex(Cpu *c, int owned, const char *name) {
  int ex; Object *o = named(OBJ_MUTEX, name, &ex);
  if (!ex && owned) { o->owner = THREAD(c); o->recursion = 1; }
  SET_LAST_ERROR(ex ? 183 : 0);
  RET(rt_handle_new(o));
}
IMP(kernel32, CreateMutexA) { create_mutex(c, ARG(1) != 0, ARG(2) ? GSTR(ARG(2)) : 0); }
IMP(kernel32, CreateMutexW) { char *n = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0; create_mutex(c, ARG(1) != 0, n); free(n); }
// (access, inherit, name): a mutex or an event made here by that name; ERROR_FILE_NOT_FOUND for none, as for another program's
// that does not run, ERROR_INVALID_PARAMETER without a name
static void open_named(Cpu *c, int type, const char *name) {
  if (!name) { SET_LAST_ERROR(87); RET(0); return; }
  Object *o = named_find(type, name); if (!o) { SET_LAST_ERROR(2); RET(0); return; }
  RET(rt_handle_new(o));
}
IMP(kernel32, OpenMutexA) { open_named(c, OBJ_MUTEX, ARG(2) ? GSTR(ARG(2)) : 0); }
IMP(kernel32, OpenMutexW) { char *n = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0; open_named(c, OBJ_MUTEX, n); free(n); }
IMP(kernel32, OpenEventA) { open_named(c, OBJ_EVENT, ARG(2) ? GSTR(ARG(2)) : 0); }
IMP(kernel32, OpenEventW) { char *n = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0; open_named(c, OBJ_EVENT, n); free(n); }
IMP(kernel32, ReleaseMutex) {
  if (rt_handle_never(ARG(0))) { SET_LAST_ERROR(288); RET(0); return; }
  pthread_mutex_lock(&rt_wait_lock); Object *o = rt_handle_get(ARG(0));
  if (!o || o->type != OBJ_MUTEX || o->owner != THREAD(c)) { pthread_mutex_unlock(&rt_wait_lock); SET_LAST_ERROR(288); RET(0); return; }
  if (--o->recursion == 0) { o->owner = 0; rt_signal(); }
  pthread_mutex_unlock(&rt_wait_lock);
  RET(1);
}
IMP(kernel32, WaitForSingleObject) { u64 h = ARG(0); RET(rt_wait(c, 1, &h, 0, (u32)ARG(1))); }
// An alertable wait ends as calls are queued to its thread, and makes them (rt_wait_alertable)
static u32 wait_ex(Cpu *c, u32 n, const u64 *hs, int all, u32 ms, int alert) { return (alert ? rt_wait_alertable : rt_wait)(c, n, hs, all, ms); }
IMP(kernel32, WaitForSingleObjectEx) { u64 h = ARG(0); RET(wait_ex(c, 1, &h, 0, (u32)ARG(1), (u32)ARG(2) != 0)); }
static void wait_many(Cpu *c, int alert) {   // (count, handles, all, ms)
  u32 n = (u32)ARG(0); u64 hs[64];
  for (u32 i = 0; i < n && i < 64; i++) hs[i] = MP(ARG(1) + PTR_SIZE * i);
  RET(wait_ex(c, n, hs, ARG(2) != 0, (u32)ARG(3), alert));
}
IMP(kernel32, WaitForMultipleObjectsEx) { wait_many(c, (u32)ARG(4) != 0); }
IMP(kernel32, WaitForMultipleObjects) { wait_many(c, 0); }
// (signal: an event, a semaphore or a mutex; wait for; ms, alertable): the first is signalled, let go by one or released, and then
// the thread waits for the second. WAIT_FAILED when the first cannot be
IMP(kernel32, SignalObjectAndWait) {
  pthread_mutex_lock(&rt_wait_lock); Object *o = rt_handle_get(ARG(0)); u32 e = !o || (o->type != OBJ_EVENT && o->type != OBJ_SEMAPHORE && o->type != OBJ_MUTEX) ? 6 : 0;
  if (!e && o->type == OBJ_SEMAPHORE) { if (o->count >= o->max) e = 298; else o->count++; }
  if (!e && o->type == OBJ_MUTEX) { if (o->owner != THREAD(c)) e = 288; else if (--o->recursion == 0) o->owner = 0; }
  if (!e && o->type == OBJ_EVENT) o->signaled = 1;
  if (!e) rt_signal();
  pthread_mutex_unlock(&rt_wait_lock);
  if (e) { SET_LAST_ERROR(e); RET(0xFFFFFFFFu); return; }
  u64 h = ARG(1); RET(wait_ex(c, 1, &h, 0, (u32)ARG(2), (u32)ARG(3) != 0));
}

// ---- waitable timers: an object no one signals, its time does (process.c: ready, rt_wait): the host's clock's, on a
// virtual clock that one's ----
static void create_timer(Cpu *c, const char *name, int manual) {   // (attributes, manual reset, name)
  int ex; Object *o = named(OBJ_TIMER, name, &ex);
  if (!ex) o->manual = manual;
  SET_LAST_ERROR(ex ? 183 : 0);   // ERROR_ALREADY_EXISTS
  RET(rt_handle_new(o));
}
IMP(kernel32, CreateWaitableTimerA) { create_timer(c, ARG(2) ? GSTR(ARG(2)) : 0, ARG(1) != 0); }
IMP(kernel32, CreateWaitableTimerW) { char *n = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0; create_timer(c, n, ARG(1) != 0); free(n); }
// (timer, LARGE_INTEGER *due, period in ms, completion routine, its argument, resume): a due time below zero is from
// now, in units of 100 ns; one of zero or more is a date (a FILETIME, UTC). The timer stops being signalled, and is
// signalled at that time, then every period if there is one. A completion routine would run as a call queued to
// this thread: it is not called, and said so once. `resume` wakes no computer here.
IMP(kernel32, SetWaitableTimer) {
  Object *o = rt_handle_get(ARG(0));
  if (!o || o->type != OBJ_TIMER) { SET_LAST_ERROR(6); RET(0); return; }
  if ((s32)ARG(2) < 0) { SET_LAST_ERROR(87); RET(0); return; }
  if (ARG(3)) { static int told; if (!told++) rt_log("SetWaitableTimer: a completion routine is not called"); }
  s64 d = (s64)M64(ARG(1)); u64 in = 0;   // from now, in microseconds
  if (d < 0) in = ((0 - (u64)d) + 9) / 10;
  else { u64 date = (u64)d / 10, now = rt_now_us() + 11644473600000000ull; if (date > now) in = date - now; }
  rt_timer_set(o, 1, in, 1000ull * (u32)ARG(2));
  SET_LAST_ERROR(0); RET(1);
}
// (timer): it is no longer set; whether it is signalled does not change
IMP(kernel32, CancelWaitableTimer) {
  Object *o = rt_handle_get(ARG(0));
  if (!o || o->type != OBJ_TIMER) { SET_LAST_ERROR(6); RET(0); return; }
  rt_timer_set(o, 0, 0, 0); RET(1);
}

// ---- critical sections: a recursive pthread mutex behind the guest's structure (40 bytes in 64-bit code, 24 in
// 32-bit), kept in its first pointer-sized field (DebugInfo), which needs no more than the pointer's alignment ----
#if GUEST_BITS == 32
typedef u32 CsCell;
#define CS_BYTES 24
#else
typedef u64 CsCell;
#define CS_BYTES 40
#endif
static pthread_mutex_t cs_init_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t *cs_mutex(u64 cs) {
  pthread_mutex_t *m = (pthread_mutex_t *)GP(__atomic_load_n((CsCell *)GP(cs), __ATOMIC_ACQUIRE));
  if (m) return m;
  pthread_mutex_lock(&cs_init_lock);
  m = (pthread_mutex_t *)GP(MP(cs));
  if (!m) {
    m = malloc(sizeof *m);
    pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(m, &a);
    __atomic_store_n((CsCell *)GP(cs), (CsCell)(uptr)m, __ATOMIC_RELEASE);
  }
  pthread_mutex_unlock(&cs_init_lock);
  return m;
}
IMP(kernel32, InitializeCriticalSection) { memset((void *)GP(ARG(0)), 0, CS_BYTES); cs_mutex(ARG(0)); }
// The spin count is kept in the structure's last field and changes nothing: a thread that waits sleeps
#define CS_SPIN(cs) (*(CsCell *)GP((cs) + CS_BYTES - sizeof(CsCell)))
IMP(kernel32, InitializeCriticalSectionAndSpinCount) { memset((void *)GP(ARG(0)), 0, CS_BYTES); CS_SPIN(ARG(0)) = (u32)ARG(1) & 0xFFFFFF; cs_mutex(ARG(0)); RET(1); }
IMP(kernel32, InitializeCriticalSectionEx) { memset((void *)GP(ARG(0)), 0, CS_BYTES); CS_SPIN(ARG(0)) = (u32)ARG(1) & 0xFFFFFF; cs_mutex(ARG(0)); RET(1); }
IMP(kernel32, SetCriticalSectionSpinCount) { RET((u32)__atomic_exchange_n(&CS_SPIN(ARG(0)), (CsCell)((u32)ARG(1) & 0xFFFFFF), __ATOMIC_RELAXED)); }   // (section, count): the count before
IMP(kernel32, DeleteCriticalSection) {
  pthread_mutex_t *m = (pthread_mutex_t *)GP(MP(ARG(0)));
  if (m) { pthread_mutex_destroy(m); free(m); MP(ARG(0)) = 0; }
}
// a virtual clock: a thread that blocks on a critical section counts as waiting (process.c) while another thread
// holds it. It waits on cs_cond and tries again at every leave, so that it is never counted with the section free
// (a leave between its first try and its wait let the clock move, once in some hundred frames of ezEngine)
static pthread_mutex_t cs_wait_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cs_cond = PTHREAD_COND_INITIALIZER;
static int cs_waiters;
static void cs_lock(pthread_mutex_t *m) {
  if (!rt_clock_virtual()) { pthread_mutex_lock(m); return; }
  if (!pthread_mutex_trylock(m)) return;
  ClockWait w = {0};
  __atomic_add_fetch(&cs_waiters, 1, __ATOMIC_SEQ_CST);
  pthread_mutex_lock(&cs_wait_lock);
  while (pthread_mutex_trylock(m)) rt_clock_wait(&w, &cs_wait_lock, &cs_cond, m, CLOCK_NEVER);
  rt_clock_wait_end(&w);
  pthread_mutex_unlock(&cs_wait_lock);
  __atomic_sub_fetch(&cs_waiters, 1, __ATOMIC_SEQ_CST);
}
static void cs_unlock(pthread_mutex_t *m) {
  pthread_mutex_unlock(m);
  if (!__atomic_load_n(&cs_waiters, __ATOMIC_SEQ_CST)) return;
  pthread_mutex_lock(&cs_wait_lock); rt_clock_release(m); pthread_cond_broadcast(&cs_cond); pthread_mutex_unlock(&cs_wait_lock);
}
IMP(kernel32, EnterCriticalSection) { cs_lock(cs_mutex(ARG(0))); }
IMP(kernel32, LeaveCriticalSection) { cs_unlock(cs_mutex(ARG(0))); }
IMP(kernel32, TryEnterCriticalSection) { RET(pthread_mutex_trylock(cs_mutex(ARG(0))) == 0); }

// ---- memory ----
// A region: what one VirtualAlloc reserved, with a bit a page (4 KiB) for committed, and one for a page decommitted
// since it was last zeroed. Its memory is all there from the start (rt_valloc: pages never touched cost nothing, so a
// reservation costs no memory); committing and decommitting only change the bits. A page committed again after a
// decommit is zeroed then, as Windows gives it back zero; wasm cannot hand pages back to the system, so a decommitted
// page that was written stays resident until it is committed again (zeroed: rt_zero_pages) or the region released
// and reused. Protection is one for the reservation and one for its commits (VirtualProtect is not kept).
typedef struct Region { u64 base, size; u32 protect, cprotect; u8 *committed, *dirty; struct Region *next; } Region;
static Region *regions;
static pthread_mutex_t region_lock = PTHREAD_MUTEX_INITIALIZER;
#define PAGE_BIT(m, i) (((m)[(i) >> 3] >> ((i) & 7)) & 1)
static Region *region_at(u64 a) { for (Region *r = regions; r; r = r->next) if (a >= r->base && a < r->base + r->size) return r; return 0; }
// commits [a, a + n) inside r (page-rounded); a page decommitted before is zeroed
static void region_commit(Region *r, u64 a, u64 n, u32 prot) {
  for (u64 i = (a - r->base) >> 12, e = (a + n - r->base + 4095) >> 12; i < e; i++) {
    if (PAGE_BIT(r->dirty, i)) { rt_zero_pages(r->base + (i << 12), 4096); r->dirty[i >> 3] &= (u8)~(1 << (i & 7)); }
    r->committed[i >> 3] |= (u8)(1 << (i & 7));
  }
  r->cprotect = prot;
}
static void region_decommit(Region *r, u64 a, u64 n) {
  for (u64 i = (a - r->base) >> 12, e = (a + n - r->base + 4095) >> 12; i < e; i++)
    if (PAGE_BIT(r->committed, i)) { r->committed[i >> 3] &= (u8)~(1 << (i & 7)); r->dirty[i >> 3] |= (u8)(1 << (i & 7)); }
}
IMP(kernel32, VirtualAlloc) {
  u64 addr = ARG(0), size = ARG(1); u32 type = (u32)ARG(2), prot = (u32)ARG(3);
  if (type & 0x20000000) { SET_LAST_ERROR(1314); RET(0); return; } // MEM_LARGE_PAGES
  if (!size) { SET_LAST_ERROR(87); RET(0); return; }
  if (addr) {
    pthread_mutex_lock(&region_lock);
    if (type & 0x2000) {   // MEM_RESERVE: a place of which any part is reserved already is refused (from its 64 KiB on: no region starts between)
      u64 at = addr & ~0xFFFFull; Region *r = regions; while (r && !(at < r->base + r->size && r->base < addr + size)) r = r->next;
      if (r) {
        pthread_mutex_unlock(&region_lock);
        if (rt_trace) rt_log("VirtualAlloc: 0x%llx (+0x%llx) refused, it is reserved already", (unsigned long long)addr, (unsigned long long)size);
        SET_LAST_ERROR(487); RET(0); return;   // ERROR_INVALID_ADDRESS
      }
    }
    // inside a reservation of ours: commit there (MEM_COMMIT), or nothing to do (MEM_RESET, ...)
    Region *r = region_at(addr);
    if (r && addr + size <= r->base + r->size) {
      u64 at = addr & ~4095ull;
      if (type & 0x1000) region_commit(r, at, addr + size - at, prot);
      pthread_mutex_unlock(&region_lock); RET(at); return;
    }
    pthread_mutex_unlock(&region_lock);
    if (rt_trace) rt_log("VirtualAlloc at a fixed address 0x%llx (+0x%llx): placed elsewhere", addr, size);
  }
  u64 p = rt_valloc(size, 65536);
  if (!p) { if (rt_trace) rt_log("VirtualAlloc: %llu bytes refused, with %llu MiB of memory (called from 0x%llx)", (unsigned long long)size, (unsigned long long)(rt_memory_end() >> 20), (unsigned long long)MP(R[RSP])); SET_LAST_ERROR(8); RET(0); return; }
  u64 pages = (size + 4095) >> 12;
  Region *r = malloc(sizeof *r); r->base = p; r->size = pages << 12; r->protect = r->cprotect = prot;
  r->committed = calloc(1, (pages + 7) >> 3); r->dirty = calloc(1, (pages + 7) >> 3);
  if (type & 0x1000) memset(r->committed, 0xFF, (pages + 7) >> 3); // MEM_COMMIT (alone, or with MEM_RESERVE)
  pthread_mutex_lock(&region_lock); r->next = regions; regions = r; pthread_mutex_unlock(&region_lock);
  RET(p);
}
// (address, size, type). MEM_RELEASE takes a region's first page and size 0, and gives all of the region back.
// MEM_DECOMMIT takes pages of one region, or its first page and size 0 for all of it. Anything else is refused as on
// Windows: no region there, or not its start where that is asked for, 487 (ERROR_INVALID_ADDRESS); a size that must be 0,
// or one that goes past the region's end, 87 (ERROR_INVALID_PARAMETER).
IMP(kernel32, VirtualFree) {
  u64 addr = ARG(0), size = ARG(1), at = addr & ~4095ull; u32 type = (u32)ARG(2), e = 0;
  // the console's graphics memory (rt/xbox-series/xmem.c) is no region: a block is released by its start, whatever the
  // size says. An address inside one releases and decommits nothing, and the answer is yes: XMemVirtualAlloc gives such
  // an address as if it had been taken by itself
  if ((type & 0x8000) && rt_gfx_free(addr)) { RET(1); return; }
  if ((type & 0xC000) && rt_gfx_inside(addr)) { RET(1); return; }
  if (type & 0x8000) { // MEM_RELEASE
    if (size) e = 87;
    else {
      pthread_mutex_lock(&region_lock);
      Region **pr = &regions; while (*pr && (*pr)->base != at) pr = &(*pr)->next;
      Region *r = *pr;
      if (r) { *pr = r->next; free(r->committed); free(r->dirty); free(r); rt_vfree(at); } else e = 487;
      pthread_mutex_unlock(&region_lock);
    }
  } else if (type & 0x4000) { // MEM_DECOMMIT
    pthread_mutex_lock(&region_lock);
    Region *r = region_at(at);
    if (!r || (!size && at != r->base)) e = 487;
    else if (size > r->base + r->size - addr) e = 87;
    else region_decommit(r, at, size ? addr + size - at : r->size);
    pthread_mutex_unlock(&region_lock);
  }
  if (e) {
    if (rt_trace) rt_log("VirtualFree: 0x%llx (+0x%llx), type 0x%x: refused, error %u", (unsigned long long)addr, (unsigned long long)size, type, e);
    SET_LAST_ERROR(e);
  }
  RET(!e);
}
IMP(kernel32, VirtualProtect) { if (ARG(3)) M32(ARG(3)) = 4; RET(1); }
IMP(kernel32, VirtualLock) { RET(1); }     // (address, bytes): no page of an app's memory is ever paged out
IMP(kernel32, VirtualUnlock) { RET(1); }
static void virtual_query(Cpu *c, u64 a, u64 out);
IMP(kernel32, VirtualQuery) { virtual_query(c, ARG(0), ARG(1)); }
IMP(kernel32, VirtualQueryEx) { virtual_query(c, ARG(1), ARG(2)); }   // (process, address, info, size): this process's
// MEMORY_BASIC_INFORMATION: base, allocation base, allocation protection, region size, state (MEM_COMMIT 0x1000,
// MEM_RESERVE 0x2000), protection (0 where reserved), type (MEM_PRIVATE); pointer-sized fields, so 28 bytes for a
// 32-bit app and 48 for a 64-bit one
static void put_mbi(u64 out, u64 base, u64 alloc, u32 aprot, u64 size, u32 state, u32 prot) {
#if GUEST_BITS == 32
  memset((void *)GP(out), 0, 28);
  M32(out) = (u32)base; M32(out + 4) = (u32)alloc; M32(out + 8) = aprot; M32(out + 12) = (u32)size; M32(out + 16) = state; M32(out + 20) = prot; M32(out + 24) = 0x20000;
#else
  memset((void *)GP(out), 0, 48);
  M64(out) = base; M64(out + 8) = alloc; M32(out + 16) = aprot; M64(out + 24) = size; M32(out + 32) = state; M32(out + 36) = prot; M32(out + 40) = 0x20000;
#endif
}
#if GUEST_BITS == 32
// A page of a lifted image, for a 32-bit app: MEM_IMAGE, the image's base, and the protection its section's flags
// give (the headers: read-only). Microsoft's C runtime asks before it trusts a __try's scope table
// (_ValidateEH3RN, in _except_handler3): the table must be in an image, in a section that is not writable.
// A 64-bit app is still told "private, read-write": no title was measured with another answer.
static int image_query(u64 a, u64 out) {
  const ModuleDef *m = rt_module_of(a);
  if (!m) return 0;
  u32 base = (u32)m->base, page = (u32)a & ~4095u, lo = base, hi = base + 0x1000, prot = 2, pe = M32(base + 0x3C);
  if (M16(base) == 0x5A4D && pe < 0xF00 && M32(base + pe) == 0x4550) {
    u32 n = M16(base + pe + 6), s = base + pe + 24 + M16(base + pe + 20);
    for (u32 i = 0; i < n && s + 40 * i + 40 <= base + 0x1000; i++) {
      u32 h = s + 40 * i, va = base + M32(h + 12), size = M32(h + 8) > M32(h + 16) ? M32(h + 8) : M32(h + 16), flags = M32(h + 36);
      if (page < va || page >= va + ((size + 4095) & ~4095u)) continue;
      lo = va; hi = va + ((size + 4095) & ~4095u);
      prot = flags & 0x80000000u ? (flags & 0x20000000u ? 0x40 : 4) : flags & 0x20000000u ? 0x20 : 2;
    }
  }
  if (page < lo || page >= hi) { lo = page; hi = page + 4096; }
  memset((void *)GP(out), 0, 28);
  M32(out) = page; M32(out + 4) = base; M32(out + 8) = 0x80; M32(out + 12) = hi - page; M32(out + 16) = 0x1000; M32(out + 20) = prot; M32(out + 24) = 0x1000000;
  return 1;
}
#endif
static void virtual_query(Cpu *c, u64 a, u64 out) {
  u32 n = GUEST_BITS == 32 ? 28 : 48;
  pthread_mutex_lock(&region_lock);
  Region *r = region_at(a);
  if (r) {   // the run of pages in the same state from a's page
    u64 i = (a - r->base) >> 12, j = i, pages = r->size >> 12; int on = PAGE_BIT(r->committed, i);
    while (j < pages && PAGE_BIT(r->committed, j) == on) j++;
    put_mbi(out, r->base + (i << 12), r->base, r->protect, (j - i) << 12, on ? 0x1000 : 0x2000, on ? r->cprotect : 0);
    pthread_mutex_unlock(&region_lock); RET(n); return;
  }
  pthread_mutex_unlock(&region_lock);
#if GUEST_BITS == 32
  if (image_query(a, out)) { RET(n); return; }
#endif
  put_mbi(out, a & ~4095ull, a & ~4095ull, 4, 4096, 0x1000, 4);
  RET(n);
}
IMP(kernel32, GetProcessHeap) { RET(0x7000); }
// What a block the app did not ask to be zeroed holds. Windows hands back a small block with whatever was there
// before (only a big one, from fresh pages, is zero), and an app can depend on that by accident: Narbacular
// Drop's player, as it starts a level, attaches the camera to itself only if a pointer it sets a few lines later
// is already non-zero (0x41d9cb tests [this+0x1e4], 0x41da5e sets it), and without the camera the level's first
// frame reads through a stale index. Here the heap is the runtime's malloc, whose leftovers depend on the runtime
// and the host as much as on the app, so a recipe can ask for small blocks filled with one byte instead
// ([quirks] heap_fill = 0xCD: the same on every host, and non-zero as the game's runs under Wine show it found there).
static void heap_fresh(void *p, u64 from, u64 to) {
  if (p && to > from && rt_heap_fill >= 0) memset((u8 *)p + from, to >= 0x7F000 ? 0 : rt_heap_fill, to - from);   // 0x7F000: above it Windows' heap allocates fresh pages
}
// The size a block was asked for: what Windows' HeapSize answers (malloc_usable_size is rounded up). An app's
// CRT grows its atexit table when HeapSize says the table is full, so a larger answer changes its calls. Kept
// beside the heap, by address (open addressing; a freed entry becomes a tombstone), so blocks stay as malloc
// lays them out.
// A 64-bit app's are in 64 parts by address, each with its lock: with one lock its threads waited for each other at
// every block (docs/memory.md#small-blocks-of-a-64-bit-app). A 32-bit app's are in one, which holds still for a walk.
enum { ASKED_PARTS = GUEST_BITS == 32 ? 1 : 64 };
typedef struct { _Alignas(64) pthread_mutex_t lock; uptr *key; u64 *size; u32 cap, used; } Asked;
static Asked asked_part[ASKED_PARTS];
static u64 asked_now, asked_most, asked_blocks;   // (atomic; rt_memory_census) the bytes asked for of blocks not freed, the most, the blocks
#define ASKED_GONE ((uptr)1)
#define ASKED_MOVES (1ull << 63)   // in a size: GlobalAlloc's GMEM_MOVEABLE block
#define ASKED_BYTES(t, j) ((t)->size[j] & ~ASKED_MOVES)
#define ASKED_HASH(p) ((u64)(p) * 0x9E3779B97F4A7C15ull)
static Asked *asked_of(uptr p) { return &asked_part[ASKED_PARTS == 1 ? 0 : ASKED_HASH(p) >> 58]; }
static u32 asked_slot(const Asked *t, uptr p) { return (u32)(ASKED_HASH(p) >> 32) & (t->cap - 1); }
static u32 asked_find(const Asked *t, uptr p) {   // (t's lock is held) its place, ~0: none
  if (t->cap && p) for (u32 j = asked_slot(t, p); t->key[j]; j = (j + 1) & (t->cap - 1)) if (t->key[j] == p) return j;
  return ~0u;
}
static void asked_count(s64 bytes, s64 blocks) {
  u64 now = __atomic_add_fetch(&asked_now, bytes, __ATOMIC_RELAXED), most = __atomic_load_n(&asked_most, __ATOMIC_RELAXED);
  if (blocks) __atomic_fetch_add(&asked_blocks, blocks, __ATOMIC_RELAXED);
  while (bytes > 0 && now > most && !__atomic_compare_exchange_n(&asked_most, &most, now, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}
static void asked_put_locked(Asked *t, uptr p, u64 n) {
  if ((t->used + 1) * 2 > t->cap) {   // grow (tombstones dropped)
    uptr *ok = t->key; u64 *os = t->size; u32 oc = t->cap;
    t->cap = oc ? oc * 2 : 4096 / ASKED_PARTS; t->key = calloc(t->cap, sizeof *t->key); t->size = malloc(t->cap * sizeof *t->size); t->used = 0;
    for (u32 i = 0; i < oc; i++) if (ok[i] > ASKED_GONE) { u32 j = asked_slot(t, ok[i]); while (t->key[j]) j = (j + 1) & (t->cap - 1); t->key[j] = ok[i]; t->size[j] = os[i]; t->used++; }
    free(ok); free(os);
  }
  u32 j = asked_slot(t, p), tomb = ~0u;
  for (; t->key[j]; j = (j + 1) & (t->cap - 1)) {
    if (t->key[j] == p) { asked_count((s64)(n & ~ASKED_MOVES) - (s64)ASKED_BYTES(t, j), 0); t->size[j] = n; return; }
    if (t->key[j] == ASKED_GONE && tomb == ~0u) tomb = j;
  }
  if (tomb != ~0u) j = tomb; else t->used++;
  t->key[j] = p; t->size[j] = n; asked_count(n & ~ASKED_MOVES, 1);
}
static void asked_drop_locked(Asked *t, uptr p) {
  u32 j = asked_find(t, p); if (j != ~0u) { t->key[j] = ASKED_GONE; asked_count(-(s64)ASKED_BYTES(t, j), -1); }
}
static void asked_put(void *p, u64 n) { if (!p) return; Asked *t = asked_of((uptr)p); pthread_mutex_lock(&t->lock); asked_put_locked(t, (uptr)p, n); pthread_mutex_unlock(&t->lock); }
static void asked_drop(void *p) { Asked *t = asked_of((uptr)p); pthread_mutex_lock(&t->lock); asked_drop_locked(t, (uptr)p); pthread_mutex_unlock(&t->lock); }
static u64 asked_note(void *p) {   // a block the heap functions did not hand out: its usable size
  u64 n = p ? malloc_usable_size(p) : 0; Asked *t = asked_of((uptr)p);
  pthread_mutex_lock(&t->lock); u32 j = asked_find(t, (uptr)p); if (j != ~0u) n = t->size[j]; pthread_mutex_unlock(&t->lock);
  return n;
}
// realloc, or with `stay` the block where it is, and its note. The lock of the old block's part is held over it: once realloc
// has given that block back, another thread can be handed its address, and must not note a size there before the old one
// is forgotten, or it is that thread's that is forgotten. (Not forgotten first, as HeapFree does: a block that grows in its
// place keeps its note where it is, and a refused one its old size)
static u8 *asked_realloc(void *old, u64 n, u64 moves, int stay) {
  Asked *t = asked_of((uptr)old);
  pthread_mutex_lock(&t->lock);
  u8 *p = stay ? old : realloc(old, n ? n : 1); int here = p && asked_of((uptr)p) == t;
  if (p && p != (u8 *)old) asked_drop_locked(t, (uptr)old);
  if (here) asked_put_locked(t, (uptr)p, n | moves);
  pthread_mutex_unlock(&t->lock);
  if (p && !here) asked_put(p, n | moves);   // (the block is this thread's: nobody else notes it)
  return p;
}
#if GUEST_BITS == 64
// The app's small blocks: malloc's own, but a block that is freed stays with the thread for its next one of that size, and
// goes on to the other threads 32 at a time. malloc has one lock for the process, and a program whose threads make and
// free many small blocks waited for it. (Not for a 32-bit app, whose blocks stay where malloc lays them out)
// A class: the blocks whose chunk (malloc_usable_size and the word before it) is at least 16 times it, up to 1 KiB
typedef struct SmallBlock { struct SmallBlock *next, *batch; } SmallBlock;   // (in the freed block; batch: the store's next 32)
enum { SMALL_CLASSES = 65, SMALL_BATCH = 32, SMALL_KEPT = 1 << 20 };   // (kept: a class's bytes in the store at most)
#define SMALL_LEAST ((sizeof(SmallBlock) + sizeof(size_t) + 15) / 16)
static __thread struct { SmallBlock *now, *full; u32 n; } small_mine[SMALL_CLASSES];   // now: n of them; full: 32 or none
static struct { _Alignas(64) pthread_mutex_t lock; SmallBlock *batches; u32 n; } small_store[SMALL_CLASSES];
static __thread int small_known; static pthread_key_t small_key; static pthread_once_t small_once = PTHREAD_ONCE_INIT;
static void small_free(SmallBlock *b) { while (b) { SmallBlock *n = b->next; free(b); b = n; } }
static void small_put(u32 k, SmallBlock *b) {   // 32 blocks to the store, or to malloc when it has enough
  pthread_mutex_lock(&small_store[k].lock);
  int room = (small_store[k].n + 1) * SMALL_BATCH * 16 * k <= SMALL_KEPT;
  if (room) { b->batch = small_store[k].batches; small_store[k].batches = b; small_store[k].n++; }
  pthread_mutex_unlock(&small_store[k].lock);
  if (!room) small_free(b);
}
static void small_end(void *x) {   // the thread ends: what it kept
  (void)x; small_known = 0;
  for (u32 k = 0; k < SMALL_CLASSES; k++) {
    if (small_mine[k].full) small_put(k, small_mine[k].full);
    small_free(small_mine[k].now); small_mine[k].now = small_mine[k].full = 0; small_mine[k].n = 0;
  }
}
static void small_start(void) { pthread_key_create(&small_key, small_end); }
static void *heap_take(u64 n, int zero) {
  if (!n) n = 1;
  u64 k = (n + sizeof(size_t) + 15) / 16; if (k < SMALL_LEAST) k = SMALL_LEAST;
  if (k < SMALL_CLASSES) {
    SmallBlock *b = small_mine[k].now;
    if (!b) {
      if ((b = small_mine[k].full)) small_mine[k].full = 0;
      else if (__atomic_load_n(&small_store[k].batches, __ATOMIC_RELAXED)) {
        pthread_mutex_lock(&small_store[k].lock);
        if ((b = small_store[k].batches)) { small_store[k].batches = b->batch; small_store[k].n--; }
        pthread_mutex_unlock(&small_store[k].lock);
      }
      if (b) small_mine[k].n = SMALL_BATCH;
    }
    if (b) { small_mine[k].now = b->next; small_mine[k].n--; if (zero) memset(b, 0, n); return b; }
  }
  return zero ? calloc(1, n) : malloc(n);
}
static void heap_give(void *p) {
  if (!p) return;
  u64 k = (malloc_usable_size(p) + sizeof(size_t)) / 16;
  if (k < SMALL_LEAST || k >= SMALL_CLASSES) { free(p); return; }
  if (!small_known) { small_known = 1; pthread_once(&small_once, small_start); pthread_setspecific(small_key, small_mine); }
  if (small_mine[k].n == SMALL_BATCH) {
    if (small_mine[k].full) small_put((u32)k, small_mine[k].full);
    small_mine[k].full = small_mine[k].now; small_mine[k].now = 0; small_mine[k].n = 0;
  }
  SmallBlock *b = p; b->next = small_mine[k].now; small_mine[k].now = b; small_mine[k].n++;
}
#else
static void *heap_take(u64 n, int zero) { return zero ? calloc(1, n ? n : 1) : malloc(n ? n : 1); }
static void heap_give(void *p) { free(p); }
#endif
static u64 asked_size(void *p) { return asked_note(p) & ~ASKED_MOVES; }
IMP(kernel32, HeapAlloc) { u64 n = ARG(2); void *p = heap_take(n, (ARG(1) & 8) != 0);
  if (!p) {   // said: an app's own "out of memory" comes far from its cause
    rt_log("HeapAlloc: %llu bytes refused, with %llu MiB of memory (called from 0x%llx)", (unsigned long long)n, (unsigned long long)(rt_memory_end() >> 20), (unsigned long long)MP(R[RSP]));
    SET_LAST_ERROR(8); RET(0); return;   // ERROR_NOT_ENOUGH_MEMORY
  }
  if (!(ARG(1) & 8)) heap_fresh(p, 0, n); asked_put(p, n); RET((uptr)p); }
// The global heap of 16-bit Windows: a handle is the block itself (GMEM_MOVEABLE blocks never move), locked or not
IMP(kernel32, GlobalAlloc) { u64 n = ARG(1); void *p = (ARG(0) & 0x40) ? calloc(1, n ? n : 1) : malloc(n ? n : 1); if (!(ARG(0) & 0x40)) heap_fresh(p, 0, n); asked_put(p, n | (ARG(0) & 2 ? ASKED_MOVES : 0)); RET((uptr)p); }
IMP(kernel32, GlobalFree) { void *p = (void *)GP(ARG(0)); asked_drop(p); free(p); RET(0); }
IMP(kernel32, GlobalLock) { RET(ARG(0)); }
IMP(kernel32, GlobalUnlock) { SET_LAST_ERROR(0); RET(0); }
IMP(kernel32, GlobalHandle) { RET(ARG(0)); }
IMP(kernel32, GlobalSize) { RET(ARG(0) ? asked_size((void *)GP(ARG(0))) : 0); }
IMP(kernel32, HeapFree) { void *p = (void *)GP(ARG(2)); asked_drop(p); heap_give(p); RET(1); }
IMP(kernel32, HeapReAlloc) { // (heap, flags, block, size): a grown block's new bytes are zero with HEAP_ZERO_MEMORY (8)
  void *old = (void *)GP(ARG(2)); u64 n = ARG(3), had = asked_size(old), room = old ? malloc_usable_size(old) : 0;
  if (ARG(1) & 0x10) { if (n > room) { RET(0); return; } }   // HEAP_REALLOC_IN_PLACE_ONLY: it fits in the block or fails
  int stay = (ARG(1) & 0x10) != 0; u8 *p = 0;
#if GUEST_BITS == 64
  // (without malloc's lock: a block that has the room and is not left more than half empty stays, a small one is taken as HeapAlloc's)
  if (old && n <= room && (room <= 64 || n >= room / 2)) stay = 1;
  else if (old && !stay && n <= 1000 && had <= n) { if ((p = heap_take(n, 0))) { memcpy(p, old, had); asked_drop(old); heap_give(old); asked_put(p, n); } }
#endif
  if (!p) p = asked_realloc(old, n, 0, stay);
  if (p && n > had) { if (ARG(1) & 8) memset(p + had, 0, n - had); else heap_fresh(p, had, n); }
  RET((uptr)p);
}
IMP(kernel32, HeapSize) { RET(asked_size((void *)GP(ARG(2)))); }
// GlobalReAlloc and LocalReAlloc (block, size, flags): a handle is the block, so a block that moves is a new handle.
// It may move with GMEM_MOVEABLE (2), or when GlobalAlloc was told so; else it grows only where it is, as a fixed
// block does on Windows. GMEM_ZEROINIT (0x40) zeroes the new bytes; GMEM_MODIFY (0x80) changes only the block's flags,
// which are not kept. (MFC grows its thread-local slots' table so: LocalReAlloc(table, size, LMEM_MOVEABLE))
IMP(kernel32, GlobalReAlloc) {
  void *old = (void *)GP(ARG(0)); u64 n = ARG(1); u32 flags = (u32)ARG(2);
  if (!old) { SET_LAST_ERROR(6); RET(0); return; }   // ERROR_INVALID_HANDLE
  if (flags & 0x80) { RET(ARG(0)); return; }
  u64 note = asked_note(old), moves = note & ASKED_MOVES, had = note & ~ASKED_MOVES;
  if (!(flags & 2) && !moves && n > malloc_usable_size(old)) { SET_LAST_ERROR(8); RET(0); return; }   // ERROR_NOT_ENOUGH_MEMORY: it does not fit where it is
  u8 *p = asked_realloc(old, n, moves, !((flags & 2) || moves));
  if (!p) { SET_LAST_ERROR(8); RET(0); return; }
  if (n > had) { if (flags & 0x40) memset(p + had, 0, n - had); else heap_fresh(p, had, n); }
  RET((uptr)p);
}
// The local heap's blocks have no note of the size asked for: it would be a lock and a place in the table for each,
// and the table's growth moves an app's later blocks. LocalSize answers the block's usable size (Windows' may be
// larger than what was asked too), and the bytes past the size asked are zero, so that a block grown with
// LMEM_ZEROINIT has no old byte in them. Without LMEM_MOVEABLE a block is taken for a fixed one.
static void *local_block(u8 *p, u64 n) { if (p) memset(p + n, 0, malloc_usable_size(p) - n); return p; }
IMP(kernel32, LocalReAlloc) {
  void *old = (void *)GP(ARG(0)); u64 n = ARG(1), had = old ? malloc_usable_size(old) : 0; u32 flags = (u32)ARG(2);
  if (!old) { SET_LAST_ERROR(6); RET(0); return; }
  if (flags & 0x80) { RET(ARG(0)); return; }
  u8 *p = (flags & 2) ? realloc(old, n ? n : 1) : n <= had ? old : 0;
  if (!p) { SET_LAST_ERROR(8); RET(0); return; }
  if (n > had) { if (flags & 0x40) memset(p + had, 0, n - had); else heap_fresh(p, had, n); }
  RET((uptr)local_block(p, n));
}
IMP(kernel32, LocalAlloc) { u64 n = ARG(1); RET((uptr)local_block((ARG(0) & 0x40) ? calloc(1, n ? n : 1) : malloc(n ? n : 1), n)); }
IMP(kernel32, LocalSize) { RET(ARG(0) ? malloc_usable_size((void *)GP(ARG(0))) : 0); }
IMP(kernel32, LocalFree) { free((void *)GP(ARG(0))); RET(0); }

// file mappings without files: shared memory inside the process
// (file or INVALID_HANDLE_VALUE, security, protection, size high, size low, name). A file's mapping is a copy of its
// bytes, made now: what readers of a mapped file see (writes through the view do not reach the file). But a large file
// mapped to be read, or to be written in copies of a view's own, is not copied: the mapping holds the file, and each view
// reads its own part of it. (Strife maps its archive of 1.8 GB and looks at it a part at a time, as a 32-bit program must.)
// A mapping with a name is copied too: it is kept for good (named), and would keep its file from being deleted or emptied.
// A smaller one is copied as ever: its bytes are a block of a 32-bit app's heap, whose place later blocks depend on
#define MAPPED_IN_PARTS (64ull << 20)
static u64 mapped_now, mappings_now;   // (rt_memory_census) the file mappings' bytes, the mappings
static void create_mapping(Cpu *c, const char *name) {
  u64 fh = ARG(0), size = (ARG(3) << 32) | (u32)ARG(4);
  VFile *vf = 0; Object *file = 0;
  if (fh != PSEUDO_PROCESS) {   // INVALID_HANDLE_VALUE: the pagefile, at the guest's width
    file = rt_handle_hold(fh);   // (until its bytes are read)
    if (!file || file->type != OBJ_FILE || !file->vf) { if (file) rt_object_release(file); SET_LAST_ERROR(6); RET(0); return; }
    vf = file->vf; if (!size) size = vfs_size(vf);
    if (!size) { rt_object_release(file); SET_LAST_ERROR(1006); RET(0); return; }   // ERROR_FILE_INVALID: an empty file cannot be mapped
  }
  int ex; Object *o = named(OBJ_MAPPING, name, &ex); u32 how = (u32)ARG(2);
  // (PAGE_READONLY, _WRITECOPY and the two that may be run as well; SEC_IMAGE is no plain copy of the file)
  if (!ex && !(name && *name) && vf && size >= MAPPED_IN_PARTS && size <= vfs_size(vf) && (how & 0xAA) && !(how & 0x1000000)) { o->size = size; o->vf = vfs_map(vf); o->manual = (how & 0x22) != 0; o->file = file; file = 0; }
  else if (!ex) {
    o->size = size; o->view = rt_valloc(o->size, 65536);
    if (o->view) { pthread_mutex_lock(&rt_wait_lock); mapped_now += size; mappings_now++; pthread_mutex_unlock(&rt_wait_lock); }
    if (vf && o->view) { u64 *pos = vfs_pos(vf), keep = *pos; u64 n = vfs_size(vf); vfs_read_at(vf, 0, (void *)GP(o->view), n < size ? n : size); *pos = keep; }
  }
  if (file) rt_object_release(file);
  SET_LAST_ERROR(ex ? 183 : 0);
  RET(o->view || o->file ? rt_handle_new(o) : 0);
}
IMP(kernel32, CreateFileMappingA) { create_mapping(c, ARG(5) ? GSTR(ARG(5)) : 0); }
IMP(kernel32, CreateFileMappingW) { char *n = ARG(5) ? rt_narrow(GWSTR(ARG(5))) : 0; create_mapping(c, n); free(n); }
static void open_mapping(Cpu *c, const char *name) {
  int ex; Object *o = named(OBJ_MAPPING, name, &ex);
  if (!ex) { SET_LAST_ERROR(2); RET(0); return; }
  RET(rt_handle_new(o));
}
IMP(kernel32, OpenFileMappingA) { open_mapping(c, GSTR(ARG(2))); }
IMP(kernel32, OpenFileMappingW) { char *n = rt_narrow(GWSTR(ARG(2))); open_mapping(c, n); free(n); }
// A mapping lives while a handle or a view holds it: a view stays valid after the mapping's handle is closed, until
// UnmapViewOfFile. Then its bytes go too. (Tag maps every texture file it loads, dozens of times a second; when the
// bytes were never freed, it grew by about 100 KB a frame and failed at 2 GiB after five minutes of play.)
// pages, from: of a view that read its part of a large file, how many pages, and from which 64 KiB on (VIEW_ALONE: it may be
// written in, and is no other view's); else 0. (No larger: the block's class would be another)
#define VIEW_ALONE (~0u)
typedef struct View { u64 at; Object *o; struct View *next; u32 pages, from; } View;
static View *views;   // under rt_wait_lock
void rt_mapping_free(Object *o) { if (o->view) { rt_vfree(o->view); mapped_now -= o->size; mappings_now--; } if (o->file) { vfs_unmap(o->vf); rt_object_drop(o->file); } free(o); }
void rt_memory_census(RtMemCensus *m) {
  memset(m, 0, sizeof *m);
  m->heap = __atomic_load_n(&asked_now, __ATOMIC_RELAXED); m->heap_most = __atomic_load_n(&asked_most, __ATOMIC_RELAXED); m->heap_blocks = __atomic_load_n(&asked_blocks, __ATOMIC_RELAXED);
  pthread_mutex_lock(&region_lock);
  for (Region *r = regions; r; r = r->next) {
    m->regions++; m->reserved += r->size;
    u64 n = r->size >> 12, i = 0;   // (a bit a page: eight bytes at a time, a 64-bit app reserves gigabytes)
    for (; i + 64 <= n; i += 64) { u64 bits; memcpy(&bits, r->committed + (i >> 3), 8); m->committed += 4096ull * (u64)__builtin_popcountll(bits); }
    for (; i < n; i++) if (PAGE_BIT(r->committed, i)) m->committed += 4096;
  }
  pthread_mutex_unlock(&region_lock);
  pthread_mutex_lock(&rt_wait_lock); m->mappings = mappings_now; m->mapped = mapped_now; pthread_mutex_unlock(&rt_wait_lock);
}
// What fills the module's memory (SW_D3D11_STATS): the space below the images, the images, the runtime's data, and
// malloc's heap, read by walking its chunks (dlmalloc: a chunk's size and flags are the word before its block; 2: in
// use): the app's blocks (the heap functions'), the runtime's own, the free ones, and the sizes that hold the most.
// Nothing is counted between two reports. Other threads go on meanwhile, so a walk may stop early: it says so.
// (A 32-bit app's only: a 64-bit one's regions come between the heap's parts, rt/core.c.)
#if GUEST_BITS == 32
typedef struct { u32 size, n; } SizeSum;
static int by_bytes(const void *a, const void *b) { const SizeSum *x = a, *y = b; u64 p = (u64)x->size * x->n, q = (u64)y->size * y->n; return p < q ? 1 : p > q ? -1 : 0; }
static void size_add(SizeSum *t, u32 cap, u32 *n, u32 size) {
  for (u32 i = 0; i < *n; i++) if (t[i].size == size) { t[i].n++; return; }
  if (*n < cap) t[(*n)++] = (SizeSum){size, 1};
}
static void sizes_text(char *out, u32 room, SizeSum *t, u32 n) {
  qsort(t, n, sizeof *t, by_bytes); out[0] = 0;
  for (u32 i = 0, k = 0; i < n && i < 12 && k < room - 40; i++) k += snprintf(out + k, room - k, "%s%u x %.0f KiB", i ? ", " : "", t[i].n, t[i].size / 1024.0);
}
enum { WALK_SIZES = 512 };
static struct { u64 use[2][5], blocks[2][5], free, free_n, free_most; u32 nsum[2], stopped; SizeSum sums[2][WALK_SIZES]; } walk;   // [0]: the app's, [1]: the runtime's; by size (walk_limit)
static const u32 walk_limit[5] = {256, 4096, 65536, 1048576, ~0u};
static void walk_chunks(u32 at, u32 end) {   // the chunks from the start of malloc's range `at` (under the notes' lock)
  for (at = ((at + 23) & ~15u) - 8; at < end && end - at >= 16;) {
    u32 head = *(volatile u32 *)(uptr)(at + 4), size = head & ~7u;
    if (!size && (head & 3) == 3) { at += 4; if (!((at + 4) & 0xFFFF)) at += 12; continue; }   // the fence at a segment's end, and the next segment's first chunk
    if (!size || size > end - at) { walk.stopped = 1; return; }
    if (!(head & 2)) { walk.free += size; walk.free_n++; if (size > walk.free_most) walk.free_most = size; at += size; continue; }
    uptr p = at + 8; u32 k = 0; int own = asked_find(asked_part, p) == ~0u;
    while (size > walk_limit[k]) k++;
    walk.use[own][k] += size; walk.blocks[own][k]++; if (size >= 16384) size_add(walk.sums[own], WALK_SIZES, &walk.nsum[own], size);
    at += size;
  }
}
void rt_memory_report(void) {
  extern char __global_base, __stack_high, __heap_base; extern u32 rt_low_heap[3];
  u64 low = ~0ull, high = 0; u32 stack = (u32)(uptr)&__stack_high, data = (u32)(uptr)&__global_base, heap = (u32)(uptr)&__heap_base;
  for (unsigned k = 0; k < rt_module_count; k++) { const ModuleDef *d = &rt_modules[k]; if (d->base < low) low = d->base; if (d->base + d->size > high) high = d->base + d->size; }
  pthread_mutex_lock(&asked_part[0].lock);
  memset(&walk, 0, sizeof walk);
  u32 end = (u32)((uptr)sbrk(0) - 1) + 1;
  walk_chunks(rt_low_heap[0], rt_low_heap[1]); walk_chunks(heap, end ? end : ~0xFFFFu);
  u32 cap = asked_part[0].cap, taken = asked_part[0].used; u64 live = asked_blocks;
  pthread_mutex_unlock(&asked_part[0].lock);
  const double M = 1048576.0; u64 sum[2] = {0}, n[2] = {0}; char text[2][400], sizes[2][400];
  for (int o = 0; o < 2; o++) {
    for (u32 k = 0, j = 0; k < 5; k++) {
      static const char *const name[5] = {"to 256 bytes", "to 4 KiB", "to 64 KiB", "to 1 MiB", "above"};
      sum[o] += walk.use[o][k]; n[o] += walk.blocks[o][k];
      j += snprintf(text[o] + j, sizeof text[o] - j, "%s%s %.1f in %llu", k ? ", " : "", name[k], walk.use[o][k] / M, (unsigned long long)walk.blocks[o][k]);
    }
    sizes_text(sizes[o], sizeof sizes[o], walk.sums[o], walk.nsum[o]);
  }
  u32 used = rt_low_heap[1] - rt_low_heap[0];   // of the range below the images (process.c)
  rt_log("memory: %.1f MiB: the runtime's stack %.1f, below the images %.1f (%.1f of it malloc's), images %.1f, the runtime's data %.1f, above it malloc's %.1f; "
         "in malloc's: the app's blocks %.1f in %llu, the runtime's %.1f in %llu, free %.1f in %llu (the largest %.1f)%s; the table of the app's blocks: %u places, %u taken, %llu blocks",
         rt_memory_end() / 1048576.0, stack / M, low > stack && low < data ? (low - stack) / M : 0.0, used / M, (high - low) / M,
         (heap - data) / M, (end - heap) / M, sum[0] / M, (unsigned long long)n[0], sum[1] / M, (unsigned long long)n[1],
         walk.free / M, (unsigned long long)walk.free_n, walk.free_most / M, walk.stopped ? " (the walk stopped early)" : "", cap, taken, (unsigned long long)live);
  rt_log("memory: the app's blocks by size, MiB: %s; the sizes that hold the most: %s", text[0], sizes[0]);
  rt_log("memory: the runtime's blocks by size, MiB: %s; the sizes that hold the most: %s", text[1], sizes[1]);
}
#else
void rt_memory_report(void) {}
#endif
static void map_view(Cpu *c) {
  Object *o = rt_handle_hold(ARG(0));   // (the view's hold)
  if (!o || o->type != OBJ_MAPPING) { if (o) rt_object_release(o); RET(0); return; }
  u64 from = (ARG(2) << 32) | (u32)ARG(3), at = o->view + from, n = 0; int alike = 0;
  if (o->file) {   // a part of a large file: the pages that hold it, zeros after the file's end. Two views alike that are only read are one
    u32 e = from & 0xFFFF ? 1132 : from >= o->size || ARG(4) > o->size - from ? 5 : 0;   // ERROR_MAPPED_ALIGNMENT, ERROR_ACCESS_DENIED
    n = ((ARG(4) ? ARG(4) : o->size - from) + 4095) & ~4095ull;
    alike = o->manual && !((u32)ARG(1) & 3);   // (FILE_MAP_COPY 1, FILE_MAP_WRITE 2)
    if (!e && alike) {
      View *v = malloc(sizeof *v), *w; *v = (View){.o = o, .pages = (u32)(n >> 12), .from = (u32)(from >> 16)};
      pthread_mutex_lock(&rt_wait_lock);
      for (w = views; w && !(w->o == o && w->pages == v->pages && w->from == v->from); w = w->next) {}
      if (w) { at = v->at = w->at; v->next = views; views = v; }   // (v is another thread's to unmap from here on)
      pthread_mutex_unlock(&rt_wait_lock);
      if (w) { RET(at); return; }
      free(v);
    }
    if (!e && !(at = rt_valloc(n, 65536))) { e = 8; rt_log("MapViewOfFile: %llu bytes refused, with %llu MiB of memory", (unsigned long long)n, (unsigned long long)(rt_memory_end() >> 20)); }   // ERROR_NOT_ENOUGH_MEMORY
    if (!e) {
      u64 there = vfs_size(o->vf), want = from >= there ? 0 : n < there - from ? n : there - from;
      if (want && vfs_read_at(o->vf, from, (void *)GP(at), want) != (s64)want) { rt_vfree(at); e = 1117; }   // ERROR_IO_DEVICE
    }
    if (e) { rt_object_release(o); SET_LAST_ERROR(e); RET(0); return; }
  }
  View *v = malloc(sizeof *v); *v = (View){.at = at, .o = o, .pages = (u32)(n >> 12), .from = alike ? (u32)(from >> 16) : VIEW_ALONE};
  pthread_mutex_lock(&rt_wait_lock); v->next = views; views = v; if (n) { mapped_now += n; mappings_now++; } pthread_mutex_unlock(&rt_wait_lock);
  RET(at);
}
IMP(kernel32, MapViewOfFile) { map_view(c); }
// (mapping, access, offset high, offset low, size, address): a view at an address the app chooses is not made
IMP(kernel32, MapViewOfFileEx) { if (ARG(5)) { SET_LAST_ERROR(487); RET(0); return; } map_view(c); }
IMP(kernel32, UnmapViewOfFile) {
  pthread_mutex_lock(&rt_wait_lock);
  for (View **pv = &views; *pv; pv = &(*pv)->next) if ((*pv)->at == ARG(0)) {
    View *v = *pv; Object *o = v->o; *pv = v->next;
    View *w = v->pages ? views : 0; while (w && w->at != v->at) w = w->next;   // (another view of the same bytes)
    if (v->pages && !w) { rt_vfree(v->at); mapped_now -= 4096ull * v->pages; mappings_now--; }
    free(v);
    if (--o->refs == 0) rt_mapping_free(o);
    break;
  }
  pthread_mutex_unlock(&rt_wait_lock);
  RET(1);
}

// ---- time ----
// (the clock itself is clock.c)
#if GUEST_BITS == 32
// 32-bit apps: every clock is the app's clock
IMP(kernel32, QueryPerformanceCounter) { rt_clock_polled(); M64(ARG(0)) = rt_uptime_us(); RET(1); }
IMP(kernel32, QueryPerformanceFrequency) { M64(ARG(0)) = 1000000; RET(1); }
IMP(kernel32, GetTickCount) { rt_clock_polled(); RET((u32)(rt_uptime_us() / 1000)); }
IMP(kernel32, GetTickCount64) { RET64(rt_uptime_us() / 1000); }
static u64 filetime_now(void) { return rt_now_us() * 10 + 116444736000000000ull; }
#else
// 64-bit apps: the host's clocks, or the app's with SW_CLOCK (a Windows x64 desktop app's sessions) and with a
// recipe's [quirks] longest_frame (a held clock is one clock: every function reads the same)
#define rt_clock_virtual() (rt_clock_virtual() || rt_clock_held())
static u64 filetime_now(void) { if (rt_clock_virtual()) return rt_now_us() * 10 + 116444736000000000ull; struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (u64)t.tv_sec * 10000000 + (u64)t.tv_nsec / 100 + 116444736000000000ull; }
IMP(kernel32, QueryPerformanceCounter) { if (rt_clock_virtual()) { rt_clock_polled(); M64(ARG(0)) = rt_uptime_us(); } else M64(ARG(0)) = (u64)host_now_us(); RET(1); }
IMP(kernel32, QueryPerformanceFrequency) { M64(ARG(0)) = 1000000; RET(1); }
IMP(kernel32, GetTickCount) { if (rt_clock_virtual()) { rt_clock_polled(); RET((u32)(rt_uptime_us() / 1000)); } else RET((u32)(host_now_us() / 1000)); }
IMP(kernel32, GetTickCount64) { RET(rt_clock_virtual() ? rt_uptime_us() / 1000 : (u64)(host_now_us() / 1000)); }
#undef rt_clock_virtual
#endif
IMP(kernel32, CompareFileTime) { u64 a = M64(ARG(0)), b = M64(ARG(1)); RET(a < b ? (u64)-1 : a > b); }
IMP(kernel32, GetSystemTimeAsFileTime) { M64(ARG(0)) = filetime_now(); }
IMP(kernel32, GetSystemTimePreciseAsFileTime) { M64(ARG(0)) = filetime_now(); }
IMP(kernel32, GetSystemTimeAdjustment) { M32(ARG(0)) = 156250; M32(ARG(1)) = 156250; M32(ARG(2)) = 1; RET(1); }
IMP(kernel32, SetSystemTime) { SET_LAST_ERROR(1314); RET(0); }
static void put_systemtime(u64 ft, u64 out) {
  time_t s = (time_t)((ft - 116444736000000000ull) / 10000000); struct tm tm; gmtime_r(&s, &tm);
  M16(out) = tm.tm_year + 1900; M16(out + 2) = tm.tm_mon + 1; M16(out + 4) = tm.tm_wday; M16(out + 6) = tm.tm_mday;
  M16(out + 8) = tm.tm_hour; M16(out + 10) = tm.tm_min; M16(out + 12) = tm.tm_sec; M16(out + 14) = (ft / 10000) % 1000;
}
IMP(kernel32, GetSystemTime) { put_systemtime(filetime_now(), ARG(0)); }
IMP(kernel32, GetLocalTime) { put_systemtime(filetime_now() - (s64)rt_zone_bias_now() * 600000000, ARG(0)); }   // (the zone: rt/zone.c)
IMP(kernel32, FileTimeToSystemTime) {
  u64 ft = M64(ARG(0)), out = ARG(1);
  time_t s = (time_t)((ft - 116444736000000000ull) / 10000000); struct tm tm; gmtime_r(&s, &tm);
  M16(out) = tm.tm_year + 1900; M16(out + 2) = tm.tm_mon + 1; M16(out + 4) = tm.tm_wday; M16(out + 6) = tm.tm_mday;
  M16(out + 8) = tm.tm_hour; M16(out + 10) = tm.tm_min; M16(out + 12) = tm.tm_sec; M16(out + 14) = (ft / 10000) % 1000;
  RET(1);
}
static void cpu_times(u64 a, u64 b, u64 k, u64 u) {
  u64 now = filetime_now(), run = (u64)(host_now_us() * 10);
  if (a) M64(a) = now - run; if (b) M64(b) = 0; if (k) M64(k) = 0; if (u) M64(u) = run;
}
IMP(kernel32, GetProcessTimes) { cpu_times(ARG(1), ARG(2), ARG(3), ARG(4)); RET(1); }
IMP(kernel32, GetThreadTimes) { cpu_times(ARG(1), ARG(2), ARG(3), ARG(4)); RET(1); }

// ---- modules ----
// modules: lifted images are real modules (their base); system DLLs are pseudo handles whose functions
// GetProcAddress finds in the runtime's import table
#define GALAXY64 0x7FE30000ull
#define OPENGL32 0x7FD50000ull
#define HID 0x7FCC0000ull
__attribute__((weak)) void rt_galaxy64_loaded(const char *path);   // galaxy64.c: where the app has its Galaxy64.dll
static const struct { const char *name; u64 h; } system_modules[] = {
  {"kernel32", 0x7FF00000ull}, {"kernelbase", 0x7FF10000ull}, {"ntdll", 0x7FF20000ull}, {"kernelx", 0x7FF30000ull},
  {"xgameruntime", 0x7FF40000ull}, {"ucrtbase", 0x7FF50000ull}, {"msvcrt", 0x7FF60000ull},
  {"user32", 0x7FF70000ull}, {"advapi32", 0x7FF80000ull}, {"gameinput", 0x7FF90000ull}, {"xmem", 0x7FFA0000ull},
  {"d3d12_xs", 0x7FFB0000ull}, {"d3d12", 0x7FFC0000ull}, {"dxgi", 0x7FFD0000ull}, {"xg_xs", 0x7FFE0000ull}, {"xcrdapi", 0x7FFF0000ull},
  {"mfplat", 0x7FE00000ull}, {"d3dcompiler_47", 0x7FE10000ull}, {"xaudio2_9", 0x7FE20000ull},
  {"psapi", 0x7FE40000ull},   // (its functions are kernel32's K32 ones: process.c. SDL2 asks it where the program is)
#if GUEST_BITS == 32
  // the desktop's DLLs a title looks functions up in (rt/windows-x86/)
  {"gdi32", 0x7FD00000ull}, {"d3d9", 0x7FD10000ull}, {"dinput8", 0x7FD20000ull}, {"winmm", 0x7FD30000ull}, {"ddraw", 0x7FD40000ull}, {"opengl32", 0x7FD50000ull}, {"dsound", 0x7FD60000ull}, {"dinput", 0x7FD70000ull},
  // two DLLs a program loads to tell which DirectX is installed (the DirectX 9 SDK's GetDXVersion sample: d3d8 is
  // there from 8.0, dpnhpast from 8.1), and looks no function up in: Windows XP has them, so their names have handles
  {"d3d8", 0x7FD90000ull}, {"dpnhpast", 0x7FDA0000ull}, {"userenv", 0x7FDB0000ull},
  // the controllers a program looks for by name (SDL 2): XInput as the DirectX runtime installs it, and HID's, of which there is none
  {"xinput1_3", 0x7FDC0000ull}, {"hid", 0x7FDD0000ull},
  {"d3d11", 0x7FDE0000ull},   // (a library: module_handle)
  {"secur32", 0x7FDF0000ull},   // (rt/windows-x86/secur32.c: libcurl loads it by its whole path)
#else
  // the desktop's DLLs a 64-bit app looks functions up in (rt/windows/, rt/windows-x64/)
  {"gdi32", 0x7FD00000ull}, {"winmm", 0x7FD30000ull}, {"dsound", 0x7FD60000ull}, {"dbghelp", 0x7FD70000ull}, {"ws2_32", 0x7FD80000ull}, {"ole32", 0x7FD90000ull},
  {"shell32", 0x7FDA0000ull}, {"dwmapi", 0x7FDB0000ull}, {"d3d11", 0x7FDC0000ull}, {"vulkan-1", 0x7FDD0000ull}, {"version", 0x7FDE0000ull},
  {"libxess", 0x7FDF0000ull}, {"galaxy64", GALAXY64},   // (libraries: module_handle)
  {"xinput1_4", 0x7FCF0000ull}, {"xinput9_1_0", 0x7FCE0000ull}, {"secur32", 0x7FCD0000ull},
  {"opengl32", OPENGL32}, {"hid", HID},   // (module_handle)
#endif
  // API sets and console variants: the DLL behind them
  {"ntuser", 0x7FF70000ull}, {"minuser", 0x7FF70000ull}, {"advapi32legacy", 0x7FF80000ull}, {"api-ms-win-core", 0x7FF00000ull},
};
#if GUEST_BITS == 32
__attribute__((weak)) void imp_dinput_DirectInputCreateA(Cpu *c);   // the dinput8 library's, where the recipe names it
#endif
u64 rt_method_import(const char *dll, const char *name);   // process.c
static u64 module_handle(const char *n) {
  const ModuleDef *m = rt_module_named(n);
  if (m) return rt_module_loaded(m) ? m->base : 0;   // an on-demand DLL has no handle until LoadLibrary loads it
#if GUEST_BITS == 64
  // libxess.dll (rt/windows-x64/xess.c) is there for an app whose recipe names the library `xess`, and for no other; and
  // Intel's "libxess_fg.dll" and "libxess_dx11.dll" are other DLLs. GOG Galaxy's galaxy64.dll (rt/windows-x64/galaxy64.c) the
  // same way, with the library `galaxy`: a wrapper over several stores loads it by its path, or imports it at the first call
  const char *file = n; for (const char *s = n; *s; s++) if (*s == '\\' || *s == '/') file = s + 1;
  if (!strncasecmp(file, "libxess", 7)) return (!file[7] || !strcasecmp(file + 7, ".dll")) && rt_method_import("libxess", "xessGetVersion") ? 0x7FDF0000ull : 0;
  // OpenGL (rt/windows-x64/opengl32.c) the same way, with the library `opengl32`; and "hidapi.dll" is no hid.dll (rt/windows/hid.c)
  if (!strncasecmp(file, "opengl32", 8)) return (!file[8] || !strcasecmp(file + 8, ".dll")) && rt_method_import("opengl32", "wglCreateContext") ? OPENGL32 : 0;
  if (!strncasecmp(file, "hid", 3)) return (!file[3] || !strcasecmp(file + 3, ".dll")) && rt_method_import("hid", "HidD_GetHidGuid") ? HID : 0;
  if (!strncasecmp(file, "galaxy64", 8)) return (!file[8] || !strcasecmp(file + 8, ".dll")) && rt_method_import("galaxy64", "Init") ? GALAXY64 : 0;
#endif
#if GUEST_BITS == 32
  // (spike: a packer loads the API sets its program imports from by name; the C runtime's are ucrtbase's)
  if (getenv("SW_INTERP_ANY") && !strncasecmp(n, "api-ms-win-crt-", 15)) return 0x7FF50000ull;
  // a desktop app names a DLL exactly: "d3d9d.dll" (Direct3D's debug build, which D3DX looks for) is not "d3d9.dll"
  const char *base = strrchr(n, '\\'); base = base ? base + 1 : n;
  size_t len = strlen(base); if (len > 4 && !strcasecmp(base + len - 4, ".dll")) len -= 4;
  for (unsigned i = 0; i < sizeof system_modules / sizeof system_modules[0]; i++) if (strlen(system_modules[i].name) == len && !strncasecmp(base, system_modules[i].name, len)) {
    if (len == 6 && !strncasecmp(base, "dinput", 6) && !imp_dinput_DirectInputCreateA) return 0;   // not in this app: id Tech 3 then takes the windows' mouse
    // there for an app whose recipe names the library `d3d11`: one that looks for it and can do without goes on with what it has
    if (len == 5 && !strncasecmp(base, "d3d11", 5) && !rt_method_import("d3d11", "D3D11CreateDevice")) return 0;
    return system_modules[i].h;
  }
#else
  // a DLL's name begins with the one here ("xaudio2_9redist.dll"), an API set's holds it ("ext-ms-win-ntuser-window-l1-1-0").
  // "GFSDK_SSAO_D3D11.win64.dll" is no Direct3D
  const char *base = n; for (const char *s = n; *s; s++) if (*s == '\\' || *s == '/') base = s + 1;
  if (!strncasecmp(base, "xinput", 6) && !rt_method_import("xinput1_4", "XInputGetState")) return 0;   // (rt/windows-x64/xinput.c: the console's base has none)
  int set = !strncasecmp(base, "api-ms-", 7) || !strncasecmp(base, "ext-ms-", 7);
  for (unsigned i = 0; i < sizeof system_modules / sizeof system_modules[0]; i++) if (set ? strcasestr(base, system_modules[i].name) != 0 : !strncasecmp(base, system_modules[i].name, strlen(system_modules[i].name))) return system_modules[i].h;
#endif
  return 0;
}
static const char *system_name(u64 h) {
  for (unsigned i = 0; i < sizeof system_modules / sizeof system_modules[0]; i++) if (system_modules[i].h == h) return system_modules[i].name;
  return 0;
}
// (the first entry with a handle names the module GetProcAddress resolves against)
IMP(kernel32, GetModuleHandleA) { RET(ARG(0) ? module_handle(GSTR(ARG(0))) : image_base); }
IMP(kernel32, GetModuleHandleW) {
  if (!ARG(0)) { RET(image_base); return; }
  char *n = rt_narrow(GWSTR(ARG(0))); RET(module_handle(n)); free(n);
}
IMP(kernel32, GetModuleHandleExW) {
  u32 flags = (u32)ARG(0); u64 h;
  if (flags & 4) { const ModuleDef *m = rt_module_of(ARG(1)); h = m ? m->base : 0; } // GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
  else if (!ARG(1)) h = image_base;
  else { char *n = rt_narrow(GWSTR(ARG(1))); h = module_handle(n); free(n); }
  MP(ARG(2)) = h; if (!h) SET_LAST_ERROR(126); RET(h != 0);
}
IMP(kernel32, GetModuleHandleExA) {
  u32 flags = (u32)ARG(0); u64 h;
  if (flags & 4) { const ModuleDef *m = rt_module_of(ARG(1)); h = m ? m->base : 0; } // GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
  else h = ARG(1) ? module_handle(GSTR(ARG(1))) : image_base;
  MP(ARG(2)) = h; if (!h) SET_LAST_ERROR(126); RET(h != 0);
}
// A lifted DLL loaded by a whole path (LoadLibrary) has that path, as Windows gives the one a module was loaded from:
// an engine compares the two and unloads a DLL that came from somewhere else (id Tech 4's game DLL). C:\title and
// the exe's folder are two names of one folder here, so the name asked with is the one to give back. The path is
// that of the call that loaded it, whole and with the ".dll" the loader adds to a name with no dot: one for a module
// already loaded changes nothing, and a load by a bare name has none
int rt_full_path(const char *n, char *out, size_t cap);   // files.c
static struct { const ModuleDef *m; char path[300]; } asked_path[16];
static void asked_with(const ModuleDef *m, const char *n) {
  int k = 0; while (k < 15 && asked_path[k].m && asked_path[k].m != m) k++;
  if (!n[0] || n[1] != ':' || strlen(n) >= sizeof asked_path[0].path) { if (asked_path[k].m == m) asked_path[k].path[0] = 0; return; }
  char *p = asked_path[k].path; size_t cap = sizeof asked_path[k].path;
  asked_path[k].m = m; rt_full_path(n, p, cap);
  size_t l = strlen(p); if (!strchr(strrchr(p, '\\'), '.') && l + 5 <= cap) strcpy(p + l, ".dll");
}
static const char *module_path_of(u64 h) {
  static char buf[16][300]; static int k;
  const ModuleDef *m = h ? rt_module_of(h) : &rt_modules[0];
  if (!m) return 0;
  for (int i = 0; i < 16; i++) if (asked_path[i].m == m && asked_path[i].path[0]) return asked_path[i].path;
  char *b = buf[k++ & 15];
  if (!strncasecmp(m->name, "c:/", 3)) snprintf(b, 300, "C:\\%s", m->name + 3);   // a DLL lifted from the image's drive
  else if (vfs_title_dir()) { const char *e = getenv("SW_EXE"); snprintf(b, 300, "%.*s\\%s", (int)(strrchr(e, '\\') - e), e, m->name); }   // beside the exe, where the image put it
  else snprintf(b, 300, "C:\\title\\%s", m->name);
  for (char *p = b; *p; p++) if (*p == '/') *p = '\\';
  return b;
}
IMP(kernel32, GetModuleFileNameA) {
  u32 n = (u32)ARG(2); const char *p = module_path_of(ARG(0));
  if (!n || !p) { RET(0); return; }
  snprintf(GSTR(ARG(1)), n, "%s", p); RET(strlen(GSTR(ARG(1))));
}
// K32GetModuleFileNameExA(process, module, name, characters) and K32GetModuleBaseNameA (the name without its folder):
// as GetModuleFileNameA, for the only process there is. The length copied; a name too long is cut and terminated, as
// their documentation says; no room at all, ERROR_INSUFFICIENT_BUFFER
static void module_name_ex(Cpu *c, int base) {
  u32 n = (u32)ARG(3); const char *p = module_path_of(ARG(1));
  if (!p) { SET_LAST_ERROR(126); RET(0); return; }   // ERROR_MOD_NOT_FOUND
  if (base) { const char *s = strrchr(p, '\\'); if (s) p = s + 1; }
  if (!n) { SET_LAST_ERROR(122); RET(0); return; }
  u32 k = (u32)strlen(p); if (k > n - 1) k = n - 1;
  memcpy(GSTR(ARG(2)), p, k); GSTR(ARG(2))[k] = 0; RET(k);
}
IMP(kernel32, K32GetModuleFileNameExA) { module_name_ex(c, 0); }
IMP(kernel32, K32GetModuleBaseNameA) { module_name_ex(c, 1); }
IMP(kernel32, K32GetModuleFileNameExW) {   // the same in UTF-16
  u32 n = (u32)ARG(3); const char *p = module_path_of(ARG(1)); wchar16 w[300];
  if (!p) { SET_LAST_ERROR(126); RET(0); return; }
  if (!n) { SET_LAST_ERROR(122); RET(0); return; }
  u32 k = (u32)rt_widen(p, w, 300); if (k > n - 1) k = n - 1;
  memcpy(GWSTR(ARG(2)), w, 2ull * k); GWSTR(ARG(2))[k] = 0; RET(k);
}
// (process, flags: 1 for the name in the kernel's form, name, &characters): the exe's full name, and its length
IMP(kernel32, QueryFullProcessImageNameW) {
  Object *o = ARG(0) == PSEUDO_PROCESS ? 0 : rt_handle_get(ARG(0)); wchar16 w[300]; u32 n;
  if (ARG(0) != PSEUDO_PROCESS && (!o || o->type != OBJ_PROCESS)) { SET_LAST_ERROR(6); RET(0); return; }
  if (!ARG(2) || !ARG(3)) { SET_LAST_ERROR(87); RET(0); return; }
  n = (u32)rt_widen(module_path_of(0), w, 300); if (M32(ARG(3)) < n + 1) { SET_LAST_ERROR(122); RET(0); return; }
  memcpy(GWSTR(ARG(2)), w, 2ull * (n + 1)); M32(ARG(3)) = n; RET(1);
}
IMP(kernel32, QueryFullProcessImageNameA) {
  Object *o = ARG(0) == PSEUDO_PROCESS ? 0 : rt_handle_get(ARG(0)); const char *p = module_path_of(0); u32 n = (u32)strlen(p);
  if (ARG(0) != PSEUDO_PROCESS && (!o || o->type != OBJ_PROCESS)) { SET_LAST_ERROR(6); RET(0); return; }
  if (!ARG(2) || !ARG(3)) { SET_LAST_ERROR(87); RET(0); return; }
  if (M32(ARG(3)) < n + 1) { SET_LAST_ERROR(122); RET(0); return; }
  strcpy(GSTR(ARG(2)), p); M32(ARG(3)) = n; RET(1);
}
IMP(kernel32, GetModuleFileNameW) {
  u32 n = (u32)ARG(2), i = 0; const char *p = module_path_of(ARG(0));
  if (!n || !p) { RET(0); return; }
  for (; p[i] && i + 1 < n; i++) GWSTR(ARG(1))[i] = (u8)p[i];
  GWSTR(ARG(1))[i] = 0;
  RET(i);
}
// A copy of a lifted DLL loaded under another name: ezEngine's plugins load from "<plugin>.loaded" or "<plugin><n>.loaded",
// a copy beside the DLL (so that the DLL can be rebuilt while it runs): the module is the DLL's
static const ModuleDef *module_or_copy(const char *n) {
  const ModuleDef *m = rt_module_named(n); size_t l = strlen(n);
  if (m || l < 8 || l > 290 || strcasecmp(n + l - 7, ".loaded")) return m;
  char b[300]; memcpy(b, n, l - 7); b[l - 7] = 0;
  if ((m = rt_module_named(b))) return m;
  for (size_t k = l - 7; k > 0 && b[k - 1] >= '0' && b[k - 1] <= '9'; k--) b[k - 1] = 0;
  return rt_module_named(b);
}
static void loaded(Cpu *c, const char *n) {
  const ModuleDef *m = module_or_copy(n);
  if (m && !rt_module_loaded(m)) asked_with(m, n);   // before its DllMain runs, which may ask for its own file name
  u64 h = m ? rt_module_load(c, m) : module_handle(n);
  if (!h) SET_LAST_ERROR(126);
#if GUEST_BITS == 64
  if (h == GALAXY64 && rt_galaxy64_loaded) rt_galaxy64_loaded(n);
#endif
  if (rt_trace) rt_log("LoadLibrary %s -> 0x%llx", n, h);
  RET(h);
}
IMP(kernel32, LoadLibraryA) { loaded(c, GSTR(ARG(0))); }
IMP(kernel32, LoadLibraryExA) { loaded(c, GSTR(ARG(0))); }
IMP(kernel32, LoadLibraryW) { char *n = rt_narrow(GWSTR(ARG(0))); loaded(c, n); free(n); }
IMP(kernel32, LoadLibraryExW) { char *n = rt_narrow(GWSTR(ARG(0))); loaded(c, n); free(n); }
IMP(kernel32, FreeLibrary) { const ModuleDef *m = rt_module_of(ARG(0)); RET(m && m->base == ARG(0) ? rt_module_free(c, m) : 1); }
IMP(kernel32, GetProcAddress) {
  u64 h = ARG(0), name = ARG(1);
  const ModuleDef *m = rt_module_of(h);
  if (m && m->base == h) { u64 a = rt_module_export(m, name < 0x10000 ? (const char *)(uptr)name : GSTR(name)); if (!a) SET_LAST_ERROR(127); RET(a); return; }
  const char *sys = system_name(h); char ordinal[8];
  if (!sys) { SET_LAST_ERROR(127); RET(0); return; }
  // by ordinal: the name "#n", which the runtime's files give to the functions whose numbers they know (ALIAS, rt.h)
  if (name < 0x10000) snprintf(ordinal, sizeof ordinal, "#%u", (u32)name);
  const char *what = name < 0x10000 ? ordinal : GSTR(name);
  u64 a = rt_dynamic_import(sys, what);
  if (!a && !strcmp(sys, "kernel32")) a = rt_dynamic_import("kernelbase", what);
  // (spike: a packer binds its program's imports this way, and stops at the first that is missing; a program that
  // imports them itself gets a stub, so this one does too)
  if (!a && getenv("SW_INTERP_ANY")) { char full[200]; snprintf(full, sizeof full, "%s.dll!%s", sys, what); a = rt_stub_import(strdup(full)); }
  if (!a) SET_LAST_ERROR(127);
  RET(a);
}

// ---- strings and code pages ----
IMP(kernel32, GetCommandLineA) { static u64 p; if (!p) { p = (uptr)strdup(rt_command_line); } RET(p); }
IMP(kernel32, GetCommandLineW) { static u64 p; if (!p) p = (uptr)rt_widen_guest(rt_command_line); RET(p); }
IMP(kernel32, GetACP) { RET(GUEST_BITS == 32 ? 1252 : 65001); } // an old 32-bit app's C runtime builds its tables from a single-byte code page
IMP(kernel32, GetOEMCP) { RET(437); }
IMP(kernel32, GetCPInfo) { u64 p = ARG(1); memset((void *)GP(p), 0, 20); M32(p) = 1; M8(p + 4) = '?'; RET(1); }
IMP(kernel32, SetConsoleCP) { RET(1); }
IMP(kernel32, SetConsoleOutputCP) { RET(1); }
IMP(kernel32, GetConsoleMode) { RET(0); }
// (rt_utf8_next, but for half a surrogate pair: rt_narrow writes each half of one as three bytes, so the A functions' text has them,
// and a 64-bit app may well name 65001 for that text, as GetACP does. Two halves that make a pair are read as one there)
static u32 utf8_or_pair(const u8 *s, s64 n, s64 *at, int *broken) {
  s64 i = *at; u32 cp = rt_utf8_next(s, n, at);
  if (cp != 0xFFFD || (s[i] == 0xEF && *at == i + 3)) return cp;   // (EF BF BD is U+FFFD itself)
  if (GUEST_BITS == 64 && s[i] == 0xED && n - i >= 6) {
    s64 k = i; u32 high = rt_text_next(s, n, &k), low = rt_text_next(s, n, &k);
    if (k == i + 6 && (high & 0xFC00) == 0xD800 && (low & 0xFC00) == 0xDC00) { *at = k; return 0x10000 + ((high & 0x3FF) << 10 | (low & 0x3FF)); }
  }
  *broken = 1; return cp;
}
// In a 32-bit app every page but UTF-8 is Latin-1, one byte a character, as its A functions read text (GetACP says 1252)
static int single_byte(u32 page) { return GUEST_BITS == 32 && page != 65001; }
// UTF-8 or ASCII <-> UTF-16
IMP(kernel32, MultiByteToWideChar) {
  const u8 *s = (const u8 *)GP(ARG(2)); s32 n = (s32)ARG(3); wchar16 *out = GWSTR(ARG(4)); s32 cap = (s32)ARG(5);
  if (n < 0) n = (s32)strlen((const char *)s) + 1;
  if (single_byte((u32)ARG(0))) { // one character a byte; a buffer that is too short is filled first
    if (cap) for (s32 i = 0; i < n && i < cap; i++) out[i] = s[i];
    if (cap && n > cap) { SET_LAST_ERROR(122); RET(0); return; }
    RET(n); return;
  }
  // UTF-8. In a 64-bit app any other page is UTF-8 too, as its A functions read and write it, and a byte that is none is a letter by itself
  s32 o = 0; int utf8 = (u32)ARG(0) == 65001, broken = 0;
  for (s64 i = 0; i < n;) {
    u32 cp = utf8 ? utf8_or_pair(s, n, &i, &broken) : rt_text_next(s, n, &i);
    if (broken && (ARG(1) & 8)) { SET_LAST_ERROR(1113); RET(0); return; }   // MB_ERR_INVALID_CHARS
    if (cp >= 0x10000) { if (cap) { if (o + 2 > cap) { SET_LAST_ERROR(122); RET(0); return; } out[o] = 0xD800 | ((cp - 0x10000) >> 10); out[o + 1] = 0xDC00 | (cp & 0x3FF); } o += 2; }
    else { if (cap) { if (o + 1 > cap) { SET_LAST_ERROR(122); RET(0); return; } out[o] = cp; } o++; }
  }
  RET(o);
}
IMP(kernel32, WideCharToMultiByte) {
  const wchar16 *s = GWSTR(ARG(2)); s32 n = (s32)ARG(3); u8 *out = (u8 *)GP(ARG(4)); s32 cap = (s32)ARG(5);
  if (n < 0) n = (s32)rt_wcslen(s) + 1;
  if (single_byte((u32)ARG(0))) { // one byte a character; for one the page lacks the caller's own or '?', and the caller is told
    u8 lacks = ARG(6) ? M8(ARG(6)) : '?'; u32 lost = 0;
    for (s32 i = 0; i < n && (!cap || i < cap); i++) { int has = s[i] < 0x100; if (!has) lost = 1; if (cap) out[i] = has ? (u8)s[i] : lacks; }
    if (ARG(7)) M32(ARG(7)) = lost;
    if (cap && n > cap) { SET_LAST_ERROR(122); RET(0); return; }
    RET(n); return;
  }
  s32 o = 0; u32 lost = 0; int utf8 = (u32)ARG(0) == 65001;   // (lost: a letter was replaced. A buffer that is too short: UTF-8 does not say, any other page says no)
  if (ARG(7) && !utf8) M32(ARG(7)) = 0;
  for (s32 i = 0; i < n; i++) {
    u32 cp = s[i];
    if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < n && (s[i + 1] & 0xFC00) == 0xDC00) cp = 0x10000 + ((cp - 0xD800) << 10) + (s[++i] - 0xDC00);
    else if (cp >= 0xD800 && cp < 0xE000 && utf8) { // half of a pair alone (in the A functions' text, any other page, it stays what it is)
      if (ARG(1) & 0x80) { SET_LAST_ERROR(1113); RET(0); return; }   // WC_ERR_INVALID_CHARS
      cp = 0xFFFD; lost = 1;
    }
    u8 b[4]; int k = 0;
    if (cp < 0x80) b[k++] = cp;
    else if (cp < 0x800) { b[k++] = 0xC0 | cp >> 6; b[k++] = 0x80 | (cp & 0x3F); }
    else if (cp < 0x10000) { b[k++] = 0xE0 | cp >> 12; b[k++] = 0x80 | ((cp >> 6) & 0x3F); b[k++] = 0x80 | (cp & 0x3F); }
    else { b[k++] = 0xF0 | cp >> 18; b[k++] = 0x80 | ((cp >> 12) & 0x3F); b[k++] = 0x80 | ((cp >> 6) & 0x3F); b[k++] = 0x80 | (cp & 0x3F); }
    if (cap) { if (o + k > cap) { SET_LAST_ERROR(122); RET(0); return; } memcpy(out + o, b, k); }
    o += k;
  }
  if (ARG(7) && utf8) M32(ARG(7)) = lost;
  RET(o);
}

// ---- ntdll functions kernel32 forwards: exception handling is not implemented yet ----

// ---- slim reader/writer locks and condition variables: runtime objects behind the guest's pointer-sized cell ----
typedef struct { pthread_mutex_t m; pthread_cond_t cv; int readers, writer; } Srw;
typedef struct { pthread_mutex_t m; pthread_cond_t cv; u64 seq; } Cond;
static pthread_mutex_t lazy_lock = PTHREAD_MUTEX_INITIALIZER;
#if GUEST_BITS == 32
typedef u32 LazyCell;
#else
typedef u64 LazyCell;
#endif
static void *lazy(u64 at, size_t size) {
  void *p = (void *)GP(__atomic_load_n((LazyCell *)GP(at), __ATOMIC_ACQUIRE));
  if (p) return p;
  pthread_mutex_lock(&lazy_lock);
  p = (void *)GP(MP(at));
  if (!p) { p = calloc(1, size); pthread_mutex_init((pthread_mutex_t *)p, 0); pthread_cond_init((pthread_cond_t *)((char *)p + sizeof(pthread_mutex_t)), 0); __atomic_store_n((LazyCell *)GP(at), (LazyCell)(uptr)p, __ATOMIC_RELEASE); }
  pthread_mutex_unlock(&lazy_lock);
  return p;
}
static void srw_lock(u64 at, int excl) {
  Srw *l = lazy(at, sizeof(Srw)); pthread_mutex_lock(&l->m);
  ClockWait w = {0}; int virt = rt_clock_virtual();
  if (excl) { while (l->writer || l->readers) { if (virt) rt_clock_wait(&w, &l->m, &l->cv, l, CLOCK_NEVER); else pthread_cond_wait(&l->cv, &l->m); } l->writer = 1; }
  else { while (l->writer) { if (virt) rt_clock_wait(&w, &l->m, &l->cv, l, CLOCK_NEVER); else pthread_cond_wait(&l->cv, &l->m); } l->readers++; }
  rt_clock_wait_end(&w); pthread_mutex_unlock(&l->m);
}
static int srw_try(u64 at, int excl) {
  Srw *l = lazy(at, sizeof(Srw)); int ok = 0; pthread_mutex_lock(&l->m);
  if (excl ? !(l->writer || l->readers) : !l->writer) { if (excl) l->writer = 1; else l->readers++; ok = 1; }
  pthread_mutex_unlock(&l->m); return ok;
}
static void srw_unlock(u64 at, int excl) {
  Srw *l = lazy(at, sizeof(Srw)); pthread_mutex_lock(&l->m);
  if (excl) l->writer = 0; else l->readers--;
  if (rt_clock_virtual()) rt_clock_release(l);
  pthread_cond_broadcast(&l->cv); pthread_mutex_unlock(&l->m);
}
IMP(kernel32, InitializeSRWLock) { MP(ARG(0)) = 0; }
IMP(kernel32, AcquireSRWLockExclusive) { srw_lock(ARG(0), 1); }
IMP(kernel32, AcquireSRWLockShared) { srw_lock(ARG(0), 0); }
IMP(kernel32, TryAcquireSRWLockExclusive) { RET(srw_try(ARG(0), 1)); }
IMP(kernel32, TryAcquireSRWLockShared) { RET(srw_try(ARG(0), 0)); }
IMP(kernel32, ReleaseSRWLockExclusive) { srw_unlock(ARG(0), 1); }
IMP(kernel32, ReleaseSRWLockShared) { srw_unlock(ARG(0), 0); }
IMP(kernel32, InitializeConditionVariable) { MP(ARG(0)) = 0; }
static void cond_wake(u64 at) { Cond *v = lazy(at, sizeof(Cond)); pthread_mutex_lock(&v->m); v->seq++; if (rt_clock_virtual()) rt_clock_release(v); pthread_cond_broadcast(&v->cv); pthread_mutex_unlock(&v->m); }
IMP(kernel32, WakeConditionVariable) { cond_wake(ARG(0)); }
IMP(kernel32, WakeAllConditionVariable) { cond_wake(ARG(0)); }
// the waiter takes the condition's mutex before it lets go of the lock, so no wake falls between the two.
// A virtual clock: the wait counts as one (process.c), and after the first frame a time-out is the clock's
static int cond_wait(Cpu *c, u64 at, u32 ms, void (*release)(u64, int), void (*acquire)(u64, int), u64 lock, int mode) {
  Cond *v = lazy(at, sizeof(Cond)); int ok = 1;
  pthread_mutex_lock(&v->m); u64 seq = v->seq;
  release(lock, mode);
  int virt = rt_clock_virtual(), clock_timed = ms && ms != 0xFFFFFFFF && rt_clock_threads(); ClockWait w = {0};
  u64 wake = clock_timed ? rt_clock_virtual_us() + 1000ull * ms : CLOCK_NEVER;
  struct timespec until; if (ms != 0xFFFFFFFF) { clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; } }
  while (v->seq == seq) {
    if (clock_timed && rt_clock_virtual_us() >= wake) { ok = 0; break; }
    if (virt && (ms == 0xFFFFFFFF || clock_timed)) rt_clock_wait(&w, &v->m, &v->cv, v, wake);
    else if (ms == 0xFFFFFFFF) pthread_cond_wait(&v->cv, &v->m);
    else if (pthread_cond_timedwait(&v->cv, &v->m, &until)) { ok = v->seq != seq; break; }
  }
  rt_clock_wait_end(&w);
  pthread_mutex_unlock(&v->m);
  acquire(lock, mode);
  if (!ok) SET_LAST_ERROR(1460); // ERROR_TIMEOUT
  return ok;
}
static void srw_release(u64 l, int shared) { srw_unlock(l, !shared); }
static void srw_acquire(u64 l, int shared) { srw_lock(l, !shared); }
static void cs_release(u64 l, int x) { (void)x; cs_unlock(cs_mutex(l)); }
static void cs_acquire(u64 l, int x) { (void)x; cs_lock(cs_mutex(l)); }
IMP(kernel32, SleepConditionVariableSRW) { RET(cond_wait(c, ARG(0), (u32)ARG(2), srw_release, srw_acquire, ARG(1), (int)(ARG(3) & 1))); }
IMP(kernel32, SleepConditionVariableCS) { RET(cond_wait(c, ARG(0), (u32)ARG(2), cs_release, cs_acquire, ARG(1), 0)); }

// INIT_ONCE: 0 new, 1 running, 2 done
IMP(kernel32, InitOnceExecuteOnce) {
  u64 once = ARG(0), fn = ARG(1), param = ARG(2), ctx = ARG(3);
  for (;;) {
    u64 expect = 0;
    if (__atomic_compare_exchange_n((u64 *)GP(once), &expect, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      u32 ok = (u32)rt_guest_call(c, fn, once, param, ctx, 0);
      __atomic_store_n((u64 *)GP(once), ok ? 2 : 0, __ATOMIC_RELEASE);
      RET(ok); return;
    }
    if (expect == 2) { RET(1); return; }
    sched_yield();
  }
}
IMP(kernel32, InitOnceBeginInitialize) {
  u64 once = ARG(0); u32 flags = (u32)ARG(1);
  for (;;) {
    u64 expect = 0;
    if (__atomic_compare_exchange_n((u64 *)GP(once), &expect, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { if (ARG(2)) M32(ARG(2)) = 1; RET(1); return; }
    if (expect == 2) { if (ARG(2)) M32(ARG(2)) = 0; RET(1); return; }
    if (flags & 2) { SET_LAST_ERROR(170); RET(0); return; } // INIT_ONCE_CHECK_ONLY
    sched_yield();
  }
}
IMP(kernel32, InitOnceComplete) { __atomic_store_n((u64 *)GP(ARG(0)), (ARG(1) & 4) ? 0 : 2, __ATOMIC_RELEASE); RET(1); } // INIT_ONCE_INIT_FAILED

// Fiber local storage: per thread, as TLS (no fibers). 4,080 slots as Windows has had since version 1903 (128 before),
// and as there slot 0 is given to nobody. 64 are in the TEB, in a place of ours, the others in a block of the thread's.
// A slot may have a callback: FlsFree calls it with each value that is not 0, on the thread that frees. Windows calls it
// too when a thread ends, with that thread's values: that is not done here.
#define FLS_SLOTS 4080
#define FLS_AT(t, i, make) slot_at(t, i, TEB_FLS_SLOTS, TEB_FLS_MORE, FLS_SLOTS, make)
enum { FLS_NO_CALLBACK = 1, FLS_FREEING = 2 };
static CsCell fls_used[FLS_SLOTS] = {FLS_NO_CALLBACK};   // 0: free; one of these two; or its callback
IMP(kernel32, FlsAlloc) {
  pthread_mutex_lock(&rt_wait_lock);
  u32 i = 0; while (i < FLS_SLOTS && fls_used[i]) i++;
  if (i < FLS_SLOTS) { fls_used[i] = ARG(0) ? (CsCell)ARG(0) : FLS_NO_CALLBACK; u64 at = FLS_AT(THREAD(c), i, 0); if (at) MP(at) = 0; }
  pthread_mutex_unlock(&rt_wait_lock);
  if (i < FLS_SLOTS) { RET(i); return; }
  static int told; if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) rt_log("FlsAlloc: refused, all %d slots are taken", FLS_SLOTS - 1);
  SET_LAST_ERROR(8); RET(0xFFFFFFFF);
}
IMP(kernel32, FlsFree) {
  u32 i = (u32)ARG(0), n = 0; u64 back = 0, *values = 0, at; Thread *t;
  pthread_mutex_lock(&rt_wait_lock);
  int ok = i && i < FLS_SLOTS && fls_used[i] && fls_used[i] != FLS_FREEING;
  if (ok) {
    back = fls_used[i]; fls_used[i] = FLS_FREEING;   // (nobody is given the slot before its callback has run)
    if (back != FLS_NO_CALLBACK) {
      for (unsigned k = 0; (t = rt_thread_next(&k));) if ((at = FLS_AT(t, i, 0)) && MP(at)) n++;
      if (n && !(values = malloc(n * sizeof *values))) rt_fatal("FlsFree: no memory for %u values", n);
      n = 0; for (unsigned k = 0; values && (t = rt_thread_next(&k));) if ((at = FLS_AT(t, i, 0)) && MP(at)) values[n++] = MP(at);
    }
  }
  pthread_mutex_unlock(&rt_wait_lock);
  if (!ok) { SET_LAST_ERROR(87); RET(0); return; }
  for (u32 k = 0; k < n; k++) rt_guest_call(c, back, values[k], 0, 0, 0);   // (without the lock: the callback may signal or wait)
  free(values);
  pthread_mutex_lock(&rt_wait_lock);
  for (unsigned k = 0; (t = rt_thread_next(&k));) if ((at = FLS_AT(t, i, 0))) MP(at) = 0;
  fls_used[i] = 0;
  pthread_mutex_unlock(&rt_wait_lock);
  RET(1);
}
IMP(kernel32, FlsGetValue) {
  u32 i = (u32)ARG(0); int ok = i && i < FLS_SLOTS; u64 at = ok ? FLS_AT(THREAD(c), i, 0) : 0;
  SET_LAST_ERROR(ok ? 0 : 87); RET(at ? MP(at) : 0);
}
IMP(kernel32, FlsSetValue) {
  u32 i = (u32)ARG(0); int ok = i && i < FLS_SLOTS; u64 at = ok ? FLS_AT(THREAD(c), i, 1) : 0;
  if (at) MP(at) = ARG(1); else SET_LAST_ERROR(ok ? 8 : 87);
  RET(at != 0);
}
IMP(kernel32, GetThreadId) { Object *o = ARG(0) == PSEUDO_THREAD ? THREAD(c)->handle : rt_handle_get(ARG(0)); RET(o && o->type == OBJ_THREAD ? o->thread->id : 0); }

// ---- WaitOnAddress / WakeByAddress (Rust's and MSVC's STL locks): one wait list for all addresses ----
static pthread_mutex_t addr_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t addr_cond = PTHREAD_COND_INITIALIZER;
static u64 addr_seq;
static int same(u64 a, u64 b, u64 size) {
  switch (size) { case 1: return __atomic_load_n((u8 *)GP(a), __ATOMIC_SEQ_CST) == M8(b); case 2: return __atomic_load_n((u16 *)GP(a), __ATOMIC_SEQ_CST) == M16(b);
  case 4: return __atomic_load_n((u32 *)GP(a), __ATOMIC_SEQ_CST) == M32(b); default: return __atomic_load_n((u64 *)GP(a), __ATOMIC_SEQ_CST) == M64(b); }
}
IMP(kernel32, WaitOnAddress) { // (address, compare, size, ms): returns when *address differs from *compare, or woken
  u64 a = ARG(0), cmp = ARG(1), size = ARG(2); u32 ms = (u32)ARG(3);
  struct timespec until; if (ms != 0xFFFFFFFF) { clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; } }
  pthread_mutex_lock(&addr_lock);
  u64 seq = addr_seq; int ok = 1;
  int virt = rt_clock_virtual(), clock_timed = ms && ms != 0xFFFFFFFF && rt_clock_threads(); ClockWait w = {0};   // as cond_wait
  u64 wake = clock_timed ? rt_clock_virtual_us() + 1000ull * ms : CLOCK_NEVER;
  while (same(a, cmp, size) && seq == addr_seq) {
    if (clock_timed && rt_clock_virtual_us() >= wake) { ok = 0; break; }
    if (virt && (ms == 0xFFFFFFFF || clock_timed)) rt_clock_wait(&w, &addr_lock, &addr_cond, &addr_cond, wake);
    else if (ms == 0xFFFFFFFF) pthread_cond_wait(&addr_cond, &addr_lock);
    else if (pthread_cond_timedwait(&addr_cond, &addr_lock, &until)) { ok = !same(a, cmp, size) || seq != addr_seq; break; }
  }
  rt_clock_wait_end(&w);
  pthread_mutex_unlock(&addr_lock);
  if (!ok) SET_LAST_ERROR(1460);
  RET(ok);
}
static void addr_wake(void) { pthread_mutex_lock(&addr_lock); addr_seq++; if (rt_clock_virtual()) rt_clock_release(&addr_cond); pthread_cond_broadcast(&addr_cond); pthread_mutex_unlock(&addr_lock); }
IMP(kernel32, WakeByAddressSingle) { addr_wake(); }
IMP(kernel32, WakeByAddressAll) { addr_wake(); }

// ---- interlocked singly linked lists; one lock for all ----
// SLIST_HEADER: the first entry, then the depth. 32-bit: Next (4 bytes), Depth (2), Sequence (2); 64-bit (the header
// we write): Next (8), Depth (2 at +8). An entry starts with its Next pointer (pointer-sized).
static pthread_mutex_t slist_lock = PTHREAD_MUTEX_INITIALIZER;
#define SL_DEPTH(h) M16((h) + PTR_SIZE)
IMP(kernel32, InitializeSListHead) { u64 h = ARG(0); M64(h) = 0; if (PTR_SIZE == 8) M64(h + 8) = 0; } // 8 bytes (32-bit) or 16
IMP(kernel32, InterlockedPushEntrySList) { pthread_mutex_lock(&slist_lock); u64 h = ARG(0), e = ARG(1), old = MP(h); MP(e) = old; MP(h) = e; SL_DEPTH(h) += 1; if (PTR_SIZE == 4) M16(h + 6) += 1; pthread_mutex_unlock(&slist_lock); RET(old); }
IMP(kernel32, InterlockedPopEntrySList) { pthread_mutex_lock(&slist_lock); u64 h = ARG(0), e = MP(h); if (e) { MP(h) = MP(e); SL_DEPTH(h) -= 1; if (PTR_SIZE == 4) M16(h + 6) += 1; } pthread_mutex_unlock(&slist_lock); RET(e); }
IMP(kernel32, InterlockedFlushSList) { pthread_mutex_lock(&slist_lock); u64 h = ARG(0), e = MP(h); MP(h) = 0; SL_DEPTH(h) = 0; pthread_mutex_unlock(&slist_lock); RET(e); }
IMP(kernel32, QueryDepthSList) { RET(SL_DEPTH(ARG(0))); }
IMP(kernel32, EncodePointer) { RET(ARG(0)); } // no secret to mix in: the identity, which DecodePointer undoes
IMP(kernel32, DecodePointer) { RET(ARG(0)); }
IMP(kernel32, DisableThreadLibraryCalls) { RET(1); }
IMP(kernel32, RtlPcToFileHeader) { // (pc, &base): the image holding pc
  const ModuleDef *m = rt_module_of(ARG(0)); u64 b = m ? m->base : 0;
  if (ARG(1)) MP(ARG(1)) = b; RET(b);
}
// STARTUPINFO: 68 bytes for a 32-bit guest, 104 for a 64-bit one; all zero but its size
#define STARTUPINFO_SIZE (GUEST_BITS == 32 ? 68 : 104)
IMP(kernel32, GetStartupInfoW) { u64 p = ARG(0); memset((void *)GP(p), 0, STARTUPINFO_SIZE); M32(p) = STARTUPINFO_SIZE; }
IMP(kernel32, GetStartupInfoA) { u64 p = ARG(0); memset((void *)GP(p), 0, STARTUPINFO_SIZE); M32(p) = STARTUPINFO_SIZE; }
IMP(kernel32, RoInitialize) { RET(0); }
IMP(kernel32, RoUninitialize) {}

// ---- the thread pool's work objects: each submit runs the callback on a thread of its own ----
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg); // process.c
typedef struct { u32 magic; u64 cb, ctx; int pending; pthread_mutex_t m; pthread_cond_t cv; } TpWork;
#define TPMAGIC 0x54505752u
static TpWork *tp_work(u64 p) { TpWork *w = (TpWork *)GP(p); return p && w->magic == TPMAGIC ? w : 0; }
typedef struct { TpWork *w; u64 cb, ctx; u32 simple; int first; } TpRun;   // first: with the quirk below, where the submitter is
// A recipe's [quirks] pool_work_first = <ms> (docs/spec/recipe.md#quirks): the call that submits returns when the
// callback has returned, or after <ms>. For an app that counts on its work being done before it looks: a thread takes
// some milliseconds to start here. The run belongs to whoever is last: the submitter if the callback was in time, the
// callback's thread if it was not. The lock and the condition are the runtime's own, for all submits: the clock may
// still wake a wait that has just ended (process.c, rt_clock_threads_moved), so they must never be freed.
enum { TP_AWAITED = 1, TP_RETURNED, TP_LEFT };   // the submitter waits; the callback has returned; the submitter has gone on
static pthread_mutex_t tp_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tp_cond = PTHREAD_COND_INITIALIZER;
static void tp_ended(TpRun *r) {   // the callback has returned
  if (rt_pool_work_first) {
    pthread_mutex_lock(&tp_lock);
    int mine = r->first == TP_LEFT;
    if (!mine) { r->first = TP_RETURNED; if (rt_clock_virtual()) rt_clock_release(r); pthread_cond_broadcast(&tp_cond); }
    pthread_mutex_unlock(&tp_lock);
    if (!mine) return;
  }
  free(r);
}
static void tp_start(void (*run)(Cpu *, void *), TpRun *r) {
  if (!rt_pool_work_first) { rt_spawn_native(run, r); return; }
  u32 ms = (u32)rt_pool_work_first; r->first = TP_AWAITED;
  int clock_timed = rt_clock_threads(), in_time = 1; ClockWait w = {0};   // as cond_wait
  u64 wake = clock_timed ? rt_clock_virtual_us() + 1000ull * ms : CLOCK_NEVER;
  struct timespec until; clock_gettime(CLOCK_REALTIME, &until); until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000; if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
  if (!rt_spawn_native(run, r)) return;   // (the host has no thread: nothing runs, as without the quirk)
  pthread_mutex_lock(&tp_lock);
  while (r->first != TP_RETURNED) {
    if (clock_timed) { if (rt_clock_virtual_us() >= wake) { in_time = 0; break; } rt_clock_wait(&w, &tp_lock, &tp_cond, r, wake); }
    else if (pthread_cond_timedwait(&tp_cond, &tp_lock, &until)) { in_time = r->first == TP_RETURNED; break; }
  }
  rt_clock_wait_end(&w);
  if (!in_time) r->first = TP_LEFT;
  pthread_mutex_unlock(&tp_lock);
  if (in_time) free(r);
}
static void tp_main(Cpu *c, void *arg) {
  TpRun *r = arg; static u8 instance[64]; // PTP_CALLBACK_INSTANCE: an opaque pointer the callback may hand back to us
  if (r->simple) rt_guest_call(c, r->cb, (uptr)instance, r->ctx, 0, 0);      // (instance, context)
  else rt_guest_call(c, r->cb, (uptr)instance, r->ctx, (uptr)r->w, 0);      // (instance, context, work)
  if (r->w) { pthread_mutex_lock(&r->w->m); r->w->pending--; if (rt_clock_virtual()) rt_clock_release(r->w); pthread_cond_broadcast(&r->w->cv); pthread_mutex_unlock(&r->w->m); }
  tp_ended(r);
}
IMP(kernel32, CreateThreadpoolWork) { // (callback, context, environment)
  TpWork *w = calloc(1, sizeof *w); w->magic = TPMAGIC; w->cb = ARG(0); w->ctx = ARG(1);
  pthread_mutex_init(&w->m, 0); pthread_cond_init(&w->cv, 0); RET((uptr)w);
}
IMP(kernel32, SubmitThreadpoolWork) {
  TpWork *w = tp_work(ARG(0)); if (!w) return;
  pthread_mutex_lock(&w->m); w->pending++; pthread_mutex_unlock(&w->m);
  TpRun *r = calloc(1, sizeof *r); r->w = w; r->cb = w->cb; r->ctx = w->ctx; tp_start(tp_main, r);
}
IMP(kernel32, WaitForThreadpoolWorkCallbacks) { // (work, cancel pending): ours have all started
  TpWork *w = tp_work(ARG(0)); if (!w) return;
  ClockWait cw = {0};
  pthread_mutex_lock(&w->m); while (w->pending) { if (rt_clock_virtual()) rt_clock_wait(&cw, &w->m, &w->cv, w, CLOCK_NEVER); else pthread_cond_wait(&w->cv, &w->m); }
  rt_clock_wait_end(&cw); pthread_mutex_unlock(&w->m);
}
IMP(kernel32, CloseThreadpoolWork) {} // kept: a callback still running may name it
IMP(kernel32, TrySubmitThreadpoolCallback) { TpRun *r = calloc(1, sizeof *r); r->cb = ARG(0); r->ctx = ARG(1); r->simple = 1; tp_start(tp_main, r); RET(1); }
IMP(kernel32, CallbackMayRunLong) { RET(1); }
// (function, context, flags): the older call, a function that takes the context alone and gives a DWORD back
static void work_item(Cpu *c, void *arg) { TpRun *r = arg; rt_guest_call(c, r->cb, r->ctx, 0, 0, 0); tp_ended(r); }
IMP(kernel32, QueueUserWorkItem) { TpRun *r = calloc(1, sizeof *r); r->cb = ARG(0); r->ctx = ARG(1); tp_start(work_item, r); RET(1); }
IMP(kernel32, FreeLibraryWhenCallbackReturns) {} // modules are never unloaded here

// ---- psapi (kernel32's K32 names): the lifted images, for code that looks for its modules' unwind tables ----
IMP(kernel32, K32EnumProcessModules) { // (process, modules[], bytes, &needed)
  u64 out = ARG(1); u32 cap = (u32)ARG(2) / PTR_SIZE;
  for (unsigned i = 0; i < rt_module_count && i < cap; i++) MP(out + PTR_SIZE * i) = rt_modules[i].base;
  if (ARG(3)) M32(ARG(3)) = rt_module_count * PTR_SIZE;
  RET(1);
}
IMP(kernel32, K32GetModuleInformation) { // (process, module, MODULEINFO* {base, size, entry}, bytes)
  const ModuleDef *m = rt_module_of(ARG(1));
  if (!m || ARG(3) < 3u * PTR_SIZE) { SET_LAST_ERROR(87); RET(0); return; }
  u64 mi = ARG(2); MP(mi) = m->base; M32(mi + PTR_SIZE) = (u32)m->size; MP(mi + 2 * PTR_SIZE) = m->entry;
  RET(1);
}
