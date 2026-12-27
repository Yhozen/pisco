// SPDX-License-Identifier: GPL-2.0-or-later
// GLSL 1.10 (OpenGL 2.0's shading language, as games of 2013 write it for the compatibility profile) as WGSL: one
// vertex and one fragment shader of a program, with the fixed-function attributes and matrices they read. Written
// from the GLSL 1.10 specification. Nothing here knows the runtime.
//
// A shader is read into tokens and written out again declaration by declaration, statement by statement; WGSL's
// expressions are GLSL's but for the names of types and functions, swizzles as the target of an assignment, mod, and
// the ?: operator. What it does not read is an error, given as GLSL compilers give theirs, never a wrong shader:
// structures, loops, ?:, the comma operator, two functions of one name, vectors compared with ==, a matrix made of a
// number, preprocessor lines but #version and a #define of a name without arguments, attributes and matrices of the
// shader's own.
//
// The uniform block: mvp, modelview, projection (64 bytes each), `misc` (x: +1, or -1 for a target that is a texture,
// whose rows OpenGL counts from the bottom; y: the target's height), `border` for each of 4 samplers (width, height, on),
// then the program's own from GLSL_BLOCK on (gl.c fills it).
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "glsl.h"

enum { MOST = 8192, NAMES = 256 };
typedef struct { char *s; int n; char kind; } Tok;   // kind: i a name, n a number, p punctuation, 0 the end
typedef struct { char *p; size_t n, cap; } Buf;
typedef struct { char name[48], type[16]; int global, gives; } Name;   // global: 1 a uniform, 2 a varying, 3 a constant or variable of the file, 4 a function (gives: the shape of what it returns, below); 0 a local
typedef struct {
  char *text; Tok t[MOST]; int n, at; Buf out; char *err; size_t err_cap; int bad;
  Name names[NAMES]; int count; int fragment;
} Ctx;

