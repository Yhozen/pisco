// SPDX-License-Identifier: GPL-2.0-or-later
// Guest workloads (pisco's fixtures/bench/src/work.rs in C), plus two iOS-shaped ones: Objective-C message sends
// through a dyld-style stub, and C++-style virtual calls. Freestanding: built for aarch64 Linux (lifted by pisco,
// run in Unicorn) and for the host (the native reference).
typedef unsigned char u8; typedef unsigned int u32; typedef unsigned long long u64;
#define BYTES (64u << 20)
#define WORDS (2u << 20)
#define TABLE (4u << 20)
#define VECS (1u << 20)
static u8 bytes[BYTES]; static u32 words[WORDS]; static u32 table[TABLE]; static float vecs[VECS][4];
__attribute__((noinline)) u64 fib(u32 n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
__attribute__((noinline)) u64 fnv(const u8 *d, u32 n) { u64 h = 0xcbf29ce484222325ull; for (u32 i = 0; i < n; i++) { h ^= d[i]; h *= 0x100000001b3ull; } return h; }
static void fill(u32 *d, u32 n, u32 s) { for (u32 i = 0; i < n; i++) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; d[i] = s; } }
static void sift(u32 *a, u32 i, u32 n) { for (;;) { u32 l = 2 * i + 1; if (l >= n) break; u32 m = l; if (l + 1 < n && a[l + 1] > a[l]) m = l + 1; if (a[i] >= a[m]) break; u32 t = a[i]; a[i] = a[m]; a[m] = t; i = m; } }
__attribute__((noinline)) void hsort(u32 *a, u32 n) { for (u32 i = n / 2; i-- > 0;) sift(a, i, n); for (u32 e = n - 1; e > 0; e--) { u32 t = a[0]; a[0] = a[e]; a[e] = t; sift(a, 0, e); } }
__attribute__((noinline)) void transform(float (*v)[4], u32 n, const float m[4][4]) {
  for (u32 i = 0; i < n; i++) { float q[4] = {v[i][0], v[i][1], v[i][2], v[i][3]}; for (int r = 0; r < 4; r++) v[i][r] = m[r][0] * q[0] + m[r][1] * q[1] + m[r][2] * q[2] + m[r][3] * q[3]; }
}
__attribute__((noinline)) u32 gather(const u32 *t, u32 n, u32 steps) { u32 mask = n - 1, i = 1, acc = 0; for (u32 k = 0; k < steps; k++) { i = t[i & mask] ^ i * 2654435761u; acc += i; } return acc; }

// Objective-C shaped: an object's first word is its class; a class has a method cache (selector, IMP) of 2^k buckets.
struct bucket { u64 sel; u64 (*imp)(void *, u64, u64); };
struct cls { u64 isa, super; struct bucket *b; u32 mask, pad; };
struct obj { struct cls *isa; u64 v; };
u64 msg(void *o, u64 sel, u64 a); // objc_msgSend: msgsend.S on aarch64 (through a stub), msgsend_host below on the host
static u64 m_add(void *o, u64 s, u64 a) { return ((struct obj *)o)->v += a; }
static u64 m_xor(void *o, u64 s, u64 a) { return ((struct obj *)o)->v ^= a * 0x9e3779b97f4a7c15ull; }
static u64 m_get(void *o, u64 s, u64 a) { return ((struct obj *)o)->v; }
static u64 m_mix(void *o, u64 s, u64 a) { struct obj *p = o; p->v = (p->v << 7 | p->v >> 57) + a; return p->v; }
static struct bucket cache1[16], cache2[16];
static struct cls c1 = {0, 0, cache1, 15}, c2 = {0, 0, cache2, 15};
static void put(struct bucket *b, u32 mask, u64 sel, void *imp) { u32 i = sel & mask; while (b[i].sel) i = (i + 1) & mask; b[i].sel = sel; b[i].imp = imp; }
__attribute__((noinline)) u64 objc(u32 n) {
  put(cache1, 15, 0x1001, m_add); put(cache1, 15, 0x2002, m_xor); put(cache1, 15, 0x3003, m_get); put(cache1, 15, 0x1011, m_mix);
  put(cache2, 15, 0x1001, m_xor); put(cache2, 15, 0x2002, m_add); put(cache2, 15, 0x3003, m_get); put(cache2, 15, 0x1011, m_add);
  static struct obj os[8]; for (int i = 0; i < 8; i++) { os[i].isa = i & 1 ? &c2 : &c1; os[i].v = i; }
  static const u64 sels[4] = {0x1001, 0x2002, 0x1011, 0x3003};
  u64 acc = 0;
  for (u32 k = 0; k < n; k++) acc += msg(&os[k & 7], sels[(k >> 3) & 3], k);
  return acc;
}
// C++ shaped: virtual calls through a table of function pointers
struct shape; struct vt { u64 (*area)(const struct shape *); u64 (*grow)(struct shape *, u64); };
struct shape { const struct vt *vt; u64 a, b; };
static u64 r_area(const struct shape *s) { return s->a * s->b; } static u64 r_grow(struct shape *s, u64 d) { s->a += d; return s->a; }
static u64 t_area(const struct shape *s) { return s->a * s->b / 2; } static u64 t_grow(struct shape *s, u64 d) { s->b += d & 3; return s->b; }
static const struct vt rv = {r_area, r_grow}, tv = {t_area, t_grow};
__attribute__((noinline)) u64 virt(u32 n) {
  static struct shape s[16]; for (int i = 0; i < 16; i++) { s[i].vt = (i % 3) ? &rv : &tv; s[i].a = i + 1; s[i].b = 2 * i + 1; }
  u64 acc = 0; for (u32 k = 0; k < n; k++) { struct shape *p = &s[k & 15]; acc += p->vt->area(p); if ((k & 255) == 0) p->vt->grow(p, k); } return acc;
}
u64 work(u64 k) {
  switch (k) {
  case 0: return fib(32);
  case 1: for (u32 i = 0; i < BYTES; i++) bytes[i] = (u8)(i * 131); return fnv(bytes, BYTES);
  case 2: fill(words, WORDS, 12345); hsort(words, WORDS); return (u64)words[0] << 32 | (words[WORDS - 1] ^ words[WORDS / 2]);
  case 3: { for (u32 i = 0; i < VECS; i++) { vecs[i][0] = (float)i; vecs[i][1] = 1; vecs[i][2] = 2; vecs[i][3] = 1; }
    static const float m[4][4] = {{0.5f, 0.1f, 0, 1}, {0, 0.9f, 0.2f, 2}, {0.3f, 0, 0.7f, 3}, {0, 0, 0, 1}};
    for (int r = 0; r < 8; r++) transform(vecs, VECS, m); float s = 0; for (u32 i = 0; i < VECS; i++) s += vecs[i][0] + vecs[i][1] + vecs[i][2];
    union { float f; u32 u; } b = {s}; return b.u; }
  case 4: fill(table, TABLE, 777); return gather(table, TABLE, 20000000);
  case 5: return objc(20000000);
  case 6: return virt(50000000);
  }
  return ~0ull;
}
