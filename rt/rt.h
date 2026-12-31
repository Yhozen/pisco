// SPDX-License-Identifier: GPL-2.0-or-later
// Runtime internals shared by the import modules. Include libc headers before this file:
// cpu.h defines the short register macros (R, X) lifted code uses.
#pragma once
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu.h"
// (wasi-libc declares these only for _GNU_SOURCE; undeclared, a call returns an int, which a wasm64 build's linker
// finds does not match libc's and turns into a trap)
char *strcasestr(const char *haystack, const char *needle);
size_t malloc_usable_size(void *p);

#define HOST(name) __attribute__((import_module("host"), import_name(name)))
HOST("fault") __attribute__((noreturn)) void host_fault(u32 kind, u64 addr);
HOST("now_us") double host_now_us(void);
// The app's clock, in microseconds since 1970: the host's, or with SW_CLOCK=<microseconds a frame> a virtual one
// that starts at a fixed date and moves by that step when a frame is presented and by the time asked for on Sleep
// (clock.c; whose Sleep, with threads: process.c). The Win32 time functions of a 32-bit app read it; rt_uptime_us is the same clock since "boot".
u64 rt_now_us(void);
u64 rt_uptime_us(void);
u64 rt_boot_us(void);     // the date it started at (rt_now_us's clock), the same for the whole run
int rt_clock_virtual(void);
int rt_clock_held(void);             // a recipe's [quirks] longest_frame on the host's clock: no more passes between two frames (clock.c)
void rt_clock_slept(u64 us);         // ... this thread slept or waited to its time-out by its own asking: on the frame thread that time passes
void rt_clock_thread_ends(void);     // ... this thread ends: without a frame thread the clock is not held
u64 rt_clock_mono_us(void);          // the host's monotonic clock, held as the app's clock is: what the sound is mixed by
u64 rt_clock_held_lost_us(void);     // ... the microseconds that did not pass for the app so far
void rt_clock_advance(u64 us);       // nothing unless the clock is virtual
void rt_clock_advance_frame(void);   // a frame was presented
typedef struct { u64 next; u32 seen; } VBlank;     // one that waits for the display, zeroed: the time, and the refresh, its last wait ended at
void rt_clock_vblank_wait(VBlank *v, u32 hz, u32 blanks);   // waits for the display's vertical blank, `blanks` after v's last (the host's refreshes, else its clock; none on a virtual one)
void rt_clock_polled(void);          // the app read the clock: a virtual one moves on after many reads in a row
void rt_clock_advance_to(u64 us);    // a virtual clock to `us` since it started, unless it is past it
u64 rt_clock_virtual_us(void);       // the virtual clock since it started
// The app's local time (zone.c, SW_TZ), in minutes west of UTC: at a moment (seconds since 1970), now, in standard time
s32 rt_zone_bias(s64 utc, int *summer); s32 rt_zone_bias_now(void); s32 rt_zone_standard(void);
s32 rt_zone_summer(void);            // what summer time adds to it: -60, or 0 where there is none
s64 rt_zone_utc(s64 local, int summer);   // a local time's moment; summer: 1, 0, or -1 when that is to be found out
HOST("read_file") u32 host_read_file(const char *name, u32 name_len, u64 offset, u64 len, u64 dst); // from the app's folder
HOST("log") void host_log(const char *text, u32 len);
HOST("gpu_open") void host_gpu_open(uptr ring);            // the GPU back end starts reading this ring (rt/d3d12_cmd.h)

// ---- the lifted image ----
extern const unsigned fn_count; extern const u64 fn_addrs[]; extern void (*const fn_ptrs[])(Cpu *);
#include "modules.h"
extern const ModuleDef rt_modules[]; extern const unsigned rt_module_count;
extern const u64 import_base, import_slots[], import_targets[]; extern const unsigned import_count;
extern const char *const import_names[];
#define image_base (rt_modules[0].base)                    // the app's exe
#define image_stack_reserve (rt_modules[0].stack_reserve)
const ModuleDef *rt_module_of(u64 addr);                   // the lifted image holding addr, or 0
const ModuleDef *rt_module_named(const char *name);       // by file name, case-insensitive, with or without ".dll"
u64 rt_module_export(const ModuleDef *m, const char *name); // from its export directory in guest memory
int rt_module_loaded(const ModuleDef *m);                  // an on-demand DLL counts once LoadLibrary has loaded it
u64 rt_module_load(Cpu *c, const ModuleDef *m);           // LoadLibrary of a lifted image: its base (an on-demand DLL: attached)
int rt_module_free(Cpu *c, const ModuleDef *m);           // FreeLibrary: an on-demand DLL's last reference detaches it