static void put(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Buf *b, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt); int n = vsnprintf(0, 0, fmt, ap); va_end(ap);
  if (b->n + (size_t)n + 1 > b->cap) { b->cap = 2 * (b->n + (size_t)n + 1); b->p = realloc(b->p, b->cap); }
  va_start(ap, fmt); vsnprintf(b->p + b->n, (size_t)n + 1, fmt, ap); va_end(ap); b->n += (size_t)n;
}
static void bad(Ctx *c, const char *fmt, ...) {
  if (c->bad) return; c->bad = 1;
  va_list ap; va_start(ap, fmt); vsnprintf(c->err, c->err_cap, fmt, ap); va_end(ap);
}
static int read_tokens(Ctx *c, const char *src) {
  c->text = strdup(src); char *p = c->text;
  struct { Tok name, t[16]; int n; } macro[32]; int macros = 0, defining = 0, from = 0; char *line = 0;   // a #define: its tokens are read as any, then taken back at its line's end
  for (;;) {
    while (isspace((unsigned char)*p) && !(defining && p == line)) p++;
    if (defining && (!*p || p >= line)) {
      int n = c->n - from; if (n > 16) { bad(c, "a long #define"); return 0; }
      memcpy(macro[macros].t, c->t + from, (size_t)n * sizeof(Tok)); macro[macros++].n = n; c->n = from; defining = 0; continue;
    }
    if (!*p) break;
    if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; continue; }
    if (p[0] == '/' && p[1] == '*') { char *e = strstr(p + 2, "*/"); if (!e) { bad(c, "a comment does not end"); return 0; } p = e + 2; continue; }
    if (!strncmp(p, "#define ", 8) && !defining) {
      p += 8; while (*p == ' ') p++;
      Tok *m = &macro[macros].name; m->s = p; while (isalnum((unsigned char)*p) || *p == '_') p++; m->n = (int)(p - m->s);
      if (macros == 31 || !m->n || *p == '(') { bad(c, "a #define with arguments, or too many"); return 0; }
      line = p + strcspn(p, "\n"); from = c->n; defining = 1; continue;
    }
    if (*p == '#') { if (strncmp(p, "#version", 8)) { bad(c, "a preprocessor line: %.20s", p); return 0; } while (*p && *p != '\n') p++; continue; }
    if (c->n >= MOST - 1) { bad(c, "too long"); return 0; }
    Tok *t = &c->t[c->n++]; t->s = p;
    if (isalpha((unsigned char)*p) || *p == '_') { while (isalnum((unsigned char)*p) || *p == '_') p++; t->kind = 'i'; }
    else if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) { while (isalnum((unsigned char)*p) || *p == '.' || ((*p == '+' || *p == '-') && (p[-1] == 'e' || p[-1] == 'E'))) p++; t->kind = 'n'; }
    else { static const char *two[] = {"+=", "-=", "*=", "/=", "==", "!=", "<=", ">=", "&&", "||", "^^", "++", "--"}; int l = 1; for (int i = 0; i < 13; i++) if (!strncmp(p, two[i], 2)) l = 2; p += l; t->kind = 'p'; }
    t->n = (int)(p - t->s);
    for (int i = 0; t->kind == 'i' && i < macros; i++) if (macro[i].name.n == t->n && !strncmp(macro[i].name.s, t->s, (size_t)t->n)) {
      c->n--; if (c->n + macro[i].n >= MOST - 1) { bad(c, "too long"); return 0; }
      memcpy(c->t + c->n, macro[i].t, (size_t)macro[i].n * sizeof(Tok)); c->n += macro[i].n; break;
    }
  }
  c->t[c->n] = (Tok){p, 0, 0}; return 1;
}
#define T (&c->t[c->at])
static int is(Ctx *c, const char *s) { return T->kind && (int)strlen(s) == T->n && !strncmp(T->s, s, (size_t)T->n); }
static int take(Ctx *c, const char *s) { if (!is(c, s)) return 0; c->at++; return 1; }
static void want(Ctx *c, const char *s) { if (!take(c, s)) bad(c, "'%s' expected before '%.*s'", s, T->n, T->s); }
static const char *type_of(const Tok *t) {   // GLSL's name of a type -> WGSL's, or 0
  static const char *const map[][2] = {{"float", "f32"}, {"int", "i32"}, {"bool", "bool"}, {"vec2", "vec2f"}, {"vec3", "vec3f"}, {"vec4", "vec4f"}, {"ivec2", "vec2i"}, {"ivec3", "vec3i"}, {"ivec4", "vec4i"}, {"mat2", "mat2x2f"}, {"mat3", "mat3x3f"}, {"mat4", "mat4x4f"}};
  if (t->kind != 'i') return 0;
  for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) if ((int)strlen(map[i][0]) == t->n && !strncmp(map[i][0], t->s, (size_t)t->n)) return map[i][1];
  return 0;
}
static Name *find(Ctx *c, const Tok *t) { for (int i = c->count - 1; i >= 0; i--) if ((int)strlen(c->names[i].name) == t->n && !strncmp(c->names[i].name, t->s, (size_t)t->n)) return &c->names[i]; return 0; }
static Name *declare(Ctx *c, const Tok *t, const char *type, int global) {
  if (t->kind != 'i' || t->n >= 48 || c->count == NAMES) { bad(c, "a name expected before '%.*s'", t->n, t->s); return &c->names[0]; }
  Name *m = &c->names[c->count++]; snprintf(m->name, sizeof m->name, "%.*s", t->n, t->s); snprintf(m->type, sizeof m->type, "%s", type); m->global = global; return m;
}

// ---- expressions: tokens from `from` to `to`, as text ----
static void expr(Ctx *c, Buf *o, int from, int to);
static int close_of(Ctx *c, int open, int to) {   // the bracket that closes the one at `open`
  int d = 0; for (int i = open; i < to; i++) { if (c->t[i].kind != 'p') continue; char k = c->t[i].s[0]; if (k == '(' || k == '[') d++; else if (k == ')' || k == ']') { if (!--d) return i; } }
  bad(c, "a bracket is not closed"); return to;
}
static int comma(Ctx *c, int from, int to) { int d = 0; for (int i = from; i < to; i++) { char k = c->t[i].kind == 'p' ? c->t[i].s[0] : 0; if (k == '(' || k == '[') d++; else if (k == ')' || k == ']') d--; else if (k == ',' && !d) return i; } return to; }
static int tok_is(const Tok *t, const char *s) { return (int)strlen(s) == t->n && !strncmp(t->s, s, (size_t)t->n); }
static void swizzle(Buf *o, const Tok *t) { put(o, "."); for (int i = 0; i < t->n; i++) { static const char from[] = "stpqrgba", to[] = "xyzwxyzw"; const char *k = strchr(from, t->s[i]); put(o, "%c", k ? to[k - from] : t->s[i]); } }

