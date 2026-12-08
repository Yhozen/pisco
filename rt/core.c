// SPDX-License-Identifier: GPL-2.0-or-later
// What every runtime needs whatever system it imitates: the log, guest memory, the virtual CPU (CPUID, the time
// stamp counter), the search of the lifted functions, random numbers and the end of the process.
#include <stdarg.h>
#include "rt.h"

void rt_log(const char *fmt, ...) { // a line longer than the buffer is written whole (D3DCompile logs whole shader sources)
  char buf[1024]; va_list ap; va_start(ap, fmt); int n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
  if (n < 0) return;
  if (n < (int)sizeof buf) { host_log(buf, (u32)n); return; }
  char *big = malloc((size_t)n + 1); if (!big) { host_log(buf, sizeof buf - 1); return; }
  va_start(ap, fmt); vsnprintf(big, (size_t)n + 1, fmt, ap); va_end(ap);
  host_log(big, (u32)n); free(big);
}
void rt_fatal(const char *fmt, ...) {
  char buf[1024]; va_list ap; va_start(ap, fmt); int n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
  if (n > (int)sizeof buf - 1) n = sizeof buf - 1;
  host_log(buf, (u32)n);
  host_fault(5, 0);
}
void rt_trap(u64 a) { rt_fatal("guest trap (int3 / ud2 / divide error) at 0x%llx", a); }
void rt_unimpl(u64 a) { rt_fatal("instruction at 0x%llx is not lifted yet", a); }

u32 rt_x16_locks[64];   // cmpxchg16b's (rt/cpu.h X16_LOCK)
// Whether the process may have a second thread: the lifted lock instructions are atomic only then (rt/cpu.h LK_*).
// The link wraps pthread_create (tools/build-app.sh: --wrap=pthread_create), so every thread the runtime starts, a
// guest's or its own, sets it first; the new thread sees it (its start comes after the store).
int rt_threads;
#include <pthread.h>
int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) {
  __atomic_store_n(&rt_threads, 1, __ATOMIC_SEQ_CST);
  return __real_pthread_create(t, a, f, x);
}

