// SPDX-License-Identifier: GPL-2.0-or-later
// dex2c's runtime: exactly the java.lang the fixture needs (Object, String, StringBuilder, the exceptions, printing),
// a bump allocator with no collector, class initialisation, type checks, and the entry point. Not the class library.
#include "dex2c.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define JM_(cls, name, params, ret) J_##cls##__##name##__##params##__##ret
#define JM(cls, name, params, ret) JM_(cls, name, params, ret)
#define INIT _5init_6
#define S_ Ljava_lang_String_2
extern Class C_java_lang_Object, C_java_lang_Class, C_java_lang_String, C_java_lang_StringBuilder,
    C_java_io_PrintStream, C_java_lang_Throwable, C_java_lang_Error, C_java_lang_NullPointerException,
    C_java_lang_ArithmeticException, C_java_lang_ArrayIndexOutOfBoundsException, C_java_lang_ClassCastException,
    C_java_lang_ArrayStoreException, C_java_lang_NegativeArraySizeException, C_java_lang_AbstractMethodError,
    C_java_lang_ExceptionInInitializerError, C_java_lang_IncompatibleClassChangeError;

Object *rt_exc;
static Object *shadow[1 << 20];
Object **rt_sp = shadow;

// ---- the heap: bump allocation from chunks, never freed. A collector would mark from the shadow stack
// [shadow, rt_sp), every class's reference statics, rt_exc and the interned strings, and sweep (non-moving: the
// emitted code keeps references in wasm locals too, so objects must not move).
char *rt_heap_cur, *rt_heap_end;

static void *rt_alloc(uint32_t size) {
  size = (size + 7) & ~7u;
  if ((uint32_t)(rt_heap_end - rt_heap_cur) < size) {
    // fresh pages from memory.grow are zero (calloc would memset 32 MB again)
    uint32_t pages = ((size > (32u << 20) ? size : (32u << 20)) + 65535) >> 16;
    long old = __builtin_wasm_memory_grow(0, pages);
    if (old < 0) { fputs("dex2c: out of memory\n", stderr); exit(3); }
    rt_heap_cur = (char *)((uintptr_t)old << 16);
    rt_heap_end = rt_heap_cur + ((uintptr_t)pages << 16);
  }
  void *p = rt_heap_cur;
  rt_heap_cur += size;
  return p;
}

Object *rt_new_slow(Class *c, uint32_t size) {
  Object *o = rt_alloc(size);
  o->cls = c;
  return o;
}

static void throw_new(Class *c, Object *msg);
static Object *jstr_ascii(const char *s);

Object *rt_new_array(Class *arr, int32_t n) {
  if (n < 0) {
    char b[16];
    snprintf(b, sizeof b, "%d", n);
    throw_new(&C_java_lang_NegativeArraySizeException, jstr_ascii(b));
    return 0;
  }
  Array *a = rt_alloc(16 + (uint32_t)n * arr->size);
  a->o.cls = arr;
  a->length = n;
  return &a->o;
}

Class *rt_array_of(Class *elem) {
  if (elem->array)
    return elem->array;
  uint32_t nvt = C_java_lang_Object.nvt;
  Class *c = calloc(1, sizeof(Class) + nvt * sizeof(void *));
  size_t n = strlen(elem->desc);
  char *d = malloc(n + 2);
  d[0] = '[';
  memcpy(d + 1, elem->desc, n + 1);
  c->o.cls = &C_java_lang_Class;
  c->desc = d;
  c->super = &C_java_lang_Object;
  c->component = elem;
  c->size = elem->kind == 3 ? elem->size : sizeof(Object *);
  c->kind = 2;
  c->state = 2;
  c->nvt = nvt;
  memcpy(c->vt, C_java_lang_Object.vt, nvt * sizeof(void *));
  elem->array = c;
  return c;
}

#define PRIM(ch, sz) Class C_##ch = { { &C_java_lang_Class, 0 }, #ch, 0, 0, 0, sz, 3, 2, 0, 0, 0, 0, 0 };
PRIM(Z, 1) PRIM(B, 1) PRIM(S, 2) PRIM(C, 2) PRIM(I, 4) PRIM(J, 8) PRIM(F, 4) PRIM(D, 8) PRIM(V, 0)
Object *S_java_lang_Integer__TYPE__Ljava_lang_Class_2 = &C_I.o;
Object *S_java_lang_Long__TYPE__Ljava_lang_Class_2 = &C_J.o;