// ---- guest calls ----
// The runtime is built for one guest width (GUEST_BITS, from the app: cpu.h defaults it to 64).
#if GUEST_BITS == 32
// Arguments of a 32-bit call (stdcall or cdecl), as an import sees them: all on the stack, above the return
// address ESP points at. The import returns normally; rt_call then removes the return address and, for a
// stdcall function, its arguments (the sizes come from `pisco gen imports`).
#define ARG(n) ((u64)M32(R[RSP] + 4 + 4 * (n)))
// Floating-point arguments and results (the C runtime's math functions): DA(n) is the nth argument when the ones
// before it are doubles (8 bytes each on the stack), FA(n) when they are floats (4 bytes); DA_INT / FA_INT an integer
// or pointer in that place. The result goes on the x87 stack (ST0).
#define DA(n) MF64(R[RSP] + 4 + 8 * (n))
#define FA(n) MF32(R[RSP] + 4 + 4 * (n))
#define DA_INT(n) ((u64)M32(R[RSP] + 4 + 8 * (n)))
#define FA_INT(n) ((u64)M32(R[RSP] + 4 + 4 * (n)))
#define DRET(v) fpush(c, (double)(v))
#define FRET(v) fpush(c, (double)(float)(v))
#define RET(v) (R[RAX] = (u32)(v))
#define RET64(v) do { u64 v_ = (u64)(v); R[RAX] = (u32)v_; R[RDX] = (u32)(v_ >> 32); } while (0)
// A 64-bit integer argument in place n takes two places, so what follows it is one further on: AFTER64(n) is the argument
// that is the nth for a 64-bit app. (A 64-bit result: RET64, never RET, which leaves its upper half as it was.)
#define GUEST_SIZE_MAX 0xFFFFFFFFull   // the largest size_t: _TRUNCATE
#define ARG64(n) (ARG(n) | ARG((n) + 1) << 32)
#define AFTER64(n) ARG((n) + 1)
#define MP(a) M32(a)   // a pointer-sized value in guest memory
#define PTR_SIZE 4
#else
// Arguments of a Win64 call, as an import sees them: RSP points at the return address.
#define ARG(n) ((n) == 0 ? R[RCX] : (n) == 1 ? R[RDX] : (n) == 2 ? R[8] : (n) == 3 ? R[9] : M64(R[RSP] + 8 + 8 * (n)))
// Win64: the nth floating-point argument is in xmm<n> and an integer one in its integer register, whatever came
// before; the result is in xmm0's low lane.
#define DA(n) (X[n].pd[0])
#define FA(n) (X[n].ps[0])
#define DA_INT(n) ARG(n)
#define FA_INT(n) ARG(n)
#define DRET(v) do { double v_ = (v); memset(&X[0], 0, 16); X[0].pd[0] = v_; } while (0)
#define FRET(v) do { float v_ = (v); memset(&X[0], 0, 16); X[0].ps[0] = v_; } while (0)
#define RET(v) (R[RAX] = (u64)(v))
#define RET64(v) RET(v)
#define GUEST_SIZE_MAX (~0ull)
#define ARG64(n) ARG(n)
#define AFTER64(n) ARG(n)
#define MP(a) M64(a)
#define PTR_SIZE 8
#endif
#define GSTR(a) ((char *)GP(a))
typedef u16 wchar16;
#define GWSTR(a) ((wchar16 *)GP(a))

