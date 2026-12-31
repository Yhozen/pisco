// SPDX-License-Identifier: GPL-2.0-or-later
// GLSL 1.10 and 1.20 written out as WGSL (gl_glsl.h). Nothing here knows the runtime: the file is also compiled natively
// for tests/gfx/gl-glsl64.sh, which validates what it writes with naga.
//
// Written from the OpenGL Shading Language's specification (1.20.8). The text is read once: a statement is written as it is
// read, an expression is a string and its type. Types are needed because WGSL converts nothing by itself: an int where a
// float is wanted (GLSL 1.20, 4.1.10), a scalar beside a vector in a function's arguments. An operation is always written in
// parentheses, so the order GLSL gives it is the one WGSL reads. WGSL refuses a stage whose constants divide by zero, or reach
// past what a function takes, where GLSL leaves the value open: such an operation gets `zero_` added, a variable that is never
// written, so it is worked out when the stage runs.
//
// Before that the preprocessor (GLSL 1.20, 3.3): a copy of the text without its directives, line for line.
#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_glsl.h"

typedef struct { char *p; size_t n, cap; int full; } Text;
static void put(Text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Text *t, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(t->p + t->n, t->cap - t->n, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= t->cap - t->n) { t->full = 1; t->n = t->cap - 1; } else t->n += (size_t)n;
}

enum { S_LOCAL, S_CONST, S_UNIFORM, S_ATTRIBUTE, S_VARYING, S_BUILTIN };
enum { SYMS = 256, ARENA = 1 << 17, DEPTH = 64 };
// at: a uniform's or a sampler's number in the program; -1: a varying the vertex stage does not make, which only its use is a mistake.
typedef struct { char name[GL_GLSL_NAME]; uint8_t type, kind; int at; } Sym;
// lvalue: may be assigned; 2: a swizzle of several components. of, parts: a swizzle is parts of that.
// lit: 1 a constant as WGSL has them (a name is none here: a `const` becomes a variable), 2 a number of the known value
typedef struct { const char *s; uint8_t type, lvalue, lit; double value; const char *of; char parts[5]; } Expr;
typedef struct { int kind; const char *s; int n; } Tok;         // 0 the end, 'i' a name, 'n' an int, 'f' a float, else the operator (its characters)
typedef struct {
  const char *s, *end, *at; int line, stage; GlslProgram *p;
  Tok tok; int tok_line;
  Sym syms[SYMS]; int nsyms;
  char *arena; size_t used;
  Text globals, init, body;   // init: the values of the variables outside main, set when it starts
  int failed, depth, scope; unsigned read;   // scope: the first name of the block being read; read: a bit for each attribute the text reads
} Ctx;

