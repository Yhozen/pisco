// SPDX-License-Identifier: GPL-2.0-or-later
// dex2c: what the C that dex2c.py emits needs of the runtime (rt.c). wasm32 only: a reference is a 32-bit pointer.
#pragma once
#include <stdint.h>
#include <math.h>

typedef struct Class Class;
typedef struct Object { Class *cls; uint32_t mon; } Object;
typedef struct ITab { Class *iface; void *const *fns; } ITab;
struct Class {
  Object o;            // a Class is an object (java.lang.Class)
  const char *desc;    // type descriptor
  Class *super;
  Class *component;    // arrays: the element class
  Class *array;        // the array-of-this class, made on first use
  uint32_t size;       // instance size; for primitives and arrays, the element size
  uint8_t kind;        // 0 class, 1 interface, 2 array, 3 primitive
  uint8_t state;       // initialisation: 0 not yet, 1 running, 2 done, 3 failed
  uint16_t pad;
  void (*clinit)(void);
  const ITab *itab;    // every interface implemented (incl. inherited), with its method table
  uint32_t nitab;
  uint32_t nvt;
  void *vt[];          // the vtable
};
typedef struct Array { Object o; int32_t length; int32_t pad; } Array;   // elements at +16
typedef struct String { Object o; int32_t count; int32_t hash; uint16_t *c; } String;   // chars outside: new-instance comes before <init>
typedef struct Throwable { Object o; Object *message; Object *cause; } Throwable;

extern Object *rt_exc;   // the pending exception
extern Object **rt_sp;   // the shadow stack: every method's reference registers (the collector's roots)

#define O(r) ((Object *)(uintptr_t)(uint32_t)(r))
#define R(p) ((int32_t)(uintptr_t)(p))
#define FLD(T, r, off) (*(T *)((char *)O(r) + (off)))
#define ADATA(T, r) ((T *)((char *)O(r) + 16))
#define ALEN(r) (((Array *)O(r))->length)
#define VT(o) ((o)->cls->vt)
#define LIKELY0(x) __builtin_expect(!!(x), 0)
#define CHK(T) if (LIKELY0(rt_exc != 0)) goto T
#define NULLCHK(r, T) if (LIKELY0((r) == 0)) { rt_throw_npe(); goto T; }
#define BOUNDS(a, i, T) if (LIKELY0((uint32_t)(i) >= (uint32_t)ALEN(a))) { rt_throw_aioobe((i), ALEN(a)); goto T; }
#define CLINIT(C, T) if (LIKELY0((C).state != 2)) { rt_clinit(&(C)); if (rt_exc) goto T; }
#ifdef DEX2C_NO_ROOTS
#define FRAME(n) (void)0
#define ROOT(s, r) (void)0
#define UNFRAME() (void)0
#else
#define FRAME(n) Object **fp = rt_sp; rt_sp = fp + (n); __builtin_memset(fp, 0, (n) * sizeof(Object *))
#define ROOT(s, r) (fp[s] = O(r))
#define UNFRAME() (rt_sp = fp)
#endif

__attribute__((returns_nonnull)) Object *rt_new_slow(Class *c, uint32_t size);
extern char *rt_heap_cur, *rt_heap_end;
static inline __attribute__((returns_nonnull)) Object *rt_new(Class *c, uint32_t size) {  // bump; memory is zeroed
  size = (size + 7) & ~7u;
  char *p = rt_heap_cur;
  if (LIKELY0((uint32_t)(rt_heap_end - p) < size))
    return rt_new_slow(c, size);
  rt_heap_cur = p + size;
  ((Object *)p)->cls = c;
  return (Object *)p;
}
Object *rt_new_array(Class *arr, int32_t n);
Class *rt_array_of(Class *elem);
int rt_isinst(Object *o, Class *c);
int rt_store_ok(Object *arr, Object *v);
void *const *rt_itab_miss(Object *o, Class *iface);
static inline void *const *rt_itab(Object *o, Class *iface) {
  const ITab *t = o->cls->itab;
  for (uint32_t k = 0, n = o->cls->nitab; k < n; k++)
    if (t[k].iface == iface)
      return t[k].fns;
  return rt_itab_miss(o, iface);
}
void rt_clinit(Class *c);
void rt_throw_npe(void);
void rt_throw_arith(void);
void rt_throw_aioobe(int32_t i, int32_t n);
void rt_throw_cce(Object *o, Class *c);
void rt_throw_ase(Object *o);
void rt_throw_abstract(void);
extern Class C_Z, C_B, C_S, C_C, C_I, C_J, C_F, C_D, C_V;

static inline float BF(int32_t b) { float f; __builtin_memcpy(&f, &b, 4); return f; }
static inline int32_t FB(float f) { int32_t b; __builtin_memcpy(&b, &f, 4); return b; }
static inline double BD(int64_t b) { double d; __builtin_memcpy(&d, &b, 8); return d; }
static inline int64_t DB(double d) { int64_t b; __builtin_memcpy(&b, &d, 8); return b; }
static inline int32_t idiv(int32_t a, int32_t b) { return b == -1 ? (int32_t)(0u - (uint32_t)a) : a / b; }
static inline int32_t irem(int32_t a, int32_t b) { return b == -1 ? 0 : a % b; }
static inline int64_t ldiv_(int64_t a, int64_t b) { return b == -1 ? (int64_t)(0ull - (uint64_t)a) : a / b; }
static inline int64_t lrem(int64_t a, int64_t b) { return b == -1 ? 0 : a % b; }
#if defined(__wasm__) && defined(__wasm_nontrapping_fptoint__)
static inline int32_t f2i(float f) { return __builtin_wasm_trunc_saturate_s_i32_f32(f); }
static inline int64_t f2l(float f) { return __builtin_wasm_trunc_saturate_s_i64_f32(f); }
static inline int32_t d2i(double d) { return __builtin_wasm_trunc_saturate_s_i32_f64(d); }
static inline int64_t d2l(double d) { return __builtin_wasm_trunc_saturate_s_i64_f64(d); }
#else
static inline int32_t d2i(double d) { return d != d ? 0 : d >= 2147483647.0 ? INT32_MAX : d <= -2147483648.0 ? INT32_MIN : (int32_t)d; }
static inline int64_t d2l(double d) { return d != d ? 0 : d >= 9223372036854775807.0 ? INT64_MAX : d <= -9223372036854775808.0 ? INT64_MIN : (int64_t)d; }
static inline int32_t f2i(float f) { return d2i(f); }
static inline int64_t f2l(float f) { return d2l(f); }
#endif
static inline int32_t cmpl_f(float a, float b) { return a > b ? 1 : a == b ? 0 : -1; }
static inline int32_t cmpg_f(float a, float b) { return a < b ? -1 : a == b ? 0 : 1; }
static inline int32_t cmpl_d(double a, double b) { return a > b ? 1 : a == b ? 0 : -1; }
static inline int32_t cmpg_d(double a, double b) { return a < b ? -1 : a == b ? 0 : 1; }
static inline int32_t cmp_l(int64_t a, int64_t b) { return (a > b) - (a < b); }