// ---- types
static int implements(Class *s, Class *iface) {
  for (uint32_t k = 0; k < s->nitab; k++)
    if (s->itab[k].iface == iface)
      return 1;
  return 0;
}

static int assignable(Class *s, Class *t) {
  if (s == t || t == &C_java_lang_Object)
    return 1;
  if (t->kind == 1)
    return s->kind != 2 && implements(s, t);
  if (t->kind == 2) {
    if (s->kind != 2)
      return 0;
    if (s->component->kind == 3 || t->component->kind == 3)
      return s->component == t->component;
    return assignable(s->component, t->component);
  }
  if (s->kind == 1)
    return 0;
  for (Class *c = s->super; c; c = c->super)
    if (c == t)
      return 1;
  return 0;
}

int rt_isinst(Object *o, Class *c) { return assignable(o->cls, c); }

int rt_store_ok(Object *arr, Object *v) { return !v || assignable(v->cls, arr->cls->component); }

void *const *rt_itab_miss(Object *o, Class *iface) {
  Class *c = o->cls;
  fprintf(stderr, "dex2c: %s does not implement %s\n", c->desc, iface->desc);
  abort();
}

// ---- exceptions
static Object *new_throwable(Class *c, Object *msg) {
  Throwable *t = (Throwable *)rt_new(c, c->size);
  t->message = msg;
  return &t->o;
}

static void throw_new(Class *c, Object *msg) { rt_exc = new_throwable(c, msg); }
void rt_throw_npe(void) { throw_new(&C_java_lang_NullPointerException, 0); }
void rt_throw_arith(void) { throw_new(&C_java_lang_ArithmeticException, jstr_ascii("/ by zero")); }
void rt_throw_aioobe(int32_t i, int32_t n) {
  char b[80];
  snprintf(b, sizeof b, "Index %d out of bounds for length %d", i, n);  // HotSpot's wording (ART: "length=%d; index=%d")
  throw_new(&C_java_lang_ArrayIndexOutOfBoundsException, jstr_ascii(b));
}
void rt_throw_cce(Object *o, Class *c) {
  char b[300];
  snprintf(b, sizeof b, "%s cannot be cast to %s", o->cls->desc, c->desc);  // not HotSpot's wording
  throw_new(&C_java_lang_ClassCastException, jstr_ascii(b));
}
void rt_throw_ase(Object *o) { throw_new(&C_java_lang_ArrayStoreException, jstr_ascii(o->cls->desc)); }
void rt_throw_abstract(void) { throw_new(&C_java_lang_AbstractMethodError, 0); }

void rt_clinit(Class *c) {
  if (c->state == 2 || c->state == 1)
    return;  // done, or running on this (the only) thread
  if (c->state == 3) {
    throw_new(&C_java_lang_ExceptionInInitializerError, jstr_ascii(c->desc));  // the JVM: NoClassDefFoundError
    return;
  }
  c->state = 1;
  if (c->super && c->kind != 1) {
    rt_clinit(c->super);
    if (rt_exc) { c->state = 3; return; }
  }
  if (c->clinit)
    c->clinit();
  if (rt_exc) {
    if (!assignable(rt_exc->cls, &C_java_lang_Error)) {
      Throwable *e = (Throwable *)new_throwable(&C_java_lang_ExceptionInInitializerError, 0);
      e->cause = rt_exc;
      rt_exc = &e->o;
    }
    c->state = 3;
    return;
  }
  c->state = 2;
}

// ---- strings
static Object *jstr_n(uint32_t n) {
  String *s = (String *)rt_new(&C_java_lang_String, sizeof(String));
  s->count = n;
  s->c = rt_alloc(n * 2 + 2);
  return &s->o;
}

static Object *jstr_ascii(const char *a) {
  uint32_t n = strlen(a);
  Object *o = jstr_n(n);
  for (uint32_t k = 0; k < n; k++)
    ((String *)o)->c[k] = (uint8_t)a[k];
  return o;
}