// Calls a guest function with up to four integer arguments and returns RAX (EAX for a 32-bit guest, where the
// arguments go on the stack and it does not matter whether the callee removes them).
u64 rt_guest_call(Cpu *c, u64 fn, u64 a0, u64 a1, u64 a2, u64 a3);
// The same many times (a sort's comparison): the lifted function found once by rt_lifted_at (0 for an import)
void (*rt_lifted_at(u64 fn))(Cpu *);
u64 rt_guest_call_at(Cpu *c, u64 fn, void (*at)(Cpu *), u64 a0, u64 a1, u64 a2, u64 a3);
int rt_fn_index(u64 t);   // core.c: the index of the lifted function at t in fn_addrs, or -1
// The targets of indirect calls found last, 1,024 of them by a hash of the address, looked up before anything else: a
// call that goes where one went before is one load and one compare. An entry is one 64-bit word, read and written
// whole, as the threads share the table: the target's address below, and above it the lifted function, which in
// WebAssembly is an index into the module's table. Nothing of an address is dropped: one at 4 GiB or above is never
// stored nor looked up, rt_dispatch searches for it. Only rt_dispatch stores, and only functions it found: an import,
// a bad pointer or code the lifter never saw is not here. What is found is true for good: the lifted functions are
// fixed when the app is built, those of a DLL it loads and frees too.
extern u64 rt_calls[1024];
#define RT_CALL_ENTRY(t) (&rt_calls[((u32)(t) * 0x9e3779b1u) >> 22])
static inline int rt_call_found(Cpu *c, u64 t) {   // calls the function at t and returns 1, or returns 0
  u64 e = __atomic_load_n(RT_CALL_ENTRY(t), __ATOMIC_RELAXED);
  if (__builtin_expect((u32)e != (u32)t || !(e >> 32) || t >> 32, 0)) return 0;
  ((void (*)(Cpu *))(uptr)(e >> 32))(c);
  return 1;
}