// ---- memory: guest regions come from the top of linear memory; malloc shares it through sbrk ----
static pthread_mutex_t mem_lock = PTHREAD_MUTEX_INITIALIZER;
// Zeroes whole pages (4 KiB, at a page) that are not zero already: a page never written is read as the system's zero
// page and stays so, which costs no memory (Linux), where memset would make every page resident.
void rt_zero_pages(u64 at, u64 size) {
  for (u64 p = at; p < at + size; p += 4096) {
    const u64 *w = (const u64 *)(uptr)p; u64 any = 0;
    for (int i = 0; i < 512; i += 4) any |= w[i] | w[i + 1] | w[i + 2] | w[i + 3];
    if (any) memset((void *)(uptr)p, 0, 4096);
  }
}
#if defined(__wasm64__) || (defined(__wasm__) && GUEST_BITS == 64)
#define RT_SPANS 1
// A 64-bit app's region of 1 MiB or more (docs/memory.md) comes straight from memory.grow, above what malloc has
// then (malloc's sbrk takes a signed size: in wasm32 it could not give 2 GiB or more at once). Its pages are new, so
// zero already, and cost no memory until they are touched: a reservation of gigabytes is cheap. Released, its range
// goes on a list of free ranges, which later regions take first (first fit, merged with their neighbours). Such a
// range may have been written, and wasm cannot give pages back to the system, so it is zeroed when it is taken
// again (rt_zero_pages).
typedef struct Span { u64 at, size; int dirty; struct Span *next; } Span;
static Span *free_spans, *live_spans;   // free: by address; live: the regions handed out
#define SPAN_MIN (1ull << 20)
static void span_put(u64 at, u64 size, int dirty) {   // a free range, merged with the ones it touches
  Span **p = &free_spans;
  while (*p && (*p)->at + (*p)->size < at) p = &(*p)->next;
  if (*p && (*p)->at + (*p)->size == at) {   // after *p
    (*p)->size += size; (*p)->dirty |= dirty;
    Span *n = (*p)->next;
    if (n && (*p)->at + (*p)->size == n->at) { (*p)->size += n->size; (*p)->dirty |= n->dirty; (*p)->next = n->next; free(n); }
    return;
  }
  if (*p && at + size == (*p)->at) { (*p)->at = at; (*p)->size += size; (*p)->dirty |= dirty; return; }
  Span *s = malloc(sizeof *s); s->at = at; s->size = size; s->dirty = dirty; s->next = *p; *p = s;
}
static u64 span_take(u64 size, u64 align) {   // under mem_lock
  size = (size + 0xFFFF) & ~0xFFFFull;
  for (Span **p = &free_spans; *p; p = &(*p)->next) {
    Span *s = *p; u64 at = (s->at + align - 1) & ~(align - 1);
    if (at + size > s->at + s->size) continue;
    u64 start = s->at, end = s->at + s->size; int dirty = s->dirty;
    *p = s->next; free(s);
    if (at > start) span_put(start, at - start, dirty);
    if (end > at + size) span_put(at + size, end - at - size, dirty);
    if (dirty) rt_zero_pages(at, size);
    return at;
  }
  u64 have = (u64)__builtin_wasm_memory_size(0) * 65536, at = (have + align - 1) & ~(align - 1);
  if (__builtin_wasm_memory_grow(0, (at + size - have) / 65536) == (uptr)-1) return 0;
  if (at > have) span_put(have, at - have, 0);
  return at;
}
u64 rt_span_alloc(u64 size, u64 align) {   // zeroed, 64 KiB pages; 0 when memory cannot grow so far
  if (align < 65536) align = 65536;
  pthread_mutex_lock(&mem_lock);
  u64 at = span_take(size, align);
  if (at) { Span *l = malloc(sizeof *l); l->at = at; l->size = (size + 0xFFFF) & ~0xFFFFull; l->dirty = 0; l->next = live_spans; live_spans = l; }
  pthread_mutex_unlock(&mem_lock);
  return at;
}
static int span_release(u64 at) {   // 1 when `at` starts a region rt_span_alloc gave
  pthread_mutex_lock(&mem_lock);
  for (Span **p = &live_spans; *p; p = &(*p)->next) if ((*p)->at == at) {
    Span *l = *p; *p = l->next; span_put(l->at, l->size, 1); free(l);
    pthread_mutex_unlock(&mem_lock); return 1;
  }
  pthread_mutex_unlock(&mem_lock); return 0;
}
#endif
u64 rt_valloc(u64 size, u64 align) {
  if (align < 4096) align = 4096;
  size = (size + 4095) & ~4095ull;
#ifdef RT_SPANS
  if (size >= SPAN_MIN) return rt_span_alloc(size, align);
#endif
  if (size != (size_t)size) return 0;   // (wasm32: 4 GiB or more cannot be, and must not wrap to a small block)
  pthread_mutex_lock(&mem_lock);
  void *p = aligned_alloc(align, size); // dlmalloc takes big blocks straight from sbrk
  pthread_mutex_unlock(&mem_lock);
  if (!p) return 0;
#if GUEST_BITS == 32
  // a 32-bit program that is not large-address-aware expects every pointer below 2 GiB
  if ((u64)(uptr)p + size > 0x80000000ull) { free(p); return 0; }
#endif
  rt_zero_pages((u64)(uptr)p, size);   // (a big block fresh from sbrk is zero, and stays unwritten)
  return (u64)(uptr)p;
}
void rt_vfree(u64 a) {   // (a host address: the same as GP(a) where guest addresses are)
#ifdef RT_SPANS
  if (span_release(a)) return;
#endif
  free((void *)(uptr)a);
}

// A loop enters its function again (rt/cpu.h AGAIN) through here: called in the function itself, the compiler
// makes the call a jump to the function's start, which is the loop it was, in the code it was in.
void rt_again(Cpu *c, void (*fn)(Cpu *)) { fn(c); }

// ---- lifted functions: an indirect call or jump finds its target by address ----
// A direct-mapped cache in front of the binary search: each slot holds an index into fn_addrs, checked against
// the address on use, so a stale or racing slot only costs the search (u32 slots: whole loads and stores).
static u32 fn_cache[4096];
int rt_fn_index(u64 t) {
  u32 h = (u32)(t ^ (t >> 12)) & 4095, k = __atomic_load_n(&fn_cache[h], __ATOMIC_RELAXED);
  if (k < fn_count && fn_addrs[k] == t) return (int)k;
  unsigned lo = 0, hi = fn_count;
  while (lo < hi) { unsigned m = (lo + hi) / 2; if (fn_addrs[m] < t) lo = m + 1; else hi = m; }
  if (lo < fn_count && fn_addrs[lo] == t) { __atomic_store_n(&fn_cache[h], (u32)lo, __ATOMIC_RELAXED); return (int)lo; }
  return -1;
}
// The targets found last, 1,024 of them by a hash of the address: a call that goes where one went before is one load
// and one compare, where the search over a program's functions (16,000 in Stockfish) is 14 steps. An entry is one
// 64-bit word, the address's low half and the function's index plus one, so threads that share the table each read
// a whole entry.
static u64 call_cache[1024];
void rt_dispatch(Cpu *c, u64 t) {
  u64 *e = &call_cache[((u32)t * 0x9e3779b1u) >> 22], v = __atomic_load_n(e, __ATOMIC_RELAXED);
  if ((u32)v == (u32)t && v >> 32 && !(t >> 32)) { fn_ptrs[(v >> 32) - 1](c); return; }
  int i = rt_fn_index(t);
  if (i >= 0) { if (!(t >> 32)) __atomic_store_n(e, ((u64)(i + 1) << 32) | (u32)t, __ATOMIC_RELAXED); fn_ptrs[i](c); return; }
#ifdef GUEST_DOS
  if (dos_call_copy(c, t)) return;
#endif
#if GUEST_BITS == 32 && defined(__wasm__)
  // what is there (code the program made or loaded, or a pointer gone wrong) and the registers, to tell which
  if (t + 16 <= __builtin_wasm_memory_size(0) * 65536ull) {
    const u8 *b = (const u8 *)(uptr)t;
    rt_log("at 0x%llx: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x; eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x esp %x", t,
           b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15],
           (u32)R[RAX], (u32)R[RBX], (u32)R[RCX], (u32)R[RDX], (u32)R[RSI], (u32)R[RDI], (u32)R[RBP], (u32)R[RSP]);
  }