static Object *jstr_units(const uint16_t *u, uint32_t n) {
  Object *o = jstr_n(n);
  memcpy(((String *)o)->c, u, n * 2);
  return o;
}

// Java's Double.toString and Float.toString (JDK 19+): the shortest decimal that rounds to the value, at least two
// digits considered when one would do, then the closest of those; plain between 10^-3 and 10^7, else d.dddE±n.
static void fmt_digits(char *out, const char *digits, int e10, int neg) {
  char *p = out;
  if (neg)
    *p++ = '-';
  int nd = strlen(digits);
  if (e10 >= -3 && e10 < 7) {
    if (e10 >= 0) {
      for (int k = 0; k <= e10; k++)
        *p++ = k < nd ? digits[k] : '0';
      *p++ = '.';
      if (nd > e10 + 1)
        for (int k = e10 + 1; k < nd; k++)
          *p++ = digits[k];
      else
        *p++ = '0';
    } else {
      *p++ = '0';
      *p++ = '.';
      for (int k = 0; k < -e10 - 1; k++)
        *p++ = '0';
      for (int k = 0; k < nd; k++)
        *p++ = digits[k];
    }
  } else {
    *p++ = digits[0];
    *p++ = '.';
    if (nd > 1)
      for (int k = 1; k < nd; k++)
        *p++ = digits[k];
    else
      *p++ = '0';
    p += sprintf(p, "E%d", e10);
  }
  *p = 0;
}

static void java_fp(char *out, double v, int is_float) {
  if (v != v) { strcpy(out, "NaN"); return; }
  if (v == INFINITY) { strcpy(out, "Infinity"); return; }
  if (v == -INFINITY) { strcpy(out, "-Infinity"); return; }
  if (v == 0) { strcpy(out, signbit(v) ? "-0.0" : "0.0"); return; }
  int neg = v < 0;
  double a = neg ? -v : v;
  char buf[40];
  int p;
  for (p = 1; p <= 17; p++) {
    snprintf(buf, sizeof buf, "%.*e", p - 1, a);
    if (is_float ? strtof(buf, 0) == (float)a : strtod(buf, 0) == a)
      break;
  }
  if (p == 1)
    snprintf(buf, sizeof buf, "%.1e", a);
  char digits[24];
  int nd = 0;
  char *s = buf;
  for (; *s && *s != 'e'; s++)
    if (*s >= '0' && *s <= '9')
      digits[nd++] = *s;
  int e10 = atoi(s + 1);
  while (nd > 1 && digits[nd - 1] == '0')
    nd--;
  digits[nd] = 0;
  fmt_digits(out, digits, e10, neg);
}

// ---- java.lang.Object
void JM(java_lang_Object, INIT, , V)(Object *self) { (void)self; }
int32_t JM(java_lang_Object, equals, Ljava_lang_Object_2, Z)(Object *self, Object *o) { return self == o; }
int32_t JM(java_lang_Object, hashCode, , I)(Object *self) { return (int32_t)((uintptr_t)self >> 3); }
Object *JM(java_lang_Object, toString, , S_)(Object *self) {
  char b[300];
  snprintf(b, sizeof b, "%s@%x", self->cls->desc, (unsigned)((uintptr_t)self >> 3));
  return jstr_ascii(b);
}
Object *JM(java_lang_Object, getClass, , Ljava_lang_Class_2)(Object *self) { return &self->cls->o; }
Object *JM(java_lang_Object, clone, , Ljava_lang_Object_2)(Object *self) {
  Class *c = self->cls;
  uint32_t size = c->kind == 2 ? 16 + ((Array *)self)->length * c->size : c->size;
  Object *o = rt_alloc(size);
  memcpy(o, self, size);
  o->mon = 0;
  return o;
}

