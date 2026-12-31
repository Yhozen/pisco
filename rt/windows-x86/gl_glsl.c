// SPDX-License-Identifier: GPL-2.0-or-later
// GLSL 1.10 and 1.20 shaders written out as WGSL (gl_glsl.h). Nothing here knows the runtime: the file is also compiled
// natively for tests/gfx/gl-glsl-x86.sh, which validates what it writes with naga.
//
// The language is the one of the OpenGL Shading Language specification, version 1.20, written from that text. Three
// steps: the preprocessor makes the tokens (macros expanded, each token with its line); one pass over them checks types
// and writes WGSL as it goes, an expression being its text and its type; the stage's frame (the block, the inputs, the
// entry point) goes around it. Names get a prefix (n_ a variable, f_ a function), so none is a word of WGSL's.
//
// Where the two languages differ:
//   - GLSL turns an int into a float where one is wanted: the conversion is written out;
//   - a value assigned to several components (v.xy = e) is assigned one by one;
//   - a function's parameters can be written to: each is copied into a variable first; `out` ones are pointers;
//   - `for` is a loop with its step in `continuing`, `?:` is select() (both sides are computed, so a function with an
//     effect is refused there);
//   - a texture can be read under a condition: WGSL's check of that is turned off, the derivatives are then as
//     undefined as OpenGL's.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_glsl.h"

// ---- memory and text ----
typedef struct Chunk { struct Chunk *next; size_t used, cap; char d[]; } Chunk;
typedef struct { char *p; size_t n, cap; } Text;
typedef struct { char kind; const char *s; int line; char painted; } Tok;   // 'i' a name, 'd' an integer, 'f' a float, 'p' a mark, 0 the end; painted: a macro's name met in that macro, no macro any more
typedef struct Macro { const char *name; int params; char **param; Tok *body; int n; struct Macro *next; int busy; } Macro;   // params: -1, no list
typedef struct { Tok *t; int n, cap; } Toks;
typedef struct { GlslType t; int count, uniform, writable, constant, known, value, impure; const char *s, *base, *swz, *sym; } E;
// count: an array's; uniform: an array in the block; base, swz: several components of `base`; known: an integer constant
typedef struct { const char *name, *s; GlslType t; int count, uniform, writable, constant, known, value, global, depth; } Sym;
typedef struct { const char *name; GlslType ret, param[16]; int out[16], n, id, impure, defined; uint32_t calls[3]; } Fn;
enum { SYMS = 512, FNS = 96 };
typedef struct {
  Chunk *mem; size_t taken; Macro *macros[1024]; Toks toks; int at, line, failed;
  int stage; char *log; size_t log_cap;
  GlGlslShader *sh; GlGlslProgram *pr;   // sh: a first reading; pr: a linked program
  Sym *syms; int nsyms, depth; Fn *fns; int nfns, cur;   // cur: the function being written
  Text decl, body, init, in;   // in: a fragment stage's varyings, from what the vertex stage gave
  int uses_coord, uses_facing, version, loops, left, deep, nest, helpers, pushed; uint32_t inputs;   // deep: expressions and statements inside each other; nest: blocks of what is written; left: ways out of the loop being written; inputs: the fixed function's that were declared, a bit each
} C;