// ---- shapes: how many numbers an expression has (1 to 4), a matrix's size as a negative number, 0 when not known.
// GLSL's built-in functions take a number where WGSL's want a vector like the other arguments, and a constructor cuts
// a longer vector: with the shapes those are written so, and what is left over is an error
static int shape_of(const char *type) { return !type ? 0 : !strncmp(type, "vec", 3) ? type[3] - '0' : !strncmp(type, "mat", 3) ? -(type[3] - '0') : !strcmp(type, "f32") || !strcmp(type, "i32") || !strcmp(type, "bool") ? 1 : 0; }
static int both(int a, int b) { return !a || !b ? 0 : a < 0 ? (b > 1 ? b : a) : b < 0 ? (a > 1 ? a : b) : a > b ? a : b; }
static int one_of(const Tok *t, const char *const *l) { while (*l && !tok_is(t, *l)) l++; return *l != 0; }
static int shape(Ctx *c, int from, int to) {
  int all = -1, compared = 0;   // -1 here: nothing yet
  for (int i = from, have = 0; i < to && !c->bad; ) {
    const Tok *t = &c->t[i]; int s = 0;
    if (t->kind == 'p' && t->s[0] != '(') {
      if (t->s[0] == ',' || (t->s[0] == '=' && t->n == 1)) return 0;
      if (strchr("<>&|=", t->s[0]) || tok_is(t, "^^") || (t->s[0] == '!' && t->n == 2)) compared = 1;
      i++; continue;
    }
    if (t->kind == 'n') { s = 1; i++; }
    else {
      int open = t->kind == 'p' ? i : i + 1 < to && tok_is(&c->t[i + 1], "(") ? i + 1 : -1, e = open < 0 ? i : close_of(c, open, to);
      static const char *const one[] = {"dot", "length", "distance", "true", "false", 0}, *const three[] = {"cross", "gl_Normal", 0}, *const four[] = {"texture2D", "ftransform", "gl_Vertex", "gl_Color", "gl_SecondaryColor", "gl_MultiTexCoord0", "gl_Position", "gl_FragCoord", "gl_FragColor", 0};
      static const char *const matrix[] = {"gl_ModelViewProjectionMatrix", "gl_ModelViewMatrix", "gl_ProjectionMatrix", 0}; Name *m;
      if (t->kind == 'p') s = shape(c, i + 1, e);
      else if (type_of(t)) s = shape_of(type_of(t));
      else if ((m = find(c, t))) s = m->global == 4 ? m->gives : shape_of(m->type);
      else if (one_of(t, one)) s = 1; else if (one_of(t, three)) s = 3; else if (one_of(t, four)) s = 4; else if (one_of(t, matrix)) s = -4;
      else if (open >= 0) for (int a = open + 1, first = 1; a < e; first = 0) { int k = comma(c, a, e), q = shape(c, a, k); s = first ? q : both(s, q); a = k + 1; }
      i = e + 1;
    }
    for (;;) {
      if (i < to && tok_is(&c->t[i], "[")) { s = s < 0 ? -s : s ? 1 : 0; i = close_of(c, i, to) + 1; }
      else if (i + 1 < to && tok_is(&c->t[i], ".")) { s = c->t[i + 1].n; i += 2; }
      else break;
    }
    all = have ? both(all, s) : s; have = 1;
  }
  return all == -1 && from >= to ? 0 : compared ? 1 : all;
}
static int last_of(Ctx *c, int from, int to, const char *const *ops) {   // the last of these operators outside every bracket, or -1
  int d = 0, at = -1;
  for (int i = from; i < to; i++) { const Tok *t = &c->t[i]; if (t->kind != 'p') continue; if (strchr("([", t->s[0])) d++; else if (strchr(")]", t->s[0])) d--; else if (!d && one_of(t, ops)) at = i; }
  return at;
}
// a call whose arguments' shapes matter: `o` gets it, and the place of its closing bracket is returned; -1: not one
static int shaped_call(Ctx *c, Buf *o, int i, int to) {
  const Tok *t = &c->t[i]; int e = close_of(c, i + 1, to), at[17], n = 0, s[16], sum = 0, most = 0; const char *ty = type_of(t);
  static const char *const widened[] = {"min", "max", "clamp", "step", "smoothstep", 0};
  if (!ty && (find(c, t) || (!one_of(t, widened) && !tok_is(t, "atan")))) return -1;
  for (int a = i + 2; a < e && !c->bad; ) { if (n == 16) { bad(c, "%.*s with too many arguments", t->n, t->s); return e; } int k = comma(c, a, e); at[n] = a; s[n] = shape(c, a, k); if (!s[n]) { bad(c, "%.*s of something whose type is not known here", t->n, t->s); return e; } sum += s[n]; if (s[n] > most) most = s[n]; n++; a = k + 1; }
  at[n] = e + 1; if (c->bad) return e;
  if (!ty) {
    int two = tok_is(t, "atan") && n == 2;
    if (two) put(o, "atan2("); else put(o, "%.*s(", t->n, t->s);
    for (int a = 0; a < n; a++) { int wide = most > 1 && s[a] == 1; if (s[a] != 1 && s[a] != most) { bad(c, "%.*s of vectors of two lengths", t->n, t->s); return e; } if (a) put(o, ", "); if (wide) put(o, "vec%df(", most); expr(c, o, at[a], at[a + 1] - 1); if (wide) put(o, ")"); }
    put(o, ")"); return e;
  }
  int size = shape_of(ty), number = ty[strlen(ty) - 1] == 'f';
  if (size < 0) {   // a matrix: of its columns, or of its numbers
    int columns = n == -size, numbers = n == size * size; for (int a = 0; a < n; a++) { if (s[a] != -size) columns = 0; if (s[a] != 1) numbers = 0; }
    if (!columns && !numbers) { bad(c, "a matrix of other than its columns or its numbers"); return e; }
  } else if (n == 1 && s[0] > size && size > 1) { put(o, "%s((", ty); expr(c, o, at[0], e); put(o, ").%.*s)", size, "xyzw"); return e; }
  else if (!(n == 1 && (s[0] == size || s[0] == 1)) && sum != size) { bad(c, "%.*s of %d numbers", t->n, t->s, sum); return e; }
  put(o, "%s(", ty);
  for (int a = 0; a < n; a++) { if (a) put(o, ", "); if (size != 1 && s[a] == 1) put(o, number ? "f32(" : "i32("); else if (size != 1) put(o, number ? "vec%df(" : "vec%di(", s[a]); expr(c, o, at[a], at[a + 1] - 1); if (size != 1) put(o, ")"); }
  put(o, ")"); return e;
}
static void list(Ctx *c, Buf *o, int from, int to) {   // a call's arguments
  // (a comparison gets brackets: WGSL reads g(a < b, c > d) as a<b, c>(d), a name with a template's list)
  static const char *const compared[] = {"<", ">", "<=", ">=", 0};
  for (int a = from; a < to && !c->bad; ) { int k = comma(c, a, to), wrap = last_of(c, a, k, compared) >= 0; if (a > from) put(o, ", "); if (wrap) put(o, "("); expr(c, o, a, k); if (wrap) put(o, ")"); a = k + 1; }
}
static void expr(Ctx *c, Buf *o, int from, int to) {
  if (comma(c, from, to) != to) { bad(c, "the comma operator"); return; }
  // (GLSL ranks < above ==, == above &&, && above ^^, ^^ above ||. WGSL wants brackets where they meet: every side that
  // has one gets them. WGSL has no ^^: a ^^ b is !(a) != !(b), which it takes of bools only)
  static const char *const either[] = {"||", 0}, *const one[] = {"^^", 0}, *const and[] = {"&&", 0}, *const equal[] = {"==", "!=", 0}, *const any[] = {"||", "^^", "&&", "==", "!=", "<", ">", "<=", ">=", 0};
  int at = last_of(c, from, to, either); if (at < 0) at = last_of(c, from, to, one); if (at < 0) at = last_of(c, from, to, and);
  if (at < 0 && (at = last_of(c, from, to, equal)) >= 0 && (shape(c, from, at) != 1 || shape(c, at + 1, to) != 1)) { bad(c, "'%.*s' of other than two numbers", c->t[at].n, c->t[at].s); return; }
  if (at >= 0) {
    for (int k = 0; k < 2 && !c->bad; k++) {
      int a = k ? at + 1 : from, b = k ? to : at, wrap = last_of(c, a, b, any) >= 0; if (a >= b) { bad(c, "nothing beside '%.*s'", c->t[at].n, c->t[at].s); return; }
      int not = tok_is(&c->t[at], "^^"); if (k) put(o, " %.*s ", not ? 2 : c->t[at].n, not ? "!=" : c->t[at].s); if (not) put(o, "!");
      if (wrap || not) put(o, "("); expr(c, o, a, b); if (wrap || not) put(o, ")");
    }
    return;
  }
  for (int i = from; i < to && !c->bad; i++) {
    const Tok *t = &c->t[i];
    if (t->kind == 'n') { put(o, "%.*s", t->n, t->s); continue; }
    if (t->kind == 'p') {
      if (t->s[0] == '.' && c->t[i + 1].kind == 'i') { swizzle(o, &c->t[++i]); continue; }
      if (t->s[0] == '?' || t->s[0] == '{' || tok_is(t, "++") || tok_is(t, "--") || (t->s[0] == '=' && t->n == 1)) { bad(c, "'%.*s' in an expression", t->n, t->s); return; }
      if (t->s[0] == '(' || t->s[0] == '[') { int e = close_of(c, i, to); put(o, "%c", t->s[0]); if (t->s[0] == '(' && i > from && t[-1].kind == 'i') list(c, o, i + 1, e); else expr(c, o, i + 1, e); put(o, "%c", t->s[0] == '(' ? ')' : ']'); i = e; continue; }
      put(o, t->n == 2 ? " %.*s " : strchr("+-*/<>", t->s[0]) ? " %.*s " : t->s[0] == ',' ? "%.*s " : "%.*s", t->n, t->s); continue;
    }
    int call = i + 1 < to && tok_is(&c->t[i + 1], "(");
    if (call) { int e = shaped_call(c, o, i, to); if (e >= 0) { i = e; continue; } }
    if (type_of(t)) { bad(c, "'%.*s' in an expression", t->n, t->s); return; }
    if (call && (tok_is(t, "texture2D") || tok_is(t, "mod"))) {
      int e = close_of(c, i + 1, to), k = comma(c, i + 2, e); if (k == e || comma(c, k + 1, e) != e) { bad(c, "%.*s with other than two arguments", t->n, t->s); return; }
      if (t->s[0] == 't') {
        Name *m = find(c, &c->t[i + 2]); if (k != i + 3 || !m || strcmp(m->type, "sampler")) { bad(c, "texture2D of something that is not a sampler"); return; }
        put(o, "tex_%s(", m->name); expr(c, o, k + 1, e); put(o, ")");
      } else { put(o, "(("); expr(c, o, i + 2, k); put(o, ") - ("); expr(c, o, k + 1, e); put(o, ") * floor(("); expr(c, o, i + 2, k); put(o, ") / ("); expr(c, o, k + 1, e); put(o, ")))"); }
      i = e; continue;
    }
    if (call && tok_is(t, "ftransform")) { put(o, "(u.mvp * gl_Vertex)"); i += 2; continue; }
    if (tok_is(t, "gl_ModelViewProjectionMatrix")) { put(o, "u.mvp"); continue; }
    if (tok_is(t, "gl_ModelViewMatrix")) { put(o, "u.modelview"); continue; }
    if (tok_is(t, "gl_ProjectionMatrix")) { put(o, "u.projection"); continue; }
    if (tok_is(t, "true") || tok_is(t, "false")) { put(o, "%.*s", t->n, t->s); continue; }
    static const char *const vertex[] = {"gl_Vertex", "gl_Color", "gl_SecondaryColor", "gl_Normal", "gl_MultiTexCoord0", "gl_Position", 0}, *const fragment[] = {"gl_FragCoord", "gl_FragColor", 0};
    if (t->n > 3 && !strncmp(t->s, "gl_", 3)) {
      const char *const *l = c->fragment ? fragment : vertex; while (*l && !tok_is(t, *l)) l++;
      if (!*l) { bad(c, "'%.*s' is not here", t->n, t->s); return; }
      put(o, "%s", *l); continue;
    }
    static const char *const same[] = {"abs", "acos", "asin", "atan", "ceil", "clamp", "cos", "cross", "degrees", "distance", "dot", "exp", "exp2", "floor", "fract", "length", "log", "log2", "max", "min", "mix", "normalize", "pow", "radians", "reflect", "sign", "sin", "smoothstep", "sqrt", "step", "tan", 0};
    Name *m = find(c, t);
    if (!m && call) { const char *const *l = same; while (*l && !tok_is(t, *l)) l++; if (*l) { put(o, "%s", *l); continue; } if (tok_is(t, "inversesqrt")) { put(o, "inverseSqrt"); continue; } }
    if (!m) { bad(c, "'%.*s' is not declared", t->n, t->s); return; }
    if (m->global == 1) put(o, "u.z_%s", m->name); else put(o, "z_%s", m->name);
  }
}

