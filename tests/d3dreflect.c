// SPDX-License-Identifier: GPL-2.0-or-later
// tests/d3dreflect.c [file.ezShaderStage...]: D3DReflect's reading of DXBC (rt/windows-x64/dxbc_reflect.h), on the host.
//   1. a container made here, as fxc lays one out (shader model 5.0: a constant buffer of a float4, a float4x4, an
//      array of two floats and a struct of three float4 rows, a texture, a sampler; two inputs, one output; a
//      compute shader's thread group): every field read back
//   2. each ezEngine shader stage given: ezShaderCompilerHLSL made the reflection the file carries after the
//      bytecode from Microsoft's D3DReflect (Code/Engine/ShaderCompilerHLSL/ShaderCompilerHLSL.cpp, version 26.9).
//      The same steps run here on what dxbc_reflect.h reads must give the same resources (type, texture type,
//      stages, slot, array size, name), constant buffer layouts (size, each constant's name, type, elements,
//      offset), vertex inputs (semantic, format, location) and tessellation control points, byte for byte.
// Prints one line; exits 1 at the first difference.
#include <stdio.h>
#include "../rt/windows-x64/dxbc_reflect.h"

static int fails; static unsigned n_res, n_const, n_in;
#define CHECK(what, cond) do { if (!(cond)) { printf("FAIL %s: %s\n", ctx, what); fails++; return 0; } } while (0)
static const char *ctx = "";

