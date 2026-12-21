// SPDX-License-Identifier: GPL-2.0-or-later
// ARB vertex and fragment programs written out as WGSL (gl_arb.h). Nothing here knows the runtime: the file is also
// compiled natively for tests/gfx/gl-arb.sh, which validates what it writes with naga.
//
// The language is the one of the two extensions' specifications (ARB_vertex_program 2.14.5, ARB_fragment_program
// 3.11.5: the instructions and what each computes), written from those descriptions. A statement becomes one WGSL
// statement: every register is a vec4f, an operand is the register with its swizzle and sign, a result is written
// through the destination's mask. Not translated (the program is then refused, with the place): program matrices,
// state other than matrices, 1D and 3D textures. A point's size is dropped (a point is a pixel).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_arb.h"
#include "gl_ffp.h"

typedef struct { char *p; size_t n, cap; int full; } Text;
static void put(Text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Text *t, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  int n = vsnprintf(t->p + t->n, t->cap - t->n, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= t->cap - t->n) { t->full = 1; t->n = t->cap - 1; } else t->n += (size_t)n;
}

enum { EXPR = 96, SYMS = 192, POOL = 512, CONSTANTS = 256 };
#define AT(member) ((int)(offsetof(GlUniforms, member) / 16))   // a member's place in the block, as `h` has it
enum { S_TEMP, S_PARAM, S_ATTRIB, S_OUTPUT, S_ADDRESS };
typedef struct { char name[48]; int kind, count, first, alias, addressed; char e[EXPR]; } Sym;   // an array: `count` expressions from pool[first]; alias: 1 + the register an ALIAS names
typedef struct { int kind; const char *s; int n; double num; } Tok;            // 0 the end, 'i' a name, 'n' a number, 'R' "..", or the character
typedef struct {
  const char *s, *end, *at;
  GlArbProgram *p; Text body;
  Sym *syms; int nsyms;
  char (*pool)[EXPR]; int npool;
  char (*constants)[EXPR]; int nconstants;
  int failed, fog, uses_depth, uses_position, uses_lit;   // fog: GL_FOG_*, an option's
} Ctx;