// ---- statements ----
static int upto(Ctx *c, const char *stop) {   // the place of `stop` at this depth
  int d = 0; for (int i = c->at; i < c->n; i++) { const Tok *t = &c->t[i]; if (t->kind == 'p') { if (!d && tok_is(t, stop)) return i; if (strchr("([{", t->s[0])) d++; else if (strchr(")]}", t->s[0])) d--; } if (d < 0) break; }
  bad(c, "'%s' expected", stop); return c->n;
}
static void statement(Ctx *c, Buf *o);
static void block(Ctx *c, Buf *o) { int names = c->count; put(o, "{\n"); if (take(c, "{")) { while (!c->bad && !is(c, "}") && T->kind) statement(c, o); want(c, "}"); } else statement(c, o); put(o, "}\n"); c->count = names; }
static void declaration(Ctx *c, Buf *o, const char *type, int constant, int global) {   // the type is read; up to ';'
  int end = upto(c, ";");
  while (!c->bad && c->at < end) {
    Tok name = *T; c->at++; int k = comma(c, c->at, end);
    if (tok_is(T, "[")) { bad(c, "an array"); return; }
    Buf v = {0}; if (c->at < k) { want(c, "="); expr(c, &v, c->at, k); }
    declare(c, &name, type, global);
    const char *how = constant ? (global ? "const" : "let") : global ? "var<private>" : "var";
    if (v.p) put(o, "%s z_%.*s: %s = %s;\n", how, name.n, name.s, type, v.p); else put(o, "%s z_%.*s: %s;\n", how, name.n, name.s, type);
    free(v.p); c->at = k < end ? k + 1 : end;
  }
  c->at = end + 1;
}
static void statement(Ctx *c, Buf *o) {
  if (take(c, ";")) return;
  if (is(c, "{")) { block(c, o); return; }
  if (take(c, "if")) {
    int e = close_of(c, c->at, c->n); want(c, "("); put(o, "if ("); expr(c, o, c->at, e); put(o, ") "); c->at = e + 1; block(c, o);
    if (take(c, "else")) { put(o, "else "); if (is(c, "if")) statement(c, o); else block(c, o); }
    return;
  }
  if (take(c, "return")) { int e = upto(c, ";"); put(o, "return "); expr(c, o, c->at, e); put(o, ";\n"); c->at = e + 1; return; }
  if (take(c, "discard")) { want(c, ";"); put(o, "discard;\n"); return; }
  if (is(c, "for") || is(c, "while") || is(c, "do")) { bad(c, "a loop"); return; }
  int constant = take(c, "const"); const char *ty = type_of(T);
  if (ty && !tok_is(T + 1, "(")) { c->at++; declaration(c, o, ty, constant, 0); return; }
  // an assignment (or a call)
  int e = upto(c, ";"), a = c->at, d = 0;
  for (; a < e; a++) { const Tok *t = &c->t[a]; if (t->kind != 'p') continue; if (strchr("([", t->s[0])) d++; else if (strchr(")]", t->s[0])) d--; else if (!d && (tok_is(t, "=") || (t->n == 2 && t->s[1] == '=' && strchr("+-*/", t->s[0])))) break; }
  // (a function of the shader's own is called as it is, and may give nothing; WGSL wants a built-in one's value taken)
  if (a == e) { Name *f = is(c, "(") ? 0 : find(c, T); if (!f || strcmp(f->type, "fn")) put(o, "_ = "); expr(c, o, c->at, e); put(o, ";\n"); c->at = e + 1; return; }
  const Tok *op = &c->t[a], *last = &c->t[a - 1];
  if (last->kind == 'i' && last->n > 1 && a - c->at >= 3 && tok_is(last - 1, ".")) {   // v.xy = ...: a component at a time
    Buf target = {0}; expr(c, &target, c->at, a - 2);
    put(o, "{ let t_ = "); if (op->n == 2) { put(o, "%s", target.p ? target.p : ""); swizzle(o, last); put(o, " %c (", op->s[0]); } else put(o, "("); expr(c, o, a + 1, e); put(o, ");");
    for (int i = 0; i < last->n; i++) { Tok one = {last->s + i, 1, 'i'}; put(o, " %s", target.p ? target.p : ""); swizzle(o, &one); put(o, " = t_.%c;", "xyzw"[i & 3]); }
    put(o, " }\n"); free(target.p);
  } else { expr(c, o, c->at, a); put(o, " %.*s ", op->n, op->s); expr(c, o, a + 1, e); put(o, ";\n"); }
  c->at = e + 1;
}