// ---- logging ----
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
__attribute__((noreturn)) void rt_fatal(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
extern int rt_trace;
extern void (*rt_exit_hook)(void);   // called once when the process ends, before the host is told (statistics)
void rt_exit_process(u32 code);       // core.c: the hook, then the host ends the process

// ---- memory ----
// This thread may do anything to [at, at + size) from here on. V8 checks a thread's atomics, fills and copies against its
// own note of the memory's size, which can be older than the memory (docs/memory.md, "Why ahead"): memory.size reads that
// note, and memory.grow(0) renews it. Called for every block and region the runtime takes, before it is written.
static inline void rt_memory_seen(u64 at, u64 size) {
#ifdef __wasm__
  if (at + size > (u64)__builtin_wasm_memory_size(0) * 65536) __builtin_wasm_memory_grow(0, 0);
#else
  (void)at; (void)size;
#endif
}
static inline void *rt_block_seen(void *p, size_t n) { if (p) rt_memory_seen((u64)(uptr)p, n); return p; }
static inline void *rt_malloc(size_t n) { return rt_block_seen(malloc(n), n); }
static inline void *rt_aligned_alloc(size_t align, size_t n) { return rt_block_seen(aligned_alloc(align, n), n); }
static inline void *rt_realloc(void *p, size_t n) { return rt_block_seen(realloc(p, n), n); }   // (its own copy into a new block is the library's, before this)
static inline void *rt_calloc(size_t count, size_t each) {   // the library's fills the block at once: here between the two
  size_t n; if (__builtin_mul_overflow(count, each, &n)) n = (size_t)-1;   // (malloc refuses it, and says so in errno)
  void *p = rt_malloc(n); __asm__("" : "+r"(p));   // (or the compiler makes the library's calloc of the two again)
  return p ? memset(p, 0, n) : 0;
}
#define malloc(n) rt_malloc(n)
#define calloc(count, each) rt_calloc(count, each)
#define realloc(p, n) rt_realloc(p, n)
#define aligned_alloc(align, n) rt_aligned_alloc(align, n)
u64 rt_memory_end(void);              // the end of the memory handed out so far (the module's own goes on past it)
u64 rt_memory_take(u64 size, u64 align, u64 *from); int rt_memory_past(u64 top);   // rt/core.c: the only ones that grow it
u64 rt_valloc(u64 size, u64 align); // zeroed guest memory: VirtualAlloc's, threads' stacks, TEBs
void rt_vfree(u64 addr);            // gives it back: VirtualFree's, an ended thread's stack (in a 32-bit app a later thread takes it, and more goes with it: process.c)
void rt_zero_pages(u64 at, u64 size); // whole pages, writing only those that are not zero (rt/core.c)
// where a Windows app's memory is (kernel32.c; SW_D3D11_STATS prints it): the heap functions' blocks (the bytes asked
// for, now and at most), VirtualAlloc's regions (reserved, committed), file mappings (a mapped file is a copy; of a large one, the parts its views show)
typedef struct { u64 heap, heap_most, heap_blocks, regions, reserved, committed, mappings, mapped; } RtMemCensus;
void rt_memory_census(RtMemCensus *m);
void rt_memory_report(void);   // logs what fills the module's memory (kernel32.c)
// the console's GPU-visible region (gdk.c): zeroed blocks whose addresses carry a tag above 4 GiB (window 0..3)
u64 rt_gfx_alloc(u64 size, u64 align, u32 window);
int rt_gfx_free(u64 addr);   // 1 when addr starts a block (or an address-space-only reservation)
int rt_gfx_inside(u64 addr); // 1 when addr is in one
u8 *rt_phys_page(u64 num);   // XMem physical page `num`: where its bytes are now
// a vtable of `n` methods named "<prefix><names[i]>" in `dll`'s imports (named stubs for the missing ones)
u64 rt_com_vtable(const char *dll, const char *prefix, const char *const *names, unsigned n);

// ---- threads ----
typedef struct Thread {
  Cpu cpu;                 // first: a Cpu* is a Thread*
  u64 teb, stack_lo, stack_hi;
  u32 id;
  struct Object *handle;   // the thread's waitable object
  u64 start, param;
  void *exit_jmp;          // jmp_buf* while the guest runs; a 32-bit app's that has ended: the next that did (process.c ended_first)
  u32 exit_code;
  char *name;              // SetThreadName / SetThreadDescription
  void (*native)(Cpu *, void *); void *native_arg; // a runtime thread that calls guest code (task queue workers)
} Thread;
#define THREAD(c) ((Thread *)(c))
extern Thread *rt_main_thread;
Thread *rt_thread_new(u64 stack_size);
int rt_thread_known(u32 id); int rt_thread_runs(u32 id); struct Object *rt_thread_hold(u32 id);   // by its id (process.c)
Thread *rt_thread_next(unsigned *i);          // the threads that have not ended, from *i = 0 on, then 0 (rt_wait_lock held)
void rt_thread_attach(Thread *t, int reason); // runs the image's TLS callbacks
__attribute__((noreturn)) void rt_thread_exit(Cpu *c, u32 code);

// TEB fields
#if GUEST_BITS == 32
#define TEB_SEH 0x00   // the head of the exception handler chain; -1: empty
#define TEB_STACK_BASE 0x04
#define TEB_STACK_LIMIT 0x08
#define TEB_SELF 0x18
#define TEB_PID 0x20
#define TEB_TID 0x24
#define TEB_TLS_POINTER 0x2C
#define TEB_PEB 0x30
#define TEB_LAST_ERROR 0x34
#define TEB_TLS_SLOTS 0xE10    // TlsSlots: 64 pointers
#define TEB_TLS_MORE 0xF94     // TlsExpansionSlots: 0, or the thread's block of 1,024 more
#define PEB_IMAGE_BASE 0x08
#else
#define TEB_STACK_BASE 0x08
#define TEB_STACK_LIMIT 0x10
#define TEB_SELF 0x30
#define TEB_PID 0x40
#define TEB_TID 0x48
#define TEB_TLS_POINTER 0x58
#define TEB_PEB 0x60
#define TEB_LAST_ERROR 0x68
#define TEB_TLS_SLOTS 0x1480   // (as above)
#define TEB_TLS_MORE 0x1780
#define PEB_IMAGE_BASE 0x10
#endif
#define TEB_ERRNO 0x1900 // ours: msvcrt's per-thread errno
#define TEB_FLS_MORE 0x1910 // ours: the block with FlsAlloc's slots from the 64th on, or 0 (kernel32.c)
#define TEB_FLS_SLOTS 0x1A00 // ours: the first 64 of them
#define TEB_SIZE 0x2000
#define SET_LAST_ERROR(e) (M32(THREAD(c)->teb + TEB_LAST_ERROR) = (e))
extern u64 rt_peb;

// ---- handles ----
enum ObjType { OBJ_NONE, OBJ_EVENT, OBJ_SEMAPHORE, OBJ_MUTEX, OBJ_THREAD, OBJ_FILE, OBJ_MAPPING, OBJ_PROCESS, OBJ_TIMER, OBJ_PORT };
enum { FILE_OVERLAPPED = 1, FILE_SKIP_PORT = 2 };   // Object.modes: opened with FILE_FLAG_OVERLAPPED; its completion port gets no packets
typedef struct Object {
  int type, refs;
  int signaled;            // events, threads
  union { int manual; int modes; };      // manual-reset event | files: FILE_OVERLAPPED, FILE_SKIP_PORT
  // a waitable timer's three lie in a semaphore's and a mutex's places: an Object is one of malloc's blocks, which lie
  // among a 32-bit app's, so a larger one moves the app's (Tag's recorded trace differed, docs/speed.md)
  union { s64 count; u64 due; };    // semaphores, completion ports (packets) | timers, while `armed`: when it is signalled next (process.c: timer_now_us)
  union { s64 max; u64 period; };   // semaphores | timers: and again every period (us, or 0)
  union { Thread *owner; struct Object *file; };   // mutexes | mappings of a large file, whose views read their own part: the file, held; `vf` is their own of it, `manual` that nobody writes in a view (kernel32.c)
  union { int recursion; int armed; };   // mutexes | timers
  int fd;                  // files: a host descriptor (standard handles), or
  struct VFile *vf;        // a file of the app's file system (vfs.c)
  int delete_on_close;
  union { u64 size, key; }; union { u64 view, port; };   // mappings | files: their completion port (windows/ioport.c) and its key
  char name[64];
  Thread *thread;
} Object;
_Static_assert(sizeof(void *) != 4 || sizeof(Object) == 144, "a 32-bit app's blocks would move");
u64 rt_handle_new(Object *o);
Object *rt_handle_get(u64 h);
// 1 when the number can be no object's handle, whatever is open: 0 above all, and PSEUDO_THREAD. It reads nothing but the
// number, so it needs no lock: a wait or a signal on such a handle fails without taking rt_wait_lock (process.c rt_wait)
#define HANDLE_PLACES 65536u   // the table's places; the first is never used
static inline int rt_handle_never(u64 h) { return h < 0x1004 || h >= 0x1000 + 4ull * HANDLE_PLACES || (h & 3); }
Object *rt_object_new(int type);
void rt_handle_close(u64 h);
Object *rt_handle_hold(u64 h);        // the object, which a CloseHandle meanwhile leaves alone until
void rt_object_release(Object *o);    // this
void rt_mapping_free(Object *o);   // kernel32.c: a mapping no handle or view holds, and its bytes (rt_wait_lock held)
void rt_object_drop(Object *o);    // process.c: one hold less, and the object goes with the last (rt_wait_lock held)
#if GUEST_BITS == 32
#define PSEUDO_PROCESS 0xFFFFFFFFull
#define PSEUDO_THREAD 0xFFFFFFFEull
#else
#define PSEUDO_PROCESS 0xFFFFFFFFFFFFFFFFull
#define PSEUDO_THREAD 0xFFFFFFFFFFFFFFFEull
#endif
// every wait and every signal go through this lock and condition
extern pthread_mutex_t rt_wait_lock;
extern pthread_cond_t rt_wait_cond;
void rt_signal(void); // after a change that can satisfy a wait, with rt_wait_lock held
u32 rt_wait(Cpu *c, u32 n, const u64 *handles, int all, u32 ms);
u32 rt_wait_alertable(Cpu *c, u32 n, const u64 *handles, int all, u32 ms);   // WAIT_IO_COMPLETION (0xC0) after the calls queued to the thread
int rt_calls_queue(Object *thread, u64 fn, u64 arg);   // a call queued to a thread; 0: it has ended
int rt_calls_run(Cpu *c);                              // this thread's queued calls, made now: how many
void rt_timer_set(Object *o, int arm, u64 in, u64 period);   // a waitable timer: signalled `in` us from now, then every `period` us (0: once); arm 0: cancelled
// Threads on a virtual clock (process.c; docs/spec/sessions.md, Time). A thread that blocks says so, so that the
// clock can move to the next sleeper's time when every thread waits. Only with a virtual clock.
typedef struct ClockWait {
  struct ClockWait *next;
  u64 wake;                                    // the virtual time it wakes at (since the clock started), or ~0
  pthread_mutex_t *m; pthread_cond_t *cv;      // what wakes it: locked and broadcast when the clock reaches `wake`
  const void *key;                             // what it waits for (rt_clock_release)
  pthread_t self; int armed, released, spin;
  u64 seen; int twice;                         // a thread that spins: the state of the waits at its last Sleep(0), seen twice (process.c)
} ClockWait;
#define CLOCK_NEVER (~0ull)
int rt_clock_threads(void);          // a virtual clock and a frame thread: the rule for threads holds
int rt_clock_other_thread(void);     // ... and this thread is not the frame thread
void rt_clock_sleep(u64 us);         // Sleep on a virtual clock
void rt_clock_spun(void);            // Sleep(0) or SwitchToThread on a virtual clock
// with *m held (the lock of a condition variable cv that `key`'s wakes broadcast): counted as waiting, block once
// (until a wake, the clock reaching `wake`, or a slice of the host's time); the caller looks again and loops
void rt_clock_wait(ClockWait *w, pthread_mutex_t *m, pthread_cond_t *cv, const void *key, u64 wake);
void rt_clock_wait_end(ClockWait *w);    // the wait is over
void rt_clock_release(const void *key);  // a wake for the threads waiting on `key` (before its broadcast)
void rt_clock_host_pending(int d);       // work the host will finish (a GPU fence an event waits for): +1, then -1
void rt_clock_host_busy(void);           // an answer that says the host is still at work: a thread that asks in a loop is not idle

// ---- imports ----
typedef void (*ImportFn)(Cpu *c);
#define IMP(dll, name) void imp_##dll##_##name(Cpu *c)
// ALIAS(dll, "imported name", fn, bytes): an import that is not a C identifier (by ordinal, "#23"; a C++ method,
// "?createSound@System@FMOD@@QAG..."; a name with other characters) is answered by IMP(dll, fn), which removes
// `bytes` of arguments from a 32-bit guest's stack (-1: as the import libraries say for fn). `pisco gen imports`
// collects them into the module's alias table; `pisco census` and the progress map read them as well.
#define ALIAS(dll, name, fn, bytes) extern const int rt_alias_unused_
// a data import: the IAT slot gets the address `rt_data_import` returns
u64 rt_data_import(const char *name);
u64 rt_dynamic_import(const char *dll, const char *name); // GetProcAddress
const char *rt_import_name(u64 addr);
u64 rt_stub_import(const char *full);                     // a named address that only logs (unknown vtable slots)

// ---- the app's recipe (recipe.gen.c, from `pisco gen recipe`) ----
// The virtual CPU's features, one bit each. Without a recipe an app gets all of them.
enum { CPU_FPU = 1, CPU_TSC = 2, CPU_CX8 = 4, CPU_CMOV = 8, CPU_MMX = 0x10, CPU_FXSR = 0x20, CPU_SSE = 0x40, CPU_SSE2 = 0x80, CPU_SSE3 = 0x100,
       CPU_SSSE3 = 0x200, CPU_SSE41 = 0x400, CPU_SSE42 = 0x800, CPU_POPCNT = 0x1000, CPU_CX16 = 0x2000, CPU_PCLMUL = 0x4000 };
extern const unsigned rt_cpu_features;
extern const int rt_heap_fill;   // [quirks] heap_fill, or -1
extern const int rt_pool_work_first;   // [quirks] pool_work_first: milliseconds, 0 without the quirk
extern const int rt_one_processor;     // [quirks] one_processor: 1: the app's code runs in one thread at a time (process.c)
int rt_turn_enter(void);               // for a caller of the app's code other than rt_guest_call: the turn is this thread's; whether it took it
void rt_turn_leave(int took);          // and after the code returned
int rt_host_display(s32 *w, s32 *h, u32 *hz);   // the display the host has (SW_DISPLAY=<w>x<h>@<hz>), 0 when it does not say (clock.c)
extern const int rt_display_hz, rt_vsync_forced;   // run.display's refresh (60 when not said); [quirks] vsync = "forced": 1
extern const int rt_processors;                      // cpu.processors: the processors the system reports (1 when not said)
extern const int rt_display_w, rt_display_h;       // run.display's size: the display's largest mode (0 x 0 when not said)
// registry values: `key` is the full key path ("HKEY_LOCAL_MACHINE\\Software\\..."), a number (REG_DWORD) or a string (REG_SZ)
typedef struct { const char *key, *name, *string; unsigned number; } RegistryValue;
extern const RegistryValue rt_registry[]; extern const unsigned rt_registry_count;

// ---- strings ----
size_t rt_wcslen(const wchar16 *s);
u32 rt_utf8_next(const u8 *s, s64 n, s64 *at);   // the code point at s[*at] of n bytes, U+FFFD for what is no UTF-8; *at goes past it
u32 rt_text_next(const u8 *s, s64 n, s64 *at);   // the same as rt_widen reads: a byte that is no UTF-8 is a letter by itself
char *rt_narrow(const wchar16 *s);          // malloc'd UTF-8
wchar16 *rt_widen_guest(const char *s);     // guest memory (malloc), UTF-16: a unit for each byte
size_t rt_widen(const char *s, wchar16 *out, size_t cap);   // UTF-8 as UTF-16 into `out` (cap units with its zero); its length in units