// ---- 1. a container of our own ----
typedef struct { uint8_t b[4096]; uint32_t n; } Buf;
static uint32_t put(Buf *b, uint32_t v) { memcpy(b->b + b->n, &v, 4); b->n += 4; return b->n - 4; }
static uint32_t puts_(Buf *b, const char *s) { uint32_t at = b->n; size_t l = strlen(s) + 1; memcpy(b->b + b->n, s, l); b->n += (uint32_t)l; while (b->n & 3) b->b[b->n++] = 0; return at; }
static void set(Buf *b, uint32_t at, uint32_t v) { memcpy(b->b + at, &v, 4); }
static uint32_t chunk(Buf *c, const char *tag, const Buf *d) { uint32_t at = c->n; memcpy(c->b + c->n, tag, 4); c->n += 4; put(c, d->n); memcpy(c->b + c->n, d->b, d->n); c->n += d->n; return at; }
static void type9(Buf *r, uint32_t cls, uint32_t type, uint32_t rows, uint32_t cols, uint32_t elems, uint32_t members, uint32_t table, uint32_t name) {
  put(r, cls | type << 16); put(r, rows | cols << 16); put(r, elems | members << 16); put(r, table); put(r, 0); put(r, 0); put(r, 0); put(r, 0); put(r, name);
}
static int synthetic(void) {
  ctx = "synthetic";
  Buf r = {0};
  // header: 1 cbuffer, 3 bindings, target ps_5_0, flags, creator; then RD11's eight words
  uint32_t h_cb = 4, h_bind = 12, h_creator = 24;
  put(&r, 1); put(&r, 0); put(&r, 3); put(&r, 0); put(&r, 0xFFFF0500u); put(&r, 0x100); put(&r, 0);
  put(&r, 0x31314452u); for (int i = 0; i < 7; i++) put(&r, 0);
  uint32_t binds = r.n; set(&r, h_bind, binds);
  for (int i = 0; i < 3 * 8; i++) put(&r, 0);
  uint32_t cbs = r.n; set(&r, h_cb, cbs);
  for (int i = 0; i < 6; i++) put(&r, 0);
  uint32_t vars = r.n; for (int i = 0; i < 4 * 10; i++) put(&r, 0);
  // types: float4 (vector), float4x4 (column-major matrix), float[2] (scalar, 2 elements), a struct of r0, r1, r2
  uint32_t n_float4 = puts_(&r, "float4"), n_float4x4 = puts_(&r, "float4x4"), n_float = puts_(&r, "float"), n_t = puts_(&r, "Transform");
  uint32_t t_float4 = r.n; type9(&r, 1, 3, 1, 4, 0, 0, 0, n_float4);
  uint32_t t_mat = r.n; type9(&r, 3, 3, 4, 4, 0, 0, 0, n_float4x4);
  uint32_t t_arr = r.n; type9(&r, 0, 3, 1, 1, 2, 0, 0, n_float);
  uint32_t n_r0 = puts_(&r, "r0"), n_r1 = puts_(&r, "r1"), n_r2 = puts_(&r, "r2");
  uint32_t table = r.n; put(&r, n_r0); put(&r, t_float4); put(&r, 0); put(&r, n_r1); put(&r, t_float4); put(&r, 16); put(&r, n_r2); put(&r, t_float4); put(&r, 32);
  uint32_t t_struct = r.n; type9(&r, 5, 0, 1, 12, 0, 3, table, n_t);
  const char *vn[4] = {"Color", "World", "Weights", "Xf"}; uint32_t vt[4] = {t_float4, t_mat, t_arr, t_struct}, vs[4] = {0, 16, 80, 112}, vz[4] = {16, 64, 20, 48};
  for (int i = 0; i < 4; i++) { uint32_t at = vars + 40 * i, nm = puts_(&r, vn[i]); set(&r, at, nm); set(&r, at + 4, vs[i]); set(&r, at + 8, vz[i]); set(&r, at + 12, 2); set(&r, at + 16, vt[i]); set(&r, at + 24, 0xFFFFFFFFu); set(&r, at + 32, 0xFFFFFFFFu); }
  uint32_t n_cb = puts_(&r, "PerObject"); set(&r, cbs, n_cb); set(&r, cbs + 4, 4); set(&r, cbs + 8, vars); set(&r, cbs + 12, 160);
  const char *bn[3] = {"Diffuse_AutoSampler", "Diffuse", "PerObject"}; uint32_t bt[3] = {3, 2, 0}, bd[3] = {0, 4, 0}, bp[3] = {0, 1, 2};
  for (int i = 0; i < 3; i++) { uint32_t at = binds + 32 * i, nm = puts_(&r, bn[i]); set(&r, at, nm); set(&r, at + 4, bt[i]); set(&r, at + 8, bt[i] == 2 ? 5 : 0); set(&r, at + 12, bd[i]); set(&r, at + 16, bt[i] == 2 ? 0xFFFFFFFFu : 0); set(&r, at + 20, bp[i]); set(&r, at + 24, 1); }
  set(&r, h_creator, puts_(&r, "Microsoft (R) HLSL Shader Compiler 10.1"));
  // ISGN: POSITION (float, xyz) and TEXCOORD1 (uint, xy); OSGN: SV_Target (system value 0 in the file)
  Buf in = {0}; put(&in, 2); put(&in, 8);
  uint32_t e0 = in.n; for (int i = 0; i < 12; i++) put(&in, 0);
  uint32_t s0 = puts_(&in, "POSITION"), s1 = puts_(&in, "TEXCOORD");
  set(&in, e0, s0); set(&in, e0 + 12, 3); set(&in, e0 + 16, 0); set(&in, e0 + 20, 0x0707);
  set(&in, e0 + 24, s1); set(&in, e0 + 28, 1); set(&in, e0 + 36, 1); set(&in, e0 + 40, 1); set(&in, e0 + 44, 0x0303);
  Buf out = {0}; put(&out, 1); put(&out, 8); uint32_t o0 = out.n; for (int i = 0; i < 6; i++) put(&out, 0);
  set(&out, o0, puts_(&out, "SV_Target")); set(&out, o0 + 12, 3); set(&out, o0 + 20, 0x0F);
  // SHEX: a compute shader's version, dcl_thread_group 8, 4, 2, ret
  Buf sh = {0}; put(&sh, 0x00050050u); put(&sh, 7); put(&sh, 0x9B | 4u << 24); put(&sh, 8); put(&sh, 4); put(&sh, 2); put(&sh, 0x3E | 1u << 24);
  Buf st = {0}; for (int i = 0; i < 37; i++) put(&st, i == 0 ? 42 : i == 30 ? 3 : 0);
  Buf c = {0}; memcpy(c.b, "DXBC", 4); c.n = 24; put(&c, 0); put(&c, 5); uint32_t offs = c.n; for (int i = 0; i < 5; i++) put(&c, 0);
  set(&c, offs, chunk(&c, "RDEF", &r)); set(&c, offs + 4, chunk(&c, "ISGN", &in)); set(&c, offs + 8, chunk(&c, "OSGN", &out));
  set(&c, offs + 12, chunk(&c, "SHEX", &sh)); set(&c, offs + 16, chunk(&c, "STAT", &st)); set(&c, 24, c.n);

  DxRefl x; DxType t; const char *mn; uint32_t mt, mo;
  CHECK("parsed", dx_parse(&x, c.b, c.n) == 0);
  CHECK("version, target, flags, creator", x.version == 0x00050050u && x.target == 0xFFFF0500u && x.flags == 0x100 && x.creator && !strcmp(x.creator, "Microsoft (R) HLSL Shader Compiler 10.1"));
  CHECK("counts", x.ncb == 1 && x.nbind == 3 && x.nin == 2 && x.nout == 1 && x.npc == 0);
  CHECK("bindings", !strcmp(x.bind[0].name, "Diffuse_AutoSampler") && x.bind[0].type == 3 && x.bind[1].type == 2 && x.bind[1].dim == 4 && x.bind[1].ret == 5 && x.bind[1].bind == 1 && x.bind[2].bind == 2 && x.bind[2].count == 1 && x.bind[2].id == 2);
  CHECK("cbuffer", !strcmp(x.cb[0].name, "PerObject") && x.cb[0].nvars == 4 && x.cb[0].size == 160);
  CHECK("variables", !strcmp(x.cb[0].vars[1].name, "World") && x.cb[0].vars[1].start == 16 && x.cb[0].vars[1].size == 64 && x.cb[0].vars[1].flags == 2 && x.cb[0].vars[3].start == 112 && x.cb[0].vars[0].tex_start == 0xFFFFFFFFu);
  CHECK("float4", dx_type(&x, x.cb[0].vars[0].type, &t) && t.cls == 1 && t.type == 3 && t.rows == 1 && t.cols == 4 && t.elems == 0 && t.name && !strcmp(t.name, "float4"));
  CHECK("float4x4", dx_type(&x, x.cb[0].vars[1].type, &t) && t.cls == 3 && t.rows == 4 && t.cols == 4);
  CHECK("float[2]", dx_type(&x, x.cb[0].vars[2].type, &t) && t.cls == 0 && t.elems == 2);
  CHECK("struct", dx_type(&x, x.cb[0].vars[3].type, &t) && t.cls == 5 && t.members == 3 && !strcmp(t.name, "Transform"));
  CHECK("members", dx_member(&x, &t, 2, &mn, &mt, &mo) && !strcmp(mn, "r2") && mt == t_float4 && mo == 32 && !dx_member(&x, &t, 3, &mn, &mt, &mo));
  CHECK("inputs", !strcmp(x.in[0].name, "POSITION") && x.in[0].comp == 3 && x.in[0].mask == 7 && x.in[0].rw == 7 && !strcmp(x.in[1].name, "TEXCOORD") && x.in[1].index == 1 && x.in[1].reg == 1 && x.in[1].comp == 1 && x.in[1].mask == 3);
  CHECK("output", !strcmp(x.out[0].name, "SV_Target") && x.out[0].sysval == 64 && x.out[0].mask == 15);
  CHECK("thread group", x.tg[0] == 8 && x.tg[1] == 4 && x.tg[2] == 2);
  CHECK("STAT", x.stat[0] == 42 && x.stat[30] == 3);
  dx_free(&x);
  c.b[24]++; CHECK("a wrong size refused", dx_parse(&x, c.b, c.n) == -1); c.b[24]--;
  set(&c, offs + 4, c.n); CHECK("a chunk outside refused", dx_parse(&x, c.b, c.n) == -1);
  return 1;
}

