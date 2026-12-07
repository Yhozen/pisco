// SPDX-License-Identifier: GPL-2.0-or-later
// What a DXBC container (shader models 4.0 to 5.1) says of its shader: RDEF's constant buffers, their variables and
// types and the resources bound, the input, output and patch constant signatures (ISGN, OSGN, PCSG and their
// ISG1, OSG1, OSG5, PSG1 forms), SHEX's or SHDR's version and a compute shader's thread group, STAT's counts and
// SFI0's required features. The layouts are the ones Wine's d3dcompiler reads (dlls/d3dcompiler_43/reflection.c).
// Plain C and nothing of the runtime: d3dreflect.c makes D3DReflect's objects of it, and tests/d3dreflect.c checks it
// on the host. Strings point into the container, which the caller keeps for as long as it uses what is read.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { const char *name; uint32_t index, reg, sysval, comp, mask, rw, stream, minprec; } DxSig;
typedef struct { const char *name; uint32_t type, ret, dim, samples, bind, count, flags, space, id; } DxBind;
typedef struct { const char *name; uint32_t start, size, flags, type; const void *deflt; uint32_t tex_start, tex_size, samp_start, samp_size; } DxVar;
typedef struct { const char *name; uint32_t nvars, size, flags, type; DxVar *vars; } DxCB;
// a type: class, base type, rows, columns, elements, members, the RDEF offset of its member table, its name (5.0 on)
typedef struct { uint32_t cls, type, rows, cols, elems, members, table; const char *name; } DxType;
typedef struct {
  const uint8_t *rdef; uint32_t rdef_size;    // the RDEF chunk's data, for types read when asked for
  uint32_t version, target, flags;            // SHEX's version token; RDEF's target and flags
  const char *creator;
  uint32_t ncb, nbind, nin, nout, npc;
  DxCB *cb; DxBind *bind; DxSig *in, *out, *pc;
  uint32_t stat[37];                          // STAT's words (zero past its size)
  uint32_t tg[3];                             // a compute shader's dcl_thread_group
  uint64_t requires;                          // SFI0
  int dxil;                                   // a DXIL part (shader model 6): no RDEF to read
} DxRefl;

static uint32_t dx_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
// a string at `off` of a chunk of `size` bytes, ending inside it; 0 if not
static const char *dx_str(const uint8_t *base, uint32_t size, uint32_t off) {
  if (off >= size || !memchr(base + off, 0, size - off)) return 0;
  return (const char *)base + off;
}
static int dx_target5(const DxRefl *r) { return (r->target & 0xFFFF) >= 0x500; }

// The type at an RDEF offset. 0 if it is not inside RDEF
static int dx_type(const DxRefl *r, uint32_t off, DxType *t) {
  uint32_t words = dx_target5(r) ? 9 : 4;
  memset(t, 0, sizeof *t);
  if (!r->rdef || off > r->rdef_size || r->rdef_size - off < 4 * words) return 0;
  const uint8_t *p = r->rdef + off; uint32_t w;
  w = dx_u32(p); t->cls = w & 0xFFFF; t->type = w >> 16;
  w = dx_u32(p + 4); t->rows = w & 0xFFFF; t->cols = w >> 16;
  w = dx_u32(p + 8); t->elems = w & 0xFFFF; t->members = w >> 16;
  t->table = dx_u32(p + 12);
  if (words == 9) { uint32_t n = dx_u32(p + 32); t->name = n ? dx_str(r->rdef, r->rdef_size, n) : 0; }
  if (t->members && (t->table > r->rdef_size || (r->rdef_size - t->table) / 12 < t->members)) t->members = 0;
  return 1;
}
// A struct's member i: its name, its type's RDEF offset, its offset in the struct
static int dx_member(const DxRefl *r, const DxType *t, uint32_t i, const char **name, uint32_t *type, uint32_t *offset) {
  if (i >= t->members) return 0;
  const uint8_t *p = r->rdef + t->table + 12 * i;
  *name = dx_str(r->rdef, r->rdef_size, dx_u32(p)); *type = dx_u32(p + 4); *offset = dx_u32(p + 8);
  return *name != 0;
}