// ---- a file ----
typedef struct { char name[48], type[16]; } Varying;
typedef struct { Buf body; Varying v[GLSL_VARYINGS]; int varyings; } Stage;
static void add_uniform(Ctx *c, GlslProgram *p, const Tok *name, const Tok *type) {
  static const char *const known[] = {"float", "vec2", "vec3", "vec4", "int", "sampler2D"}; int k = 0; while (k < 6 && !tok_is(type, known[k])) k++;
  if (k == 6) { bad(c, "a uniform of type %.*s", type->n, type->s); return; }
  for (int i = 0; i < p->count; i++) if (tok_is(name, p->u[i].name)) return;   // (the other stage has it too)
  if (p->count == GLSL_UNIFORMS) { bad(c, "too many uniforms"); return; }
  GlslUniform *u = &p->u[p->count++]; *u = (GlslUniform){.comps = k < 4 ? k + 1 : 1, .integer = k >= 4, .sampler = -1}; snprintf(u->name, sizeof u->name, "%.*s", name->n, name->s);
  if (k == 5) { if (p->samplers == 4) { bad(c, "more than 4 samplers"); return; } u->sampler = p->samplers++; return; }
  int align = u->comps == 1 ? 4 : u->comps == 2 ? 8 : 16; p->bytes = (p->bytes + align - 1) & -align; u->offset = p->bytes; p->bytes += 4 * u->comps;
}
static void file(Ctx *c, Stage *s, GlslProgram *p) {
  while (T->kind && !c->bad) {
    if (take(c, ";")) continue;
    if (is(c, "uniform") || is(c, "varying")) {
      int uniform = is(c, "uniform"); c->at++; const Tok *type = T; c->at++;
      do {
        const Tok *name = T; c->at++; if (is(c, "[")) { bad(c, "an array"); return; }
        if (uniform) { add_uniform(c, p, name, type); if (c->bad) return; declare(c, name, tok_is(type, "sampler2D") ? "sampler" : type_of(type), 1); }
        else { const char *ty = type_of(type); if (!ty || s->varyings == GLSL_VARYINGS) { bad(c, "a varying of type %.*s", type->n, type->s); return; } Name *m = declare(c, name, ty, 2); Varying *v = &s->v[s->varyings++]; snprintf(v->name, sizeof v->name, "%s", m->name); snprintf(v->type, sizeof v->type, "%s", ty); }
      } while (take(c, ","));
      want(c, ";"); continue;
    }
    int constant = take(c, "const"), nothing = is(c, "void"); const char *ty = type_of(T);
    if (!ty && !nothing) { bad(c, "'%.*s' where a declaration begins", T->n, T->s); return; }
    c->at++;
    if (!tok_is(T + 1, "(")) { declaration(c, &s->body, ty, constant, 3); continue; }
    Tok name = *T; Name *other = find(c, &name); if (other) { bad(c, "a second '%.*s'", name.n, name.s); return; }
    declare(c, &name, "fn", 4)->gives = nothing ? 0 : shape_of(ty); c->at += 2; int names = c->count; Buf copies = {0};
    put(&s->body, "fn z_%.*s(", name.n, name.s);
    while (!c->bad && !is(c, ")")) {
      take(c, "in"); if (is(c, "out") || is(c, "inout")) { bad(c, "an out parameter"); return; }
      if (is(c, "void")) { c->at++; continue; }
      const char *pt = type_of(T); if (!pt) { bad(c, "a parameter of type %.*s", T->n, T->s); return; } c->at++;
      put(&s->body, "a_%.*s: %s, ", T->n, T->s, pt); put(&copies, "var z_%.*s = a_%.*s;\n", T->n, T->s, T->n, T->s);   // (GLSL's parameters can be assigned to)
      declare(c, T, pt, 0); c->at++; take(c, ",");
    }
    want(c, ")"); put(&s->body, ")%s%s {\n%s", nothing ? "" : " -> ", nothing ? "" : ty, copies.p ? copies.p : ""); free(copies.p);
    want(c, "{"); while (!c->bad && !is(c, "}") && T->kind) statement(c, &s->body); want(c, "}"); put(&s->body, "}\n"); c->count = names;
  }
  Tok m = {"main", 4, 'i'}; if (!c->bad && !find(c, &m)) bad(c, "no main");
}
static int stage(const char *src, int fragment, Stage *s, GlslProgram *p, char *err, size_t cap) {
  Ctx *c = calloc(1, sizeof *c); c->err = err; c->err_cap = cap; c->fragment = fragment;
  if (read_tokens(c, src)) file(c, s, p);
  int ok = !c->bad; free(c->text); free(c); return ok;
}
int glsl_check(const char *source, char *error, size_t cap) {
  // (which stage it is does not matter here but for gl_ names: either will do)
  for (int f = 0; f < 2; f++) { Stage s = {0}; GlslProgram p = {0}; int ok = stage(source, f, &s, &p, error, cap); free(s.body.p); if (ok) { if (cap) *error = 0; return 1; } }
  return 0;
}
int glsl_link(const char *vertex, const char *fragment, GlslProgram *p) {
  memset(p, 0, sizeof *p); Stage v = {0}, f = {0}; Buf head = {0}, vs = {0}, fs = {0};
  int ok = stage(vertex, 0, &v, p, p->error, sizeof p->error) && stage(fragment, 1, &f, p, p->error, sizeof p->error);
  for (int i = 0; ok && i < f.varyings; i++) {
    int k = 0; while (k < v.varyings && strcmp(v.v[k].name, f.v[i].name)) k++;
    if (k == v.varyings || strcmp(v.v[k].type, f.v[i].type)) { snprintf(p->error, sizeof p->error, "the vertex shader does not give the varying %s", f.v[i].name); ok = 0; }
  }
  if (ok) {
    p->bytes = (p->bytes + 15) & -16;
    put(&head, "struct U { mvp: mat4x4f, modelview: mat4x4f, projection: mat4x4f, misc: vec4f, border: array<vec4f, 4>");
    for (int i = 0; i < p->count; i++) if (p->u[i].sampler < 0) { static const char *const f32s[] = {"", "f32", "vec2f", "vec3f", "vec4f"}; put(&head, ", z_%s: %s", p->u[i].name, p->u[i].integer ? "i32" : f32s[p->u[i].comps]); }
    put(&head, " }\n@group(0) @binding(0) var<uniform> u: U;\n");
    for (int i = 0; i < p->count; i++) if (p->u[i].sampler >= 0) {
      int k = p->u[i].sampler; const char *n = p->u[i].name;
      // (GL_CLAMP_TO_BORDER, which WebGPU has not: what linear filtering against a border of nothing gives)
      put(&head, "@group(0) @binding(%d) var t_%s: texture_2d<f32>;\n@group(0) @binding(%d) var s_%s: sampler;\n"
                 "fn tex_%s(at: vec2f) -> vec4f { let c = textureSampleLevel(t_%s, s_%s, at, 0.0); if (u.border[%d].z == 0.0) { return c; } let e = clamp(min(at, 1.0 - at) * u.border[%d].xy + 0.5, vec2f(0.0), vec2f(1.0)); return c * e.x * e.y; }\n", 1 + 2 * k, n, 2 + 2 * k, n, n, n, n, k, k);
    }
    put(&head, "struct V { @builtin(position) at: vec4f");
    for (int i = 0; i < v.varyings; i++) put(&head, ", @location(%d) z_%s: %s", i, v.v[i].name, v.v[i].type);
    put(&head, " }\n"); for (int i = 0; i < v.varyings; i++) put(&head, "var<private> z_%s: %s;\n", v.v[i].name, v.v[i].type);
    put(&vs, "%svar<private> gl_Vertex: vec4f;\nvar<private> gl_Color: vec4f;\nvar<private> gl_SecondaryColor: vec4f;\nvar<private> gl_Normal: vec3f;\nvar<private> gl_MultiTexCoord0: vec4f;\nvar<private> gl_Position: vec4f;\n%s", head.p, v.body.p);
    put(&vs, "struct VIn { @location(0) p: vec2f, @location(1) c: vec4f, @location(2) t: vec2f, @location(3) n: vec3f, @location(4) c2: vec3f }\n@vertex fn main(i: VIn) -> V {\n"
             "gl_Vertex = vec4f(i.p, 0.0, 1.0); gl_Color = i.c; gl_MultiTexCoord0 = vec4f(i.t, 0.0, 1.0); gl_Normal = i.n; gl_SecondaryColor = vec4f(i.c2, 1.0);\nz_main();\nvar o: V;\n"
             "o.at = vec4f(gl_Position.x, gl_Position.y * u.misc.x, (gl_Position.z + gl_Position.w) * 0.5, gl_Position.w);\n");
    for (int i = 0; i < v.varyings; i++) put(&vs, "o.z_%s = z_%s;\n", v.v[i].name, v.v[i].name);
    put(&vs, "return o;\n}\n");
    put(&fs, "%svar<private> gl_FragCoord: vec4f;\nvar<private> gl_FragColor: vec4f;\n%s@fragment fn main(i: V) -> @location(0) vec4f {\n"
             "gl_FragCoord = vec4f(i.at.x, select(i.at.y, u.misc.y - i.at.y, u.misc.x > 0.0), i.at.z, i.at.w);\n", head.p, f.body.p);
    for (int i = 0; i < f.varyings; i++) put(&fs, "z_%s = i.z_%s;\n", f.v[i].name, f.v[i].name);
    put(&fs, "z_main();\nreturn gl_FragColor;\n}\n");
    p->vs = vs.p; p->fs = fs.p;
  }
  free(v.body.p); free(f.body.p); free(head.p); return ok;
}