// ---- 2. ezEngine's shader stages ----
typedef struct { const uint8_t *p, *end; } Rd;
static int rd(Rd *r, void *v, size_t n) { if ((size_t)(r->end - r->p) < n) return 0; memcpy(v, r->p, n); r->p += n; return 1; }
static int rd_str(Rd *r, char *s, size_t cap) { uint32_t n; if (!rd(r, &n, 4) || n >= cap || !rd(r, s, n)) return 0; s[n] = 0; return 1; }
// what ezShaderCompilerHLSL::GetEZFormat makes of an input's mask and component type
static int ez_format(const DxSig *s) {
  int n = 0; for (uint32_t m = s->mask + 1; m > 1; m >>= 1) n++;   // Log2i(mask + 1)
  static const int u[5] = {0, 37, 16, 5, 2}, i_[5] = {0, 38, 17, 6, 3}, f[5] = {0, 36, 15, 4, 1};   // ezGALResourceFormat: R, RG, RGB, RGBA
  if (n < 1 || n > 4) return 0;
  return s->comp == 1 ? u[n] : s->comp == 2 ? i_[n] : s->comp == 3 ? f[n] : 0;
}
static int ez_semantic(const char *name, uint32_t index) {
  static const char *const names[] = {"POSITION", "NORMAL", "TANGENT", "BITANGENT", "COLOR", "TEXCOORD", "BONEINDICES", "BONEWEIGHTS", "DATAOFFSETS"};
  static const int sem[] = {0, 1, 2, 21, 3, 11, 22, 24, 26};
  for (int i = 0; i < 9; i++) if (!strcmp(name, names[i])) return sem[i] + (i >= 4 && i <= 7 ? (int)index : 0);
  return -1;
}
static int shader_stage(const char *path) {
  ctx = path;
  FILE *f = fopen(path, "rb"); CHECK("opened", f);
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc((size_t)n); size_t got = fread(b, 1, (size_t)n, f); fclose(f);
  CHECK("read", got == (size_t)n);
  Rd r = {b, b + n}; uint8_t version, cp = 0, stage, debug; uint32_t hash, size;
  CHECK("header", rd(&r, &version, 1) && version >= 6 && rd(&r, &hash, 4) && (version < 7 || rd(&r, &cp, 1)) && rd(&r, &stage, 1) && rd(&r, &debug, 1) && rd(&r, &size, 4) && (size_t)(r.end - r.p) >= size);
  const uint8_t *code = r.p; r.p += size;
  DxRefl x; CHECK("bytecode parsed", dx_parse(&x, code, size) == 0);
  if (stage == 1) CHECK("control points", cp == x.stat[30]);
  // the resources, as ezShaderCompilerHLSL::ReflectShaderStage keeps them
  uint16_t nres; CHECK("resource count read", rd(&r, &nres, 2));
  uint32_t kept = 0;
  for (uint32_t i = 0; i < x.nbind; i++) {
    const DxBind *bd = &x.bind[i]; int rt = 0, tt = 0;
    static const int dims[11] = {0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9};   // D3D_SRV_DIMENSION: buffer 1, 1D 2, 1D array 3, 2D 4, 2D array 5, MS 6, MS array 7, 3D 8, cube 9, cube array 10
    if (bd->type == 2 || bd->type == 4) { rt = bd->type == 2 ? 4 : 8; if (bd->dim == 1) { rt = bd->type == 2 ? 6 : 9; tt = 0; } else tt = bd->dim < 11 ? dims[bd->dim] : 0; }
    else if (bd->type == 5) rt = 7; else if (bd->type == 7) rt = 11; else if (bd->type == 6) rt = 10; else if (bd->type == 8) rt = 12;
    else if (bd->type == 9 || bd->type == 10 || bd->type == 11) rt = 10; else if (bd->type == 0) rt = 2; else if (bd->type == 3) rt = 1;
    if (!rt) continue;
    char want[256]; snprintf(want, sizeof want, "%s", bd->name);
    size_t wl = strlen(want); if (rt == 1 && wl > 12 && !strcmp(want + wl - 12, "_AutoSampler")) want[wl - 12] = 0;
    uint8_t ert, ett; uint16_t estages; int16_t group, slot; uint32_t count; char name[256]; uint8_t layout;
    CHECK("resource read", kept < nres && rd(&r, &ert, 1) && rd(&r, &ett, 1) && rd(&r, &estages, 2) && rd(&r, &group, 2) && rd(&r, &slot, 2) && rd(&r, &count, 4) && rd_str(&r, name, sizeof name) && rd(&r, &layout, 1));
    kept++; n_res++;
    if (ert != rt || ett != tt || estages != 1u << stage || slot != (int16_t)bd->bind || count != bd->count || strcmp(name, want) || layout != (rt == 2)) {
      printf("FAIL %s: resource %s: ezEngine has type %u/%u, stages %u, slot %d, count %u, name %s; here %d/%d, slot %u, count %u, name %s\n", path, bd->name, ert, ett, estages, slot, count, name, rt, tt, bd->bind, bd->count, want);
      fails++; return 0;
    }
    if (rt != 2) continue;
    const DxCB *cb = 0; for (uint32_t k = 0; k < x.ncb; k++) if (!strcmp(x.cb[k].name, bd->name)) cb = &x.cb[k];
    CHECK("its constant buffer", cb);
    uint32_t total; uint16_t nconst; CHECK("layout read", rd(&r, &total, 4) && rd(&r, &nconst, 2));
    CHECK("constant buffer size", total == cb->size);
    uint32_t made = 0;
    for (uint32_t v = 0; v < cb->nvars; v++) {
      DxType t; CHECK("variable type", dx_type(&x, cb->vars[v].type, &t));
      int type = 0;   // ezShaderConstant::Type: Float1 1..4, Int1 5..8, UInt1 9..12, Mat3x3 13, Mat4x4 14, Transform 15, Bool 16, Struct 17
      if (t.cls == 0 || t.cls == 1) { if (t.type == 3) type = 1 + t.cols - 1; else if (t.type == 2) type = 5 + t.cols - 1; else if (t.type == 19) type = 9 + t.cols - 1; else if (t.type == 1 && t.cols == 1) type = 16; }
      else if (t.cls == 3) { if (t.type == 3 && t.cols == 3 && t.rows == 3) type = 13; else if (t.type == 3 && t.cols == 4 && t.rows == 4) type = 14; }
      else if (t.cls == 5) {
        type = 17; const char *m[3]; uint32_t mt, mo;
        if (cb->vars[v].size == 48 && t.members == 3 && dx_member(&x, &t, 0, &m[0], &mt, &mo) && dx_member(&x, &t, 1, &m[1], &mt, &mo) && dx_member(&x, &t, 2, &m[2], &mt, &mo)
            && !strcmp(m[0], "r0") && !strcmp(m[1], "r1") && !strcmp(m[2], "r2")) type = 15;
      }
      if (!type) continue;
      char cname[256]; uint8_t ctype, elems; uint16_t off;
      CHECK("constant read", made < nconst && rd_str(&r, cname, sizeof cname) && rd(&r, &ctype, 1) && rd(&r, &elems, 1) && rd(&r, &off, 2));
      made++; n_const++;
      if (strcmp(cname, cb->vars[v].name) || ctype != type || elems != (t.elems > 1 ? t.elems : 1) || off != (uint16_t)cb->vars[v].start) {
        printf("FAIL %s: %s.%s: ezEngine has type %u, %u elements, offset %u; here %s, %d, %u, %u\n", path, cb->name, cb->vars[v].name, ctype, elems, off, cname, type, t.elems > 1 ? t.elems : 1, cb->vars[v].start);
        fails++; return 0;
      }
    }
    CHECK("constant count", made == nconst);
  }
  CHECK("resource count", kept == nres);
  uint16_t nin; CHECK("input count read", rd(&r, &nin, 2));
  uint32_t ins = 0;
  for (uint32_t i = 0; stage == 0 && i < x.nin; i++) {
    if (!strncasecmp(x.in[i].name, "SV_", 3) && ez_semantic(x.in[i].name, 0) < 0) continue;
    uint8_t sem, fmt, loc; CHECK("input read", ins < nin && rd(&r, &sem, 1) && rd(&r, &fmt, 1) && rd(&r, &loc, 1));
    ins++; n_in++;
    if (sem != ez_semantic(x.in[i].name, x.in[i].index) || fmt != ez_format(&x.in[i]) || loc != (uint8_t)x.in[i].reg) {
      printf("FAIL %s: input %s%u: ezEngine has semantic %u, format %u, location %u; here %d, %d, %u\n", path, x.in[i].name, x.in[i].index, sem, fmt, loc, ez_semantic(x.in[i].name, x.in[i].index), ez_format(&x.in[i]), x.in[i].reg);
      fails++; return 0;
    }
  }
  CHECK("input count", ins == nin && r.p == r.end);
  dx_free(&x); free(b);
  return 1;
}

int main(int argc, char **argv) {
  synthetic();
  int stages = 0;
  for (int i = 1; i < argc; i++) if (shader_stage(argv[i])) stages++;
  if (fails) return 1;
  printf("d3dreflect: our container read back");
  if (argc > 1) printf("; %d of ezEngine's shader stages as Microsoft's D3DReflect gave them to ezEngine (%u resources, %u constants, %u vertex inputs)", stages, n_res, n_const, n_in);
  printf("\n");
  return 0;
}