#endif
  rt_fatal("indirect call or jump to 0x%llx, which is no lifted function (return address 0x%llx)", t, (u64)MP(R[RSP]));
}

void rt_call_ic(Cpu *c, u64 t, u64 *ic) {
  int i = t >> 32 ? -1 : rt_fn_index(t);
  if (i >= 0) { __atomic_store_n(ic, ((u64)(i + 1) << 32) | (u32)t, __ATOMIC_RELAXED); fn_ptrs[i](c); return; }
  rt_call(c, t);
}

volatile u32 rt_last_pc;
// --trace-pc: the last 256 blocks entered, and SW_BREAK=<hex address>: when that block is entered, the registers,
// the top of the stack and the blocks before it are logged (the run goes on); SW_BREAK_SKIP=<n>: from its n+1th time
volatile u32 rt_pc_ring[257];   // (the host reads it after a trap: [256] is where the next one goes)
#define pc_ring rt_pc_ring
#define pc_at rt_pc_ring[256]
static s64 break_at = -2;
void rt_pc(Cpu *c, u32 pc) {
  rt_last_pc = pc; pc_ring[pc_at++ & 255] = pc;
  // SW_WATCH=<hex address>: a guest byte checked as each block is entered; a change is logged with the blocks before it
  static s64 watch = -2; static int watched = -1, watch_said;
  if (watch == -2) { const char *e = getenv("SW_WATCH"); watch = e && *e ? (s64)strtoull(e, 0, 16) : -1; }
  if (watch >= 0 && watch_said < 20) {
    int now = M8((u64)watch);
    if (watched >= 0 && now != watched) {
      char b[400]; int n = 0; watch_said++;
      for (int i = 24; i >= 1; i--) n += snprintf(b + n, sizeof b - n, " %x", pc_ring[(pc_at - 1 - i) & 255]);
      rt_log("watch 0x%llx: 0x%02x -> 0x%02x entering 0x%x, after%s", (unsigned long long)watch, watched, now, pc, b);
    }
    watched = now;
  }
  if (break_at == -2) { const char *e = getenv("SW_BREAK"); break_at = e ? (s64)strtoull(e, 0, 16) : -1; }
  if ((s64)pc != break_at) return;
  static s64 skip = -1; if (skip < 0) { const char *e = getenv("SW_BREAK_SKIP"); skip = e ? strtoll(e, 0, 10) : 0; }   // (the first N times: not logged)
  if (skip > 0) { skip--; return; }
  rt_log("break at 0x%x: eax %08x ecx %08x edx %08x ebx %08x esp %08x ebp %08x esi %08x edi %08x", pc, (u32)R[0], (u32)R[1], (u32)R[2], (u32)R[3], (u32)R[4], (u32)R[5], (u32)R[6], (u32)R[7]);
  char line[200]; int n = 0;
  for (int i = 0; i < 8; i++) n += snprintf(line + n, sizeof line - n, " %08x", M32(R[4] + 4 * i));
  rt_log("  stack:%s", line);
  if (R[5] >= 0x1000) { n = 0; for (int i = 0; i < 8; i++) n += snprintf(line + n, sizeof line - n, " %08x", M32(R[5] + 4 * i)); rt_log("  [ebp]:%s", line); }
  n = 0; for (int i = 32; i >= 1; i--) n += snprintf(line + n, sizeof line - n, " %x", pc_ring[(pc_at - 1 - i) & 255]);
  rt_log("  blocks before:%s", line);
  // SW_BREAK_DUMP=<hex address or register name>[+<hex offset>],<bytes>: memory there too
  const char *d = getenv("SW_BREAK_DUMP");
  if (d) {
    static const char *names[8] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    u32 a = 0; const char *q = d; int r = -1;
    for (int i = 0; i < 8; i++) if (!strncmp(d, names[i], 3)) r = i;
    if (r >= 0) { a = (u32)R[r]; q = d + 3; if (*q == '+') a += (u32)strtoul(q + 1, (char **)&q, 16); else if (*q == '-') a -= (u32)strtoul(q + 1, (char **)&q, 16); }
    else a = (u32)strtoul(d, (char **)&q, 16);
    u32 len = *q == ',' ? (u32)strtoul(q + 1, 0, 10) : 64;
    for (u32 o = 0; o < len; o += 16) { n = snprintf(line, sizeof line, "  %08x:", a + o); for (u32 k = 0; k < 16 && o + k < len; k++) n += snprintf(line + n, sizeof line - n, " %02x", M8(a + o + k)); rt_log("%s", line); }
  }
}