// ---- java.lang.String
static String *S(Object *o) { return (String *)o; }
int32_t JM(java_lang_String, length, , I)(Object *s) { return S(s)->count; }
int32_t JM(java_lang_String, isEmpty, , Z)(Object *s) { return S(s)->count == 0; }
int32_t JM(java_lang_String, charAt, I, C)(Object *s, int32_t i) {
  if ((uint32_t)i >= (uint32_t)S(s)->count) {
    char b[80];
    snprintf(b, sizeof b, "Index %d out of bounds for length %d", i, S(s)->count);
    throw_new(&C_java_lang_ArrayIndexOutOfBoundsException, jstr_ascii(b));  // the JVM: StringIndexOutOfBounds
    return 0;
  }
  return S(s)->c[i];
}
int32_t JM(java_lang_String, hashCode, , I)(Object *s) {
  String *t = S(s);
  if (t->hash == 0) {
    uint32_t h = 0;
    for (int32_t k = 0; k < t->count; k++)
      h = 31 * h + t->c[k];
    t->hash = (int32_t)h;
  }
  return t->hash;
}
int32_t JM(java_lang_String, equals, Ljava_lang_Object_2, Z)(Object *s, Object *o) {
  if (s == o)
    return 1;
  if (!o || o->cls != &C_java_lang_String || S(o)->count != S(s)->count)
    return 0;
  return memcmp(S(s)->c, S(o)->c, S(s)->count * 2) == 0;
}
Object *JM(java_lang_String, toString, , S_)(Object *s) { return s; }
Object *JM(java_lang_String, concat, S_, S_)(Object *s, Object *t) {
  if (!t) { rt_throw_npe(); return 0; }
  Object *o = jstr_n(S(s)->count + S(t)->count);
  memcpy(S(o)->c, S(s)->c, S(s)->count * 2);
  memcpy(S(o)->c + S(s)->count, S(t)->c, S(t)->count * 2);
  return o;
}
void JM(java_lang_String, INIT, _3C, V)(Object *s, Object *chars) {
  if (!chars) { rt_throw_npe(); return; }
  S(s)->count = ALEN(R(chars));
  S(s)->c = rt_alloc(S(s)->count * 2 + 2);
  memcpy(S(s)->c, ADATA(uint16_t, R(chars)), S(s)->count * 2);
}
Object *JM(java_lang_String, valueOf, _3CII, S_)(Object *chars, int32_t off, int32_t n) {
  if (!chars) { rt_throw_npe(); return 0; }
  if (off < 0 || n < 0 || off + n > ALEN(R(chars))) { rt_throw_aioobe(off, ALEN(R(chars))); return 0; }
  return jstr_units(ADATA(uint16_t, R(chars)) + off, n);
}
Object *JM(java_lang_String, valueOf, I, S_)(int32_t v) { char b[16]; snprintf(b, sizeof b, "%d", v); return jstr_ascii(b); }
Object *JM(java_lang_String, valueOf, J, S_)(int64_t v) { char b[24]; snprintf(b, sizeof b, "%lld", (long long)v); return jstr_ascii(b); }
Object *JM(java_lang_String, valueOf, C, S_)(int32_t v) { uint16_t c = v; return jstr_units(&c, 1); }
Object *JM(java_lang_String, valueOf, Z, S_)(int32_t v) { return jstr_ascii(v ? "true" : "false"); }
Object *JM(java_lang_String, valueOf, D, S_)(double v) { char b[40]; java_fp(b, v, 0); return jstr_ascii(b); }
Object *JM(java_lang_String, valueOf, F, S_)(float v) { char b[40]; java_fp(b, v, 1); return jstr_ascii(b); }
Object *JM(java_lang_String, valueOf, Ljava_lang_Object_2, S_)(Object *o) {
  if (!o)
    return jstr_ascii("null");
  Object *(*ts)(Object *) = (Object * (*)(Object *)) o->cls->vt[2];  // Object.toString's slot
  return ts(o);
}