static void fail_at(C *c, int line, const char *f, ...) __attribute__((format(printf, 3, 4)));
#define fail(c, ...) fail_at(c, c->toks.t && c->at < c->toks.n ? c->toks.t[c->at].line : c->line, __VA_ARGS__)
// What one shader may take: bytes; tokens, macros' among them; one thing inside another. And what a browser takes of
// what is written: Chrome's WGSL reader stops at 128 things inside each other, blocks and parentheses together,
// at 512 terms of a sum and at 127 else ifs
enum { MEMORY = 128 << 20, TOKENS = 1 << 20, DEEP = 200, BLOCKS = 40, PARENS = 64, TERMS = 250, ELSES = 120 };
static void *take(C *c, size_t n) {
  n = (n + 15) & ~(size_t)15;
  if (!c->mem || c->mem->used + n > c->mem->cap) {
    size_t cap = n > 65536 ? n : 65536; c->taken += cap; if (c->taken > MEMORY) fail(c, "a shader that takes more than %d MB to translate", MEMORY >> 20);
    Chunk *k = malloc(sizeof *k + 16 + cap); if (!k) abort();
    k->next = c->mem; k->used = 0; k->cap = cap; c->mem = k;
  }
  void *p = c->mem->d + ((16 - (uintptr_t)c->mem->d % 16) % 16) + c->mem->used; c->mem->used += n; return p;
}
static const char *fmt(C *c, const char *f, ...) __attribute__((format(printf, 2, 3)));
static const char *fmt(C *c, const char *f, ...) {
  va_list ap; va_start(ap, f); int n = vsnprintf(0, 0, f, ap); va_end(ap);
  char *p = take(c, (size_t)n + 1); va_start(ap, f); vsnprintf(p, (size_t)n + 1, f, ap); va_end(ap); return p;
}
static void put(Text *t, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void put(Text *t, const char *f, ...) {
  va_list ap; va_start(ap, f); int n = vsnprintf(0, 0, f, ap); va_end(ap);
  if (t->n + (size_t)n + 1 > t->cap) { t->cap = 2 * (t->cap + (size_t)n) + 1024; t->p = realloc(t->p, t->cap); if (!t->p) abort(); }
  va_start(ap, f); vsnprintf(t->p + t->n, (size_t)n + 1, f, ap); va_end(ap); t->n += (size_t)n;
}
static void fail_at(C *c, int line, const char *f, ...) {
  if (c->failed) return;
  c->failed = 1; int n = snprintf(c->log, c->log_cap, "0:%d: ", line);
  if ((size_t)n >= c->log_cap) return;
  va_list ap; va_start(ap, f); vsnprintf(c->log + n, c->log_cap - (size_t)n, f, ap); va_end(ap);
}

// ---- the preprocessor ----
static int alpha(int ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'; }
static int digit(int ch) { return ch >= '0' && ch <= '9'; }
static void push(C *c, Toks *l, Tok t) {
  if (c->pushed++ > TOKENS) { fail_at(c, t.line, "a shader of more than %d words", TOKENS); return; }
  if (l->n == l->cap) { int cap = l->cap ? 2 * l->cap : 64; Tok *q = take(c, (size_t)cap * sizeof *q); if (l->n) memcpy(q, l->t, (size_t)l->n * sizeof *q); l->t = q; l->cap = cap; }
  l->t[l->n++] = t;
}
// one line's tokens (comments are spaces already)
static void scan(C *c, const char *s, const char *end, int line, Toks *out) {
  while (s < end && !c->failed) {
    if (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\f' || *s == '\v') { s++; continue; }
    const char *b = s; char kind;
    if (alpha(*s)) { while (s < end && (alpha(*s) || digit(*s))) s++; kind = 'i'; }
    else if (digit(*s) || (*s == '.' && s + 1 < end && digit(s[1]))) {
      kind = 'd';
      if (*s == '0' && s + 1 < end && (s[1] | 32) == 'x') { s += 2; while (s < end && (digit(*s) || ((*s | 32) >= 'a' && (*s | 32) <= 'f'))) s++; }
      else {
        while (s < end && digit(*s)) s++;
        if (s < end && *s == '.') { kind = 'f'; s++; while (s < end && digit(*s)) s++; }
        if (s < end && (*s | 32) == 'e') { const char *q = s + 1; if (q < end && (*q == '+' || *q == '-')) q++; if (q < end && digit(*q)) { kind = 'f'; while (q < end && digit(*q)) q++; s = q; } }
      }
      const char *e = s; if (s < end && (*s | 32) == 'f' && kind == 'f') s++;
      push(c, out, (Tok){kind, fmt(c, "%.*s", (int)(e - b), b), line, 0}); continue;
    } else {
      static const char *const marks[] = {"<<=", ">>=", "==", "!=", "<=", ">=", "&&", "||", "^^", "++", "--", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", "##"};
      size_t n = 1; kind = 'p';
      for (size_t i = 0; i < sizeof marks / sizeof *marks; i++) { size_t k = strlen(marks[i]); if ((size_t)(end - s) >= k && !memcmp(s, marks[i], k)) { n = k; break; } }
      if (n == 1 && !strchr("(){}[];,.+-*/%<>=!?:&|^~#", *s)) { fail_at(c, line, "a character that is not GLSL's (0x%02x)", (unsigned char)*s); return; }
      s += n;
    }
    push(c, out, (Tok){kind, fmt(c, "%.*s", (int)(s - b), b), line, 0});
  }
}
static int is(Tok t, const char *s) { return t.kind && !strcmp(t.s, s); }
static Macro **bucket(C *c, const char *name) { uint32_t h = 5381; for (; *name; name++) h = h * 33 + (unsigned char)*name; return &c->macros[h % 1024]; }
static Macro *macro(C *c, const char *name) { for (Macro *m = *bucket(c, name); m; m = m->next) if (!strcmp(m->name, name)) return m; return 0; }
// `in` with its macros expanded, onto `out`
static void expand(C *c, const Tok *in, int n, Toks *out, int deep) {
  if (deep > 64) { fail_at(c, n ? in[0].line : 0, "macros too deep"); return; }
  for (int i = 0; i < n && !c->failed; i++) {
    Macro *m = in[i].kind == 'i' && !in[i].painted ? macro(c, in[i].s) : 0;
    if (!m || m->busy || (m->params >= 0 && !(i + 1 < n && is(in[i + 1], "(")))) {
      if (is(in[i], "__LINE__")) push(c, out, (Tok){'d', fmt(c, "%d", in[i].line), in[i].line, 0}); else { Tok t = in[i]; t.painted |= m && m->busy; push(c, out, t); }
      continue;
    }
    Toks sub = {0}; int line = in[i].line;
    if (m->params >= 0) {
      Toks arg[16]; memset(arg, 0, sizeof arg); int k = 0, level = 0, j = i + 2, closed = 0;
      for (; j < n; j++) {
        if (!level && is(in[j], ")")) { closed = 1; break; }
        if (!level && is(in[j], ",")) { if (++k >= 16) break; continue; }
        if (is(in[j], "(")) level++; else if (is(in[j], ")")) level--;
        push(c, &arg[k], in[j]);
      }
      int given = closed ? (k || arg[0].n || m->params ? k + 1 : 0) : -1;
      if (given != m->params) { fail_at(c, line, "%s: %d arguments, not %d", m->name, given, m->params); return; }
      for (int b = 0; b < m->n && !c->failed; b++) {
        if (c->pushed++ > TOKENS) { fail_at(c, line, "a shader of more than %d words", TOKENS); return; }   // (an argument may be of no words)
        int p = -1; if (m->body[b].kind == 'i') for (int q = 0; q < m->params; q++) if (!strcmp(m->param[q], m->body[b].s)) p = q;
        if (p < 0) push(c, &sub, m->body[b]); else expand(c, arg[p].t, arg[p].n, &sub, deep + 1);
      }
      i = j;
    } else for (int b = 0; b < m->n; b++) push(c, &sub, m->body[b]);
    for (int b = 0; b < sub.n; b++) sub.t[b].line = line;
    m->busy = 1; expand(c, sub.t, sub.n, out, deep + 1); m->busy = 0;
  }
}
// an #if's expression: numbers, defined(), and the operators of C
typedef struct { const Tok *t; int n, at, bad, deep; } If;
static int if_is(If *f, const char *s) { if (f->at < f->n && is(f->t[f->at], s)) { f->at++; return 1; } return 0; }
static int32_t if_value(If *f, int least) {   // (32 bits, wrapping: -INT_MIN and INT_MIN / -1 too)
  int32_t v = 0; if (f->deep > DEEP) { f->bad = 1; return 0; }
  f->deep++;
  if (if_is(f, "!")) v = !if_value(f, 9); else if (if_is(f, "-")) v = (int32_t)(0 - (uint32_t)if_value(f, 9)); else if (if_is(f, "+")) v = if_value(f, 9);
  else if (if_is(f, "(")) { v = if_value(f, 0); if (!if_is(f, ")")) f->bad = 1; }
  else if (f->at < f->n && f->t[f->at].kind == 'd') v = (int32_t)strtoll(f->t[f->at++].s, 0, 0);
  else f->bad = 1;
  f->deep--;
  static const struct { const char *s; int rank; } ops[] = {{"||", 1}, {"&&", 2}, {"==", 3}, {"!=", 3}, {"<=", 4}, {">=", 4}, {"<", 4}, {">", 4}, {"+", 5}, {"-", 5}, {"*", 6}, {"/", 6}, {"%", 6}};
  for (;;) {
    int k = -1; for (int i = 0; i < 13; i++) if (f->at < f->n && is(f->t[f->at], ops[i].s) && ops[i].rank > least) { k = i; break; }
    if (k < 0 || f->bad) return v;
    f->at++; int32_t r = if_value(f, ops[k].rank); uint32_t x = (uint32_t)v, y = (uint32_t)r;
    switch (k) { case 0: v = v || r; break; case 1: v = v && r; break; case 2: v = v == r; break; case 3: v = v != r; break; case 4: v = v <= r; break; case 5: v = v >= r; break;
                 case 6: v = v < r; break; case 7: v = v > r; break; case 8: v = (int32_t)(x + y); break; case 9: v = (int32_t)(x - y); break; case 10: v = (int32_t)(x * y); break; default: if (!r) { f->bad = 1; return 0; } v = r == -1 ? (k == 11 ? (int32_t)(0 - x) : 0) : k == 11 ? v / r : v % r; }
  }
}
static int condition(C *c, const Tok *t, int n, int line) {
  Toks a = {0}, b = {0};
  for (int i = 0; i < n; i++) {   // defined NAME, defined(NAME): before macros are expanded
    if (!is(t[i], "defined")) { push(c, &a, t[i]); continue; }
    int paren = i + 1 < n && is(t[i + 1], "("), k = i + 1 + paren;
    if (k >= n || t[k].kind != 'i' || (paren && !(k + 1 < n && is(t[k + 1], ")")))) { fail_at(c, line, "defined without a name"); return 0; }
    push(c, &a, (Tok){'d', macro(c, t[k].s) ? "1" : "0", line, 0}); i = k + paren;
  }
  expand(c, a.t, a.n, &b, 0);
  If f = {b.t, b.n, 0, 0, 0}; int32_t v = if_value(&f, 0);
  if (!c->failed && (f.bad || f.at != f.n)) fail_at(c, line, "an #if expression that is not translated");
  return v != 0;
}
static void undefine(C *c, const char *name) { for (Macro **m = bucket(c, name); *m; m = &(*m)->next) if (!strcmp((*m)->name, name)) { *m = (*m)->next; return; } }
static void define(C *c, const char *s, const char *end, const Tok *t, int n, int line) {
  if (n < 1 || t[0].kind != 'i') { fail_at(c, line, "#define without a name"); return; }
  Macro *m = take(c, sizeof *m); memset(m, 0, sizeof *m); m->name = t[0].s; m->params = -1;
  // (a parameter list only when the parenthesis touches the name)
  const char *q = s; while (q < end && (*q == ' ' || *q == '\t')) q++;
  q += strlen(t[0].s); int i = 1;
  if (q < end && *q == '(') {
    m->param = take(c, 16 * sizeof *m->param); m->params = 0; i = 2;
    while (i < n && !is(t[i], ")")) { if (t[i].kind != 'i' || m->params == 16) { fail_at(c, line, "#define %s: its parameters", m->name); return; } m->param[m->params++] = (char *)(uintptr_t)t[i++].s; if (i < n && is(t[i], ",")) i++; }
    if (i++ >= n) { fail_at(c, line, "#define %s: its parameters", m->name); return; }
  }
  for (int k = i; k < n; k++) if (is(t[k], "##")) { fail_at(c, line, "## is not GLSL 1.20's"); return; }
  m->body = take(c, (size_t)(n - i + 1) * sizeof *m->body); m->n = n - i; for (int k = i; k < n; k++) m->body[k - i] = t[k];
  undefine(c, m->name); Macro **at = bucket(c, m->name); m->next = *at; *at = m;
}
static void preprocess(C *c, const char *src, size_t len) {
  // lines joined at a backslash, and comments as spaces
  char *s = take(c, len + 2); int *lines = take(c, (len + 2) * sizeof *lines); size_t n = 0; int line = 1;
  for (size_t i = 0; i < len && src[i];) {
    if (src[i] == '\\' && i + 1 < len && (src[i + 1] == '\n' || (src[i + 1] == '\r' && i + 2 < len && src[i + 2] == '\n'))) { i += src[i + 1] == '\r' ? 3 : 2; line++; continue; }
    if (src[i] == '/' && i + 1 < len && src[i + 1] == '/') { while (i < len && src[i] != '\n' && src[i] != '\r') i++; continue; }
    if (src[i] == '/' && i + 1 < len && src[i + 1] == '*') {
      size_t k = i + 2; while (k + 1 < len && !(src[k] == '*' && src[k + 1] == '/')) { if (src[k] == '\n' || (src[k] == '\r' && src[k + 1] != '\n')) line++; k++; }
      if (k + 1 >= len) { fail_at(c, line, "a comment that does not end"); return; }
      lines[n] = line; s[n++] = ' '; i = k + 2; continue;
    }
    // (a carriage return alone ends a line as well)
    char ch = src[i] == '\r' ? (i + 1 < len && src[i + 1] == '\n' ? ' ' : '\n') : src[i];
    lines[n] = line; s[n++] = ch; if (ch == '\n') line++;
    i++;
  }
  s[n] = '\n'; lines[n] = line; c->line = line;
  struct { int on, taken, parent; } st[32]; int top = 0; st[0].on = 1; st[0].taken = 1; st[0].parent = 1;
  Toks run = {0};   // (a macro's arguments may go over several lines: text between directives is expanded together)
  for (size_t at = 0; at < n && !c->failed;) {
    size_t e = at; while (e < n && s[e] != '\n') e++;
    size_t b = at; while (b < e && (s[b] == ' ' || s[b] == '\t')) b++;
    int l = lines[at];
    if (b < e && s[b] == '#') {
      expand(c, run.t, run.n, &c->toks, 0); run = (Toks){0};
      Toks t = {0}; if (st[top].on || !memcmp(s + b, "#", 1)) { int was = c->failed; char *log = c->log; char spare[8]; size_t cap = c->log_cap; if (!st[top].on) { c->log = spare; c->log_cap = sizeof spare; } scan(c, s + b + 1, s + e, l, &t); if (!st[top].on) { c->failed = was; c->log = log; c->log_cap = cap; } }
      const char *d = t.n ? t.t[0].s : "";
      const char *rest = s + b + 1; while (rest < s + e && (*rest == ' ' || *rest == '\t')) rest++; rest += strlen(d);
      if (!strcmp(d, "if") || !strcmp(d, "ifdef") || !strcmp(d, "ifndef")) {
        if (top == 31) { fail_at(c, l, "#if too deep"); return; }
        int v = 0, on = st[top].on;
        if (on) { if (d[2]) { if (t.n < 2 || t.t[1].kind != 'i') { fail_at(c, l, "#%s without a name", d); return; } v = (macro(c, t.t[1].s) != 0) == (d[2] == 'd'); } else v = condition(c, t.t + 1, t.n - 1, l); }
        top++; st[top].parent = on; st[top].on = on && v; st[top].taken = v;
      } else if (!strcmp(d, "elif") || !strcmp(d, "else")) {
        if (!top) { fail_at(c, l, "#%s without #if", d); return; }
        int v = 0; if (st[top].parent && !st[top].taken) v = d[2] == 's' ? 1 : condition(c, t.t + 1, t.n - 1, l);
        st[top].on = st[top].parent && v; st[top].taken |= v;
      } else if (!strcmp(d, "endif")) { if (!top) { fail_at(c, l, "#endif without #if"); return; } top--; }
      else if (!st[top].on || !t.n) {}
      else if (!strcmp(d, "define")) define(c, rest, s + e, t.t + 1, t.n - 1, l);
      else if (!strcmp(d, "undef")) { if (t.n > 1) undefine(c, t.t[1].s); }
      else if (!strcmp(d, "version")) {
        c->version = t.n > 1 ? atoi(t.t[1].s) : 0;
        if (c->version != 110 && c->version != 120) fail_at(c, l, "#version %d: GLSL 1.10 and 1.20 are translated", c->version);
        undefine(c, "__VERSION__"); define(c, fmt(c, "__VERSION__ %d", c->version), 0, (Tok[2]){{'i', "__VERSION__", l, 0}, {'d', fmt(c, "%d", c->version), l, 0}}, 2, l);
      }
      else if (!strcmp(d, "error")) fail_at(c, l, "#error%.*s", (int)(s + e - rest), rest);
      else if (!strcmp(d, "extension")) { if (t.n > 3 && is(t.t[t.n - 1], "require")) fail_at(c, l, "#extension %s is not here", t.t[1].s); }
      else if (strcmp(d, "pragma") && strcmp(d, "line")) fail_at(c, l, "#%s", d);
    } else if (st[top].on) scan(c, s + at, s + e, l, &run);
    at = e + 1;
  }
  if (!c->failed && top) fail_at(c, line, "#if without #endif");
  if (!c->failed) expand(c, run.t, run.n, &c->toks, 0);
}

// ---- types ----
static const GlslType T_FLOAT = {GLSL_FLOAT, 1, 1}, T_INT = {GLSL_INT, 1, 1}, T_BOOL = {GLSL_BOOL, 1, 1};
static GlslType vec(int kind, int n) { return (GlslType){(uint8_t)kind, (uint8_t)n, 1}; }
// a constant that is written out, one number or a vector of them: is one a 0?
static int has_zero(const char *s) {
  for (;;) {
    while (*s && strchr("(-, )", *s)) s++;
    if (!strncmp(s, "vec", 3) && digit(s[3])) { while (*s && *s != '(') s++; continue; }
    char *end; double v = strtod(s, &end); if (end == s || !*end || !strchr(",)", *end)) return end != s && !*end && v == 0;
    if (v == 0) return 1;
    s = end;
  }
}
static int same(GlslType a, GlslType b) { return a.kind == b.kind && a.rows == b.rows && a.cols == b.cols; }
static int scalar(GlslType t) { return t.rows == 1 && t.cols == 1 && t.kind >= GLSL_FLOAT && t.kind <= GLSL_BOOL; }
static int matrix(GlslType t) { return t.cols > 1; }
static int sampler(GlslType t) { return t.kind >= GLSL_SAMPLER_2D; }
static const char *type_name(C *c, GlslType t) {   // WGSL's
  static const char *const s[] = {"void", "f32", "i32", "bool", "texture_2d<f32>", "texture_cube<f32>"}, *const v[] = {"", "f", "i", "<bool>"};
  if (matrix(t)) return fmt(c, "mat%dx%df", t.cols, t.rows);
  return t.rows > 1 ? fmt(c, "vec%d%s", t.rows, v[t.kind]) : s[t.kind];
}
static const char *glsl_name(C *c, GlslType t) {
  static const char *const s[] = {"void", "float", "int", "bool", "sampler2D", "samplerCube"}, *const v[] = {"", "", "i", "b"};
  if (matrix(t)) return t.cols == t.rows ? fmt(c, "mat%d", t.cols) : fmt(c, "mat%dx%d", t.cols, t.rows);
  return t.rows > 1 ? fmt(c, "%svec%d", v[t.kind], t.rows) : s[t.kind];
}
static int type_of(const char *s, GlslType *t) {
  static const struct { const char *s; GlslType t; } names[] = {{"void", {GLSL_VOID, 1, 1}}, {"float", {GLSL_FLOAT, 1, 1}}, {"int", {GLSL_INT, 1, 1}}, {"bool", {GLSL_BOOL, 1, 1}},
    {"sampler2D", {GLSL_SAMPLER_2D, 1, 1}}, {"samplerCube", {GLSL_SAMPLER_CUBE, 1, 1}}};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(s, names[i].s)) { *t = names[i].t; return 1; }
  int kind = GLSL_FLOAT; const char *q = s; if (*q == 'i') { kind = GLSL_INT; q++; } else if (*q == 'b') { kind = GLSL_BOOL; q++; }
  if (!strncmp(q, "vec", 3) && q[3] >= '2' && q[3] <= '4' && !q[4]) { *t = vec(kind, q[3] - '0'); return 1; }
  if (!strncmp(s, "mat", 3) && s[3] >= '2' && s[3] <= '4') {
    if (!s[4]) { *t = (GlslType){GLSL_FLOAT, (uint8_t)(s[3] - '0'), (uint8_t)(s[3] - '0')}; return 1; }
    if (s[4] == 'x' && s[5] >= '2' && s[5] <= '4' && !s[6]) { *t = (GlslType){GLSL_FLOAT, (uint8_t)(s[5] - '0'), (uint8_t)(s[3] - '0')}; return 1; }
  }
  return 0;
}

// ---- tokens of the pass ----
static Tok peek(C *c) { return c->at < c->toks.n && !c->failed ? c->toks.t[c->at] : (Tok){0, "the end", c->line, 0}; }
static Tok peek2(C *c) { return c->at + 1 < c->toks.n && !c->failed ? c->toks.t[c->at + 1] : (Tok){0, "", c->line, 0}; }
static Tok next(C *c) { Tok t = peek(c); c->at++; return t; }
static int accept(C *c, const char *s) { if (is(peek(c), s)) { c->at++; return 1; } return 0; }
static void expect(C *c, const char *s) { if (!accept(c, s)) fail(c, "'%s' expected, not '%s'", s, peek(c).s); }

// ---- names ----
static Sym *sym(C *c, const char *name) { for (int i = c->nsyms; i-- > 0;) if (!strcmp(c->syms[i].name, name)) return &c->syms[i]; return 0; }
static Sym *declare(C *c, const char *name, GlslType t, int count, const char *s) {
  for (int i = c->nsyms; i-- > 0 && c->syms[i].depth == c->depth;) if (!strcmp(c->syms[i].name, name)) { fail(c, "%s is declared twice", name); return &c->syms[i]; }
  if (c->nsyms == SYMS) { fail(c, "too many names"); return &c->syms[0]; }
  Sym *y = &c->syms[c->nsyms++]; memset(y, 0, sizeof *y); y->name = name; y->t = t; y->count = count; y->s = s; y->depth = c->depth; y->global = !c->depth; return y;
}
static void enter(C *c) { c->depth++; }
static void leave(C *c) { c->depth--; while (c->nsyms && c->syms[c->nsyms - 1].depth > c->depth) c->nsyms--; }
static const GlGlslVar *var_of(const GlGlslVars *l, const char *name) { for (int i = 0; i < l->count; i++) if (!strcmp(l->v[i].name, name)) return &l->v[i]; return 0; }
static int note(C *c, GlGlslVars *l, const char *name, GlslType t, int count) {
  if (strlen(name) >= sizeof l->v[0].name) { fail(c, "%s: a name this long", name); return 0; }
  if (l->count == GL_GLSL_VARS) { fail(c, "more than %d of a kind of variable", GL_GLSL_VARS); return 0; }
  GlGlslVar *v = &l->v[l->count++]; memset(v, 0, sizeof *v); strcpy(v->name, name); v->type = t; v->count = (uint16_t)count; return 1;
}

// ---- expressions ----
static E expression(C *c);
static E none(void) { E e; memset(&e, 0, sizeof e); e.t = T_FLOAT; e.s = "0.0"; return e; }
static E made(C *c, GlslType t, const char *s) {
  int deep = 0, most = 0; const char *q = s; for (; *q; q++) if (*q == '(' || *q == '[') { if (++deep > most) most = deep; } else if (*q == ')' || *q == ']') deep--;
  if (q - s > 65536) { fail(c, "an expression this long"); return none(); }   // (constants inside each other are written out)
  if (most > PARENS) { fail(c, "more than %d parentheses inside each other", PARENS); return none(); }
  E e; memset(&e, 0, sizeof e); e.t = t; e.s = s; return e;
}
static E number(C *c, long long v) { int n = (int)(uint32_t)v; E e = made(c, T_INT, fmt(c, n < 0 ? "(%d)" : "%d", n)); e.constant = e.known = 1; e.value = n; return e; }   // (32 bits, wrapping)
// What WGSL has to be told with an argument written more than once (vec3(texture2D(...)) is three components of it)
// becomes a function of its own, so that an argument is computed once, as GLSL says: `make` writes the expression of
// its arguments, first of names for them
typedef E (*Make)(C *c, const void *what, E *a, int n);
static int plain(const char *s) {   // a variable, a component or an element of one
  if (!strncmp(s, "(*p_", 4)) s += 2;
  for (; *s; s++) if (!alpha(*s) && !digit(*s) && *s != '.' && *s != '[' && *s != ']' && *s != ')') return 0;
  return 1;
}
static const char *helper(C *c, GlslType t, const char *params, const char *value, const char *args) {
  int id = c->helpers++; put(&c->decl, "fn h_%d(%s) -> %s { return %s; }\n", id, params, type_name(c, t), value); return fmt(c, "h_%d(%s)", id, args);
}
static int own(C *c, const E *a) {   // a constant that a function of its own can name: not one declared in this function
  if (!a->constant) return 0;
  for (const char *s = a->s; *s;) {
    if (!alpha(*s)) { s++; continue; }
    const char *b = s; while (alpha(*s) || digit(*s)) s++;
    for (int i = c->nsyms; i-- > 0 && !c->syms[i].global;) if (strlen(c->syms[i].s) == (size_t)(s - b) && !memcmp(c->syms[i].s, b, (size_t)(s - b))) return 0;
  }
  return 1;
}
static E once(C *c, Make make, const void *what, const E *a, int n) {
  E q[16]; int again = 0, named = 0, given[16]; memcpy(q, a, (size_t)n * sizeof *q);
  for (int i = 0; i < n; i++) if (sampler(a[i].t) || a[i].count || a[i].t.kind == GLSL_VOID) goto as_is;
  for (int i = 0; i < n; i++) if ((given[i] = !own(c, &a[i]))) q[i].s = fmt(c, "q%d_", i);
  E e = make(c, what, q, n); if (c->failed) return e;
  for (int i = 0; i < n; i++) if (given[i] && !plain(a[i].s)) { const char *name = fmt(c, "q%d_", i), *at = strstr(e.s, name); again |= at && strstr(at + 1, name); }
  if (again) {
    const char *params = "", *args = "";
    for (int i = 0; i < n; i++) if (given[i]) { const char *comma = named++ ? ", " : ""; params = fmt(c, "%s%sq%d_: %s", params, comma, i, type_name(c, a[i].t)); args = fmt(c, "%s%s%s", args, comma, a[i].s); }
    e.s = helper(c, e.t, params, e.s, args); return e;
  }
as_is:
  memcpy(q, a, (size_t)n * sizeof *q); return make(c, what, q, n);
}
// an integer (or a vector of them) as floats
static E to_float(C *c, E a) {
  if (a.t.kind != GLSL_INT) return a;
  E e = made(c, vec(GLSL_FLOAT, a.t.rows), a.known ? fmt(c, a.value < 0 ? "(%d.0)" : "%d.0", a.value) : fmt(c, "%s(%s)", a.t.rows > 1 ? fmt(c, "vec%df", a.t.rows) : "f32", a.s));
  e.constant = a.constant; e.impure = a.impure; return e;
}
static E as_type(C *c, E a, GlslType t, const char *what) {   // what an assignment, an argument or a result takes
  if (a.count) { fail(c, "%s: an array", what); return a; }
  if (same(a.t, t)) return a;
  if (a.t.kind == GLSL_INT && t.kind == GLSL_FLOAT && a.t.rows == t.rows && !matrix(t)) return to_float(c, a);
  fail(c, "%s: a %s where a %s is wanted", what, glsl_name(c, a.t), glsl_name(c, t)); return a;
}
static E splat(C *c, E a, GlslType t) {   // a scalar as every component of a vector
  if (!scalar(a.t) || scalar(t)) return a;
  E e = made(c, vec(a.t.kind, t.rows), fmt(c, "%s(%s)", type_name(c, vec(a.t.kind, t.rows)), a.s)); e.constant = a.constant; e.impure = a.impure; return e;
}
// What is in the parentheses, when it is a sum (or a product, an &&, an ||) that goes on: ((a + b) + c) is written
// (a + b + c), which is the same, or a sum of 130 terms would be too deep for a browser
static const char *longer(C *c, const char *op, const char *s) {
  if (*s != '(' || !strchr("+-*/&|", *op)) return s;
  int deep = 0, k = 1; const char *q = s;
  for (; *q; q++) {
    if (*q == '(' || *q == '[') deep++; else if (*q == ')' || *q == ']') { if (!--deep && q[1]) return s; }
    else if (deep == 1 && *q == ' ') {
      size_t n = strcspn(q + 1, " "); if (n > 2 || !q[n + 1]) return s;
      if (n != strlen(op) || !(n == 1 ? strchr(*op == '+' || *op == '-' ? "+-" : "*/", q[1]) != 0 : !strncmp(q + 1, op, 2))) return s;
      k++; q += n + 1;
    }
  }
  if (k >= TERMS) { fail(c, "more than %d terms in a row", TERMS); return s; }
  return k > 1 ? fmt(c, "%.*s", (int)(q - s) - 2, s + 1) : s;
}
static E binary(C *c, const char *op, E a, E b) {
  if (c->failed) return none();
  if (a.count || b.count || sampler(a.t) || sampler(b.t) || a.t.kind == GLSL_VOID || b.t.kind == GLSL_VOID) { fail(c, "'%s' of what is no number", op); return none(); }
  int both = a.constant && b.constant, impure = a.impure | b.impure; E e;
  if (!strcmp(op, "&&") || !strcmp(op, "||") || !strcmp(op, "^^")) {
    if (!same(a.t, T_BOOL) || !same(b.t, T_BOOL)) { fail(c, "'%s' of a %s and a %s", op, glsl_name(c, a.t), glsl_name(c, b.t)); return none(); }
    e = made(c, T_BOOL, fmt(c, "(%s %s %s)", longer(c, op, a.s), op[0] == '^' ? "!=" : op, b.s)); e.constant = both; e.impure = impure; return e;
  }
  if (a.known && b.known && strchr("+-*/", op[0]) && !op[1] && !(op[0] == '/' && !b.value)) {
    long long x = a.value, y = b.value; return number(c, op[0] == '+' ? x + y : op[0] == '-' ? x - y : op[0] == '*' ? x * y : x / y);
  }
  if (op[0] == '/' && a.t.kind == GLSL_INT && b.known && !b.value) { fail(c, "divided by 0"); return none(); }
  int equal = !strcmp(op, "==") || !strcmp(op, "!="), order = !strcmp(op, "<") || !strcmp(op, ">") || !strcmp(op, "<=") || !strcmp(op, ">=");
  if (a.t.kind != b.t.kind) { a = to_float(c, a); b = to_float(c, b); }
  if (op[0] == '/' && b.constant && (a.constant || b.t.kind == GLSL_INT || matrix(a.t)) && has_zero(b.s)) { fail(c, "%s divided by 0", a.constant ? "a constant" : matrix(a.t) ? "a matrix" : "an int"); return none(); }   // (no value in WGSL)
  if (a.t.kind != b.t.kind || (a.t.kind == GLSL_BOOL && !equal)) { fail(c, "'%s' of a %s and a %s", op, glsl_name(c, a.t), glsl_name(c, b.t)); return none(); }
  if (equal || order) {
    if (!same(a.t, b.t) || matrix(a.t) || (order && !scalar(a.t))) { fail(c, "'%s' of a %s and a %s", op, glsl_name(c, a.t), glsl_name(c, b.t)); return none(); }
    e = made(c, T_BOOL, fmt(c, scalar(a.t) ? "(%s %s %s)" : op[0] == '=' ? "all(%s %s %s)" : "any(%s %s %s)", a.s, op, b.s)); e.constant = both; e.impure = impure; return e;
  }
  if (!strchr("+-*/", op[0])) { fail(c, "'%s' is not GLSL 1.20's", op); return none(); }
  GlslType t = a.t; const char *s = 0;
  if (op[0] == '*' && (matrix(a.t) || matrix(b.t)) && !scalar(a.t) && !scalar(b.t)) {
    if (matrix(a.t) && matrix(b.t)) { if (a.t.cols != b.t.rows) goto sizes; t.cols = b.t.cols; }
    else if (matrix(a.t)) { if (a.t.cols != b.t.rows) goto sizes; t = vec(GLSL_FLOAT, a.t.rows); }
    else { if (a.t.rows != b.t.rows) goto sizes; t = vec(GLSL_FLOAT, b.t.cols); }
  } else if (matrix(a.t) || matrix(b.t)) {
    if (op[0] == '*') t = matrix(a.t) ? a.t : b.t;
    else if (op[0] == '/' && scalar(b.t)) s = fmt(c, "(%s * (1.0 / %s))", a.s, b.s);
    else if (!same(a.t, b.t) || op[0] == '/') goto sizes;
  } else if (!same(a.t, b.t)) {
    if (scalar(a.t)) { t = b.t; if (op[0] != '*') a = splat(c, a, b.t); } else if (scalar(b.t)) { if (op[0] != '*') b = splat(c, b, a.t); } else goto sizes;
  }
  e = made(c, t, s ? s : fmt(c, "(%s %s %s)", longer(c, op, a.s), op, b.s)); e.constant = both; e.impure = impure; return e;
sizes:
  fail(c, "'%s' of a %s and a %s", op, glsl_name(c, a.t), glsl_name(c, b.t)); return none();
}
static const char *component(C *c, const E *a, int col, int row) {   // one number of a value
  if (matrix(a->t)) return fmt(c, "%s[%d][%d]", a->s, col, row);
  return a->t.rows > 1 ? fmt(c, "%s.%c", a->s, "xyzw"[row]) : a->s;
}
static const char *cast(C *c, int from, int to, const char *s) { return from == to ? s : fmt(c, "%s(%s)", to == GLSL_FLOAT ? "f32" : to == GLSL_INT ? "i32" : "bool", s); }
static E construct(C *c, const void *what, E *a, int n) {
  GlslType t = *(const GlslType *)what;
  E e = none(); int impure = 0, constant = 1;
  if (!n) { fail(c, "%s() of nothing", glsl_name(c, t)); return e; }
  for (int i = 0; i < n; i++) { impure |= a[i].impure; constant &= a[i].constant; if (a[i].count || sampler(a[i].t) || a[i].t.kind == GLSL_VOID) { fail(c, "%s() of what is no number", glsl_name(c, t)); return e; } }
  const char *tn = type_name(c, t);
  if (scalar(t)) { if (n > 1) { fail(c, "%s() of %d values", glsl_name(c, t), n); return e; } if (a[0].known && t.kind == GLSL_INT) return a[0]; if (a[0].known && t.kind == GLSL_FLOAT) return to_float(c, a[0]); e = made(c, t, cast(c, a[0].t.kind, t.kind, component(c, &a[0], 0, 0))); }
  else if (n == 1 && scalar(a[0].t)) {
    E s = a[0].t.kind == t.kind ? a[0] : t.kind == GLSL_FLOAT && a[0].t.kind == GLSL_INT ? to_float(c, a[0]) : made(c, vec(t.kind, 1), cast(c, a[0].t.kind, t.kind, a[0].s));
    if (!matrix(t)) e = made(c, t, fmt(c, "%s(%s)", tn, s.s));
    else { const char *l = ""; for (int i = 0; i < t.cols; i++) for (int j = 0; j < t.rows; j++) l = fmt(c, "%s%s%s", l, *l ? ", " : "", i == j ? s.s : "0.0"); e = made(c, t, fmt(c, "%s(%s)", tn, l)); }
  } else if (matrix(t) && n == 1 && matrix(a[0].t)) {
    const char *l = ""; for (int i = 0; i < t.cols; i++) for (int j = 0; j < t.rows; j++) l = fmt(c, "%s%s%s", l, *l ? ", " : "", i < a[0].t.cols && j < a[0].t.rows ? component(c, &a[0], i, j) : i == j ? "1.0" : "0.0");
    e = made(c, t, fmt(c, "%s(%s)", tn, l));
  } else {   // from the numbers of all the arguments, one after another; the last may have more than are left
    int want = t.rows * t.cols, have = 0; const char *l = "";
    for (int i = 0; i < n; i++) {
      if (have >= want) { fail(c, "%s() of too many values", glsl_name(c, t)); return e; }
      for (int x = 0; x < a[i].t.cols; x++) for (int y = 0; y < a[i].t.rows && have < want; y++) {
        const char *s = a[i].known && t.kind == GLSL_FLOAT ? to_float(c, a[i]).s : cast(c, a[i].t.kind, t.kind, component(c, &a[i], x, y));
        // (a whole vector at once, where it fits)
        if (!y && !matrix(a[i].t) && a[i].t.rows > 1 && !matrix(t) && a[i].t.kind == t.kind && have + a[i].t.rows <= want) { l = fmt(c, "%s%s%s", l, *l ? ", " : "", a[i].s); have += a[i].t.rows; break; }
        l = fmt(c, "%s%s%s", l, *l ? ", " : "", s); have++;
      }
    }
    if (have < want) { fail(c, "%s() of too few values", glsl_name(c, t)); return e; }
    e = made(c, t, fmt(c, "%s(%s)", tn, l));
  }
  e.impure = impure; e.constant = constant; return e;
}
// The built-in functions that take one kind of value and give it back. scalars: from which argument on a float may stand
// for a vector (8: none)
static const struct { const char *name, *wgsl; int n, scalars; } generic[] = {
  {"radians", "radians", 1, 8}, {"degrees", "degrees", 1, 8}, {"sin", "sin", 1, 8}, {"cos", "cos", 1, 8}, {"tan", "tan", 1, 8}, {"asin", "asin", 1, 8}, {"acos", "acos", 1, 8},
  {"atan", "atan", 1, 8}, {"atan", "atan2", 2, 8}, {"pow", "pow", 2, 8}, {"exp", "exp", 1, 8}, {"log", "log", 1, 8}, {"exp2", "exp2", 1, 8}, {"log2", "log2", 1, 8}, {"sqrt", "sqrt", 1, 8},
  {"inversesqrt", "inverseSqrt", 1, 8}, {"abs", "abs", 1, 8}, {"sign", "sign", 1, 8}, {"floor", "floor", 1, 8}, {"ceil", "ceil", 1, 8}, {"fract", "fract", 1, 8}, {"min", "min", 2, 1}, {"max", "max", 2, 1},
  {"clamp", "clamp", 3, 1}, {"mix", "mix", 3, 2}, {"step", "step", 2, 0}, {"smoothstep", "smoothstep", 3, 0}, {"dFdx", "dpdx", 1, 8}, {"fwidth", "fwidth", 1, 8},
  {"normalize", "normalize", 1, 8}, {"reflect", "reflect", 2, 8}, {"faceforward", "faceForward", 3, 8},
};
typedef struct { const char *name; int *found; } Builtin;
static E call_builtin(C *c, const void *what, E *a, int n) {
  const char *name = ((const Builtin *)what)->name; int *found = ((const Builtin *)what)->found;
  E e = none(); *found = 1; int impure = 0, constant = 1;
  for (int i = 0; i < n; i++) { impure |= a[i].impure; constant &= a[i].constant; if (a[i].count) { fail(c, "%s: an array", name); return e; } }
#define NEED(k) if (n != (k)) { fail(c, "%s: %d arguments", name, n); return e; }
#define GIVE(t, ...) do { e = made(c, t, fmt(c, __VA_ARGS__)); e.impure = impure; e.constant = constant; return e; } while (0)
  int cube = !strncmp(name, "textureCube", 11), flat = !strncmp(name, "texture2D", 9);
  if (cube || flat) {
    const char *how = name + (cube ? 11 : 9); int proj = !strncmp(how, "Proj", 4), lod = !strcmp(how + 4 * proj, "Lod");
    if ((*how && !proj && !lod) || (proj && cube) || (how[4 * proj] && !lod) || n < 2 || n > 3 || (lod && n != 3)) { *found = 0; return e; }
    if (c->stage != GL_GLSL_FRAGMENT) { fail(c, "%s in a vertex shader", name); return e; }
    if (a[0].t.kind != (cube ? GLSL_SAMPLER_CUBE : GLSL_SAMPLER_2D)) { fail(c, "%s of a %s", name, glsl_name(c, a[0].t)); return e; }
    int dims = cube ? 3 : proj ? a[1].t.rows : 2;
    if (a[1].t.kind == GLSL_INT) a[1] = to_float(c, a[1]);
    if (a[1].t.kind != GLSL_FLOAT || matrix(a[1].t) || a[1].t.rows != dims || (proj && dims < 3)) { fail(c, "%s at a %s", name, glsl_name(c, a[1].t)); return e; }
    E more = n == 3 ? as_type(c, a[2], T_FLOAT, name) : none(); constant = 0;
    const char *at = !proj ? a[1].s : plain(a[1].s) ? fmt(c, "(%s.xy / %s.%c)", a[1].s, a[1].s, dims == 3 ? 'z' : 'w')
      : helper(c, vec(GLSL_FLOAT, 2), fmt(c, "a: vec%df", dims), dims == 3 ? "(a.xy / a.z)" : "(a.xy / a.w)", a[1].s);
    GIVE(vec(GLSL_FLOAT, 4), "%s(t_%s, s_%s, %s%s%s)", lod ? "textureSampleLevel" : n == 3 ? "textureSampleBias" : "textureSample", a[0].s, a[0].s, at, n == 3 ? ", " : "", n == 3 ? more.s : "");
  }
  // comparisons of vectors, a component at a time
  static const struct { const char *name, *op; } relations[] = {{"lessThan", "<"}, {"lessThanEqual", "<="}, {"greaterThan", ">"}, {"greaterThanEqual", ">="}, {"equal", "=="}, {"notEqual", "!="}};
  for (int i = 0; i < 6; i++) if (!strcmp(name, relations[i].name)) {
    NEED(2) if (a[0].t.kind != a[1].t.kind) { a[0] = to_float(c, a[0]); a[1] = to_float(c, a[1]); }
    if (!same(a[0].t, a[1].t) || a[0].t.rows < 2 || matrix(a[0].t) || (i < 4 && a[0].t.kind == GLSL_BOOL)) { fail(c, "%s of a %s and a %s", name, glsl_name(c, a[0].t), glsl_name(c, a[1].t)); return e; }
    GIVE(vec(GLSL_BOOL, a[0].t.rows), "(%s %s %s)", a[0].s, relations[i].op, a[1].s);
  }
  if (!strcmp(name, "any") || !strcmp(name, "all") || !strcmp(name, "not")) {
    NEED(1) if (a[0].t.kind != GLSL_BOOL || a[0].t.rows < 2) { fail(c, "%s of a %s", name, glsl_name(c, a[0].t)); return e; }
    if (*name == 'n') GIVE(a[0].t, "(!%s)", a[0].s);
    GIVE(T_BOOL, "%s(%s)", name, a[0].s);
  }
  if (!strcmp(name, "transpose")) { NEED(1) if (!matrix(a[0].t)) { fail(c, "transpose of a %s", glsl_name(c, a[0].t)); return e; } GlslType t = {GLSL_FLOAT, a[0].t.cols, a[0].t.rows}; GIVE(t, "transpose(%s)", a[0].s); }
  if (!strcmp(name, "matrixCompMult")) {
    NEED(2) if (!matrix(a[0].t) || !same(a[0].t, a[1].t)) { fail(c, "matrixCompMult of a %s and a %s", glsl_name(c, a[0].t), glsl_name(c, a[1].t)); return e; }
    const char *l = ""; for (int i = 0; i < a[0].t.cols; i++) l = fmt(c, "%s%s%s[%d] * %s[%d]", l, i ? ", " : "", a[0].s, i, a[1].s, i);
    GIVE(a[0].t, "%s(%s)", type_name(c, a[0].t), l);
  }
  static const char *const known[] = {"length", "distance", "dot", "cross", "refract", "mod", "dFdy"}; int own = -1;
  for (int i = 0; i < 7; i++) if (!strcmp(name, known[i])) own = i;
  int g = -1, named = 0;
  for (int i = 0; i < (int)(sizeof generic / sizeof *generic); i++) if (!strcmp(name, generic[i].name)) { named = 1; if (generic[i].n == n) g = i; }
  if (own < 0 && !named) { *found = 0; return e; }
  if (own < 0 && g < 0) { fail(c, "%s: %d arguments", name, n); return e; }
  if (own == 4 && n == 3 && !scalar(a[2].t)) { fail(c, "refract of a ratio that is a %s", glsl_name(c, a[2].t)); return e; }
  GlslType t = T_FLOAT; int from = own == 5 ? 1 : own == 4 ? 2 : own >= 0 ? 8 : generic[g].scalars;   // (mod's divisor and refract's ratio may be floats)
  for (int i = 0; i < n; i++) { a[i] = to_float(c, a[i]); if (a[i].t.kind != GLSL_FLOAT || matrix(a[i].t)) { fail(c, "%s of a %s", name, glsl_name(c, a[i].t)); return e; } if (a[i].t.rows > 1 && t.rows == 1) t = a[i].t; }
  for (int i = 0; i < n; i++) if (!same(a[i].t, t)) {
    if (!scalar(a[i].t) || i < from) { fail(c, "%s of a %s and a %s", name, glsl_name(c, a[0].t), glsl_name(c, a[i].t)); return e; }
    if (own != 4) a[i] = splat(c, a[i], t);
  }
  int one = scalar(t);   // (WGSL's geometric functions are vectors' only)
  if (g >= 0 && one && !strcmp(name, "normalize")) GIVE(t, "sign(%s)", a[0].s);
  if (g >= 0 && one && !strcmp(name, "reflect")) GIVE(t, "(%s - 2.0 * %s * %s * %s)", a[0].s, a[1].s, a[0].s, a[1].s);
  if (g >= 0 && one && !strcmp(name, "faceforward")) GIVE(t, "select(-%s, %s, %s * %s < 0.0)", a[0].s, a[0].s, a[2].s, a[1].s);
  if (g >= 0 && c->stage != GL_GLSL_FRAGMENT && (!strcmp(name, "dFdx") || !strcmp(name, "fwidth"))) { fail(c, "%s in a vertex shader", name); return e; }
  switch (own) {
  case 0: NEED(1) GIVE(T_FLOAT, one ? "abs(%s)" : "length(%s)", a[0].s);
  case 1: NEED(2) if (one) GIVE(T_FLOAT, "abs(%s - %s)", a[0].s, a[1].s); GIVE(T_FLOAT, "distance(%s, %s)", a[0].s, a[1].s);
  case 2: NEED(2) if (one) GIVE(T_FLOAT, "(%s * %s)", a[0].s, a[1].s); GIVE(T_FLOAT, "dot(%s, %s)", a[0].s, a[1].s);
  case 3: NEED(2) if (t.rows != 3) { fail(c, "cross of a %s", glsl_name(c, t)); return e; } GIVE(t, "cross(%s, %s)", a[0].s, a[1].s);
  case 4: NEED(3) if (one) { fail(c, "refract of floats"); return e; } GIVE(t, "refract(%s, %s, %s)", a[0].s, a[1].s, a[2].s);
  case 5: NEED(2) GIVE(t, "(%s - %s * floor(%s / %s))", a[0].s, a[1].s, a[0].s, a[1].s);
  case 6: NEED(1) if (c->stage != GL_GLSL_FRAGMENT) { fail(c, "dFdy in a vertex shader"); return e; } constant = 0; GIVE(t, "(dpdy(%s) * u.misc.w)", a[0].s);   // (up is the way OpenGL counts)
  }
  const char *l = ""; for (int i = 0; i < n; i++) l = fmt(c, "%s%s%s", l, i ? ", " : "", a[i].s);
  GIVE(t, "%s(%s)", generic[g].wgsl, l);
}
static E call(C *c, const char *name) {
  E a[16]; int n = 0; expect(c, "(");
  if (accept(c, "void")) expect(c, ")");
  else if (!accept(c, ")")) {
    do { if (n == 16) { fail(c, "%s: more than 16 arguments", name); return none(); } a[n++] = expression(c); } while (accept(c, ","));
    expect(c, ")");
  }
  if (c->failed) return none();
  GlslType t; if (type_of(name, &t)) { if (t.kind == GLSL_VOID || sampler(t)) { fail(c, "%s() makes nothing", name); return none(); } return once(c, construct, &t, a, n); }
  int fit = -1, any = 0;
  for (int pass = 0; pass < 2 && fit < 0; pass++) for (int i = 0; i < c->nfns && fit < 0; i++) {
    Fn *f = &c->fns[i]; if (strcmp(f->name, name)) continue;
    any = 1; int ok = f->n == n;
    for (int k = 0; ok && k < n; k++) ok = !a[k].count && (same(a[k].t, f->param[k]) || (pass && !f->out[k] && a[k].t.kind == GLSL_INT && f->param[k].kind == GLSL_FLOAT && a[k].t.rows == f->param[k].rows && !matrix(f->param[k])));
    if (ok) fit = i;
  }
  if (fit < 0) {
    if (any) { fail(c, "no %s takes these arguments", name); return none(); }
    int found = 1; Builtin what = {name, &found}; E e = once(c, call_builtin, &what, a, n);
    if (!found) fail(c, "no function %s", name);
    return e;
  }
  Fn *f = &c->fns[fit]; const char *l = ""; int impure = f->impure;
  if (fit == c->cur) { fail(c, "%s calls itself", name); return none(); }
  if (c->cur >= 0) c->fns[c->cur].calls[fit / 32] |= 1u << fit % 32;
  for (int k = 0; k < n; k++) {
    impure |= a[k].impure; const char *s;
    if (sampler(f->param[k])) s = fmt(c, "t_%s, s_%s", a[k].s, a[k].s);
    else if (f->out[k]) {
      Sym *y = a[k].sym ? sym(c, a[k].sym) : 0; impure = 1;
      if (!y || !a[k].writable || y->global || strcmp(y->s, a[k].s)) { fail(c, "%s: its out argument is not a whole variable of the function", name); return none(); }
      for (int i = 0; i < k; i++) if (f->out[i] && !strcmp(a[i].s, a[k].s)) { fail(c, "%s: two out arguments that are one variable", name); return none(); }
      s = a[k].s[0] == '(' ? fmt(c, "%.*s", (int)strlen(a[k].s) - 3, a[k].s + 2) : fmt(c, "&%s", a[k].s);   // (a pointer already: "(*p_x)")
    } else s = as_type(c, a[k], f->param[k], name).s;
    l = fmt(c, "%s%s%s", l, k ? ", " : "", s);
  }
  if (impure && c->cur >= 0) c->fns[c->cur].impure |= f->impure;
  E e = made(c, f->ret, fmt(c, "f_%s_%d(%s)", name, f->id, l)); e.impure = impure; return e;
}
// gl_Vertex, gl_Normal, gl_Color, gl_MultiTexCoord0 to 7: GLSL_FIXED_*, or 0
static int fixed_input(const char *name) {
  if (!strncmp(name, "gl_MultiTexCoord", 16) && name[16] >= '0' && name[16] <= '7' && !name[17]) return GLSL_FIXED_TEXCOORD + name[16] - '0';
  return !strcmp(name, "gl_Vertex") ? GLSL_FIXED_VERTEX : !strcmp(name, "gl_Normal") ? GLSL_FIXED_NORMAL : !strcmp(name, "gl_Color") ? GLSL_FIXED_COLOR : 0;
}
static E builtin_variable(C *c, const char *name) {
  int fs = c->stage == GL_GLSL_FRAGMENT, fixed = fs ? 0 : fixed_input(name); E e = none();
  if (fixed) {   // an attribute declared where it is first named
    GlslType t = vec(GLSL_FLOAT, fixed == GLSL_FIXED_NORMAL ? 3 : 4); e = made(c, t, fmt(c, "n_%s", name));
    if (!(c->inputs >> fixed & 1)) {
      c->inputs |= 1u << fixed; put(&c->decl, "var<private> %s: %s;\n", e.s, type_name(c, t));
      if (c->sh && note(c, &c->sh->attributes, name, t, 0)) { GlGlslVar *v = &c->sh->attributes.v[c->sh->attributes.count - 1]; v->used = 1; v->fixed = (uint8_t)fixed; }
    }
    e.base = e.s; return e;
  }
  if (!fs && !strcmp(name, "gl_Position")) { e = made(c, vec(GLSL_FLOAT, 4), "g_position"); e.writable = 1; }
  else if (!fs && !strcmp(name, "gl_PointSize")) { e = made(c, T_FLOAT, "g_point_size"); e.writable = 1; }
  else if (fs && !strcmp(name, "gl_FragColor")) { e = made(c, vec(GLSL_FLOAT, 4), "g_color"); e.writable = 1; }
  else if (fs && !strcmp(name, "gl_FragData")) { e = made(c, vec(GLSL_FLOAT, 4), "g_color"); e.writable = 1; expect(c, "["); E i = expression(c); expect(c, "]"); if (!i.known || i.value) fail(c, "gl_FragData other than 0"); }
  else if (fs && !strcmp(name, "gl_FragCoord")) { c->uses_coord = 1; e = made(c, vec(GLSL_FLOAT, 4), "g_coord"); }
  else if (fs && !strcmp(name, "gl_FrontFacing")) { c->uses_facing = 1; e = made(c, T_BOOL, "g_facing"); }
  else fail(c, "%s is not translated", name);
  e.base = e.s; return e;
}
// a uniform as its place in the block: an element of an array is a row's first components, a mat2 two rows'
static const char *from_rows(C *c, GlslType t, const char *s) {
  if (matrix(t)) { if (t.rows > 2) return s; const char *l = ""; for (int i = 0; i < t.cols; i++) l = fmt(c, "%s%s%s[%d].xy", l, i ? ", " : "", s, i); return fmt(c, "%s(%s)", type_name(c, t), l); }
  static const char *const parts[] = {"", ".x", ".xy", ".xyz", ""}; const char *v = fmt(c, "%s%s", s, parts[t.rows]);
  return t.kind == GLSL_BOOL ? fmt(c, t.rows > 1 ? "(%s != vec%di(0))" : "(%s != 0)", v, t.rows) : v;
}
static E primary(C *c) {
  Tok t = next(c);
  if (t.kind == 'd') return number(c, strtoll(t.s, 0, 0));
  if (t.kind == 'f') { const char *s = t.s[0] == '.' ? fmt(c, "0%s", t.s) : t.s; E e = made(c, T_FLOAT, strpbrk(s, ".eE") ? s : fmt(c, "%s.0", s)); e.constant = 1;
    double v = strtod(s, 0); if (v >= 3.4028235677973366e38) fail(c, "%s is more than a float holds", s);
    if (v > 3.4028234e38) e.s = "3.4028234663852885e+38";   // (the greatest float, FLT_MAX: a browser refuses a text a little above it)
    return e;
  }
  if (is(t, "(")) { E e = expression(c); expect(c, ")"); e.writable = 0; e.sym = 0; return e; }
  if (is(t, "true") || is(t, "false")) { E e = made(c, T_BOOL, t.s); e.constant = 1; return e; }
  if (t.kind != 'i') { c->at--; fail(c, "an expression expected, not '%s'", t.s); return none(); }
  if (is(peek(c), "(")) return call(c, t.s);
  Sym *y = sym(c, t.s);
  if (y && y->global && c->sh) { GlGlslVar *v = (GlGlslVar *)var_of(&c->sh->uniforms, t.s); if (!v) v = (GlGlslVar *)var_of(&c->sh->attributes, t.s); if (!v) v = (GlGlslVar *)var_of(&c->sh->varyings, t.s); if (v) v->used = 1; }
  if (!y) { c->at--; if (!strncmp(t.s, "gl_", 3)) { c->at++; return builtin_variable(c, t.s); } fail(c, "%s is not declared", t.s); return none(); }
  if (sampler(y->t) && y->global && c->stage != GL_GLSL_FRAGMENT) { fail(c, "%s: a texture is not read in a vertex shader", t.s); return none(); }
  E e = made(c, y->t, y->s); e.count = y->count; e.uniform = y->uniform && y->count; e.writable = y->writable; e.constant = y->constant; e.known = y->known; e.value = y->value; e.base = y->s; e.sym = y->name;
  if (y->uniform && !y->count) e.s = from_rows(c, y->t, y->s);
  if (y->known) e.s = fmt(c, y->value < 0 ? "(%d)" : "%d", y->value);
  return e;
}
static E postfix(C *c) {
  E e = primary(c);
  while (!c->failed) {
    if (accept(c, "[")) {
      E i = expression(c); expect(c, "]");
      if (c->failed) break;
      if (!same(i.t, T_INT) || (!e.count && scalar(e.t)) || sampler(e.t) || e.swz || e.t.kind == GLSL_VOID) { fail(c, "[] of a %s with a %s", glsl_name(c, e.t), glsl_name(c, i.t)); break; }
      int most = e.count ? e.count : matrix(e.t) ? e.t.cols : e.t.rows;
      if (i.known && (i.value < 0 || i.value >= most)) { fail(c, "[%d] of %d", i.value, most); break; }
      E r = e; r.known = 0; r.impure |= i.impure; r.constant &= i.constant;
      if (e.count) { r.count = 0; r.uniform = 0; r.s = fmt(c, "%s[%s]", e.s, i.s); if (e.uniform) r.s = matrix(e.t) && !plain(i.s) ? helper(c, e.t, "i: i32", from_rows(c, e.t, fmt(c, "%s[i]", e.s)), i.s) : from_rows(c, e.t, r.s); }
      else { r.t = matrix(e.t) ? vec(GLSL_FLOAT, e.t.rows) : vec(e.t.kind, 1); r.s = fmt(c, "%s[%s]", e.s, i.s); }
      r.base = r.s; e = r;
    } else if (accept(c, ".")) {
      Tok f = next(c); static const char *const sets[] = {"xyzw", "rgba", "stpq"}; char to[5] = ""; size_t n = strlen(f.s); int set = -1, twice = 0;
      if (e.count && is(f, "length")) { expect(c, "("); expect(c, ")"); e = number(c, e.count); continue; }
      if (f.kind != 'i' || e.count || matrix(e.t) || scalar(e.t) || sampler(e.t) || e.t.kind == GLSL_VOID || n > 4) { fail(c, ".%s of a %s", f.s, glsl_name(c, e.t)); break; }
      for (int s = 0; s < 3; s++) if (strchr(sets[s], f.s[0])) set = s;
      for (size_t k = 0; k < n && set >= 0; k++) { const char *q = strchr(sets[set], f.s[k]); if (!q || q - sets[set] >= e.t.rows) { set = -1; break; } to[k] = "xyzw"[q - sets[set]]; if (memchr(to, to[k], k)) twice = 1; }
      if (set < 0) { fail(c, ".%s of a %s", f.s, glsl_name(c, e.t)); break; }
      if (e.swz) { char in[5] = ""; for (size_t k = 0; k < n; k++) in[k] = e.swz[strchr("xyzw", to[k]) - "xyzw"]; memcpy(to, in, 5); }   // (components of components)
      const char *base = e.swz ? e.base : e.s; E r = e;
      r.t = vec(e.t.kind, (int)n); r.s = fmt(c, "%s.%s", base, to); r.known = 0; r.swz = n > 1 ? fmt(c, "%s", to) : 0; r.base = n > 1 ? base : r.s; if (twice) r.writable = 0;
      e = r;
    } else break;
  }
  return e;
}
static E unary(C *c);
static E unary_of(C *c) {
  Tok t = peek(c);
  if (accept(c, "+")) { E e = unary(c); e.writable = 0; return e; }
  if (accept(c, "-")) {
    E a = unary(c); if (c->failed) return a;
    if (a.known) return number(c, -(long long)a.value);
    if (a.count || (a.t.kind != GLSL_FLOAT && a.t.kind != GLSL_INT)) { fail(c, "- of a %s", glsl_name(c, a.t)); return a; }
    E e = made(c, a.t, matrix(a.t) ? fmt(c, "(%s * -1.0)", a.s) : fmt(c, "(-%s)", a.s)); e.constant = a.constant; e.impure = a.impure; return e;
  }
  if (accept(c, "!")) { E a = unary(c); if (!same(a.t, T_BOOL) || a.count) fail(c, "! of a %s", glsl_name(c, a.t)); E e = made(c, T_BOOL, fmt(c, "(!%s)", a.s)); e.constant = a.constant; e.impure = a.impure; return e; }
  if (is(t, "++") || is(t, "--")) { fail(c, "%s inside an expression is not translated", t.s); return none(); }
  return postfix(c);
}
static int deeper(C *c) { if (c->deep < DEEP) { c->deep++; return 1; } fail(c, "more than %d things inside each other", DEEP); return 0; }
static E unary(C *c) { if (!deeper(c)) return none(); E e = unary_of(c); c->deep--; return e; }
static E ranked(C *c, int least) {
  static const struct { const char *s; int rank; } ops[] = {{"||", 1}, {"^^", 2}, {"&&", 3}, {"==", 4}, {"!=", 4}, {"<", 5}, {">", 5}, {"<=", 5}, {">=", 5}, {"+", 6}, {"-", 6}, {"*", 7}, {"/", 7}};
  E a = unary(c);
  for (;;) {
    int k = -1; for (int i = 0; i < 13; i++) if (is(peek(c), ops[i].s) && ops[i].rank > least) { k = i; break; }
    if (k < 0 || c->failed) return a;
    c->at++; E b = ranked(c, ops[k].rank); a = binary(c, ops[k].s, a, b);
  }
}
static E chosen(C *c, const void *what, E *a, int n) {   // ?: of a condition and two matrices, a column at a time
  (void)what; (void)n; const char *l = ""; for (int i = 0; i < a[1].t.cols; i++) l = fmt(c, "%s%sselect(%s[%d], %s[%d], %s)", l, i ? ", " : "", a[2].s, i, a[1].s, i, a[0].s);
  return made(c, a[1].t, fmt(c, "%s(%s)", type_name(c, a[1].t), l));
}
static E choice(C *c) {
  E q = ranked(c, 0);
  if (!accept(c, "?")) return q;
  E a = expression(c); expect(c, ":"); E b = expression(c);
  if (c->failed) return none();
  if (a.t.kind != b.t.kind) { a = to_float(c, a); b = to_float(c, b); }
  if (!same(q.t, T_BOOL) || q.count || !same(a.t, b.t) || a.count || b.count || sampler(a.t) || a.t.kind == GLSL_VOID) { fail(c, "?: of a %s, a %s and a %s", glsl_name(c, q.t), glsl_name(c, a.t), glsl_name(c, b.t)); return none(); }
  if (a.impure || b.impure) { fail(c, "?: with a function that has an effect"); return none(); }
  E e = matrix(a.t) ? once(c, chosen, 0, (E[3]){q, a, b}, 3) : made(c, a.t, fmt(c, "select(%s, %s, %s)", b.s, a.s, q.s));
  e.impure = q.impure; e.constant = q.constant && a.constant && b.constant; return e;
}
static E expression(C *c) { if (!deeper(c)) return none(); E e = choice(c); c->deep--; return e; }   // (without the comma and the assignments)

// ---- statements ----
static void statement(C *c);
static void assign(C *c, E l, const char *op, E r) {
  if (c->failed) return;
  if (!l.writable || l.count) { fail(c, "'%s=' to what cannot be written", op); return; }
  if (l.impure && (*op || l.swz)) { fail(c, "'%s=' to an element whose index has an effect", op); return; }   // (it is written more than once)
  if (*op) { E now = l; r = binary(c, op, now, r); }
  r = as_type(c, r, l.t, "="); if (c->failed) return;
  if (c->cur >= 0) { Sym *y = l.sym ? sym(c, l.sym) : 0; if (!y || y->global || y->s[0] == '(') c->fns[c->cur].impure = 1; }
  if (!l.swz) { put(&c->body, "%s = %s;\n", l.s, r.s); return; }
  put(&c->body, "{ let v = %s;", r.s); for (int i = 0; l.swz[i]; i++) put(&c->body, " %s.%c = v.%c;", l.base, l.swz[i], "xyzw"[i]); put(&c->body, " }\n");
}
static void simple(C *c) {   // an expression as a statement: an assignment, ++, --, a call
  Tok t = peek(c);
  if (is(t, "++") || is(t, "--")) { c->at++; E l = unary(c); assign(c, l, t.s[0] == '+' ? "+" : "-", number(c, 1)); return; }
  E l = expression(c); Tok o = peek(c); size_t n = strlen(o.s);
  if (c->failed) return;
  if (is(o, "++") || is(o, "--")) { c->at++; assign(c, l, o.s[0] == '+' ? "+" : "-", number(c, 1)); return; }
  if (o.kind == 'p' && (is(o, "=") || (n == 2 && o.s[1] == '=' && strchr("+-*/", o.s[0])))) {
    c->at++; E r = expression(c); if (is(peek(c), "=")) { fail(c, "an assignment inside an expression is not translated"); return; }
    assign(c, l, n == 2 ? fmt(c, "%c", o.s[0]) : "", r); return;
  }
  if (sampler(l.t)) { fail(c, "a statement that is a %s", glsl_name(c, l.t)); return; }
  put(&c->body, l.t.kind == GLSL_VOID ? "%s;\n" : "_ = %s;\n", l.s);
}
static int precision(Tok t) { return is(t, "highp") || is(t, "mediump") || is(t, "lowp"); }
static int array_size(C *c) {   // [n] after a name, or 0
  if (!accept(c, "[")) return 0;
  E n = expression(c); expect(c, "]");
  if (!c->failed && (!n.known || n.value < 1 || n.value > 4096)) fail(c, "an array's size that is not a constant from 1 to 4096");
  return c->failed ? 1 : n.value;
}
static const char *array_type(C *c, GlslType t, int count) { return count ? fmt(c, "array<%s, %d>", type_name(c, t), count) : type_name(c, t); }
static const char *zero(C *c, GlslType t, int count) { return fmt(c, "%s()", array_type(c, t, count)); }
static int starts_type(C *c) { GlslType t; Tok k = peek(c); return k.kind == 'i' && (precision(k) || is(k, "const") || (type_of(k.s, &t) && !is(peek2(c), "("))); }
static GlslType a_type(C *c) {
  while (precision(peek(c))) c->at++;
  Tok t = next(c); GlslType r = T_FLOAT;
  if (is(t, "struct")) { c->at--; fail(c, "structures are not translated"); } else if (t.kind != 'i' || !type_of(t.s, &r)) { c->at--; fail(c, "a type expected, not '%s'", t.s); }
  return r;
}
static void locals(C *c) {   // a declaration in a function
  int constant = accept(c, "const"); GlslType t = a_type(c);
  if (!c->failed && (t.kind == GLSL_VOID || sampler(t))) fail(c, "a variable of type %s", glsl_name(c, t));
  do {
    Tok n = next(c); if (n.kind != 'i') { c->at--; fail(c, "a name expected, not '%s'", n.s); return; }
    int count = array_size(c); const char *s = fmt(c, "n_%s", n.s), *value = zero(c, t, count); E e = none();
    for (int i = 0; i < c->nsyms; i++) if (c->syms[i].depth == 1 && !strcmp(c->syms[i].name, n.s)) s = fmt(c, "r_%s", n.s);   // (it hides a parameter, which is in the same scope in WGSL)
    if (accept(c, "=")) { if (count) { fail(c, "an array with a value"); return; } e = as_type(c, expression(c), t, "="); value = e.s; }
    else if (constant) { fail(c, "a constant without a value"); return; }
    if (c->failed) return;
    Sym *y = declare(c, n.s, t, count, s); y->writable = !constant;
    if (constant) { y->constant = e.constant; y->known = e.known; y->value = e.value; }
    put(&c->body, "%s %s: %s = %s;\n", constant ? "let" : "var", s, array_type(c, t, count), value);
  } while (accept(c, ","));
}
static int nested(C *c, int n) { c->nest += n; if (n > 0 && c->nest > BLOCKS) fail(c, "more than %d blocks inside each other (a loop is up to 3)", BLOCKS); return 1; }
static void block(C *c) { nested(c, 1); put(&c->body, "{\n"); enter(c); if (accept(c, "{")) { while (!c->failed && !accept(c, "}")) { if (!peek(c).kind) { fail(c, "'}' expected"); break; } statement(c); } } else statement(c); leave(c); put(&c->body, "}\n"); nested(c, -1); }
static const char *test(C *c) { expect(c, "("); E e = expression(c); expect(c, ")"); if (!c->failed && !same(e.t, T_BOOL)) fail(c, "a condition that is a %s", glsl_name(c, e.t)); return e.s; }
static void statement_of(C *c);
static void statement(C *c) { if (!deeper(c)) return; statement_of(c); c->deep--; }
static void statement_of(C *c) {
  if (c->failed || accept(c, ";")) return;
  if (is(peek(c), "{")) { block(c); return; }
  if (accept(c, "if")) {   // (else if is written as it is, however many there are)
    int more = 0;
    do { if (more++ > ELSES) { fail(c, "more than %d else ifs in a row", ELSES); return; } const char *s = test(c); put(&c->body, "if (%s) ", s); block(c); if (!accept(c, "else")) return; put(&c->body, "else "); } while (accept(c, "if"));
    block(c); return;
  }
  if (accept(c, "while")) { const char *s = test(c); put(&c->body, "loop { if (!%s) { break; }\n", s); c->loops++; int left = c->left; nested(c, 1); block(c); nested(c, -1); c->loops--; c->left = left | (c->left & 2); put(&c->body, "}\n"); return; }
  if (accept(c, "do")) {
    put(&c->body, "loop {\n"); c->loops++; int left = c->left; nested(c, 1); block(c); nested(c, -1); c->loops--; c->left = left | (c->left & 2);
    if (!accept(c, "while")) { fail(c, "'while' expected, not '%s'", peek(c).s); return; }
    const char *s = test(c); expect(c, ";"); put(&c->body, "continuing { break if !%s; }\n}\n", s); return;
  }
  if (accept(c, "for")) {
    int line = c->toks.t[c->at - 1].line; expect(c, "("); put(&c->body, "{\n"); enter(c);
    if (!accept(c, ";")) { if (starts_type(c)) locals(c); else do simple(c); while (accept(c, ",")); expect(c, ";"); }
    put(&c->body, "loop {\n"); int left = c->left, ends = 1;
    if (accept(c, ";")) ends = 0; else { E e = expression(c); expect(c, ";"); if (!c->failed && !same(e.t, T_BOOL)) fail(c, "a condition that is a %s", glsl_name(c, e.t)); put(&c->body, "if (!%s) { break; }\n", e.s); }
    // the step is written after the body, and read before it
    Text body = c->body; c->body = (Text){0};
    if (!is(peek(c), ")")) do simple(c); while (accept(c, ","));
    expect(c, ")"); Text step = c->body; c->body = body;
    c->loops++; c->left = 0; nested(c, 2); block(c); nested(c, -2); c->loops--;
    if (!ends && !c->left) fail_at(c, line, "a loop without an end");   // (WGSL has none)
    c->left = left | (c->left & 2);
    put(&c->body, "continuing {\n%s}\n}\n}\n", step.p ? step.p : ""); free(step.p); leave(c); return;
  }
  if (is(peek(c), "break") || is(peek(c), "continue")) { Tok t = next(c); if (!c->loops) { fail(c, "%s outside a loop", t.s); return; } expect(c, ";"); if (t.s[0] == 'b') c->left |= 1; put(&c->body, "%s;\n", t.s); return; }
  if (accept(c, "discard")) {
    if (c->stage != GL_GLSL_FRAGMENT) { fail(c, "discard in a vertex shader"); return; }
    expect(c, ";"); c->fns[c->cur].impure = 1; put(&c->body, "discard;\n");
    // (WGSL's discard goes on, without effects: a loop could then be one without an end)
    if (c->loops) { GlslType r = c->fns[c->cur].ret; c->left |= 2; if (r.kind == GLSL_VOID) put(&c->body, "return;\n"); else put(&c->body, "return %s;\n", zero(c, r, 0)); }
    return;
  }
  if (accept(c, "return")) {
    GlslType r = c->fns[c->cur].ret; c->left |= 2;
    if (accept(c, ";")) { if (r.kind != GLSL_VOID) fail(c, "return without a value"); put(&c->body, "return;\n"); return; }
    if (r.kind == GLSL_VOID) { fail(c, "return with a value"); return; }
    E e = as_type(c, expression(c), r, "return"); expect(c, ";"); put(&c->body, "return %s;\n", e.s); return;
  }
  if (starts_type(c)) locals(c); else do simple(c); while (accept(c, ","));   // (statements in a row, with commas)
  expect(c, ";");
}

// ---- what stands outside the functions ----
static void function(C *c, GlslType ret, const char *name) {   // after the name
  Fn f; memset(&f, 0, sizeof f); f.name = name; f.ret = ret; const char *names[16];
  GlslType t; if (type_of(name, &t) || sampler(ret)) { fail(c, "a function %s of type %s", name, glsl_name(c, ret)); return; }
  expect(c, "(");
  if (is(peek(c), "void") && is(peek2(c), ")")) c->at++;
  if (!accept(c, ")")) {
    do {
      if (f.n == 16) { fail(c, "%s: more than 16 parameters", name); return; }
      int out = 0; for (;;) { if (accept(c, "const") || accept(c, "in")) continue; if (accept(c, "out") || accept(c, "inout")) { out = 1; continue; } break; }
      GlslType p = a_type(c); names[f.n] = peek(c).kind == 'i' ? next(c).s : 0;
      if (c->failed) return;
      if (is(peek(c), "[")) { fail(c, "%s: a parameter that is an array is not translated", name); return; }
      if (p.kind == GLSL_VOID || (sampler(p) && out)) { fail(c, "%s: a parameter of type %s", name, glsl_name(c, p)); return; }
      f.param[f.n] = p; f.out[f.n++] = out;
    } while (accept(c, ","));
    expect(c, ")");
  }
  if (c->failed) return;
  int at = -1; for (int i = 0; i < c->nfns; i++) { if (strcmp(c->fns[i].name, name) || c->fns[i].n != f.n) continue; int ok = 1; for (int k = 0; k < f.n; k++) ok &= same(c->fns[i].param[k], f.param[k]); if (ok) at = i; }
  if (at < 0) { if (c->nfns == FNS) { fail(c, "more than %d functions", FNS); return; } at = c->nfns++; f.id = at; f.impure = 0; c->fns[at] = f; }
  Fn *g = &c->fns[at];
  if (!same(g->ret, ret) || memcmp(g->out, f.out, sizeof f.out)) { fail(c, "%s was announced otherwise", name); return; }
  // (what a function that is only announced does is not known yet: it counts as one with an effect)
  if (accept(c, ";")) { if (!g->defined) g->impure = 1; return; }
  if (!is(peek(c), "{")) { fail(c, "'{' expected, not '%s'", peek(c).s); return; }
  if (g->defined) { fail(c, "%s is there twice", name); return; }
  g->defined = 1; g->impure = 0; c->cur = at;
  put(&c->body, "fn f_%s_%d(", name, g->id);
  enter(c); Text head = {0};
  for (int k = 0; k < f.n; k++) {
    const char *n = names[k] ? names[k] : fmt(c, "-%d", k), *q = names[k] ? names[k] : fmt(c, "%d_", k), *tn = type_name(c, f.param[k]);
    if (sampler(f.param[k])) { put(&c->body, "%st_a_%s: %s, s_a_%s: sampler", k ? ", " : "", q, tn, q); declare(c, n, f.param[k], 0, fmt(c, "a_%s", q)); }
    else if (f.out[k]) { put(&c->body, "%sp_%s: ptr<function, %s>", k ? ", " : "", q, tn); declare(c, n, f.param[k], 0, fmt(c, "(*p_%s)", q))->writable = 1; }
    else { put(&c->body, "%sa_%s: %s", k ? ", " : "", q, tn); put(&head, "var n_%s = a_%s;\n", q, q); declare(c, n, f.param[k], 0, fmt(c, "n_%s", q))->writable = 1; }
  }
  if (ret.kind == GLSL_VOID) put(&c->body, ") {\n%s", head.p ? head.p : ""); else put(&c->body, ") -> %s {\n%s", type_name(c, ret), head.p ? head.p : "");
  free(head.p); enter(c); expect(c, "{");
  while (!c->failed && !accept(c, "}")) { if (!peek(c).kind) { fail(c, "'}' expected"); break; } statement(c); }
  // (WGSL wants a return on every way out; GLSL leaves the value undefined)
  if (ret.kind != GLSL_VOID) put(&c->body, "return %s;\n", zero(c, ret, 0));
  leave(c); leave(c); put(&c->body, "}\n"); c->cur = -1;
}
static int rows_of(GlslType t, int count) { return (matrix(t) ? t.cols : 1) * (count ? count : 1); }
enum { Q_NONE, Q_CONST, Q_UNIFORM, Q_ATTRIBUTE, Q_VARYING };
static void global(C *c) {
  if (accept(c, ";")) return;
  if (accept(c, "precision")) { a_type(c); expect(c, ";"); return; }
  int invariant = accept(c, "invariant"); if (accept(c, "centroid")) {}
  if (invariant && !is(peek(c), "varying")) { while (!c->failed && !accept(c, ";")) { if (!peek(c).kind) { fail(c, "';' expected"); return; } c->at++; } return; }   // (`invariant gl_Position;`: every position is)
  int q = accept(c, "const") ? Q_CONST : accept(c, "uniform") ? Q_UNIFORM : accept(c, "attribute") ? Q_ATTRIBUTE : accept(c, "varying") ? Q_VARYING : Q_NONE;
  GlslType t = a_type(c); if (c->failed) return;
  if (q == Q_NONE && peek(c).kind == 'i' && is(peek2(c), "(")) { const char *name = next(c).s; function(c, t, name); return; }
  if (t.kind == GLSL_VOID || (sampler(t) && q != Q_UNIFORM)) { fail(c, "a variable of type %s", glsl_name(c, t)); return; }
  do {
    Tok n = next(c); if (n.kind != 'i') { c->at--; fail(c, "a name expected, not '%s'", n.s); return; }
    if (!strncmp(n.s, "gl_", 3)) { fail(c, "a declaration of %s", n.s); return; }
    int count = array_size(c); const char *s = fmt(c, "n_%s", n.s), *tn = array_type(c, t, count);
    if (c->failed) return;
    if (q == Q_UNIFORM) {
      if (accept(c, "=")) { fail(c, "a uniform with a value is not translated"); return; }
      if (sampler(t)) {
        if (count) { fail(c, "an array of samplers is not translated"); return; }
        if (c->sh) note(c, &c->sh->uniforms, n.s, t, 0);
        declare(c, n.s, t, 0, s); continue;
      }
      if (c->sh) note(c, &c->sh->uniforms, n.s, t, count);
      declare(c, n.s, t, count, fmt(c, "u.n_%s", n.s))->uniform = 1;
    } else if (q == Q_ATTRIBUTE) {
      if (c->stage != GL_GLSL_VERTEX || t.kind != GLSL_FLOAT || matrix(t) || count) { fail(c, "an attribute %s of type %s%s", n.s, glsl_name(c, t), count ? "[]" : c->stage ? " in a fragment shader" : ""); return; }
      if (c->sh) note(c, &c->sh->attributes, n.s, t, 0);
      declare(c, n.s, t, 0, s); put(&c->decl, "var<private> %s: %s;\n", s, tn);
    } else if (q == Q_VARYING) {
      if (t.kind != GLSL_FLOAT || matrix(t) || count) { fail(c, "a varying of type %s%s is not translated", glsl_name(c, t), count ? "[]" : ""); return; }
      if (c->sh) note(c, &c->sh->varyings, n.s, t, 0);
      declare(c, n.s, t, 0, s)->writable = c->stage == GL_GLSL_VERTEX; put(&c->decl, "var<private> %s: %s;\n", s, tn);
      if (c->pr && c->stage == GL_GLSL_FRAGMENT && var_of(&c->pr->varyings, n.s)) put(&c->in, "%s = v.v_%s;\n", s, n.s);
    } else {
      E e = none(); int given = accept(c, "=");
      if (given) { if (count) { fail(c, "an array with a value"); return; } e = as_type(c, expression(c), t, "="); if (c->failed) return; }
      else if (q == Q_CONST) { fail(c, "a constant without a value"); return; }
      Sym *y = declare(c, n.s, t, count, s);
      if (q == Q_CONST && e.constant) { y->constant = 1; y->known = e.known; y->value = e.value; put(&c->decl, "const %s: %s = %s;\n", s, tn, e.s); }
      else { y->writable = q != Q_CONST; put(&c->decl, "var<private> %s: %s;\n", s, tn); if (given) put(&c->init, "%s = %s;\n", s, e.s); }
    }
  } while (!c->failed && accept(c, ","));
  expect(c, ";");
}

static void begin(C *c, int stage, char *log, size_t cap) { memset(c, 0, sizeof *c); c->stage = stage; c->log = log; c->log_cap = cap; c->cur = -1; c->version = 110; log[0] = 0; }
static void end(C *c) { while (c->mem) { Chunk *n = c->mem->next; free(c->mem); c->mem = n; } free(c->decl.p); free(c->body.p); free(c->init.p); free(c->in.p); }
static int pass(C *c, const char *text, size_t len) {
  c->syms = take(c, SYMS * sizeof *c->syms); c->fns = take(c, FNS * sizeof *c->fns);
  define(c, "__VERSION__", 0, (Tok[2]){{'i', "__VERSION__", 0, 0}, {'d', "110", 0, 0}}, 2, 0);
  preprocess(c, text, len);
  while (!c->failed && c->at < c->toks.n) global(c);
  if (c->failed) return 0;
  int m = -1; for (int i = 0; i < c->nfns; i++) { if (!strcmp(c->fns[i].name, "main") && !c->fns[i].n && c->fns[i].ret.kind == GLSL_VOID && c->fns[i].defined) m = i; }
  if (m < 0) { fail_at(c, c->line, "no main()"); return 0; }
  for (int i = 0; i < c->nfns; i++) if (!c->fns[i].defined && (strstr(c->body.p, fmt(c, "f_%s_%d(", c->fns[i].name, c->fns[i].id)) || (c->init.p && strstr(c->init.p, fmt(c, "f_%s_%d(", c->fns[i].name, c->fns[i].id))))) { fail_at(c, c->line, "%s has no body", c->fns[i].name); return 0; }
  // (a function announced first can call one that calls it: GLSL has no recursion, and neither has WGSL)
  for (int k = 0; k < c->nfns; k++) for (int i = 0; i < c->nfns; i++) if (c->fns[i].calls[k / 32] >> k % 32 & 1) for (int w = 0; w < 3; w++) c->fns[i].calls[w] |= c->fns[k].calls[w];
  for (int i = 0; i < c->nfns; i++) if (c->fns[i].calls[i / 32] >> i % 32 & 1) { fail_at(c, c->line, "%s calls itself", c->fns[i].name); return 0; }
  return m + 1;
}
int gl_glsl_read(int stage, const char *text, size_t len, GlGlslShader *s) {
  static C c; memset(s, 0, sizeof *s); s->stage = stage; begin(&c, stage, s->log, sizeof s->log); c.sh = s;
  s->ok = pass(&c, text, len) != 0; end(&c); return s->ok;
}

int gl_glsl_link(const GlGlslShader *vs, const GlGlslShader *fs, const GlGlslBinding *bound, int nbound, GlGlslProgram *p) {
  memset(p, 0, sizeof *p); p->rows = 2;
#define REFUSE(...) do { snprintf(p->log, sizeof p->log, __VA_ARGS__); return 0; } while (0)
  if (!vs || !fs) REFUSE("a program is a vertex and a fragment shader: the %s one is missing", vs ? "fragment" : "vertex");
  if (!vs->ok || !fs->ok) REFUSE("the %s shader is not compiled", vs->ok ? "fragment" : "vertex");
  for (int k = 0; k < 2; k++) {
    const GlGlslVars *u = k ? &fs->uniforms : &vs->uniforms;
    for (int i = 0; i < u->count; i++) {
      const GlGlslVar *v = &u->v[i]; int smp = v->type.kind >= GLSL_SAMPLER_2D; GlGlslVars *l = smp ? &p->samplers : &p->uniforms;
      const GlGlslVar *o = var_of(&p->uniforms, v->name); if (!o) o = var_of(&p->samplers, v->name);
      if (o) { if (!same(o->type, v->type) || o->count != v->count) REFUSE("uniform %.63s has two types", v->name); continue; }
      if (!v->used && !(!k && (o = var_of(&fs->uniforms, v->name)) && o->used)) continue;
      if (l->count == (smp ? GL_GLSL_SAMPLERS : GL_GLSL_VARS)) REFUSE("too many %s", smp ? "samplers" : "uniforms");
      GlGlslVar *n = &l->v[l->count++]; *n = *v;
      if (smp) { n->at = (uint16_t)(l->count - 1); continue; }
      uint32_t rows = (uint32_t)rows_of(v->type, v->count); if (p->rows + rows > GL_GLSL_ROWS) REFUSE("the uniforms take more than %d rows", GL_GLSL_ROWS);
      n->at = (uint16_t)p->rows; p->rows += rows;
    }
  }
  p->varyings = vs->varyings; if (p->varyings.count > GL_GLSL_VARYINGS) REFUSE("more than %d varyings", GL_GLSL_VARYINGS);
  for (int i = 0; i < p->varyings.count; i++) p->varyings.v[i].at = (uint16_t)i;
  for (int i = 0; i < fs->varyings.count; i++) {
    const GlGlslVar *v = &fs->varyings.v[i], *o = var_of(&p->varyings, v->name);
    if (!o && !v->used) continue;   // (one no code reads need not be the vertex shader's)
    if (!o) REFUSE("varying %.63s is not the vertex shader's", v->name);
    if (!same(o->type, v->type)) REFUSE("varying %.63s has two types", v->name);
  }
  // attributes: the locations asked for, then the free ones in order
  for (int i = 0; i < vs->attributes.count; i++) if (vs->attributes.v[i].used) p->attributes.v[p->attributes.count++] = vs->attributes.v[i];
  if (p->attributes.count > GL_GLSL_ATTRIBS) REFUSE("more than %d attributes", GL_GLSL_ATTRIBS);
  // (gl_Vertex is attribute 0, and nothing else can be then)
  uint32_t used = 0, placed = 0;
  for (int i = 0; i < p->attributes.count; i++) if (p->attributes.v[i].fixed == GLSL_FIXED_VERTEX) { p->attributes.v[i].at = 0; used |= 1; placed |= 1u << i; }
  for (int i = 0; i < p->attributes.count; i++) for (int k = 0; k < nbound; k++) if (!strcmp(bound[k].name, p->attributes.v[i].name)) {
    uint32_t at = bound[k].location; if (at >= GL_GLSL_ATTRIBS || used >> at & 1) REFUSE("attribute %.63s cannot be at %u", bound[k].name, at);
    used |= 1u << at; placed |= 1u << i; p->attributes.v[i].at = (uint16_t)at;
  }
  for (int i = 0; i < p->attributes.count; i++) if (!(placed >> i & 1)) { uint32_t at = 0; while (used >> at & 1) at++; used |= 1u << at; p->attributes.v[i].at = (uint16_t)at; }
  p->attribs = used; p->ok = 1; return 1;
#undef REFUSE
}

size_t gl_glsl_wgsl(int stage, const char *text, size_t len, int alpha_test, GlGlslProgram *p, char *out, size_t cap) {
  static C c; begin(&c, stage, p->log, sizeof p->log); c.pr = p;
  int m = pass(&c, text, len); Text t = {0}; size_t n = 0;
  if (m--) {
    put(&t, "diagnostic(off, derivative_uniformity);\nstruct U {\n  view: vec4f, misc: vec4f,\n");
    for (int i = 0; i < p->uniforms.count; i++) {
      const GlGlslVar *v = &p->uniforms.v[i]; GlslType ty = v->type; const char *s;
      if (ty.kind == GLSL_BOOL) ty.kind = GLSL_INT;
      if (matrix(ty)) s = ty.rows > 2 ? type_name(&c, ty) : fmt(&c, "array<vec4f, %d>", ty.cols); else s = ty.kind == GLSL_INT ? "vec4i" : "vec4f";
      put(&t, v->count ? "  @align(16) n_%s: array<%s, %d>,\n" : "  @align(16) n_%s: %s,\n", v->name, s, v->count);
    }
    put(&t, "}\n@group(0) @binding(0) var<uniform> u: U;\nstruct V {\n  @builtin(position)%s position: vec4f,\n", stage == GL_GLSL_VERTEX ? " @invariant" : "");
    for (int i = 0; i < p->varyings.count; i++) put(&t, "  @location(%d) v_%s: %s,\n", p->varyings.v[i].at, p->varyings.v[i].name, type_name(&c, p->varyings.v[i].type));
    put(&t, "}\n");
    if (stage == GL_GLSL_VERTEX) {
      if (p->attributes.count) { put(&t, "struct VIn {\n"); for (int i = 0; i < p->attributes.count; i++) put(&t, "  @location(%d) a%d: vec4f,\n", p->attributes.v[i].at, p->attributes.v[i].at); put(&t, "}\n"); }
      put(&t, "var<private> g_position: vec4f;\nvar<private> g_point_size: f32;\n%s%s@vertex fn main(%s) -> V {\n", c.decl.p ? c.decl.p : "", c.body.p, p->attributes.count ? "a: VIn" : "");
      for (int i = 0; i < p->attributes.count; i++) put(&t, "n_%s = a.a%d%s;\n", p->attributes.v[i].name, p->attributes.v[i].at, (const char *[]){"", ".x", ".xy", ".xyz", ""}[p->attributes.v[i].type.rows]);
      put(&t, "%sf_main_%d();\nvar o: V;\n", c.init.p ? c.init.p : "", m);
      for (int i = 0; i < p->varyings.count; i++) put(&t, "o.v_%s = n_%s;\n", p->varyings.v[i].name, p->varyings.v[i].name);
      // OpenGL's clip space as WebGPU's, and the viewport's fix (gl_ffp.h's GL_POSITION_WGSL)
      put(&t, "var q = g_position;\nq.z = (q.z + q.w) * 0.5;\nq.x = q.x * u.view.x + q.w * u.view.y;\nq.y = q.y * u.view.z + q.w * u.view.w;\no.position = q;\nreturn o;\n}\n");
    } else {
      static const char *const tests[] = {"", "false", "a < r", "a == r", "a <= r", "a > r", "a != r", "a >= r", "true"};
      for (int i = 0; i < p->samplers.count; i++) put(&t, "@group(0) @binding(%d) var t_n_%s: %s;\n@group(0) @binding(%d) var s_n_%s: sampler;\n", 1 + 2 * i, p->samplers.v[i].name, type_name(&c, p->samplers.v[i].type), 2 + 2 * i, p->samplers.v[i].name);
      if (c.uses_coord) put(&t, "override pisco_scale: f32 = 1.0;\nvar<private> g_coord: vec4f;\n");
      if (c.uses_facing) put(&t, "var<private> g_facing: bool;\n");
      put(&t, "var<private> g_color: vec4f;\n%s%s@fragment fn main(v: V%s) -> @location(0) vec4f {\n", c.decl.p ? c.decl.p : "", c.body.p, c.uses_facing ? ", @builtin(front_facing) facing: bool" : "");
      if (c.uses_coord) put(&t, "g_coord = vec4f(v.position.x / pisco_scale, u.misc.z + u.misc.w * v.position.y / pisco_scale, v.position.zw);\n");
      if (c.uses_facing) put(&t, "g_facing = facing;\n");
      put(&t, "%s%sf_main_%d();\nlet o = clamp(g_color, vec4f(0.0), vec4f(1.0));\n", c.in.p ? c.in.p : "", c.init.p ? c.init.p : "", m);
      // (both as the colour buffer holds them, and as whole numbers: gl_ffp.c)
      if (alpha_test > 0 && alpha_test < 8) put(&t, "{ let a = round(o.w * 255.0); let r = round(u.misc.x * 255.0); if (!(%s)) { discard; } }\n", tests[alpha_test]);
      put(&t, "return o;\n}\n");
    }
    if (stage == GL_GLSL_FRAGMENT) p->uses_facing = c.uses_facing;
    if (t.n + 1 > cap) snprintf(p->log, sizeof p->log, "the stage is too long (%zu bytes)", t.n); else { memcpy(out, t.p, t.n + 1); n = t.n; }
    free(t.p);
  }
  end(&c); return n;
}