static void fail(Ctx *c, const char *where, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void fail(Ctx *c, const char *where, const char *fmt, ...) {
  if (c->failed) return;
  c->failed = 1; c->p->error_at = (int)((where ? where : c->at) - c->s);
  va_list ap; va_start(ap, fmt); vsnprintf(c->p->error, sizeof c->p->error, fmt, ap); va_end(ap);
}

// ---- tokens ----
static int name_start(int ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '$'; }
static int digit(int ch) { return ch >= '0' && ch <= '9'; }
static void blank(Ctx *c) {
  for (;;) {
    while (c->at < c->end && (*c->at == ' ' || *c->at == '\t' || *c->at == '\r' || *c->at == '\n')) c->at++;
    if (c->at < c->end && *c->at == '#') { while (c->at < c->end && *c->at != '\n') c->at++; continue; }
    return;
  }
}
static Tok next(Ctx *c) {
  Tok t = {0, c->at, 0, 0};
  if (c->failed) return t;
  blank(c); t.s = c->at;
  if (c->at >= c->end) return t;
  int ch = (unsigned char)*c->at;
  if (name_start(ch)) { while (c->at < c->end && (name_start((unsigned char)*c->at) || digit((unsigned char)*c->at))) c->at++; t.kind = 'i'; }
  else if (digit(ch) || (ch == '.' && c->at + 1 < c->end && digit((unsigned char)c->at[1]))) {
    while (c->at < c->end && digit((unsigned char)*c->at)) c->at++;
    if (c->at < c->end && *c->at == '.' && !(c->at + 1 < c->end && c->at[1] == '.')) { c->at++; while (c->at < c->end && digit((unsigned char)*c->at)) c->at++; }
    if (c->at < c->end && (*c->at == 'e' || *c->at == 'E')) {
      const char *q = c->at + 1; if (q < c->end && (*q == '+' || *q == '-')) q++;
      if (q < c->end && digit((unsigned char)*q)) { while (q < c->end && digit((unsigned char)*q)) q++; c->at = q; }
    }
    char b[64]; size_t n = (size_t)(c->at - t.s); if (n >= sizeof b) n = sizeof b - 1; memcpy(b, t.s, n); b[n] = 0;
    t.kind = 'n'; t.num = strtod(b, 0);
  }
  else if (ch == '.' && c->at + 1 < c->end && c->at[1] == '.') { c->at += 2; t.kind = 'R'; }
  else { c->at++; t.kind = ch; }
  t.n = (int)(c->at - t.s);
  return t;
}
static Tok peek(Ctx *c) { const char *at = c->at; Tok t = next(c); c->at = at; return t; }
static int is(Tok t, const char *name) { return t.kind == 'i' && strlen(name) == (size_t)t.n && !memcmp(t.s, name, (size_t)t.n); }
static int accept(Ctx *c, int kind) { const char *at = c->at; Tok t = next(c); if (t.kind == kind) return 1; c->at = at; return 0; }
static void expect(Ctx *c, int kind) { Tok t = next(c); if (t.kind != kind) fail(c, t.s, "'%c' expected", kind); }
// ". name" when it is next
static int dot(Ctx *c, const char *name) { const char *at = c->at; Tok t = next(c); if (t.kind == '.') { t = next(c); if (is(t, name)) return 1; } c->at = at; return 0; }
// a whole number: an index, a size (none is near 9999)
static int integer(Ctx *c) { Tok t = next(c); if (t.kind != 'n' || t.num > 9999 || t.num != (int)t.num) { fail(c, t.s, "a number expected"); return 0; } return (int)t.num; }
// "[ n ]", or -1 when there is none
static int index_opt(Ctx *c) {
  if (!accept(c, '[')) return -1;
  int i = integer(c); expect(c, ']'); return i;
}
static int index_of(Ctx *c) { int i = index_opt(c); if (i < 0) { fail(c, 0, "'[' expected"); return 0; } return i; }

// ---- names ----
static Sym *find(Ctx *c, Tok t) {   // (an ALIAS: the register it names)
  for (int i = c->nsyms - 1; i >= 0; i--) if (is(t, c->syms[i].name)) { Sym *s = &c->syms[i]; return s->alias ? &c->syms[s->alias - 1] : s; }
  return 0;
}
static Sym *declare(Ctx *c, Tok t, int kind) {
  if (t.kind != 'i') { fail(c, t.s, "a name expected"); return 0; }
  if (find(c, t)) { fail(c, t.s, "%.*s is declared twice", t.n, t.s); return 0; }
  if (c->nsyms == SYMS || t.n >= (int)sizeof c->syms[0].name) { fail(c, t.s, "too many names, or one too long"); return 0; }
  Sym *s = &c->syms[c->nsyms++]; memset(s, 0, sizeof *s);
  memcpy(s->name, t.s, (size_t)t.n); s->kind = kind;
  return s;
}
// A register in WGSL is its number after a letter (r a temporary, p an array, adr an address): a program's names may
// have a $, or be WGSL's words
static int number_of(const Ctx *c, const Sym *s) { return (int)(s - c->syms); }

// ---- the uniform block's slots ----
static const char *slot(Ctx *c, int kind, int matrix, int transform, int row, int index, char *e) {
  GlArbProgram *p = c->p; GlArbSlot s = {(uint8_t)kind, (uint8_t)matrix, (uint8_t)transform, (uint8_t)row, (uint32_t)index};
  uint32_t i = 0, most = p->stage == GL_ARB_VERTEX ? GL_ARB_VERTEX_SLOTS : GL_ARB_FRAGMENT_SLOTS;
  for (; i < p->slot_count; i++) if (!memcmp(&p->slots[i], &s, sizeof s)) break;
  if (i == p->slot_count) {
    if (i == most) { fail(c, 0, "the program reads more than %u parameters", most); i = 0; }
    else p->slots[p->slot_count++] = s;
  }
  snprintf(e, EXPR, "u.%c[%u]", p->stage == GL_ARB_VERTEX ? 'v' : 'f', i);
  return e;
}

// ---- bindings: vertex.*, fragment.*, program.*, state.matrix.* ----
// Writes the expressions the binding names into out (one, or several for a range or a whole matrix) and returns how many
static int binding(Ctx *c, Tok first, char (*out)[EXPR], int cap) {
  GlArbProgram *p = c->p;
  if (is(first, "vertex") && p->stage == GL_ARB_VERTEX) {
    expect(c, '.'); Tok f = next(c); int a = -1;
    if (is(f, "position")) a = 0;
    else if (is(f, "normal")) a = 2;
    else if (is(f, "color")) { a = dot(c, "secondary") ? 4 : 3; if (a == 3) dot(c, "primary"); }
    else if (is(f, "fogcoord")) a = 5;
    else if (is(f, "texcoord")) { int n = index_opt(c); a = 8 + (n < 0 ? 0 : n); }
    else if (is(f, "attrib")) a = index_of(c);
    if (a < 0 || a > 15) { fail(c, f.s, "vertex.%.*s is not an attribute", f.n, f.s); return 0; }
    p->attribs |= 1u << a; snprintf(out[0], EXPR, "a.a%d", a); return 1;
  }
  if (is(first, "fragment") && p->stage == GL_ARB_FRAGMENT) {
    expect(c, '.'); Tok f = next(c);
    int a = 0;
    if (is(f, "color")) {
      if (dot(c, "secondary")) { a = GL_ARB_SECONDARY; snprintf(out[0], EXPR, "vec4f(0.0, 0.0, 0.0, 1.0)"); }   // (opengl32.c says so when a vertex program wrote one)
      else { a = GL_ARB_COLOR; dot(c, "primary"); snprintf(out[0], EXPR, "v.color"); }
    }
    else if (is(f, "texcoord")) { int n = index_opt(c); if (n >= GL_ARB_UNITS) { fail(c, f.s, "texture coordinates %d", n); return 0; } if (n < 0) n = 0; a = GL_ARB_TEXCOORD + n; snprintf(out[0], EXPR, "v.tex%d", n); }
    else if (is(f, "fogcoord")) { a = GL_ARB_FOGCOORD; snprintf(out[0], EXPR, "vec4f(-v.eye.z / v.eye.w, 0.0, 0.0, 1.0)"); }
    else if (is(f, "position")) { c->uses_position = 1; snprintf(out[0], EXPR, "fp"); }
    else { fail(c, f.s, "fragment.%.*s is not an attribute", f.n, f.s); return 0; }
    p->attribs |= 1u << a; return 1;
  }
  if (is(first, "program")) {
    expect(c, '.'); Tok f = next(c); int kind = is(f, "env") ? GL_ARB_SLOT_ENV : is(f, "local") ? GL_ARB_SLOT_LOCAL : -1;
    if (kind < 0) { fail(c, f.s, "program.%.*s", f.n, f.s); return 0; }
    expect(c, '['); Tok a = peek(c); int lo = integer(c), hi = accept(c, 'R') ? integer(c) : lo, most = kind == GL_ARB_SLOT_ENV ? GL_ARB_ENV_PARAMS : GL_ARB_LOCAL_PARAMS;
    expect(c, ']');
    if (hi < lo || hi - lo >= cap) { fail(c, a.s, "a range of %d parameters", hi - lo + 1); return 0; }
    if (hi >= most) { fail(c, a.s, "program.%.*s has %d parameters", f.n, f.s, most); return 0; }
    for (int i = lo; i <= hi; i++) slot(c, kind, 0, 0, 0, i, out[i - lo]);
    return hi - lo + 1;
  }
  if (is(first, "state")) {
    expect(c, '.'); Tok f = next(c);
    if (!is(f, "matrix")) { fail(c, f.s, "state.%.*s is not translated", f.n, f.s); return 0; }
    expect(c, '.'); Tok m = next(c); int matrix = -1, n;
    if (is(m, "mvp")) matrix = GL_ARB_M_MVP;
    else if (is(m, "modelview")) { n = index_opt(c); if (n > 0) { fail(c, m.s, "modelview matrix %d", n); return 0; } matrix = GL_ARB_M_MODELVIEW; }
    else if (is(m, "projection")) matrix = GL_ARB_M_PROJECTION;
    else if (is(m, "texture")) { n = index_opt(c); if (n >= GL_ARB_UNITS) { fail(c, m.s, "texture matrix %d", n); return 0; } matrix = GL_ARB_M_TEXTURE + (n < 0 ? 0 : n); }
    else { fail(c, m.s, "state.matrix.%.*s is not translated", m.n, m.s); return 0; }
    int transform = dot(c, "inverse") ? GL_ARB_T_INVERSE : dot(c, "transpose") ? GL_ARB_T_TRANSPOSE : dot(c, "invtrans") ? GL_ARB_T_INVTRANS : GL_ARB_T_NONE;
    int lo = 0, hi = 3;
    if (dot(c, "row")) {
      expect(c, '['); lo = integer(c); hi = accept(c, 'R') ? integer(c) : lo; expect(c, ']');
    }
    if (lo < 0 || hi > 3 || hi < lo || hi - lo >= cap) { fail(c, m.s, "rows %d to %d of a matrix", lo, hi); return 0; }
    for (int i = lo; i <= hi; i++) slot(c, GL_ARB_SLOT_MATRIX, matrix, transform, i, 0, out[i - lo]);
    return hi - lo + 1;
  }
  fail(c, first.s, "%.*s is not declared", first.n, first.s);
  return 0;
}
static int sign(Ctx *c) { if (accept(c, '-')) return 1; accept(c, '+'); return 0; }   // a sign when it is next: 1 for -
// a number as WGSL writes one (it refuses what an f32 does not hold)
static void number(char *b, size_t cap, double v) {
  const double most = 3.4028234e38;
  snprintf(b, cap, "%.9g", v > most ? most : v < -most ? -most : v);
  if (!strpbrk(b, ".eE")) { size_t n = strlen(b); if (n + 2 < cap) { b[n] = '.'; b[n + 1] = '0'; b[n + 2] = 0; } }
}
// "{ a [, b [, c [, d]]] }" after its brace, or a single signed number: a constant vector, k and its number. The
// stage has it as a `let`: WGSL works out what is written of constants alone ahead, and refuses 1 / 0
static void constant(Ctx *c, int braces, char *e) {
  double v[4] = {0, 0, 0, 1}; int n = 0;
  do {
    int neg = sign(c);
    Tok t = next(c); if (t.kind != 'n' || n == 4) { fail(c, t.s, "a number expected"); return; }
    v[n++] = neg ? -t.num : t.num;
  } while (braces && accept(c, ','));
  if (braces) expect(c, '}');
  char b[4][20], k[EXPR]; int i = 0;
  if (!braces) v[1] = v[2] = v[3] = v[0];
  for (; i < 4; i++) number(b[i], sizeof b[i], v[i]);
  snprintf(k, sizeof k, "vec4f(%s, %s, %s, %s)", b[0], b[1], b[2], b[3]);
  for (i = 0; i < c->nconstants && strcmp(c->constants[i], k); i++) {}
  if (i == CONSTANTS) { fail(c, 0, "more than %d constants", CONSTANTS); return; }
  if (i == c->nconstants) memcpy(c->constants[c->nconstants++], k, sizeof k);
  snprintf(e, EXPR, "k%d", i);
}

// ---- operands ----
static int component(int ch) { const char *x = "xyzw", *r = "rgba", *q = strchr(x, ch); if (q) return (int)(q - x); q = strchr(r, ch); return q ? (int)(q - r) : -1; }
// ".xyzw" (or rgba) when it is next: 1 or 4 components for a source, any in order for a mask
static int swizzle(Ctx *c, char *out, int mask) {
  const char *at = c->at; Tok t = next(c); int last = -1, bad = 0;
  out[0] = 0;
  if (t.kind != '.') { c->at = at; return 0; }
  t = next(c);
  if (t.kind != 'i' || t.n > 4) { fail(c, t.s, "a swizzle expected"); return 0; }
  for (int i = 0; i < t.n; i++) { int k = component(t.s[i]); bad |= k < 0 || (mask && k <= last); out[i] = "xyzw"[k & 3]; last = k; }
  out[t.n] = 0;
  if (bad) fail(c, t.s, "a swizzle expected");
  else if (!mask && t.n != 1 && t.n != 4) fail(c, t.s, "a swizzle of 1 or 4 components expected");
  return t.n;
}
// a register that is read, as a vec4f expression
static void source(Ctx *c, char *e) {
  Tok t = next(c); Sym *s = t.kind == 'i' ? find(c, t) : 0;
  e[0] = 0;
  if (t.kind == 'n') { c->at = t.s; constant(c, 0, e); }
  else if (t.kind == '{') constant(c, 1, e);
  else if (t.kind != 'i') fail(c, t.s, "an operand expected");
  else if (!s) { char one[1][EXPR]; if (binding(c, t, one, 1) == 1) memcpy(e, one[0], EXPR); }
  else if (s->kind == S_TEMP) snprintf(e, EXPR, "r%d", number_of(c, s));
  else if ((s->kind == S_PARAM && !s->count) || s->kind == S_ATTRIB) memcpy(e, s->e, EXPR);
  else if (s->kind == S_PARAM) {   // an array: [n], or [address.x +- n]
    expect(c, '['); Tok i = peek(c);
    if (i.kind == 'n') { int n = integer(c); if (n >= s->count) fail(c, i.s, "%s has %d elements", s->name, s->count); else memcpy(e, c->pool[s->first + n], EXPR); }
    else {
      next(c); Sym *a = i.kind == 'i' ? find(c, i) : 0; char sw[8];
      if (!a || a->kind != S_ADDRESS) { fail(c, i.s, "an address register expected"); return; }
      swizzle(c, sw, 0);
      int off = accept(c, '+') ? integer(c) : accept(c, '-') ? -integer(c) : 0;
      snprintf(e, EXPR, "p%d[clamp(adr%d + (%d), 0, %d)]", number_of(c, s), number_of(c, a), off, s->count - 1);
      s->addressed = 1;   // (it is written out as an array)
    }
    expect(c, ']');
  }
  else fail(c, t.s, "%s cannot be read", s->name);
}
// an operand: [-] register [. swizzle], as a vec4f expression
static void operand(Ctx *c, char *out, size_t cap) {
  char e[EXPR], sw[8]; int neg = sign(c); source(c, e); int n = swizzle(c, sw, 0);
  if (n == 1) { sw[1] = sw[2] = sw[3] = sw[0]; sw[4] = 0; }
  snprintf(out, cap, "%s%s%s%s%s", neg ? "(-" : "", e, n ? "." : "", sw, neg ? ")" : "");
}
// a destination: a register and its mask
typedef struct { char e[EXPR], mask[8]; } Dst;
static void destination(Ctx *c, Dst *d) {
  Tok t = next(c); Sym *s = t.kind == 'i' ? find(c, t) : 0;
  d->e[0] = 0;
  if (s && s->kind == S_TEMP) snprintf(d->e, sizeof d->e, "r%d", number_of(c, s));
  else if (s && s->kind == S_OUTPUT) snprintf(d->e, sizeof d->e, "%s", s->e);
  else if (is(t, "result")) {
    expect(c, '.'); Tok f = next(c);
    if (c->p->stage == GL_ARB_VERTEX) {
      if (is(f, "position")) snprintf(d->e, sizeof d->e, "o.position");
      else if (is(f, "color")) {   // (a back colour is for GL_VERTEX_PROGRAM_TWO_SIDE_ARB, which is not done: the front one is drawn)
        int back = !dot(c, "front") && dot(c, "back"), second = dot(c, "secondary"); if (!second) dot(c, "primary");
        snprintf(d->e, sizeof d->e, "%s", back || second ? "sink" : "o.color"); if (!back) c->p->results |= 1u << (second ? GL_ARB_SECONDARY : GL_ARB_COLOR);
      }
      else if (is(f, "fogcoord")) { c->p->results |= 1u << GL_ARB_FOGCOORD; snprintf(d->e, sizeof d->e, "fog"); }
      else if (is(f, "pointsize")) snprintf(d->e, sizeof d->e, "sink");
      else if (is(f, "texcoord")) { int n = index_opt(c); if (n >= GL_ARB_UNITS) fail(c, f.s, "texture coordinates %d", n); else snprintf(d->e, sizeof d->e, "o.tex%d", n < 0 ? 0 : n); }
      else fail(c, f.s, "result.%.*s is not a result", f.n, f.s);
    } else {
      if (is(f, "color")) snprintf(d->e, sizeof d->e, "oc");
      else if (is(f, "depth")) { c->uses_depth = 1; snprintf(d->e, sizeof d->e, "od"); }
      else fail(c, f.s, "result.%.*s is not a result", f.n, f.s);
    }
  }
  else fail(c, t.s, "a destination expected");
  if (swizzle(c, d->mask, 1) == 4) d->mask[0] = 0;
}
static void assign(Ctx *c, const Dst *d, int sat, const char *value) {
  char v[1024];
  if (sat) snprintf(v, sizeof v, "clamp(%s, vec4f(0.0), vec4f(1.0))", value); else snprintf(v, sizeof v, "%s", value);
  if (!d->mask[0]) { put(&c->body, "  %s = %s;\n", d->e, v); return; }
  put(&c->body, "  { let r = %s;", v);
  for (const char *m = d->mask; *m; m++) put(&c->body, " %s.%c = r.%c;", d->e, *m, *m);
  put(&c->body, " }\n");
}

// ---- statements ----
typedef struct { const char *name; int operands, stages; const char *wgsl; } Op;   // stages: 1 vertex, 2 fragment, 3 both; %1 %2 %3 the operands
static const Op ops[] = {
  {"ABS", 1, 3, "abs(%1)"}, {"ADD", 2, 3, "(%1 + %2)"}, {"DP3", 2, 3, "vec4f(dot(%1.xyz, %2.xyz))"}, {"DP4", 2, 3, "vec4f(dot(%1, %2))"},
  {"DPH", 2, 3, "vec4f(dot(%1.xyz, %2.xyz) + %2.w)"}, {"DST", 2, 3, "vec4f(1.0, %1.y * %2.y, %1.z, %2.w)"}, {"EX2", 1, 3, "vec4f(exp2(%1.x))"},
  {"EXP", 1, 1, "vec4f(exp2(floor(%1.x)), fract(%1.x), exp2(%1.x), 1.0)"}, {"FLR", 1, 3, "floor(%1)"}, {"FRC", 1, 3, "fract(%1)"},
  {"LG2", 1, 3, "vec4f(log2(%1.x))"}, {"LIT", 1, 3, "lit(%1)"},
  {"LOG", 1, 1, "vec4f(floor(log2(abs(%1.x))), abs(%1.x) / exp2(floor(log2(abs(%1.x)))), log2(abs(%1.x)), 1.0)"},
  {"MAD", 3, 3, "(%1 * %2 + %3)"}, {"MAX", 2, 3, "max(%1, %2)"}, {"MIN", 2, 3, "min(%1, %2)"}, {"MOV", 1, 3, "%1"}, {"MUL", 2, 3, "(%1 * %2)"},
  {"POW", 2, 3, "vec4f(pow(%1.x, %2.x))"}, {"RCP", 1, 3, "vec4f(1.0 / %1.x)"}, {"RSQ", 1, 3, "vec4f(inverseSqrt(abs(%1.x)))"},
  {"SGE", 2, 3, "select(vec4f(0.0), vec4f(1.0), %1 >= %2)"}, {"SLT", 2, 3, "select(vec4f(0.0), vec4f(1.0), %1 < %2)"}, {"SUB", 2, 3, "(%1 - %2)"},
  {"XPD", 2, 3, "vec4f(cross(%1.xyz, %2.xyz), 0.0)"},
  {"CMP", 3, 2, "select(%3, %2, %1 < vec4f(0.0))"}, {"COS", 1, 2, "vec4f(cos(%1.x))"}, {"SIN", 1, 2, "vec4f(sin(%1.x))"},
  {"SCS", 1, 2, "vec4f(cos(%1.x), sin(%1.x), 0.0, 0.0)"}, {"LRP", 3, 2, "mix(%3, %2, %1)"},
};
static void instruction(Ctx *c, Tok t) {
  char name[8] = ""; int sat = 0, n = t.n;
  if (n > 4 && !memcmp(t.s + n - 4, "_SAT", 4) && c->p->stage == GL_ARB_FRAGMENT) { sat = 1; n -= 4; }
  if (n != 3) { fail(c, t.s, "%.*s is not an instruction", t.n, t.s); return; }
  memcpy(name, t.s, 3);
  Dst d; char a[3][200], v[960];
  c->p->instructions++;
  if (!strcmp(name, "KIL") && c->p->stage == GL_ARB_FRAGMENT) { operand(c, a[0], sizeof a[0]); put(&c->body, "  if (any(%s < vec4f(0.0))) { discard; }\n", a[0]); return; }
  if (!strcmp(name, "ARL") && c->p->stage == GL_ARB_VERTEX) {
    Tok r = next(c); Sym *s = r.kind == 'i' ? find(c, r) : 0; char sw[8];
    if (!s || s->kind != S_ADDRESS) { fail(c, r.s, "an address register expected"); return; }
    swizzle(c, sw, 1); expect(c, ','); operand(c, a[0], sizeof a[0]);
    put(&c->body, "  adr%d = i32(floor(%s.x));\n", number_of(c, s), a[0]); return;
  }
  if (!strcmp(name, "SWZ")) {   // each component chosen by itself: one of the operand's, 0 or 1, with a sign
    destination(c, &d); expect(c, ','); source(c, a[0]); size_t k = (size_t)snprintf(v, sizeof v, "vec4f(");
    for (int i = 0; i < 4; i++) {
      expect(c, ','); int neg = sign(c); Tok x = next(c); int of = x.kind == 'i' && x.n == 1 ? component(x.s[0]) : -1;
      if (c->failed) return;
      if (of < 0 && !(x.kind == 'n' && (x.num == 0 || x.num == 1))) { fail(c, x.s, "0, 1 or a component expected"); return; }
      k += (size_t)snprintf(v + k, sizeof v - k, "%s%s", i ? ", " : "", neg ? "-" : "");
      k += (size_t)(of < 0 ? snprintf(v + k, sizeof v - k, "%d.0", (int)x.num) : snprintf(v + k, sizeof v - k, "%s.%c", a[0], "xyzw"[of]));
    }
    snprintf(v + k, sizeof v - k, ")"); assign(c, &d, sat, v); return;
  }
  if ((!strcmp(name, "TEX") || !strcmp(name, "TXP") || !strcmp(name, "TXB")) && c->p->stage == GL_ARB_FRAGMENT) {
    destination(c, &d); expect(c, ','); operand(c, a[0], sizeof a[0]); expect(c, ',');
    Tok x = next(c); if (!is(x, "texture")) { fail(c, x.s, "texture[n] expected"); return; }
    int unit = index_of(c); expect(c, ',');
    blank(c); Tok target = {'i', c->at, 0, 0};   // (1D, 2D, 3D, CUBE, RECT: a word that may begin with a digit)
    while (c->at < c->end && (name_start((unsigned char)*c->at) || digit((unsigned char)*c->at))) c->at++;
    target.n = (int)(c->at - target.s);
    if (c->failed) return;
    if (unit >= GL_ARB_UNITS) { fail(c, x.s, "texture unit %d", unit); return; }
    int cube = is(target, "CUBE"), flat = is(target, "2D"), rect = is(target, "RECT");
    if (!cube && !flat && !rect) { fail(c, target.s, "a %.*s texture is not translated", target.n, target.s); return; }
    if (((cube ? c->p->units_2d : c->p->units_cube) >> unit) & 1) { fail(c, x.s, "texture unit %d is read as two targets", unit); return; }
    if (cube) c->p->units_cube |= 1u << unit; else c->p->units_2d |= 1u << unit;
    char co[420], at[480];
    if (cube) snprintf(co, sizeof co, "%s.xyz", a[0]);
    else if (name[2] == 'P') snprintf(co, sizeof co, "%s.xy / %s.w", a[0], a[0]);
    else snprintf(co, sizeof co, "%s.xy", a[0]);
    if (rect) snprintf(at, sizeof at, "(%s) / vec2f(textureDimensions(t%d))", co, unit);   // (pixels, not 0 to 1)
    else snprintf(at, sizeof at, "%s", co);
    if (name[2] == 'B') snprintf(v, sizeof v, "textureSampleBias(t%d, s%d, %s, %s.w)", unit, unit, at, a[0]);
    else snprintf(v, sizeof v, "textureSample(t%d, s%d, %s)", unit, unit, at);
    assign(c, &d, sat, v); return;
  }
  const Op *op = 0;
  for (size_t i = 0; i < sizeof ops / sizeof *ops; i++) if (!strcmp(ops[i].name, name) && (ops[i].stages >> c->p->stage & 1)) op = &ops[i];
  if (!op) { fail(c, t.s, "%.*s is not an instruction of this stage, or is not translated", t.n, t.s); return; }
  destination(c, &d);
  for (int i = 0; i < op->operands; i++) { expect(c, ','); operand(c, a[i], sizeof a[i]); }
  if (c->failed) return;
  if (!strcmp(name, "LIT")) c->uses_lit = 1;
  size_t k = 0;
  for (const char *q = op->wgsl; *q && k + 200 < sizeof v; q++) {
    if (*q == '%') { q++; size_t l = strlen(a[*q - '1']); memcpy(v + k, a[*q - '1'], l); k += l; } else v[k++] = *q;
  }
  v[k] = 0;
  assign(c, &d, sat, v);
}
static void declaration(Ctx *c, Tok kw) {
  if (is(kw, "TEMP") || is(kw, "ADDRESS")) {
    do { int temp = is(kw, "TEMP"); declare(c, next(c), temp ? S_TEMP : S_ADDRESS); if (temp) c->p->temporaries++; else c->p->addresses++; } while (!c->failed && accept(c, ','));
    return;
  }
  if (is(kw, "ALIAS")) {   // another name for a register
    Tok n = next(c); expect(c, '='); Tok o = next(c); Sym *s = o.kind == 'i' ? find(c, o) : 0;
    if (!s) { fail(c, o.s, "a register expected"); return; }
    Sym *a = declare(c, n, s->kind); if (a) a->alias = 1 + number_of(c, s);
    return;
  }
  if (is(kw, "ATTRIB")) {
    Sym *s = declare(c, next(c), S_ATTRIB); expect(c, '='); Tok b = next(c); char one[1][EXPR];
    if (s && binding(c, b, one, 1) == 1) memcpy(s->e, one[0], EXPR);
    return;
  }
  if (is(kw, "OUTPUT")) {
    Sym *s = declare(c, next(c), S_OUTPUT); expect(c, '=');
    Dst d; destination(c, &d);
    if (s && !c->failed) { if (d.mask[0]) fail(c, 0, "an output with a mask"); snprintf(s->e, sizeof s->e, "%s", d.e); }
    return;
  }
  // PARAM name = value;  PARAM name[n] = { value, ... };
  Sym *s = declare(c, next(c), S_PARAM); if (!s) return;
  int array = 0, size = -1;
  if (accept(c, '[')) { array = 1; if (peek(c).kind == 'n') size = integer(c); expect(c, ']'); }
  expect(c, '=');
  if (!array) {
    Tok t = next(c);
    if (t.kind == '{') constant(c, 1, s->e);
    else if (t.kind == 'n' || t.kind == '-' || t.kind == '+') { c->at = t.s; constant(c, 0, s->e); }
    else { char one[1][EXPR]; if (binding(c, t, one, 1) == 1) memcpy(s->e, one[0], EXPR); }
    return;
  }
  expect(c, '{'); s->first = c->npool;
  do {
    if (c->npool + 4 > POOL) { fail(c, 0, "too many parameters"); return; }
    Tok t = next(c);
    if (t.kind == '{') { constant(c, 1, c->pool[c->npool]); c->npool++; }
    else if (t.kind == 'n' || t.kind == '-' || t.kind == '+') { c->at = t.s; constant(c, 0, c->pool[c->npool]); c->npool++; }
    else c->npool += binding(c, t, &c->pool[c->npool], POOL - c->npool);
  } while (!c->failed && accept(c, ','));
  expect(c, '}');
  s->count = c->npool - s->first;
  if (!c->failed && (!s->count || (size >= 0 && size != s->count))) fail(c, 0, "%s has %d elements, not %d", s->name, s->count, size);
}

static void option(Ctx *c) {
  static const char *const fog[3] = {"ARB_fog_linear", "ARB_fog_exp", "ARB_fog_exp2"};   // GL_FOG_LINEAR ...
  Tok o = next(c); int fragment = c->p->stage == GL_ARB_FRAGMENT;
  if (!fragment && is(o, "ARB_position_invariant")) { c->p->invariant = 1; return; }
  if (fragment && (is(o, "ARB_precision_hint_fastest") || is(o, "ARB_precision_hint_nicest"))) return;   // (one precision here)
  for (int i = 0; fragment && !c->fog && i < 3; i++) if (is(o, fog[i])) { c->fog = GL_FOG_LINEAR + i; return; }
  fail(c, o.s, "%.*s is not an option of this stage, or not beside another", o.n, o.s);
}

static const char *const alpha_pass[9] = {"", "false", "ca < r", "ca == r", "ca <= r", "ca > r", "ca != r", "ca >= r", "true"};
size_t gl_arb_wgsl(const char *text, size_t len, int alpha_test, int clip, GlArbProgram *p, char *out, size_t cap) {
  memset(p, 0, sizeof *p); p->error_at = -1;
  Ctx *c = calloc(1, sizeof *c); size_t body_cap = 8 * len + 4096;
  c->s = text; c->end = text + len; c->at = text; c->p = p;
  c->syms = calloc(SYMS, sizeof *c->syms); c->pool = calloc(POOL, EXPR); c->constants = calloc(CONSTANTS, EXPR);
  c->body = (Text){malloc(body_cap), 0, body_cap, 0};
  blank(c);
  if (c->end - c->at >= 10 && !memcmp(c->at, "!!ARBvp1.0", 10)) p->stage = GL_ARB_VERTEX;
  else if (c->end - c->at >= 10 && !memcmp(c->at, "!!ARBfp1.0", 10)) p->stage = GL_ARB_FRAGMENT;
  else fail(c, c->at, "the text does not begin a program");
  c->at += c->failed ? 0 : 10;
  if (alpha_test < 0 || alpha_test > 8) fail(c, c->s, "alpha test %d", alpha_test);
  int ended = 0;
  while (!c->failed) {
    Tok t = next(c);
    if (!t.kind) break;
    if (is(t, "END")) { ended = 1; break; }
    if (t.kind != 'i') { fail(c, t.s, "a statement expected"); break; }
    if (is(t, "OPTION")) option(c);
    else if (is(t, "TEMP") || is(t, "PARAM") || is(t, "ATTRIB") || is(t, "OUTPUT") || is(t, "ALIAS") || is(t, "ADDRESS")) declaration(c, t);
    else instruction(c, t);
    expect(c, ';');
  }
  if (!c->failed && !ended) fail(c, c->at, "the program does not end");
  Text t = {out, 0, cap, 0};
  if (!c->failed) {
    if (p->invariant) p->attribs |= 1;
    if (p->stage == GL_ARB_VERTEX) {
      if (!p->attribs) p->attribs = 1;
      put(&t, "struct U { h: array<vec4f, %d>, f: array<vec4f, %d>, v: array<vec4f, %u> }\n@group(0) @binding(0) var<uniform> u: U;\n",
          GL_ARB_FRAGMENT_AT, GL_ARB_FRAGMENT_SLOTS, p->slot_count ? p->slot_count : 1);
      put(&t, "struct VIn {\n"); for (int i = 0; i < 16; i++) if (p->attribs >> i & 1) put(&t, "  @location(%d) a%d: vec4f,\n", i, i);
      put(&t, "}\n%s", GL_VARYINGS_WGSL);
    } else {
      put(&t, "struct U { h: array<vec4f, %d>, f: array<vec4f, %d> }\n@group(0) @binding(0) var<uniform> u: U;\n", GL_ARB_FRAGMENT_AT, GL_ARB_FRAGMENT_SLOTS);
      for (int i = 0; i < GL_ARB_UNITS; i++) if ((p->units_2d | p->units_cube) >> i & 1)
        put(&t, "@group(0) @binding(%d) var t%d: texture_%s<f32>;\n@group(0) @binding(%d) var s%d: sampler;\n", 1 + 2 * i, i, p->units_cube >> i & 1 ? "cube" : "2d", 2 + 2 * i, i);
      put(&t, "%s", GL_VARYINGS_WGSL);
      if (c->uses_position) put(&t, "override pisco_scale: f32 = 1.0;\n");   // (the target's texels a pixel of the app's: the host gives it, docs/rendering.md)
      if (c->uses_depth) put(&t, "struct O { @location(0) color: vec4f, @builtin(frag_depth) depth: f32 }\n");
    }
    if (c->uses_lit) put(&t, "fn lit(a: vec4f) -> vec4f {\n  var s = 0.0;\n  if (a.x > 0.0) { s = select(pow(max(a.y, 0.0), clamp(a.w, -128.0, 128.0)), 1.0, a.w == 0.0); }\n  return vec4f(1.0, max(a.x, 0.0), s, 1.0);\n}\n");
    if (p->stage == GL_ARB_VERTEX) {
      put(&t, "@vertex fn main(a: VIn) -> V {\n  var o: V;\n  var sink: vec4f;\n  var fog: vec4f;\n  o.position = vec4f(0.0, 0.0, 0.0, 1.0);\n  o.color = vec4f(1.0);\n  o.eye = vec4f(0.0, 0.0, 0.0, 1.0);\n");
      for (int i = 0; i < GL_ARB_UNITS; i++) put(&t, "  o.tex%d = vec4f(0.0, 0.0, 0.0, 1.0);\n", i);
    } else {
      put(&t, "@fragment fn main(v: V) -> %s {\n  var oc = vec4f(0.0, 0.0, 0.0, 1.0);\n", c->uses_depth ? "O" : "@location(0) vec4f");
      if (c->uses_depth) put(&t, "  var od = vec4f(v.position.z);\n");
      if (c->uses_position) put(&t, "  let fp = vec4f(v.position.x / pisco_scale, u.h[%d].y - v.position.y / pisco_scale, v.position.zw);\n", AT(misc));
      if (clip) put(&t, "  if (dot(u.h[%d], v.eye) < 0.0) { discard; }\n", AT(clip));
    }
    for (int i = 0; i < c->nconstants; i++) put(&t, "  let k%d = %s;\n", i, c->constants[i]);
    for (int i = 0; i < c->nsyms; i++) {
      Sym *s = &c->syms[i];
      if (s->alias) continue;
      if (s->kind == S_TEMP) put(&t, "  var r%d: vec4f;   // %s\n", i, s->name);
      else if (s->kind == S_ADDRESS) put(&t, "  var adr%d: i32;   // %s\n", i, s->name);
      else if (s->addressed) {
        put(&t, "  var p%d = array<vec4f, %d>(", i, s->count);
        for (int k = 0; k < s->count; k++) put(&t, "%s%s", k ? ", " : "", c->pool[s->first + k]);
        put(&t, ");   // %s\n", s->name);
      }
    }
    if (p->invariant) {   // the position is the fixed-function stage's, term for term (gl_ffp.c); so is the eye's, for the clip plane
      static const char column[] = "u.h[%d] * a.a0.x + u.h[%d] * a.a0.y + u.h[%d] * a.a0.z + u.h[%d] * a.a0.w;\n";
      put(&t, "  o.position = "); put(&t, column, AT(mvp), AT(mvp) + 1, AT(mvp) + 2, AT(mvp) + 3);
      put(&t, "  o.eye = "); put(&t, column, AT(modelview), AT(modelview) + 1, AT(modelview) + 2, AT(modelview) + 3);
    }
    if (c->body.full) fail(c, c->s, "the program is too long");
    else put(&t, "%.*s", (int)c->body.n, c->body.p);
    if (p->stage == GL_ARB_VERTEX) {   // (OpenGL clamps a colour before it is interpolated)
      if (p->results >> GL_ARB_FOGCOORD & 1) put(&t, "  o.eye = vec4f(0.0, 0.0, -fog.x, 1.0);\n");
      put(&t, "  o.color = clamp(o.color, vec4f(0.0), vec4f(1.0));\n%s  return o;\n}\n", GL_POSITION_WGSL("u.h[0]"));
    } else {   // the colour is clamped before fog and the alpha test, as OpenGL has it (after them the target does it)
      if (c->fog || alpha_test) put(&t, "  oc = clamp(oc, vec4f(0.0), vec4f(1.0));\n");
      if (c->fog) {
        put(&t, "  let z = -v.eye.z / v.eye.w;\n  let g = u.h[%d];\n", AT(fog));   // (start, end, 1 / (end - start), density)
        put(&t, "  let f = clamp(%s, 0.0, 1.0);\n", c->fog == GL_FOG_LINEAR ? "(g.y - z) * g.z" : c->fog == GL_FOG_EXP ? "exp(-g.w * z)" : "exp(-(g.w * z) * (g.w * z))");
        put(&t, "  oc = vec4f(mix(u.h[%d].rgb, oc.rgb, f), oc.a);\n", AT(fog_color));
      }
      // (whole numbers, as the colour buffer would hold them: gl_ffp.c)
      if (alpha_test) put(&t, "  let r = round(u.h[%d].x * 255.0);\n  let ca = round(oc.a * 255.0);\n  if (!(%s)) { discard; }\n", AT(misc), alpha_pass[alpha_test]);
      if (c->uses_depth) put(&t, "  return O(oc, od.z);\n}\n"); else put(&t, "  return oc;\n}\n");
    }
    if (t.full) fail(c, c->s, "the stage does not fit in %zu bytes", cap);
  }
  int failed = c->failed;
  free(c->body.p); free(c->syms); free(c->pool); free(c->constants); free(c);
  if (failed) { if (cap) out[0] = 0; return 0; }
  return t.n;
}