// ---- the virtual CPU: what CPUID reports decides which code paths an app takes ----
// (weak: a machine's runtime, rt/microvm-x64, has its own CPU)
__attribute__((weak)) void rt_cpuid(Cpu *c) {
  u32 leaf = (u32)R[RAX], sub = (u32)R[RCX], a = 0, b = 0, d = 0, cx = 0;
  (void)sub;
  switch (leaf) {
  case 0: a = 0xD; b = 0x756E6547; d = 0x49656E69; cx = 0x6C65746E; break; // GenuineIntel
  case 1:
    a = 0x000906EA; b = (8u << 16) | (8u << 8);
    { unsigned f = rt_cpu_features; // the app's recipe may leave features out (an old app must not pick MMX paths)
      cx = (f & CPU_SSE3 ? 1u << 0 : 0) | (f & CPU_PCLMUL ? 1u << 1 : 0) | (f & CPU_SSSE3 ? 1u << 9 : 0) | (f & CPU_CX16 ? 1u << 13 : 0)
         | (f & CPU_SSE41 ? 1u << 19 : 0) | (f & CPU_SSE42 ? 1u << 20 : 0) | (f & CPU_POPCNT ? 1u << 23 : 0);
      d = (f & CPU_FPU ? 1u << 0 : 0) | (f & CPU_TSC ? 1u << 4 : 0) | (f & CPU_CX8 ? 1u << 8 : 0) | (f & CPU_CMOV ? 1u << 15 : 0)
        | (f & CPU_MMX ? 1u << 23 : 0) | (f & CPU_FXSR ? 1u << 24 : 0) | (f & CPU_SSE ? 1u << 25 : 0) | (f & CPU_SSE2 ? 1u << 26 : 0); }
    break;
  case 0x80000000: a = 0x80000007; break;
  case 0x80000001: cx = 1u << 0; d = (1u << 11) | (1u << 20) | (1u << 29); break; // LAHF; SYSCALL NX LM
  case 0x80000002: case 0x80000003: case 0x80000004: {
    static const char brand[48] = "pisco virtual CPU (lifted x86-64)";
    const u32 *w = (const u32 *)(brand + 16 * (leaf - 0x80000002)); a = w[0]; b = w[1]; cx = w[2]; d = w[3]; break;
  }
  // the time stamp counter runs at one rate whatever the CPU does (rt_rdtsc: a 3 GHz count of a steady clock):
  // invariant, as Tracy (ezEngine's profiler) checks before it times anything
  case 0x80000007: d = 1u << 8; break;
  }
  R[RAX] = a; R[RBX] = b; R[RCX] = cx; R[RDX] = d;
}
#if GUEST_BITS == 32
u64 rt_rdtsc(void) { return rt_uptime_us() * 3000; } // a 3 GHz counter on the app's clock
#else
__attribute__((weak)) u64 rt_rdtsc(void) { return (u64)(host_now_us() * 3000.0); }
#endif

// ---- the end of the process ----
HOST("exit") __attribute__((noreturn)) void host_exit(u32 code);
void (*rt_exit_hook)(void);
__attribute__((weak)) void vfs_sync_open(void) {}   // rt/vfs.c, where a runtime has it: files still open are saved
void rt_exit_process(u32 code) { void (*hook)(void) = rt_exit_hook; rt_exit_hook = 0; if (hook) hook(); vfs_sync_open(); host_exit(code); }

u64 rt_random64(void) { u64 v = 0; arc4random_buf(&v, sizeof v); return v; }