static void fail(Ctx *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void fail(Ctx *c, const char *fmt, ...) {
  if (c->failed) return;
  c->failed = 1; c->p->error_line = c->tok_line;
  va_list ap; va_start(ap, fmt); vsnprintf(c->p->error, sizeof c->p->error, fmt, ap); va_end(ap);
}
static const char *str(Ctx *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static const char *str(Ctx *c, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  size_t left = ARENA - c->used; char *o = c->arena + c->used; int n = vsnprintf(o, left, fmt, ap); va_end(ap);
  if (n < 0 || (size_t)n >= left) { fail(c, "the shader is too long"); return ""; }
  c->used += (size_t)n + 1; return o;
}

// ---- the preprocessor ----
static int letter(int ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'; }
static int digit(int ch) { return ch >= '0' && ch <= '9'; }
enum { MACROS = 128, NESTED = 32 };
typedef struct { char name[GL_GLSL_NAME]; char *text; int busy; } Macro;   // busy: its text is being written out, where its own name stays
typedef struct { Ctx *c; const char *at, *end; Text *o; Macro m[MACROS]; int n, version; } Pre;
static size_t word_of(const char *a, const char *end, char *out) { size_t n = 0; while (a + n < end && (letter(a[n]) || (n && digit(a[n])))) n++; if (out) { size_t k = n < GL_GLSL_NAME ? n : GL_GLSL_NAME - 1; memcpy(out, a, k); out[k] = 0; } return n; }
static Macro *macro(Pre *p, const char *a, size_t n) { for (int i = 0; i < p->n; i++) if (strlen(p->m[i].name) == n && !memcmp(p->m[i].name, a, n)) return &p->m[i]; return 0; }
static size_t past_number(const char *a, const char *end) { size_t n = 0; while (a + n < end && (digit(a[n]) || letter(a[n]) || a[n] == '.')) n++; return n; }
static void expand(Pre *p, const char *a, const char *end, Text *o, int deep, int condition) {   // condition: of #if, where `defined NAME` is 0 or 1 and a name that is no macro 0
  while (a < end && !p->c->failed) {
    if (o->full || deep > NESTED) { fail(p->c, "macros that become too long"); return; }
    if (digit(*a) || (*a == '.' && a + 1 < end && digit(a[1]))) { size_t n = past_number(a, end); put(o, "%.*s", (int)n, a); a += n; continue; }
    size_t n = word_of(a, end, 0); if (!n) { put(o, "%c", *a++); continue; }
    if (condition && n == 7 && !memcmp(a, "defined", 7)) {
      for (a += n; a < end && (*a == ' ' || *a == '\t'); ) a++;
      int round = a < end && *a == '('; if (round) for (a++; a < end && (*a == ' ' || *a == '\t'); ) a++;
      size_t k = word_of(a, end, 0); if (!k) { fail(p->c, "a name expected after defined"); return; }
      int is = macro(p, a, k) || (k == 11 && !memcmp(a, "__VERSION__", 11)); a += k;
      if (round) { while (a < end && (*a == ' ' || *a == '\t')) a++; if (a >= end || *a != ')') { fail(p->c, "')' expected after defined("); return; } a++; }
      put(o, " %d ", is); continue;
    }
    Macro *m = macro(p, a, n);
    if (n == 11 && !memcmp(a, "__VERSION__", 11)) put(o, "%d", p->version);
    else if (n == 8 && !memcmp(a, "__LINE__", 8)) put(o, "%d", p->c->line);
    else if (m && !m->busy) { m->busy = 1; put(o, " "); expand(p, m->text, m->text + strlen(m->text), o, deep + 1, condition); put(o, " "); m->busy = 0; }
    else if (condition) put(o, " 0 "); else put(o, "%.*s", (int)n, a);
    a += n;
  }
}
// the value of an #if's expression, already expanded: ints and the operators of C but ?: and the bits'
typedef struct { Ctx *c; const char *a, *end; int deep; } Cond;
static void gap(Cond *q) { while (q->a < q->end && (*q->a == ' ' || *q->a == '\t' || *q->a == '\r')) q->a++; }
static int has(Cond *q, const char *op) { gap(q); size_t n = strlen(op); if ((size_t)(q->end - q->a) < n || memcmp(q->a, op, n)) return 0; if (n == 1 && strchr("<>!", *op) && q->a + 1 < q->end && q->a[1] == '=') return 0; q->a += n; return 1; }
static long long cond(Cond *q, int least);
static long long cond_one(Cond *q) {
  if (++q->deep > NESTED) { fail(q->c, "an #if too deep"); return 0; }
  long long v = 0;
  if (has(q, "!")) v = !cond_one(q); else if (has(q, "-")) v = -cond_one(q); else if (has(q, "+")) v = cond_one(q);
  else if (has(q, "(")) { v = cond(q, 1); if (!has(q, ")")) fail(q->c, "')' expected in an #if"); }
  else { gap(q); if (q->a >= q->end || !digit(*q->a)) fail(q->c, "an #if that is not translated"); while (q->a < q->end && digit(*q->a) && v < 1ll << 31) v = 10 * v + *q->a++ - '0'; }
  q->deep--; return v < -(1ll << 31) || v > 1ll << 31 ? 0 : v;
}
static long long cond(Cond *q, int least) {
  static const struct { const char *s; int level; } ops[] = {{"||", 1}, {"&&", 2}, {"==", 3}, {"!=", 3}, {"<=", 4}, {">=", 4}, {"<", 4}, {">", 4}, {"+", 5}, {"-", 5}, {"*", 6}, {"/", 6}, {"%", 6}};
  long long a = cond_one(q);
  while (!q->c->failed) {
    size_t i = 0; const char *was = q->a; while (i < sizeof ops / sizeof *ops && !has(q, ops[i].s)) i++;
    if (i == sizeof ops / sizeof *ops) break;
    if (ops[i].level < least) { q->a = was; break; }
    long long b = cond(q, ops[i].level + 1); const char *s = ops[i].s;
    if ((*s == '/' || *s == '%') && !b) { fail(q->c, "a division by zero in an #if"); break; }
    switch (s[0]) { case '|': a = a || b; break; case '&': a = a && b; break; case '=': a = a == b; break; case '!': a = a != b; break; case '<': a = s[1] ? a <= b : a < b; break; case '>': a = s[1] ? a >= b : a > b; break;
    case '+': a += b; break; case '-': a -= b; break; case '*': a *= b; break; case '/': a /= b; break; default: a %= b; }
    if (a < -(1ll << 31) || a > 1ll << 31) a = 0;
  }
  return a;
}
static int condition(Pre *p, const char *a, const char *end) {
  size_t room = 1 << 14; char *s = malloc(room); if (!s) { fail(p->c, "no memory"); return 0; } s[0] = 0;
  Text o = {s, 0, room, 0}; expand(p, a, end, &o, 0, 1);
  Cond q = {p->c, s, s + o.n, 0}; long long v = p->c->failed ? 0 : cond(&q, 1); gap(&q); if (!p->c->failed && q.a < q.end) fail(p->c, "an #if that is not translated");
  free(s); return v != 0;
}
// The text without comments (a blank each) and directives; every line stays where it was. 0: failed
static char *preprocess(Ctx *c, const char *text, size_t len) {
  size_t room = 4 * len + (1 << 14); char *plain = malloc(len + 1), *out = malloc(room); Pre *p = calloc(1, sizeof *p); size_t n = 0;
  if (!plain || !out || !p) { free(plain); free(out); free(p); fail(c, "no memory"); return 0; }
  for (const char *a = text, *end = text + len; a < end; ) {
    if (a + 1 < end && a[0] == '/' && a[1] == '/') while (a < end && *a != '\n') a++;
    else if (a + 1 < end && a[0] == '/' && a[1] == '*') { plain[n++] = ' '; for (a += 2; a < end && !(a[0] == '*' && a + 1 < end && a[1] == '/'); a++) if (*a == '\n') plain[n++] = '\n'; a = end - a > 2 ? a + 2 : end; }
    else plain[n++] = *a ? *a++ : (a++, ' ');
  }
  Text o = {out, 0, room, 0}; out[0] = 0; p->c = c; p->version = 110;
  int depth = 0, off = 0, taken[NESTED] = {0};   // off: how many of the conditions around are not met, counted from the first of them; taken: a branch of it was
  for (const char *a = plain, *end = plain + n; a < end && !c->failed; ) {
    const char *z = memchr(a, '\n', (size_t)(end - a)), *q = a; if (!z) z = end;
    c->tok_line = c->line; while (q < z && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
    if (q < z && *q == '#') {
      char w[GL_GLSL_NAME], d[GL_GLSL_NAME]; for (q++; q < z && (*q == ' ' || *q == '\t'); ) q++;
      q += word_of(q, z, d); while (q < z && (*q == ' ' || *q == '\t')) q++;
      int is_if = !strcmp(d, "if"), def = !strcmp(d, "ifdef"), ndef = !strcmp(d, "ifndef");
      if (is_if || def || ndef) {
        if (depth == NESTED) { fail(c, "#if too deep"); break; }
        size_t k = word_of(q, z, w); if (!off && !is_if && !k) { fail(c, "a name expected after #%s", d); break; }
        int on = off ? 0 : is_if ? condition(p, q, z) : (macro(p, q, k) != 0 || !strcmp(w, "__VERSION__")) == def; depth++; taken[depth - 1] = on; if (off || !on) off++;
      } else if (!strcmp(d, "elif") || !strcmp(d, "else")) {
        if (!depth || taken[depth - 1] == 2) { fail(c, "#%s without its #if", d); break; } int last = d[2] == 's';
        if (off <= 1) { if (taken[depth - 1]) off = 1; else { off = 0; if (!last && !condition(p, q, z)) off = 1; else taken[depth - 1] = 1; } }
        if (last) taken[depth - 1] = 2;
      } else if (!strcmp(d, "endif")) { if (!depth) { fail(c, "#endif without its #if"); break; } depth--; if (off) off--; }
      else if (off) {}
      else if (!strcmp(d, "version")) { int v = 0; while (q < z && digit(*q) && v < 10000) v = 10 * v + *q++ - '0'; if (v != 110 && v != 120) { fail(c, "version %d is not supported: 110 and 120 are", v); break; } p->version = v; }
      else if (!strcmp(d, "define") || !strcmp(d, "undef")) {
        size_t k = word_of(q, z, w); if (!k || k >= GL_GLSL_NAME) { fail(c, k ? "a name longer than %d characters" : "a name expected after #%.0d", k ? GL_GLSL_NAME - 1 : 0); break; }
        if (!strncmp(w, "GL_", 3) || strstr(w, "__")) { fail(c, "#%s of %s: the name is GLSL's", d, w); break; }
        q += k; Macro *m = macro(p, w, k); if (d[0] == 'u') { if (m) { free(m->text); *m = p->m[--p->n]; } }
        else {
          if (q < z && *q == '(') { fail(c, "a macro with arguments is not translated"); break; }
          while (q < z && (*q == ' ' || *q == '\t')) q++;
          const char *e = z; while (e > q && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
          if (!m) { if (p->n == MACROS) { fail(c, "more than %d macros", MACROS); break; } m = &p->m[p->n++]; memcpy(m->name, w, sizeof w); } else free(m->text);
          m->text = malloc((size_t)(e - q) + 1); if (!m->text) { p->n--; fail(c, "no memory"); break; } memcpy(m->text, q, (size_t)(e - q)); m->text[e - q] = 0;
        }
      }
      else if (!strcmp(d, "error")) { fail(c, "#error %.*s", (int)(z - q > 100 ? 100 : z - q), q); break; }
      else if (d[0] && strcmp(d, "extension") && strcmp(d, "pragma") && strcmp(d, "line")) { fail(c, "#%s is not translated", d); break; }
    } else if (!off) expand(p, a, z, &o, 0, 0);
    if (z < end) { put(&o, "\n"); c->line++; }
    a = z < end ? z + 1 : end;
  }
  c->tok_line = c->line; if (!c->failed && depth) fail(c, "an #if without its #endif"); if (o.full) fail(c, "the shader is too long");
  for (int i = 0; i < p->n; i++) free(p->m[i].text);
  free(p); free(plain); c->line = 1; if (c->failed) { free(out); return 0; }
  return out;
}

// ---- tokens ----
static void blank(Ctx *c) { for (; c->at < c->end; c->at++) if (*c->at == '\n') c->line++; else if (*c->at != ' ' && *c->at != '\t' && *c->at != '\r') return; }
static void next(Ctx *c) {
  c->tok = (Tok){0, c->at, 0}; if (c->failed) return;
  blank(c);
  c->tok_line = c->line;
  const char *a = c->at, *q = a; c->tok.s = a; if (a >= c->end) return;
  if (letter(*a)) { while (q < c->end && (letter(*q) || digit(*q))) q++; c->tok.kind = 'i'; }
  else if (digit(*a) || (*a == '.' && a + 1 < c->end && digit(a[1]))) {
    int real = 0;
    if (*a == '0' && a + 1 < c->end && (digit(a[1]) || a[1] == 'x' || a[1] == 'X')) { fail(c, "octal and hexadecimal numbers are not translated"); return; }
    while (q < c->end && digit(*q)) q++;
    if (q < c->end && *q == '.') { real = 1; q++; while (q < c->end && digit(*q)) q++; }
    if (q < c->end && (*q == 'e' || *q == 'E')) { real = 1; q++; if (q < c->end && (*q == '+' || *q == '-')) q++; while (q < c->end && digit(*q)) q++; }
    c->tok.kind = real ? 'f' : 'n'; c->tok.n = (int)(q - a);
    if (q < c->end && (*q == 'f' || *q == 'F')) { c->tok.kind = 'f'; q++; }   // (the suffix is not part of the token)
    if (q < c->end && letter(*q)) { fail(c, "a letter in a number"); return; }
    c->at = q; return;
  } else {
    static const char *const two[] = {"==", "!=", "<=", ">=", "&&", "||", "^^", "+=", "-=", "*=", "/=", "++", "--"};
    q = a + 1; c->tok.kind = (unsigned char)*a;
    for (size_t i = 0; i < sizeof two / sizeof *two; i++) if (a + 1 < c->end && a[0] == two[i][0] && a[1] == two[i][1]) { q = a + 2; c->tok.kind = a[0] << 8 | a[1]; }
  }
  c->tok.n = (int)(q - a); c->at = q;
}
#define TWO(a, b) ((a) << 8 | (b))
static int is_word(const Ctx *c, const char *w) { return c->tok.kind == 'i' && (int)strlen(w) == c->tok.n && !memcmp(c->tok.s, w, (size_t)c->tok.n); }
static int accept(Ctx *c, int kind) { if (c->tok.kind != kind || c->failed) return 0; next(c); return 1; }
static int accept_word(Ctx *c, const char *w) { if (!is_word(c, w)) return 0; next(c); return 1; }
static void expect(Ctx *c, int kind) {
  if (accept(c, kind)) return;
  if (c->tok.kind) fail(c, "'%c' expected, not '%.*s'", kind, c->tok.n > 40 ? 40 : c->tok.n, c->tok.s); else fail(c, "'%c' expected at the end", kind);
}
static void name(Ctx *c, char *out) {
  out[0] = 0;
  if (c->tok.kind != 'i') { fail(c, "a name expected"); return; }
  if (c->tok.n >= GL_GLSL_NAME) { fail(c, "a name longer than %d characters", GL_GLSL_NAME - 1); return; }
  memcpy(out, c->tok.s, (size_t)c->tok.n); out[c->tok.n] = 0; next(c);
}

// ---- types ----
static const char *const type_names[] = {"void", "float", "vec2", "vec3", "vec4", "int", "bool", "mat2", "mat3", "mat4", "sampler2D"};
static const char *const wgsl_types[] = {"", "f32", "vec2f", "vec3f", "vec4f", "i32", "bool", "mat2x2f", "mat3x3f", "mat4x4f", ""};
static int type_word(const Ctx *c) { for (int i = 0; i <= GLSL_SAMPLER2D; i++) if (is_word(c, type_names[i])) return i; return -1; }
static int width(int t) { return t >= GLSL_FLOAT && t <= GLSL_VEC4 ? t - GLSL_FLOAT + 1 : t == GLSL_INT || t == GLSL_BOOL ? 1 : 0; }   // a scalar's or a vector's components
static int side(int t) { return t >= GLSL_MAT2 && t <= GLSL_MAT4 ? t - GLSL_MAT2 + 2 : 0; }
static int is_float(int t) { return t >= GLSL_FLOAT && t <= GLSL_VEC4; }
static Expr made(const char *s, int type) { return (Expr){.s = s, .type = (uint8_t)type}; }
static Expr lit(Expr e, int is) { e.lit = (uint8_t)(is != 0); return e; }   // a constant when what it was made of is
static Expr later(Ctx *c, Expr e) { return made(side(e.type) ? str(c, "(%s * (1.0 + zero_))", e.s) : e.type == GLSL_INT ? str(c, "(%s + i32(zero_))", e.s) : str(c, "(%s + zero_)", e.s), e.type); }   // the same, worked out when the stage runs
static int divides(Expr b) { return b.lit == 2 && (float)b.value != 0 && 1 / b.value >= -FLT_MAX && 1 / b.value <= FLT_MAX; }   // a known number that is not zero as a float, nor its reciprocal past the largest
static Expr to_float(Ctx *c, Expr e) { if (e.type != GLSL_INT) return e; Expr f = made(str(c, "f32(%s)", e.s), GLSL_FLOAT); f.lit = e.lit; f.value = e.value; return f; }   // (the one conversion GLSL 1.20 makes by itself)
static Expr as(Ctx *c, Expr e, int type) {
  if (type == GLSL_FLOAT) e = to_float(c, e);
  if (e.type != type) fail(c, "a %s where a %s is wanted", type_names[e.type], type_names[type]);
  return e;
}
static Expr widen(Ctx *c, Expr e, int type) { e = to_float(c, e); return e.type == GLSL_FLOAT && type != GLSL_FLOAT ? lit(made(str(c, "%s(%s)", wgsl_types[type], e.s), type), e.lit) : as(c, e, type); }

// ---- names ----
static Sym *find(Ctx *c, const char *n) { for (int i = c->nsyms - 1; i >= 0; i--) if (!strcmp(c->syms[i].name, n)) return &c->syms[i]; return 0; }
static void add(Ctx *c, const char *n, int type, int kind, int at) {
  for (int i = c->scope; i < c->nsyms; i++) if (!strcmp(c->syms[i].name, n)) { fail(c, "'%s' is declared twice", n); return; }
  if (!strncmp(n, "gl_", 3) && kind != S_BUILTIN) { fail(c, "'%s': names with gl_ are OpenGL's", n); return; }
  if (c->nsyms == SYMS) { fail(c, "more than %d names", SYMS); return; }
  Sym *s = &c->syms[c->nsyms++]; *s = (Sym){.type = (uint8_t)type, .kind = (uint8_t)kind, .at = at}; snprintf(s->name, sizeof s->name, "%s", n);
}

// ---- expressions ----
static Expr expression(Ctx *c);
// The functions, their arguments and result. gen: a float or a vector, the widest argument's, which the others are widened to
// (GLSL has mix(vec3, vec3, float), step(float, vec3); WGSL wants one type)
enum { F_GEN, F_LENGTH, F_CROSS };   // the result: the arguments' type; a float; a vec3 of vec3
static const struct { const char *name, *wgsl; int args, kind; } builtins[] = {
  {"radians", "radians", 1, F_GEN}, {"degrees", "degrees", 1, F_GEN}, {"sin", "sin", 1, F_GEN}, {"cos", "cos", 1, F_GEN}, {"tan", "tan", 1, F_GEN}, {"asin", "asin", 1, F_GEN}, {"acos", "acos", 1, F_GEN},
  {"atan", "atan", 1, F_GEN}, {"atan", "atan2", 2, F_GEN}, {"pow", "pow", 2, F_GEN}, {"exp", "exp", 1, F_GEN}, {"log", "log", 1, F_GEN}, {"exp2", "exp2", 1, F_GEN}, {"log2", "log2", 1, F_GEN}, {"sqrt", "sqrt", 1, F_GEN},
  {"inversesqrt", "inverseSqrt", 1, F_GEN}, {"abs", "abs", 1, F_GEN}, {"sign", "sign", 1, F_GEN}, {"floor", "floor", 1, F_GEN}, {"ceil", "ceil", 1, F_GEN}, {"fract", "fract", 1, F_GEN}, {"mod", 0, 2, F_GEN},
  {"min", "min", 2, F_GEN}, {"max", "max", 2, F_GEN}, {"clamp", "clamp", 3, F_GEN}, {"mix", "mix", 3, F_GEN}, {"step", "step", 2, F_GEN}, {"smoothstep", "smoothstep", 3, F_GEN}, {"normalize", "normalize", 1, F_GEN},
  {"reflect", "reflect", 2, F_GEN}, {"length", "length", 1, F_LENGTH}, {"distance", "distance", 2, F_LENGTH}, {"dot", "dot", 2, F_LENGTH}, {"cross", "cross", 2, F_CROSS},
};
static Expr call(Ctx *c, const char *fn, Expr *a, int n) {
  int known = 0;
  if (!strcmp(fn, "texture2D")) {   // (sampler, coordinates, level bias)
    if (c->stage != GL_GLSL_FRAGMENT) { fail(c, "texture2D in a vertex shader is not translated"); return a[0]; }
    if (n < 2 || n > 3 || a[0].type != GLSL_SAMPLER2D) { fail(c, "texture2D takes a sampler2D and a vec2"); return made("0.0", GLSL_FLOAT); }
    Expr uv = as(c, a[1], GLSL_VEC2);
    return made(n == 3 ? str(c, "textureSampleBias(t%s, s%s, %s, %s)", a[0].s, a[0].s, uv.s, as(c, a[2], GLSL_FLOAT).s) : str(c, "textureSample(t%s, s%s, %s)", a[0].s, a[0].s, uv.s), GLSL_VEC4);
  }
  for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
    if (strcmp(builtins[i].name, fn)) continue;
    known = 1; if (builtins[i].args != n) continue;
    int t = GLSL_FLOAT;
    // (of constants WGSL works the value out itself, and refuses the ones GLSL leaves open: log(0.0), clamp and smoothstep between ends the wrong way round)
    int lits = 1, ends = !strcmp(fn, "clamp") ? 1 : 0; for (int k = 0; k < n; k++) if (!a[k].lit) lits = 0;
    if (lits || ((ends || !strcmp(fn, "smoothstep")) && a[ends].lit && a[ends + 1].lit && !(a[ends].lit == 2 && a[ends + 1].lit == 2 && a[ends].value < a[ends + 1].value))) { a[lits ? 0 : ends] = later(c, to_float(c, a[lits ? 0 : ends])); if (lits && n == 3) a[ends] = later(c, to_float(c, a[ends])); }
    for (int k = 0; k < n; k++) { a[k] = to_float(c, a[k]); if (!is_float(a[k].type)) { fail(c, "%s of a %s", fn, type_names[a[k].type]); return a[0]; } if (a[k].type > t) t = a[k].type; }
    if (builtins[i].kind == F_CROSS && t != GLSL_VEC3) { fail(c, "cross takes two vec3"); return a[0]; }
    for (int k = 0; k < n; k++) a[k] = builtins[i].kind == F_GEN ? widen(c, a[k], t) : as(c, a[k], t);
    if (!builtins[i].wgsl) return made(str(c, "(%s - %s * floor(%s / %s))", a[0].s, a[1].s, a[0].s, a[1].lit && !divides(a[1]) ? later(c, a[1]).s : a[1].s), t);   // mod: WGSL's % takes the dividend's sign
    // (of a scalar: WGSL has no normalize, reflect or dot of one)
    if (t == GLSL_FLOAT && !strcmp(fn, "dot")) return made(str(c, "(%s * %s)", a[0].s, a[1].s), t);
    if (t == GLSL_FLOAT && !strcmp(fn, "normalize")) return made(str(c, "sign(%s)", a[0].s), t);
    if (t == GLSL_FLOAT && !strcmp(fn, "reflect")) { fail(c, "reflect of a float is not translated"); return a[0]; }
    int r = builtins[i].kind == F_LENGTH ? GLSL_FLOAT : t;
    return made(n == 1 ? str(c, "%s(%s)", builtins[i].wgsl, a[0].s) : n == 2 ? str(c, "%s(%s, %s)", builtins[i].wgsl, a[0].s, a[1].s) : str(c, "%s(%s, %s, %s)", builtins[i].wgsl, a[0].s, a[1].s, a[2].s), r);
  }
  if (known) fail(c, "%s with %d arguments", fn, n); else fail(c, "the function %s is not translated", fn);
  return made("0.0", GLSL_FLOAT);
}
static Expr construct(Ctx *c, int t, Expr *a, int n) {
  if (t == GLSL_VOID || t == GLSL_SAMPLER2D || !n) { fail(c, "%s(...) makes nothing", type_names[t]); return made("0.0", GLSL_FLOAT); }
  int lits = 1; for (int i = 0; i < n; i++) if (!a[i].lit) lits = 0;
  if (width(t) == 1) {   // of a scalar, or a vector's first component
    if (n != 1 || !width(a[0].type)) { fail(c, "%s of these arguments", type_names[t]); return a[0]; }
    Expr e = made(str(c, "%s(%s%s)", wgsl_types[t], a[0].s, width(a[0].type) > 1 ? ".x" : ""), t); if (t == GLSL_FLOAT && a[0].type != GLSL_BOOL) { e.lit = a[0].lit; e.value = a[0].value; } else e.lit = lits;
    return e;
  }
  int w = side(t), m = side(a[0].type), have = 0, want = w ? w * w : width(t);
  if (w && n == 1 && m) {   // a matrix of a matrix: its upper left part
    if (m < w) { fail(c, "a %s of a %s is not translated", type_names[t], type_names[a[0].type]); return a[0]; }
    const char *part = w == m ? "" : w == 2 ? ".xy" : ".xyz", *s = "";
    for (int i = 0; i < w; i++) s = str(c, "%s%s%s[%d]%s", s, i ? ", " : "", a[0].s, i, part);
    return lit(made(str(c, "%s(%s)", wgsl_types[t], s), t), lits);
  }
  // (WGSL makes a matrix of columns or of numbers, not of both, nor of other vectors: then each is written as its numbers)
  int split = 0; if (w) for (int i = 0; i < n; i++) if ((width(a[i].type) > 1) != (width(a[0].type) > 1) || (width(a[i].type) > 1 && width(a[i].type) != w)) split = 1;
  const char *s = "";
  for (int i = 0; i < n; i++) {
    if (a[i].type == GLSL_BOOL) a[i] = made(str(c, "f32(%s)", a[i].s), GLSL_FLOAT);
    a[i] = to_float(c, a[i]);
    if (!is_float(a[i].type)) { fail(c, "%s of a %s among others", type_names[t], type_names[a[i].type]); return a[0]; }
    if (have >= want) { fail(c, "%s: too many arguments", type_names[t]); return a[0]; }
    int k = width(a[i].type), over = have + k - want;
    if (over > 0) { if (!split) a[i].s = str(c, "%s.%.*s", a[i].s, k - over, "xyzw"); k -= over; }   // (the last one's components past the vector's are not used)
    if (split && width(a[i].type) > 1) { for (int j = 0; j < k; j++) s = str(c, "%s%s%s.%c", s, i || j ? ", " : "", a[i].s, "xyzw"[j]); have += k; continue; }
    have += k; s = str(c, "%s%s%s", s, i ? ", " : "", a[i].s);
  }
  if (have == 1) {   // one scalar: every component of a vector, a matrix's diagonal
    if (!w) return lit(made(str(c, "%s(%s)", wgsl_types[t], s), t), lits);
    const char *d = "";
    for (int i = 0; i < w * w; i++) d = str(c, "%s%s%s", d, i ? ", " : "", i % (w + 1) ? "0.0" : s);
    return lit(made(str(c, "%s(%s)", wgsl_types[t], d), t), lits);
  }
  if (have != want) { fail(c, "%s of %d components", type_names[t], have); return a[0]; }
  return lit(made(str(c, "%s(%s)", wgsl_types[t], s), t), lits);
}
static Expr variable(Ctx *c, const char *n) {
  Sym *s = find(c, n);
  if (!s) { fail(c, !strncmp(n, "gl_", 3) ? "%s is not translated" : "'%s' is not declared", n); return made("0.0", GLSL_FLOAT); }
  if (s->kind == S_BUILTIN) { Expr e = made(str(c, "%s", n), s->type); e.lvalue = 1; return e; }
  if (s->kind == S_VARYING && s->at < 0) { fail(c, "the varying '%s' is not in the vertex shader", n); return made("0.0", GLSL_FLOAT); }
  if (s->kind == S_ATTRIBUTE) c->read |= 1u << s->at;
  if (s->kind != S_UNIFORM) { Expr e = made(str(c, "g_%s", n), s->type); e.lvalue = s->kind == S_LOCAL || (s->kind == S_VARYING && c->stage == GL_GLSL_VERTEX); return e; }
  if (s->type == GLSL_SAMPLER2D) return made(str(c, "%d", s->at), s->type);
  int at = c->p->uniforms[s->at].place, w = side(s->type);
  if (w) {
    const char *cols = ""; for (int i = 0; i < w; i++) cols = str(c, "%su.s[%d]%s%s", cols, at + i, w == 2 ? ".xy" : w == 3 ? ".xyz" : "", i + 1 < w ? ", " : "");
    return made(str(c, "%s(%s)", wgsl_types[s->type], cols), s->type);
  }
  static const char *const part[] = {"", "u.s[%d].x", "u.s[%d].xy", "u.s[%d].xyz", "u.s[%d]", "i32(u.s[%d].x)", "(u.s[%d].x != 0.0)"};
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
  return made(str(c, part[s->type], at), s->type);
#pragma GCC diagnostic pop
}
static Expr primary(Ctx *c) {
  Expr e = made("0.0", GLSL_FLOAT);
  if (++c->depth > DEPTH) { fail(c, "an expression too deep"); c->depth--; return e; }
  int t = type_word(c);
  if (c->tok.kind == 'n' || c->tok.kind == 'f') {
    char num[64]; int real = c->tok.kind == 'f', n = c->tok.n; if (n > 60) { fail(c, "a number longer than 60 characters"); c->depth--; return e; }
    memcpy(num, c->tok.s, (size_t)n); num[n] = 0; double v = strtod(num, 0); if (real && v > FLT_MAX && v < 0x1.ffffffp127) { v = FLT_MAX; strcpy(num, "3.4028234663852886e38"); }   // (3.4028235e38: the nearest float is the largest)
    if (real ? v > FLT_MAX : v > 2147483647.0) fail(c, "the number %s is too large", num);
    e = made(str(c, "%s%s", num, real && !strpbrk(num, ".eE") ? ".0" : ""), real ? GLSL_FLOAT : GLSL_INT); e.lit = 2; e.value = v; next(c);
  }
  else if (accept_word(c, "true")) e = lit(made("true", GLSL_BOOL), 1);
  else if (accept_word(c, "false")) e = lit(made("false", GLSL_BOOL), 1);
  else if (accept(c, '(')) { e = expression(c); e.lvalue = 0; expect(c, ')'); }
  else if (c->tok.kind == 'i') {
    char n[GL_GLSL_NAME]; name(c, n);
    if (accept(c, '(')) {
      Expr a[16] = {{0}}; int k = 0;
      if (c->tok.kind != ')') do { if (k == 16) { fail(c, "more than 16 arguments"); break; } a[k++] = expression(c); } while (accept(c, ','));
      expect(c, ')'); if (!k && !c->failed) fail(c, "%s without arguments", n);
      if (!c->failed) e = t >= 0 ? construct(c, t, a, k) : call(c, n, a, k);
    } else if (t >= 0) fail(c, "a type where a value is wanted");
    else e = variable(c, n);
  } else fail(c, "a value expected");
  while (!c->failed) {
    if (accept(c, '.')) {
      static const char *const sets[] = {"xyzw", "rgba", "stpq"}; char n[GL_GLSL_NAME], out[5] = ""; name(c, n);
      int w = width(e.type), k = (int)strlen(n), set = -1, twice = 0;
      for (int i = 0; i < 3 && set < 0; i++) if (n[0] && strchr(sets[i], n[0])) set = i;
      if (!is_float(e.type) || w < 2 || k > 4 || set < 0) { fail(c, "'.%s' of a %s", n, type_names[e.type]); break; }
      for (int i = 0; i < k; i++) { const char *q = strchr(sets[set], n[i]); if (!q || q - sets[set] >= w) { fail(c, "'.%s' of a %s", n, type_names[e.type]); break; } char x = "xyzw"[q - sets[set]]; if (strchr(out, x)) twice = 1; out[i] = x; out[i + 1] = 0; }
      if (c->failed) break;
      // (a swizzle of a swizzle is one of what the first is of)
      Expr v = e; if (!v.of) v.of = v.s; else for (int i = 0; i < k; i++) out[i] = v.parts[strchr("xyzw", out[i]) - "xyzw"];
      e = lit(made(str(c, "%s.%s", v.of, out), GLSL_FLOAT + k - 1), v.lit); e.lvalue = v.lvalue && !twice ? k > 1 ? 2 : 1 : 0; e.of = v.of; memcpy(e.parts, out, sizeof out);
    } else if (accept(c, '[')) {
      Expr i = as(c, expression(c), GLSL_INT); expect(c, ']'); int w = side(e.type), lv = e.lvalue == 1;
      if (!w && !(is_float(e.type) && width(e.type) > 1)) { fail(c, "an element of a %s", type_names[e.type]); break; }
      if (i.lit == 2 ? i.value < 0 || i.value >= (w ? w : width(e.type)) : i.lit) { if (i.lit == 2) { fail(c, "element %d of a %s", (int)i.value, type_names[e.type]); break; } i = later(c, i); }
      e = lit(made(str(c, "%s[%s]", e.s, i.s), w ? GLSL_FLOAT + w - 1 : GLSL_FLOAT), e.lit && i.lit); e.lvalue = (uint8_t)lv;
    } else break;
  }
  c->depth--; return e;
}
static Expr unary(Ctx *c) {
  if (c->tok.kind == TWO('+', '+') || c->tok.kind == TWO('-', '-')) { fail(c, "++ and -- within an expression are not translated"); return made("0.0", GLSL_FLOAT); }
  if (++c->depth > DEPTH) { fail(c, "an expression too deep"); c->depth--; return made("0.0", GLSL_FLOAT); }
  Expr e;
  if (accept(c, '-')) { e = unary(c); if (e.type == GLSL_BOOL || e.type == GLSL_SAMPLER2D) fail(c, "- of a %s", type_names[e.type]); else { Expr v = e; e = side(e.type) ? made(str(c, "(%s * -1.0)", e.s), e.type) : made(str(c, "(-%s)", e.s), e.type); e.lit = v.lit; e.value = -v.value; } }
  else if (accept(c, '+')) { e = unary(c); e.lvalue = 0; }
  else if (accept(c, '!')) { e = as(c, unary(c), GLSL_BOOL); e = lit(made(str(c, "(!%s)", e.s), GLSL_BOOL), e.lit); }
  else e = primary(c);
  c->depth--; return e;
}
// a op b for the four arithmetic operators (GLSL 1.20, 5.9): component by component but for a product with a matrix
static int fits(Expr e) { return e.type == GLSL_INT ? e.value >= -2147483647.0 && e.value <= 2147483647.0 : e.value >= -FLT_MAX && e.value <= FLT_MAX; }
// what a op b is when both are known numbers; lit 1 (so not known) past what WGSL's constants hold: it is worked out when the stage runs
static Expr numbers(Expr e, int op, Expr a, Expr b) {
  int whole = e.type == GLSL_INT; double v = op == '+' ? a.value + b.value : op == '-' ? a.value - b.value : op == '*' ? a.value * b.value : b.value != 0 ? a.value / b.value : 0;
  if (whole) v = (double)(long long)v;
  e.lit = a.lit && b.lit; if (a.lit == 2 && b.lit == 2) { e.lit = 2; e.value = v; } return e;
}
static Expr arithmetic(Ctx *c, int op, Expr a, Expr b) {
  // (a divisor that is zero, or a constant whose value is not known here; numbers whose result is past the largest)
  if (op == '/' && b.lit && !divides(b) && !side(b.type) && b.type != GLSL_BOOL && b.type != GLSL_SAMPLER2D) b = later(c, b);
  if (a.lit && b.lit && a.type != GLSL_BOOL && a.type != GLSL_SAMPLER2D && !(a.lit == 2 && b.lit == 2 && fits(numbers(made("", a.type == GLSL_INT ? b.type : a.type), op, a, b)))) a = later(c, a);
  if (a.type == GLSL_INT && b.type == GLSL_INT) return numbers(made(str(c, "(%s %c %s)", a.s, op, b.s), GLSL_INT), op, a, b);
  a = to_float(c, a); b = to_float(c, b);
  int ma = side(a.type), mb = side(b.type), t = -1;
  if ((!is_float(a.type) && !ma) || (!is_float(b.type) && !mb)) { fail(c, "%s %c %s", type_names[a.type], op, type_names[b.type]); return a; }
  if (!ma && !mb) { if (a.type == b.type || b.type == GLSL_FLOAT) t = a.type; else if (a.type == GLSL_FLOAT) t = b.type; }
  else if (op == '*') {
    if (ma && mb) { if (ma == mb) t = a.type; }
    else if (ma ? b.type == GLSL_FLOAT || width(b.type) == ma : a.type == GLSL_FLOAT || width(a.type) == mb) t = ma ? (b.type == GLSL_FLOAT ? a.type : b.type) : a.type == GLSL_FLOAT ? b.type : a.type;
  }
  else if (op == '/' && ma && b.type == GLSL_FLOAT) return made(str(c, "(%s * (1.0 / %s))", a.s, b.s), a.type);
  else if (op != '/' && a.type == b.type) t = a.type;
  if (t < 0) { fail(c, "%s %c %s is not translated", type_names[a.type], op, type_names[b.type]); return a; }
  return numbers(made(str(c, "(%s %c %s)", a.s, op, b.s), t), op, a, b);
}
static int level_of(int k) {
  switch (k) {
  case TWO('|', '|'): return 1; case TWO('^', '^'): return 2; case TWO('&', '&'): return 3; case TWO('=', '='): case TWO('!', '='): return 4;
  case '<': case '>': case TWO('<', '='): case TWO('>', '='): return 5; case '+': case '-': return 6; case '*': case '/': return 7; default: return 0;
  }
}
static Expr binary(Ctx *c, int least) {
  Expr a = unary(c);
  for (int k, l; !c->failed && (l = level_of(k = c->tok.kind)) >= least && l; ) {
    next(c); Expr b = binary(c, l + 1);
    if (l >= 6) { a = arithmetic(c, k, a, b); continue; }
    int lits = a.lit && b.lit, first = a.lit != 0;   // (WGSL works these out too, && and || when the left side alone decides)
    if (l <= 3) { a = made(str(c, "(%s %s %s)", as(c, a, GLSL_BOOL).s, l == 1 ? "||" : l == 2 ? "!=" : "&&", as(c, b, GLSL_BOOL).s), GLSL_BOOL); a.lit = first; continue; }
    if (a.type != b.type) { a = to_float(c, a); b = to_float(c, b); }
    if (a.type != b.type || !width(a.type) || (l == 5 && (width(a.type) > 1 || a.type == GLSL_BOOL))) { fail(c, "a comparison of a %s and a %s", type_names[a.type], type_names[b.type]); break; }
    char op[3] = {(char)(k > 255 ? k >> 8 : k), (char)(k > 255 ? k & 255 : 0), 0};
    a = made(width(a.type) > 1 ? str(c, "%s(%s %s %s)", k == TWO('=', '=') ? "all" : "any", a.s, op, b.s) : str(c, "(%s %s %s)", a.s, op, b.s), GLSL_BOOL); a.lit = (uint8_t)lits;
  }
  return a;
}
static Expr expression(Ctx *c) {   // (an assignment is a statement here, and the comma separates)
  if (++c->depth > DEPTH) { fail(c, "an expression too deep"); c->depth--; return made("0.0", GLSL_FLOAT); }
  Expr a = binary(c, 1);
  if (accept(c, '?')) {   // (nothing an expression does here has an effect, so both sides may be worked out)
    Expr x = expression(c); expect(c, ':'); Expr y = expression(c); a = as(c, a, GLSL_BOOL);
    if (x.type != y.type) { x = to_float(c, x); y = to_float(c, y); }
    if (x.type != y.type || !width(x.type)) fail(c, "a ? between a %s and a %s", type_names[x.type], type_names[y.type]);
    a = lit(made(str(c, "select(%s, %s, %s)", y.s, x.s, a.s), x.type), a.lit && x.lit && y.lit);
  }
  a.lvalue = c->failed ? 0 : a.lvalue;
  c->depth--; return a;
}

// ---- statements ----
static void statement(Ctx *c, int ind);
static void precision(Ctx *c) { while (accept_word(c, "lowp") || accept_word(c, "mediump") || accept_word(c, "highp")) {} }
// an assignment, ++ or --, as WGSL's; without its semicolon (a for loop's last part has none)
static void assign(Ctx *c, Text *o) {
  int before = c->tok.kind == TWO('+', '+') || c->tok.kind == TWO('-', '-') ? c->tok.kind : 0; if (before) next(c);
  Expr l = primary(c); int k = before ? before : c->tok.kind; if (!before) next(c);
  if (c->failed) return;
  if (k != '=' && k != TWO('+', '=') && k != TWO('-', '=') && k != TWO('*', '=') && k != TWO('/', '=') && k != TWO('+', '+') && k != TWO('-', '-')) { fail(c, "an assignment expected"); return; }
  if (!l.lvalue) { fail(c, "this cannot be assigned"); return; }
  int step = k == TWO('+', '+') || k == TWO('-', '-');
  Expr r = step ? made("1", GLSL_INT) : expression(c);
  if (k != '=') r = arithmetic(c, k >> 8, l, r);
  r = as(c, r, l.type); if (c->failed) return;
  if (l.lvalue != 2) { put(o, "%s = %s", l.s, r.s); return; }
  // WGSL assigns one component at a time: the value first, as it may read what is written
  int n = (int)strlen(l.parts);
  put(o, "{ let t_ = %s;", r.s);
  for (int i = 0; i < n; i++) put(o, " %s.%c = t_.%c;", l.of, l.parts[i], "xyzw"[i]);
  put(o, " }");
}
// `type name = value, name;` after its qualifiers
static void declaration(Ctx *c, Text *o, int ind, int constant, int outside) {   // outside: of main
  int t = type_word(c); next(c);
  if (t == GLSL_VOID || t == GLSL_SAMPLER2D) { fail(c, "a variable of type %s", type_names[t]); return; }
  do {
    char n[GL_GLSL_NAME]; name(c, n);
    if (c->tok.kind == '[') { fail(c, "arrays are not translated"); return; }
    const char *v = 0; Expr e = {0}; if (accept(c, '=')) { e = as(c, expression(c), t); v = e.s; }
    if (constant && !v) { fail(c, "the constant '%s' has no value", n); return; }
    add(c, n, t, constant ? S_CONST : S_LOCAL, 0); if (c->failed) return;   // (after its value: that may read the name of an outer one)
    // (WGSL gives a variable outside a function a constant value only: it is set when main starts)
    int late = outside && v; if (late) put(&c->init, "  g_%s = %s;\n", n, v);
    put(o, "%*s%s g_%s: %s%s%s;\n", ind, "", outside ? "var<private>" : constant ? "let" : "var", n, wgsl_types[t], v && !late ? " = " : "", v && !late ? v : "");
  } while (accept(c, ','));
  expect(c, ';');
}
static void body(Ctx *c, int ind) {   // a statement as a block of its own
  int scope = c->nsyms, outer = c->scope; c->scope = scope; int block = accept(c, '{');
  if (block) { while (!c->failed && c->tok.kind && c->tok.kind != '}') statement(c, ind); expect(c, '}'); } else statement(c, ind);
  c->nsyms = scope; c->scope = outer;
}
static void statement(Ctx *c, int ind) {
  Text *o = &c->body;
  if (c->failed || accept(c, ';')) return;
  if (++c->depth > DEPTH) { fail(c, "blocks too deep"); c->depth--; return; }
  size_t used = c->used;   // (the strings of a statement's expressions are written by its end)
  int constant = accept_word(c, "const"); precision(c);
  if (c->tok.kind == '{') { put(o, "%*s{\n", ind, ""); body(c, ind + 2); put(o, "%*s}\n", ind, ""); }
  else if (accept_word(c, "if")) {
    expect(c, '('); Expr e = as(c, expression(c), GLSL_BOOL); expect(c, ')');
    put(o, "%*sif (%s) {\n", ind, "", e.s); body(c, ind + 2);
    if (accept_word(c, "else")) { put(o, "%*s} else {\n", ind, ""); body(c, ind + 2); }
    put(o, "%*s}\n", ind, "");
  } else if (accept_word(c, "while")) {
    expect(c, '('); Expr e = as(c, expression(c), GLSL_BOOL); expect(c, ')');
    put(o, "%*swhile (%s) {\n", ind, "", e.s); body(c, ind + 2); put(o, "%*s}\n", ind, "");
  } else if (accept_word(c, "for")) {   // its first part before it, in a block of their own: the name lives as long as the loop
    int scope = c->nsyms, outer = c->scope; c->scope = scope; expect(c, '('); put(o, "%*s{\n", ind, "");
    if (type_word(c) >= 0) declaration(c, o, ind + 2, 0, 0); else if (!accept(c, ';')) { put(o, "%*s", ind + 2, ""); assign(c, o); put(o, ";\n"); expect(c, ';'); }
    Expr e = made("true", GLSL_BOOL); if (c->tok.kind != ';') e = as(c, expression(c), GLSL_BOOL);
    expect(c, ';'); put(o, "%*sfor (; %s; ", ind + 2, "", e.s);
    if (c->tok.kind != ')') { size_t was = o->n; assign(c, o); if (!c->failed && o->p[was] == '{') fail(c, "a swizzle assigned in a for loop's last part is not translated"); }
    expect(c, ')'); put(o, ") {\n"); body(c, ind + 4); put(o, "%*s}\n%*s}\n", ind + 2, "", ind, ""); c->nsyms = scope; c->scope = outer;
  } else if (accept_word(c, "return")) { expect(c, ';'); put(o, "%*sreturn;\n", ind, ""); }
  else if (accept_word(c, "break")) { expect(c, ';'); put(o, "%*sbreak;\n", ind, ""); }
  else if (accept_word(c, "continue")) { expect(c, ';'); put(o, "%*scontinue;\n", ind, ""); }
  else if (accept_word(c, "discard")) { if (c->stage != GL_GLSL_FRAGMENT) fail(c, "discard in a vertex shader"); expect(c, ';'); put(o, "%*sdiscard;\n", ind, ""); }
  else if (type_word(c) >= 0) declaration(c, o, ind, constant, 0);
  else { put(o, "%*s", ind, ""); assign(c, o); if (o->n && o->p[o->n - 1] == '}') put(o, "\n"); else put(o, ";\n"); expect(c, ';'); }
  c->depth--; c->used = used;
}

// ---- the stage ----
static GlslVar *var_of(GlslVar *v, int n, const char *name_) { for (int i = 0; i < n; i++) if (!strcmp(v[i].name, name_)) return &v[i]; return 0; }
static void interface(Ctx *c, int kind) {   // after `uniform`, `attribute` or `varying`: type name, name;
  GlslProgram *p = c->p; precision(c); int t = type_word(c); if (t < 0) { fail(c, "a type that is not translated"); return; } next(c);
  if (kind == S_ATTRIBUTE && c->stage != GL_GLSL_VERTEX) { fail(c, "an attribute in a fragment shader"); return; }
  if (t == GLSL_VOID || (kind != S_UNIFORM && !is_float(t))) { fail(c, "%s of type %s is not translated", kind == S_UNIFORM ? "a uniform" : kind == S_VARYING ? "a varying" : "an attribute", type_names[t]); return; }
  do {
    char n[GL_GLSL_NAME]; name(c, n); if (c->failed) return;
    if (c->tok.kind == '[' || c->tok.kind == '=') { fail(c, c->tok.kind == '[' ? "arrays are not translated" : "a uniform's own value is not translated"); return; }
    GlslVar *v; int at = 0;
    if (kind == S_UNIFORM) {
      if ((v = var_of(p->uniforms, p->uniform_count, n))) { if (v->type != t) { fail(c, "the uniform '%s' has another type in the vertex shader", n); return; } }
      else {
        int slots = side(t) ? side(t) : 1;
        if (p->uniform_count == GL_GLSL_UNIFORMS || p->slot_count + slots > GL_GLSL_SLOTS || (t == GLSL_SAMPLER2D && p->sampler_count == GL_GLSL_SAMPLERS)) { fail(c, "too many uniforms"); return; }
        v = &p->uniforms[p->uniform_count++]; memcpy(v->name, n, sizeof n); v->type = (uint8_t)t; v->place = p->slot_count; p->slot_count += slots;
        if (t == GLSL_SAMPLER2D) p->samplers[p->sampler_count++] = (int)(v - p->uniforms);
      }
      at = (int)(v - p->uniforms);
      if (t == GLSL_SAMPLER2D) {
        int k = 0; while (p->samplers[k] != at) k++;
        at = k; put(&c->globals, "@group(0) @binding(%d) var t%d: texture_2d<f32>;\n@group(0) @binding(%d) var s%d: sampler;\n", 1 + 2 * k, k, 2 + 2 * k, k);
      }
    } else if (kind == S_ATTRIBUTE) {   // its place is found once all are known (locations)
      if (p->attrib_count == GL_GLSL_ATTRIBS) { fail(c, "more than %d attributes", GL_GLSL_ATTRIBS); return; }
      at = p->attrib_count; v = &p->attribs[p->attrib_count++]; memcpy(v->name, n, sizeof n); v->type = (uint8_t)t; v->place = -1;
    } else {
      v = var_of(p->varyings, p->varying_count, n);
      if (c->stage == GL_GLSL_FRAGMENT && !p->alone && !v) at = -1;   // (a mistake only where it is read: variable)
      if (v && v->type != t) { fail(c, "the varying '%s' has another type in the vertex shader", n); return; }
      if (!v && !at) { if (p->varying_count == GL_GLSL_VARYINGS) { fail(c, "more than %d varyings", GL_GLSL_VARYINGS); return; } v = &p->varyings[p->varying_count++]; memcpy(v->name, n, sizeof n); v->type = (uint8_t)t; v->place = p->varying_count - 1; }
    }
    add(c, n, t, kind, at);
    if (kind != S_UNIFORM) put(&c->globals, "var<private> g_%s: %s;\n", n, wgsl_types[t]);
  } while (accept(c, ','));
  expect(c, ';');
}
static void locations(GlslProgram *p) {   // the ones glBindAttribLocation gave, then the lowest free
  unsigned used = 0;
  for (int i = 0; i < p->attrib_count; i++) { GlslVar *b = var_of(p->bound, p->bound_count, p->attribs[i].name); if (b) { p->attribs[i].place = b->place; used |= 1u << b->place; } }
  for (int i = 0; i < p->attrib_count; i++) if (p->attribs[i].place < 0) { int k = 0; while (used >> k & 1) k++; p->attribs[i].place = k; used |= 1u << k; }
}
static void read_stage(Ctx *c) {
  int mains = 0; next(c);
  while (!c->failed && c->tok.kind) {
    c->used = 0;
    if (accept(c, ';')) continue;
    if (accept_word(c, "precision")) { precision(c); if (type_word(c) < 0) fail(c, "a type expected"); next(c); expect(c, ';'); continue; }
    if (accept_word(c, "invariant") && c->tok.kind == 'i' && !is_word(c, "varying")) { char n[GL_GLSL_NAME]; do name(c, n); while (accept(c, ',')); expect(c, ';'); continue; }   // (every stage's position is)
    if (accept_word(c, "uniform")) { interface(c, S_UNIFORM); continue; }
    if (accept_word(c, "attribute")) { interface(c, S_ATTRIBUTE); continue; }
    if (accept_word(c, "varying")) { interface(c, S_VARYING); continue; }
    if (accept_word(c, "void")) {
      char n[GL_GLSL_NAME]; name(c, n); expect(c, '('); accept_word(c, "void"); expect(c, ')');
      if (!c->failed && strcmp(n, "main")) { fail(c, "functions other than main are not translated"); return; }
      if (mains++) { fail(c, "main is defined twice"); return; }
      if (!c->failed && c->tok.kind != '{') { fail(c, "'{' expected"); return; }
      body(c, 2); continue;
    }
    int constant = accept_word(c, "const"); precision(c);
    if (type_word(c) < 0) { fail(c, "'%.*s' is not translated here", c->tok.n > 40 ? 40 : c->tok.n, c->tok.s); return; }
    const char *q = c->at; while (q < c->end && (*q == ' ' || letter(*q) || digit(*q))) q++;
    if (q < c->end && *q == '(') { fail(c, "functions other than main are not translated"); return; }
    declaration(c, &c->globals, 0, constant, 1);
  }
  if (!c->failed && !mains) fail(c, "there is no main");
}
size_t gl_glsl_wgsl(const char *text, size_t len, int stage, GlslProgram *p, char *out, size_t cap) {
  size_t room = 16 * len + (1 << 16);
  Ctx *c = calloc(1, sizeof *c); char *texts = c ? malloc(3 * room) : 0;
  if (!c || !texts || !(c->arena = malloc(ARENA))) { if (c) free(c->arena); free(texts); free(c); p->error_line = 0; snprintf(p->error, sizeof p->error, "no memory"); return 0; }
  c->line = c->tok_line = 1; c->stage = stage; c->p = p; p->error[0] = 0; p->error_line = 0; char *own = preprocess(c, text, len); c->s = c->at = own ? own : ""; c->end = c->s + strlen(c->s); texts[0] = texts[room] = texts[2 * room] = 0;
  c->globals = (Text){texts, 0, room, 0}; c->init = (Text){texts + room, 0, room, 0}; c->body = (Text){texts + 2 * room, 0, room, 0};
  if (stage == GL_GLSL_VERTEX) { add(c, "gl_Position", GLSL_VEC4, S_BUILTIN, 0); add(c, "gl_PointSize", GLSL_FLOAT, S_BUILTIN, 0); }   // (a point is a pixel: its size is dropped)
  else add(c, "gl_FragColor", GLSL_VEC4, S_BUILTIN, 0);
  if (!c->failed) read_stage(c);
  Text o = {out, 0, cap, 0}; if (cap) out[0] = 0;
  if (!c->failed) {
    put(&o, "diagnostic(off, derivative_uniformity);\nstruct U { view: vec4f, depth: vec4f, s: array<vec4f, %d> }\n@group(0) @binding(0) var<uniform> u: U;\nvar<private> zero_: f32;\n", p->slot_count ? p->slot_count : 1);
    int inputs = stage == GL_GLSL_VERTEX || p->varying_count;
    if (inputs) {
      put(&o, "struct V {\n%s", stage == GL_GLSL_VERTEX ? "  @builtin(position) @invariant position: vec4f,\n" : "");
      for (int i = 0; i < p->varying_count; i++) put(&o, "  @location(%d) v%d: %s,\n", i, i, wgsl_types[p->varyings[i].type]);
      put(&o, "}\n");
    }
    put(&o, stage == GL_GLSL_VERTEX ? "var<private> gl_Position: vec4f;\nvar<private> gl_PointSize: f32;\n" : "var<private> gl_FragColor: vec4f;\n");
    put(&o, "%sfn g_main() {\n%s%s}\n", c->globals.p, c->init.p, c->body.p);
    if (stage == GL_GLSL_VERTEX) {
      int k = 0; for (int i = 0; i < p->attrib_count; i++) if (c->read >> i & 1) p->attribs[k++] = p->attribs[i];
      p->attrib_count = k; locations(p);   // (one that nothing reads is none of the program's: OpenGL 2.1, 2.15.3)
      if (p->attrib_count) {
        put(&o, "struct VIn {\n");
        for (int i = 0; i < p->attrib_count; i++) put(&o, "  @location(%d) a%d: vec4f,\n", p->attribs[i].place, i);
        put(&o, "}\n");
      }
      put(&o, "@vertex fn main(%s) -> V {\n", p->attrib_count ? "a: VIn" : "");
      for (int i = 0; i < p->attrib_count; i++) put(&o, "  g_%s = a.a%d%s;\n", p->attribs[i].name, i, (const char *[]){".x", ".xy", ".xyz", ""}[p->attribs[i].type - GLSL_FLOAT]);
      // OpenGL's clip space as WebGPU's: z from -w to w becomes 0 to w; `view` places x and y, and `depth` turns z over for a depth range that is (gl_glsl.h)
      put(&o, "  g_main();\n  var o: V;\n  let p = gl_Position;\n  o.position = vec4f(p.x * u.view.x + p.w * u.view.y, p.y * u.view.z + p.w * u.view.w, p.z * u.depth.x + p.w * u.depth.y, p.w);\n");
      for (int i = 0; i < p->varying_count; i++) put(&o, "  o.v%d = g_%s;\n", i, p->varyings[i].name);
      put(&o, "  return o;\n}\n");
    } else {
      put(&o, "@fragment fn main(%s) -> @location(0) vec4f {\n", inputs ? "v: V" : "");
      for (int i = 0; i < p->varying_count; i++) { Sym *s = find(c, p->varyings[i].name); if (s && s->kind == S_VARYING) put(&o, "  g_%s = v.v%d;\n", s->name, i); }
      put(&o, "  g_main();\n  return gl_FragColor;\n}\n");
    }
    if (o.full || c->globals.full || c->init.full || c->body.full) fail(c, "the shader is too long");
  }
  size_t n = c->failed ? 0 : o.n;
  free(own); free(c->arena); free(texts); free(c);
  return n;
}