// ---- java.lang.StringBuilder (its buffer is outside the Java heap here)
typedef struct SB { Object o; uint16_t *buf; int32_t count; int32_t cap; } SB;
static SB *B(Object *o) { return (SB *)o; }
static void sb_put(Object *o, const uint16_t *u, int32_t n) {
  SB *b = B(o);
  if (b->count + n > b->cap) {
    int32_t cap = b->cap * 2 + n + 16;
    uint16_t *nb = rt_alloc(cap * 2);
    memcpy(nb, b->buf, b->count * 2);
    b->buf = nb;
    b->cap = cap;
  }
  memcpy(b->buf + b->count, u, n * 2);
  b->count += n;
}
static void sb_ascii(Object *o, const char *a) {
  uint16_t t[64];
  int32_t n = 0;
  while (*a) {
    t[n++] = (uint8_t)*a++;
    if (n == 64) { sb_put(o, t, n); n = 0; }
  }
  sb_put(o, t, n);
}
void JM(java_lang_StringBuilder, INIT, , V)(Object *o) { (void)o; }
void JM(java_lang_StringBuilder, INIT, S_, V)(Object *o, Object *s) {
  if (!s) { rt_throw_npe(); return; }
  sb_put(o, S(s)->c, S(s)->count);
}
#define SBR Ljava_lang_StringBuilder_2
Object *JM(java_lang_StringBuilder, append, S_, SBR)(Object *o, Object *s) {
  if (!s)
    sb_ascii(o, "null");
  else
    sb_put(o, S(s)->c, S(s)->count);
  return o;
}
Object *JM(java_lang_StringBuilder, append, Ljava_lang_Object_2, SBR)(Object *o, Object *v) {
  Object *s = JM(java_lang_String, valueOf, Ljava_lang_Object_2, S_)(v);
  if (rt_exc)
    return 0;
  return JM(java_lang_StringBuilder, append, S_, SBR)(o, s);
}
Object *JM(java_lang_StringBuilder, append, I, SBR)(Object *o, int32_t v) { char b[16]; snprintf(b, sizeof b, "%d", v); sb_ascii(o, b); return o; }
Object *JM(java_lang_StringBuilder, append, J, SBR)(Object *o, int64_t v) { char b[24]; snprintf(b, sizeof b, "%lld", (long long)v); sb_ascii(o, b); return o; }
Object *JM(java_lang_StringBuilder, append, C, SBR)(Object *o, int32_t v) { uint16_t c = v; sb_put(o, &c, 1); return o; }
Object *JM(java_lang_StringBuilder, append, Z, SBR)(Object *o, int32_t v) { sb_ascii(o, v ? "true" : "false"); return o; }
Object *JM(java_lang_StringBuilder, append, D, SBR)(Object *o, double v) { char b[40]; java_fp(b, v, 0); sb_ascii(o, b); return o; }
Object *JM(java_lang_StringBuilder, append, F, SBR)(Object *o, float v) { char b[40]; java_fp(b, v, 1); sb_ascii(o, b); return o; }
Object *JM(java_lang_StringBuilder, toString, , S_)(Object *o) { return jstr_units(B(o)->buf, B(o)->count); }
int32_t JM(java_lang_StringBuilder, length, , I)(Object *o) { return B(o)->count; }
void JM(java_lang_StringBuilder, setLength, I, V)(Object *o, int32_t n) {
  while (B(o)->count < n) { uint16_t z = 0; sb_put(o, &z, 1); }
  B(o)->count = n;
}

// ---- java.lang.Throwable and the exceptions: every constructor is Throwable's
void JM(java_lang_Throwable, INIT, , V)(Object *o) { (void)o; }
void JM(java_lang_Throwable, INIT, S_, V)(Object *o, Object *m) { ((Throwable *)o)->message = m; }
Object *JM(java_lang_Throwable, getMessage, , S_)(Object *o) { return ((Throwable *)o)->message; }
Object *JM(java_lang_Throwable, getCause, , Ljava_lang_Throwable_2)(Object *o) { return ((Throwable *)o)->cause; }
#define EXC(c)                                                                     \
  void JM(c, INIT, , V)(Object *o) { (void)o; }                                     \
  void JM(c, INIT, S_, V)(Object *o, Object *m) { ((Throwable *)o)->message = m; }
EXC(java_lang_Exception) EXC(java_lang_Error) EXC(java_lang_RuntimeException) EXC(java_lang_IllegalStateException)
EXC(java_lang_IllegalArgumentException) EXC(java_lang_ArithmeticException) EXC(java_lang_NullPointerException)

