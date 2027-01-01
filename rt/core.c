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
// A 64-bit app's region of 64 KiB or more (a Linux app's: of 1 MiB or more), or at a multiple of that as VirtualAlloc's
// are (docs/memory.md), comes
// straight from rt_memory_take, in units of 64 KiB (malloc's sbrk takes a signed size: in wasm32 it could not give
// 2 GiB or more at once; and malloc lays a header before each block, so between two blocks of 64 KiB at multiples of
// 64 KiB it leaves nearly as much again). New pages are zero already, and cost no memory until they are touched: a
// reservation of gigabytes is cheap. A released region's units are free: later regions take the lowest place that is
// large enough. They may have been written, and wasm cannot give pages back to the system, so they are zeroed when
// they are taken again (rt_zero_pages).
// `unit_free` has a bit for each free unit. Over its words lies a tree that knows, for each half, quarter, ... of the
// memory, its longest run of free units and those at its two ends: the lowest run of n units is found in one way down.
#define UNIT 65536ull
#ifdef __wasm64__
#define UNIT_WORDS 4096u   // 16 GiB, the most a 64-bit memory can have
#else
#define UNIT_WORDS 1024u
#endif
static u64 unit_free[UNIT_WORDS], unit_used[UNIT_WORDS];   // used: free, and written perhaps
static u32 unit_len[UNIT_WORDS * 64];                      // a region's units, at its first
static struct { u32 low, high, most; } run[2 * UNIT_WORDS];   // the free units at the part's start, at its end, the longest run; [1]: all, [UNIT_WORDS + k]: word k
static void run_word(u32 k) {
  u64 w = unit_free[k], x = w; u32 m = 0;
  for (; x; x &= x << 1) m++;
  run[UNIT_WORDS + k].low = ~w ? (u32)__builtin_ctzll(~w) : 64; run[UNIT_WORDS + k].high = ~w ? (u32)__builtin_clzll(~w) : 64; run[UNIT_WORDS + k].most = m;
}
static void units_set(u32 at, u32 n, int is_free, int used) {   // n >= 1
  u32 a = at >> 6, b = (at + n - 1) >> 6;
  for (u32 k = a; k <= b; k++) {
    u64 m = ~0ull; if (k == a) m &= ~0ull << (at & 63); if (k == b) m &= ~0ull >> (63 - ((at + n - 1) & 63));
    unit_free[k] = is_free ? unit_free[k] | m : unit_free[k] & ~m; unit_used[k] = used ? unit_used[k] | m : unit_used[k] & ~m;
    run_word(k);
  }
  u32 len = 64;   // of each half
  for (a = (a + UNIT_WORDS) >> 1, b = (b + UNIT_WORDS) >> 1; a; a >>= 1, b >>= 1, len *= 2) for (u32 k = a; k <= b; k++) {
    u32 l = 2 * k, r = l + 1, both = run[l].high + run[r].low, m = run[l].most > run[r].most ? run[l].most : run[r].most;
    run[k].low = run[l].low == len ? len + run[r].low : run[l].low; run[k].high = run[r].high == len ? len + run[l].high : run[r].high; run[k].most = both > m ? both : m;
  }
}
static u32 units_find(u32 n) {   // the lowest run of n free units, or ~0
  if (run[1].most < n) return ~0u;
  u32 k = 1, at = 0, len = UNIT_WORDS * 32;   // of each half
  for (; k < UNIT_WORDS; len /= 2) {
    k *= 2;
    if (run[k].most >= n) continue;
    if (run[k].high + run[k + 1].low >= n) return at + len - run[k].high;
    k++; at += len;
  }
  u64 w = unit_free[k - UNIT_WORDS];
  for (u32 i = 1; i < n; i++) w &= w >> 1;
  return at + (u32)__builtin_ctzll(w);
}
// n free units for `size` bytes that end in the last of them. Only the pages asked for are made zero there: nobody is given
// the rest of a unit that holds a region, and released, all of the region's units count as used again (span_release)
static u64 units_take(u32 at, u32 n, u64 size) {
  for (u32 i = at; i < at + n; i++) if (unit_used[i >> 6] >> (i & 63) & 1) {
    u64 left = size - (i - at) * UNIT;
    rt_memory_seen(i * UNIT, UNIT); rt_zero_pages(i * UNIT, left < UNIT ? left : UNIT);   // (another thread may have added it since this one last looked)
  }
  units_set(at, n, 0, 0);
  return at * UNIT;
}
static u64 span_take(u64 size, u64 align) {   // under mem_lock
  if (size > UNIT_WORDS * 64 * UNIT) return 0;
  if (align < UNIT) align = UNIT;
  u32 n = (u32)((size + UNIT - 1) / UNIT), more = align > UNIT ? (u32)(align / UNIT) - 1 : 0, at = units_find(n + more);
  if (at != ~0u) return units_take((at + more) & ~more, n, size);
  // the free units at the memory's end, and what is missing after them
  u64 end = rt_memory_end(), from; u32 e = (u32)(end / UNIT), tail = 0;
  if (!more) while (tail < e && unit_free[(e - 1 - tail) >> 6] >> ((e - 1 - tail) & 63) & 1) tail++;   // (fewer than n)
  u64 a = rt_memory_take((n - tail) * UNIT, align, &from);
  if (tail && a && a != end) { units_set((u32)(a / UNIT), n - tail, 1, 0); tail = 0; a = rt_memory_take(n * UNIT, align, &from); }   // (malloc took what was there)
  if (!a) return 0;
  if (a > from) units_set((u32)(from / UNIT), (u32)((a - from) / UNIT), 1, 0);
  return tail ? units_take(e - tail, tail, tail * UNIT) : a;   // (tail < n: the region goes on past them)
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
u64 rt_span_alloc(u64 size, u64 align) {   // zeroed, whole units; 0 when memory cannot grow so far
  pthread_mutex_lock(&mem_lock);
  u64 at = span_take(size, align);
  if (at) unit_len[at / UNIT] = (u32)((size + UNIT - 1) / UNIT);
  pthread_mutex_unlock(&mem_lock);
  return at;
}
static int span_release(u64 at) {   // 1 when `at` starts a region rt_span_alloc gave
  if (at % UNIT || at / UNIT >= UNIT_WORDS * 64) return 0;
  pthread_mutex_lock(&mem_lock);
  u32 u = (u32)(at / UNIT), n = unit_len[u];
  if (n) { unit_len[u] = 0; units_set(u, n, 1, 1); }
  pthread_mutex_unlock(&mem_lock); return n != 0;
}
#endif
#if GUEST_BITS == 32
u64 rt_valloc_limit = 0x80000000ull;   // where a 32-bit program's regions end: 4 GiB for a large-address-aware exe (process.c)
#endif
u64 rt_valloc(u64 size, u64 align) {
  if (align < 4096) align = 4096;
  size = (size + 4095) & ~4095ull;
#ifdef RT_SPANS
#ifdef GUEST_LINUX
  // A Linux app's of less than 1 MiB are malloc's, and so from the 64 MiB a process starts with while there is room: its
  // mmap asks for a multiple of 4 KiB only, so malloc loses little between two, and each fork copies the memory whole
  if (size >= 1u << 20) return rt_span_alloc(size, align);
#else
  if (size >= UNIT || align >= UNIT) return rt_span_alloc(size ? size : 4096, align);
#endif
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
#ifdef RT_LATE_LIFT
// Code the program made as it runs (LATE=1, tools/late-lift.sh): the host translates what is at t now and gives back
// its function's slot in the table, or 0. The translation's data and stack are in rt_late_area.
__attribute__((import_module("host"), import_name("late_lift"))) u32 host_late_lift(u32 t, u32 base, u32 size);
u8 rt_late_area[16 << 20] __attribute__((aligned(65536)));
#endif
#ifdef RT_INTERP
#include "rt.h"
void interp_load(const u32 *r, u32 fs, u32 ip); int interp_run(u32 *r, u32 *ip, u32 lo, u32 hi, u32 ret, u32 sp0); int interp_exception(void);
extern u64 interp_count;
// how many different byte values dominate the first MiB of code: a count, and nothing of what is there
static void rt_randomness(void) {
  static u32 h[256]; __builtin_memset(h, 0, sizeof h);
  for (u32 a = 0x401000; a < 0x501000; a++) h[M8(a)]++;
  rt_log("first MiB of code: %u int3 bytes, %u zero bytes of 1048576", h[0xCC], h[0]);
}
// SW_INTERP=<dll>: that module's code is interpreted; what it calls outside itself runs as ever
static int rt_interpret(Cpu *c, u32 t) {
  static const ModuleDef *m; static int looked;
  if (!looked) { const char *e = getenv("SW_INTERP"); if (e && *e) { m = rt_module_named(e); looked = m != 0; } }
  if (!m || t - (u32)m->base >= (u32)m->size) return 0;
  u32 ret = M32(R[RSP]), sp0 = (u32)R[RSP], ip = t, r[8];
  for (;;) {
    for (int i = 0; i < 8; i++) r[i] = (u32)R[i];
    interp_load(r, (u32)c->fs_base, ip);
    int bad = interp_run(r, &ip, (u32)m->base, (u32)m->base + (u32)m->size, ret, sp0);
    for (int i = 0; i < 8; i++) R[i] = r[i];
    if (bad) rt_fatal("interpreter: exception %d at 0x%x after %llu instructions", interp_exception(), ip, interp_count);
    if (ip == ret && (u32)R[RSP] > sp0) break;
    u32 back = M32(R[RSP]);
    static int told; if (rt_trace && told++ < 200) { const char *n = rt_import_name(ip); rt_log("interp: out to %s 0x%x, back to 0x%x (%llu instructions)", n ? n : "code", ip, back, interp_count); }
    const char *n = rt_import_name(ip);
    if (n && __builtin_strstr(n, "MessageBox")) {
      u32 sp = (u32)R[RSP]; int wide = n[__builtin_strlen(n) - 1] == 'W';
      for (int k = 2; k <= 3; k++) { u32 p = M32(sp + 4 * k); char b[400]; int i = 0; for (; p && i < 399; i++) { u32 ch = wide ? M16(p + 2 * i) : M8(p + i); if (!ch) break; b[i] = ch < 128 ? (char)ch : '?'; } b[i] = 0; rt_log("MessageBox %s: %s", k == 2 ? "says" : "title", b); }
    }
    rt_call(c, ip);
    ip = back;
  }
  static int said; if (said++ < 20) { rt_log("interp: 0x%x returned after %llu instructions in all", t, interp_count); rt_randomness(); }
  return 1;
}
#endif
#ifdef RT_INTERP
// SW_INTERP_ANY=1: whatever has no translated function is interpreted, until it reaches one that does, an import, or
// its caller. No compiler at run time, nothing written out
int interp_run_any(u32 *r, u32 *ip, u32 ret, u32 sp0, const u8 *has, u32 base, u32 span, u32 tok, u32 toks);
static int rt_interpret_any(Cpu *c, u32 t) {
  static int on = -1; static u8 *has; static u32 base, span;
  if (on < 0) { const char *e = getenv("SW_INTERP_ANY"); on = e && *e == '1';
    if (on && fn_count) { base = (u32)fn_addrs[0]; span = (u32)fn_addrs[fn_count - 1] - base + 1; has = calloc(span / 8 + 1, 1);
      for (unsigned i = 0; i < fn_count; i++) { u32 a = (u32)fn_addrs[i] - base; has[a >> 3] |= 1 << (a & 7); } } }
  if (!on) return 0;
  u32 ret = M32(R[RSP]), sp0 = (u32)R[RSP], ip = t, r[8];
  for (;;) {
    for (int i = 0; i < 8; i++) r[i] = (u32)R[i];
    interp_load(r, (u32)c->fs_base, ip);
    int bad = interp_run_any(r, &ip, ret, sp0, has, base, span, (u32)import_base, 8 * 32768);
    for (int i = 0; i < 8; i++) R[i] = r[i];
    if (bad) rt_fatal("interpreter: exception %d at 0x%x", interp_exception(), ip);
    if (ip == ret && (u32)R[RSP] > sp0) break;
    u32 back = M32(R[RSP]); rt_call(c, ip); ip = back;
  }
  static int said; if (said++ < 5) rt_log("interp: 0x%x, untranslated, returned after %llu instructions in all", t, interp_count);
  return 1;
}
#endif
void rt_dispatch(Cpu *c, u64 t) {
#ifdef RT_INTERP
  if (rt_interpret(c, (u32)t)) return;
#endif
  if (rt_call_found(c, t)) return;
  int i = rt_fn_index(t);
  if (i >= 0) { if (!(t >> 32)) __atomic_store_n(RT_CALL_ENTRY(t), (u64)(uptr)fn_ptrs[i] << 32 | (u32)t, __ATOMIC_RELAXED); fn_ptrs[i](c); return; }
#ifdef GUEST_DOS
  if (dos_call_copy(c, t)) return;
  if (dos_call_made(c, (u32)t)) return;
#endif
#ifdef RT_INTERP
  if (rt_interpret_any(c, (u32)t)) return;
#endif
#ifdef RT_LATE_LIFT
  { const ModuleDef *m = rt_module_of(t);   // outside any image: the 64 KiB block it is in, and the next
    u32 k = host_late_lift((u32)t, m ? (u32)m->base : (u32)t & ~0xFFFFu, m ? (u32)m->size : 0x20000);
    if (k) { __atomic_store_n(RT_CALL_ENTRY(t), (u64)k << 32 | (u32)t, __ATOMIC_RELAXED); ((void (*)(Cpu *))(uptr)k)(c); return; } }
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
  // The caches, those Windows' bases tell of too (rt/kernel32.c proc_caches): 32 KiB of data and of instructions, 256 KiB,
  // 12 MiB, each in lines of 64 bytes. A size of 0 is no answer a processor gives: the memcpy of Intel's compiler takes
  // every copy of 64 bytes and more for one larger than the cache then, and jumps by a table past its end
  case 2: a = 0x76036301; b = 0x00F0B5FF; d = 0x00C30000; break;   // (0xFF: leaf 4 says it)
  case 4: {
    static const struct { u32 type, level, ways, sets, how; } k[4] = {{1, 1, 8, 64, 0}, {2, 1, 8, 64, 0}, {3, 2, 4, 1024, 0}, {3, 3, 16, 12288, 6}};   // (type 3: both; how: the third holds the others', and hashes its sets)
    if (sub < 4) { a = k[sub].type | k[sub].level << 5 | 1u << 8; b = 63 | (k[sub].ways - 1) << 22; cx = k[sub].sets - 1; d = k[sub].how; }
    break;
  }
  case 0x80000000: a = 0x80000007; break;
  case 0x80000001: cx = 1u << 0; d = (1u << 11) | (1u << 20) | (1u << 29); break; // LAHF; SYSCALL NX LM
  case 0x80000002: case 0x80000003: case 0x80000004: {
    static const char brand[48] = "pisco virtual CPU (lifted x86-64)";
    const u32 *w = (const u32 *)(brand + 16 * (leaf - 0x80000002)); a = w[0]; b = w[1]; cx = w[2]; d = w[3]; break;
  }
  case 0x80000006: cx = 256u << 16 | 4u << 12 | 64; break;   // (the second level's KiB, ways and line)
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

// (spike: a Windows program that makes a system call itself is stopped there)
__attribute__((weak)) void rt_syscall(Cpu *c, u64 next) { rt_fatal("a system call of its own, number 0x%llx, returning to 0x%llx", (u64)R[RAX], next); }