// D3D_NAME for the outputs whose system value the signature leaves 0
static uint32_t dx_sysval(const char *n, uint32_t v) {
  if (!strcasecmp(n, "sv_depth")) return 65;
  if (!strcasecmp(n, "sv_coverage")) return 66;
  if (!strcasecmp(n, "sv_depthgreaterequal")) return 67;
  if (!strcasecmp(n, "sv_depthlessequal")) return 68;
  if (!strcasecmp(n, "sv_target")) return 64;
  return v;
}
// ISGN, OSGN, PCSG: 6 words an element (name, index, system value, component type, register, masks); OSG5 has the
// stream first (7); ISG1, OSG1, PSG1 the stream first and the minimum precision last (8)
static int dx_sig(const uint8_t *d, uint32_t size, uint32_t words, int stream_first, DxSig **out, uint32_t *count) {
  if (size < 8) return 0;
  uint32_t n = dx_u32(d);
  if ((size - 8) / (4 * words) < n) return 0;
  DxSig *s = calloc(n ? n : 1, sizeof *s);
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t *p = d + 8 + 4 * words * i; DxSig *e = &s[i];
    if (stream_first) { e->stream = dx_u32(p); p += 4; }
    e->name = dx_str(d, size, dx_u32(p));
    if (!e->name) { free(s); return 0; }
    e->index = dx_u32(p + 4); e->sysval = dx_sysval(e->name, dx_u32(p + 8)); e->comp = dx_u32(p + 12); e->reg = dx_u32(p + 16);
    uint32_t m = dx_u32(p + 20); e->mask = m & 0xFF; e->rw = m >> 8 & 0xFF;
    if (words == 8) e->minprec = dx_u32(p + 24);
  }
  free(*out); *out = s; *count = n;
  return 1;
}
static int dx_rdef(DxRefl *r, const uint8_t *d, uint32_t size) {
  if (size < 28) return 0;
  r->rdef = d; r->rdef_size = size;
  uint32_t ncb = dx_u32(d), cb_off = dx_u32(d + 4), nbind = dx_u32(d + 8), bind_off = dx_u32(d + 12);
  r->target = dx_u32(d + 16); r->flags = dx_u32(d + 20); r->creator = dx_str(d, size, dx_u32(d + 24));
  uint32_t bw = (r->target & 0xFFFF) >= 0x501 ? 10 : 8, vw = dx_target5(r) ? 10 : 6;
  if (nbind && (bind_off > size || (size - bind_off) / (4 * bw) < nbind)) return 0;
  if (ncb && (cb_off > size || (size - cb_off) / 24 < ncb)) return 0;
  r->bind = calloc(nbind ? nbind : 1, sizeof *r->bind); r->nbind = nbind;
  for (uint32_t i = 0; i < nbind; i++) {
    const uint8_t *p = d + bind_off + 4 * bw * i; DxBind *b = &r->bind[i];
    if (!(b->name = dx_str(d, size, dx_u32(p)))) return 0;
    b->type = dx_u32(p + 4); b->ret = dx_u32(p + 8); b->dim = dx_u32(p + 12); b->samples = dx_u32(p + 16);
    b->bind = dx_u32(p + 20); b->count = dx_u32(p + 24); b->flags = dx_u32(p + 28);
    if (bw == 10) { b->space = dx_u32(p + 32); b->id = dx_u32(p + 36); } else b->id = b->bind;
  }
  r->cb = calloc(ncb ? ncb : 1, sizeof *r->cb); r->ncb = ncb;
  for (uint32_t i = 0; i < ncb; i++) {
    const uint8_t *p = d + cb_off + 24 * i; DxCB *c = &r->cb[i];
    if (!(c->name = dx_str(d, size, dx_u32(p)))) return 0;
    c->nvars = dx_u32(p + 4); uint32_t voff = dx_u32(p + 8); c->size = dx_u32(p + 12); c->flags = dx_u32(p + 16); c->type = dx_u32(p + 20);
    if (c->nvars && (voff > size || (size - voff) / (4 * vw) < c->nvars)) return 0;
    c->vars = calloc(c->nvars ? c->nvars : 1, sizeof *c->vars);
    for (uint32_t k = 0; k < c->nvars; k++) {
      const uint8_t *q = d + voff + 4 * vw * k; DxVar *v = &c->vars[k];
      if (!(v->name = dx_str(d, size, dx_u32(q)))) return 0;
      v->start = dx_u32(q + 4); v->size = dx_u32(q + 8); v->flags = dx_u32(q + 12); v->type = dx_u32(q + 16);
      uint32_t def = dx_u32(q + 20); v->deflt = def && def < size && size - def >= v->size ? d + def : 0;
      if (vw == 10) { v->tex_start = dx_u32(q + 24); v->tex_size = dx_u32(q + 28); v->samp_start = dx_u32(q + 32); v->samp_size = dx_u32(q + 36); }
      else { v->tex_start = v->samp_start = 0xFFFFFFFFu; }
    }
  }
  return 1;
}
// SHEX / SHDR: the version token, and a compute shader's dcl_thread_group (opcode 0x9B: x, y, z)
static int dx_shex(DxRefl *r, const uint8_t *d, uint32_t size) {
  if (size < 8) return 0;
  r->version = dx_u32(d);
  if ((r->version >> 16) != 5) return 1;
  uint32_t words = dx_u32(d + 4); if (words > size / 4) words = size / 4;
  for (uint32_t at = 2; at < words;) {
    uint32_t tok = dx_u32(d + 4 * at), len = tok >> 24 & 0x1F;
    if (!len) { if (at + 1 >= words) break; len = dx_u32(d + 4 * (at + 1)); }
    if (!len || len > words - at) break;
    if ((tok & 0xFF) == 0x9B && len == 4) { r->tg[0] = dx_u32(d + 4 * at + 4); r->tg[1] = dx_u32(d + 4 * at + 8); r->tg[2] = dx_u32(d + 4 * at + 12); }
    at += len;
  }
  return 1;
}
static void dx_free(DxRefl *r) {
  for (uint32_t i = 0; r->cb && i < r->ncb; i++) free(r->cb[i].vars);
  free(r->cb); free(r->bind); free(r->in); free(r->out); free(r->pc);
  memset(r, 0, sizeof *r);
}
// 0 when read; -1 when the container is not one (its size, a chunk outside it, a part that does not parse)
static int dx_parse(DxRefl *r, const uint8_t *b, size_t n) {
  memset(r, 0, sizeof *r);
  if (n < 32 || memcmp(b, "DXBC", 4) || dx_u32(b + 24) != n) return -1;
  uint32_t count = dx_u32(b + 28);
  if ((n - 32) / 4 < count) return -1;
  for (uint32_t i = 0; i < count; i++) {
    uint32_t off = dx_u32(b + 32 + 4 * i);
    if (off > n - 8 || dx_u32(b + off + 4) > n - 8 - off) { dx_free(r); return -1; }
    const uint8_t *d = b + off + 8; uint32_t size = dx_u32(b + off + 4); int ok = 1;
    char tag[5] = {0}; memcpy(tag, b + off, 4);
    if (!strcmp(tag, "RDEF")) ok = dx_rdef(r, d, size);
    else if (!strcmp(tag, "ISGN")) ok = dx_sig(d, size, 6, 0, &r->in, &r->nin);
    else if (!strcmp(tag, "ISG1")) ok = dx_sig(d, size, 8, 1, &r->in, &r->nin);
    else if (!strcmp(tag, "OSGN")) ok = dx_sig(d, size, 6, 0, &r->out, &r->nout);
    else if (!strcmp(tag, "OSG5")) ok = dx_sig(d, size, 7, 1, &r->out, &r->nout);
    else if (!strcmp(tag, "OSG1")) ok = dx_sig(d, size, 8, 1, &r->out, &r->nout);
    else if (!strcmp(tag, "PCSG")) ok = dx_sig(d, size, 6, 0, &r->pc, &r->npc);
    else if (!strcmp(tag, "PSG1")) ok = dx_sig(d, size, 8, 1, &r->pc, &r->npc);
    else if (!strcmp(tag, "SHEX") || !strcmp(tag, "SHDR")) ok = dx_shex(r, d, size);
    else if (!strcmp(tag, "STAT")) memcpy(r->stat, d, size < sizeof r->stat ? size & ~3u : sizeof r->stat);
    else if (!strcmp(tag, "SFI0") && size >= 8) memcpy(&r->requires, d, 8);
    else if (!strcmp(tag, "DXIL")) r->dxil = 1;
    if (!ok) { dx_free(r); return -1; }
  }
  return 0;
}