// ---- java.lang.reflect.Array (d8 lowers multi-dimensional new to it)
static Object *multi(Class *arr, const int32_t *dims, int32_t nd) {
  Object *a = rt_new_array(arr, dims[0]);
  if (!a || nd == 1)
    return a;
  for (int32_t k = 0; k < dims[0]; k++) {
    Object *sub = multi(arr->component, dims + 1, nd - 1);
    if (!sub)
      return 0;
    ADATA(Object *, R(a))[k] = sub;
  }
  return a;
}
Object *JM(java_lang_reflect_Array, newInstance, Ljava_lang_Class_2_3I, Ljava_lang_Object_2)(Object *cls, Object *dims) {
  int32_t nd = ALEN(R(dims));
  Class *c = (Class *)cls;
  for (int32_t k = 0; k < nd; k++)
    c = rt_array_of(c);
  for (int32_t k = 0; k < nd; k++)
    if (ADATA(int32_t, R(dims))[k] < 0) {
      char b[16];
      snprintf(b, sizeof b, "%d", ADATA(int32_t, R(dims))[k]);
      throw_new(&C_java_lang_NegativeArraySizeException, jstr_ascii(b));
      return 0;
    }
  return multi(c, ADATA(int32_t, R(dims)), nd);
}

// ---- java.lang.System and java.io.PrintStream: UTF-16 out as UTF-8 (the fixture prints ASCII)
typedef struct PS { Object o; int32_t fd; } PS;
Object *S_java_lang_System__out__Ljava_io_PrintStream_2;
int64_t JM(java_lang_System, nanoTime, , J)(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}
static void put_units(const uint16_t *u, int32_t n) {
  for (int32_t k = 0; k < n; k++) {
    uint32_t c = u[k];
    if (c >= 0xD800 && c < 0xDC00 && k + 1 < n && u[k + 1] >= 0xDC00 && u[k + 1] < 0xE000)
      c = 0x10000 + ((c - 0xD800) << 10) + (u[++k] - 0xDC00);
    if (c < 0x80) putchar(c);
    else if (c < 0x800) { putchar(0xC0 | c >> 6); putchar(0x80 | (c & 63)); }
    else if (c < 0x10000) { putchar(0xE0 | c >> 12); putchar(0x80 | (c >> 6 & 63)); putchar(0x80 | (c & 63)); }
    else { putchar(0xF0 | c >> 18); putchar(0x80 | (c >> 12 & 63)); putchar(0x80 | (c >> 6 & 63)); putchar(0x80 | (c & 63)); }
  }
}
void JM(java_io_PrintStream, println, S_, V)(Object *ps, Object *s) {
  (void)ps;
  if (s) put_units(S(s)->c, S(s)->count);
  else fputs("null", stdout);
  putchar('\n');
}

// ---- entry
#ifndef MAIN_SYM
#define MAIN_SYM J_fx_Main__main___3Ljava_lang_String_2__V
#define MAIN_CLS C_fx_Main
#endif
void MAIN_SYM(Object *args);
extern Class MAIN_CLS;

int main(int argc, char **argv) {
  static char obuf[1 << 16];
  setvbuf(stdout, obuf, _IOFBF, sizeof obuf);
  S_java_lang_System__out__Ljava_io_PrintStream_2 = rt_new(&C_java_io_PrintStream, sizeof(PS));
  ((PS *)S_java_lang_System__out__Ljava_io_PrintStream_2)->fd = 1;
  Object *args = rt_new_array(rt_array_of(&C_java_lang_String), argc - 1);
  for (int k = 1; k < argc; k++)
    ADATA(Object *, R(args))[k - 1] = jstr_ascii(argv[k]);
  if (getenv("DEX2C_PREFAULT_MB")) {  // experiment: touch the heap's pages up front, so page faults leave the timings
    uint32_t pages = (uint32_t)atoi(getenv("DEX2C_PREFAULT_MB")) * 16;
    long old = __builtin_wasm_memory_grow(0, pages);
    if (old >= 0) {
      rt_heap_cur = (char *)((uintptr_t)old << 16);
      rt_heap_end = rt_heap_cur + ((uintptr_t)pages << 16);
      memset(rt_heap_cur, 0, (size_t)pages << 16);
    }
  }
  rt_clinit(&MAIN_CLS);
  if (!rt_exc)
    MAIN_SYM(args);
  fflush(stdout);
  if (rt_exc) {
    Object *m = ((Throwable *)rt_exc)->message;
    fprintf(stderr, "Exception in thread \"main\" %s", rt_exc->cls->desc);
    if (m) { fputs(": ", stderr); fflush(stderr); put_units(S(m)->c, S(m)->count); fflush(stdout); }
    fputc('\n', stderr);
    return 1;
  }
  return 0;
}
