// SPDX-License-Identifier: GPL-2.0-or-later
// What every runtime needs whatever system it imitates: the log, guest memory, the virtual CPU (CPUID, the time
// stamp counter), the search of the lifted functions, random numbers and the end of the process.
#include <errno.h>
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
#ifdef __wasm__
// The one place that takes new memory, for malloc (sbrk) and for the regions below; docs/memory.md, "Who may grow the
// memory". memory_end is the end of what was handed out. The module's memory goes on past it: when less than half of
// RESERVE is left there, it is grown to a whole one. So a page of a request up to that half was added by an earlier
// growth. That matters because V8 lets a thread use pages that another has just added in plain loads and stores only:
// atomics, memory.copy and memory.fill (memcpy, memset, calloc) check against the thread's own note of the memory's
// size, which it renews when it next calls a function, and trap until then.
// A Linux app's process has none: it has one thread, so no other's note can be old, and a fork copies the memory whole
// (web/kernel.mjs), which makes every page of the copy resident, the untouched ones too.
#ifndef RESERVE_MIB   // (to measure with another: OPT="-O2 -DRESERVE_MIB=512" tools/build-app.sh)
#ifdef GUEST_LINUX
#define RESERVE_MIB 0
#else
#define RESERVE_MIB 512
#endif
#endif
#define RESERVE ((u64)RESERVE_MIB << 20)
static pthread_mutex_t end_lock = PTHREAD_MUTEX_INITIALIZER;   // (the last taken: nothing else is locked under it)
static u64 memory_end;
static int reach(u64 end) {   // the module's memory goes past `end`; 0 when it cannot (under end_lock)
  static u64 refused = ~0ull;   // the lowest end the host has refused: not asked for again, only what a request needs
  u64 have = (u64)__builtin_wasm_memory_size(0) * 65536;
  if (end + RESERVE / 2 <= have) return 1;
  have = (u64)__builtin_wasm_memory_grow(0, 0) * 65536;   // (the size itself: this thread's note of it may be old)
  for (u64 more = RESERVE; more >= 65536; more /= 2) {   // near the module's most: half of the reserve, a quarter, ...
    if (end + more / 2 <= have) return 1;
    if (end + more >= refused) continue;
    if (__builtin_wasm_memory_grow(0, (end + more - have) / 65536) != (uptr)-1) return 1;
    refused = end + more;
  }
  return end <= have || __builtin_wasm_memory_grow(0, (end - have + 65535) / 65536) != (uptr)-1;
}
static u64 end_now(void) { return memory_end ? memory_end : (memory_end = (u64)__builtin_wasm_memory_size(0) * 65536); }   // (at first all there is: malloc starts with it)
u64 rt_memory_end(void) { pthread_mutex_lock(&end_lock); u64 e = end_now(); pthread_mutex_unlock(&end_lock); return e; }
u64 rt_memory_take(u64 size, u64 align, u64 *from) {   // whole 64 KiB pages at a multiple of `align`, or 0; *from: where the memory ended before
  pthread_mutex_lock(&end_lock);
  u64 start = end_now(), at = (start + align - 1) & ~(align - 1);
  if (reach(at + size)) memory_end = at + size; else at = 0;
  pthread_mutex_unlock(&end_lock);
  if (from) *from = start;
  return at;
}
int rt_memory_past(u64 top) {   // an image lies below `top`: nothing handed out from now on does
  pthread_mutex_lock(&end_lock);
  int ok = end_now() >= top || reach(top);
  if (ok && memory_end < top) memory_end = top;
  pthread_mutex_unlock(&end_lock);
  return ok;
}
#endif
#if defined(__wasm64__) || (defined(__wasm__) && GUEST_BITS == 64)
#define RT_SPANS 1
// A 64-bit app's region of 1 MiB or more (docs/memory.md) comes straight from rt_memory_take, above what malloc has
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
    rt_memory_seen(at, size);   // (another thread may have added it since this one last looked)
    if (dirty) rt_zero_pages(at, size);
    return at;
  }
  u64 from, at = rt_memory_take(size, align, &from);
  if (at > from) span_put(from, at - from, 0);
  return at;
}
// The C library's sbrk, which malloc grows its heap with, for apps whose regions grow the memory too (who may grow it:
// docs/memory.md). wasi-libc's malloc (dlmalloc, sys_alloc) starts out believing that nobody else does: it asks for
// what is missing beside its last free block, then, when that did not follow its heap, for the rest, and takes the
// two for one piece. A region another thread took in between would be inside malloc's heap, and both would write
// there. So its first request is refused: from then on it asks for each piece whole ("noncontiguous"; pieces that do
// follow each other it still joins). Then it asks sbrk(0) where the piece ends: that is the end of malloc's last piece,
// which is not the memory's when a region came after it.
void *sbrk(intptr_t n) {   // under malloc's lock
  static u64 end; static int asked;
  if (!n) return (void *)(uptr)(end ? end : rt_memory_end());
  if (n < 0 || n & 0xFFFF) abort();   // (as the library's)
  if (!asked) { asked = 1; return (void *)-1; }
  u64 at = rt_memory_take((u64)n, 65536, 0);
  if (!at) { errno = ENOMEM; return (void *)-1; }
  end = at + (u64)n;
  return (void *)(uptr)at;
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
#if GUEST_BITS == 32
u64 rt_valloc_limit = 0x80000000ull;   // where a 32-bit program's regions end: 4 GiB for a large-address-aware exe (process.c)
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
  // a 32-bit program expects every pointer below 2 GiB, unless its exe says it is large-address-aware
  if ((u64)(uptr)p + size > rt_valloc_limit) { free(p); return 0; }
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
// The targets found last (rt.h rt_call_found)
u64 rt_calls[1024];
_Static_assert(sizeof rt_calls[0] == 8 && __atomic_always_lock_free(8, 0), "an entry of rt_calls is read and written whole");
void rt_dispatch(Cpu *c, u64 t) {
  if (rt_call_found(c, t)) return;
  int i = rt_fn_index(t);
  if (i >= 0) { if (!(t >> 32)) __atomic_store_n(RT_CALL_ENTRY(t), (u64)(uptr)fn_ptrs[i] << 32 | (u32)t, __ATOMIC_RELAXED); fn_ptrs[i](c); return; }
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
void rt_cpuid(Cpu *c) {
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
__attribute__((weak)) u64 rt_rdtsc(void) { return rt_clock_held() ? rt_uptime_us() * 3000 : (u64)(host_now_us() * 3000.0); }
#endif

// ---- the end of the process ----
HOST("exit") __attribute__((noreturn)) void host_exit(u32 code);
void (*rt_exit_hook)(void);
__attribute__((weak)) void vfs_sync_open(void) {}   // rt/vfs.c, where a runtime has it: files still open are saved
__attribute__((weak)) void rt_registry_sync(void) {}   // rt/windows/registry.c: what the app changed in the registry is kept
void rt_exit_process(u32 code) { void (*hook)(void) = rt_exit_hook; rt_exit_hook = 0; if (hook) hook(); vfs_sync_open(); rt_registry_sync(); host_exit(code); }

u64 rt_random64(void) { u64 v = 0; arc4random_buf(&v, sizeof v); return v; }
