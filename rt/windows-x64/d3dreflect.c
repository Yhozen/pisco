// SPDX-License-Identifier: GPL-2.0-or-later
// d3dcompiler_47's D3DReflect: an ID3D11ShaderReflection (or ID3D12ShaderReflection, the same methods) on a DXBC
// container, read by dxbc_reflect.h. Its constant buffers, variables and types are objects of their own whose
// vtables have no IUnknown (as Direct3D's): they live as long as the reflection. An index or name that is not
// there gives a null object, whose GetDesc fails, as Direct3D's do. The descriptions are 64-bit Windows' layouts.
// A container of shader model 6 (DXIL, no RDEF) is refused: this is DXBC's reflection only.
#include "rt.h"
#include "dxbc_reflect.h"

#define S_OK 0
#define S_FALSE 1
#define E_FAIL 0x80004005u
#define E_NOINTERFACE 0x80004002u
#define E_NOTIMPL 0x80004001u
#define E_INVALIDARG 0x80070057u
#define D3DERR_INVALIDCALL 0x8876086Cu
#define MAGIC 0x52464C44u

typedef struct Refl Refl;
typedef struct { u64 vtbl; Refl *r; u32 i; } CBuf;                 // ID3D11ShaderReflectionConstantBuffer
typedef struct { u64 vtbl; Refl *r; u32 cb, v; } Var;              // ID3D11ShaderReflectionVariable
typedef struct Type { u64 vtbl; Refl *r; u32 off, member_offset; DxType t; struct Type *next; } Type;   // ID3D11ShaderReflectionType
struct Refl { u64 vtbl; u32 magic, refs; int d3d12; u8 *blob; DxRefl d; CBuf *cbs; Var **vars; Type *types; pthread_mutex_t lock; };

static u64 vt_refl, vt_cb, vt_var, vt_type;
static CBuf null_cb; static Var null_var; static Type null_type;
static void make_vtables(void) {
  static const char *const refl[] = {"QueryInterface", "AddRef", "Release", "GetDesc", "GetConstantBufferByIndex", "GetConstantBufferByName", "GetResourceBindingDesc",
    "GetInputParameterDesc", "GetOutputParameterDesc", "GetPatchConstantParameterDesc", "GetVariableByName", "GetResourceBindingDescByName", "GetMovInstructionCount",
    "GetMovcInstructionCount", "GetConversionInstructionCount", "GetBitwiseInstructionCount", "GetGSInputPrimitive", "IsSampleFrequencyShader", "GetNumInterfaceSlots",
    "GetMinFeatureLevel", "GetThreadGroupSize", "GetRequiresFlags"};
  static const char *const cb[] = {"GetDesc", "GetVariableByIndex", "GetVariableByName"};
  static const char *const var[] = {"GetDesc", "GetType", "GetBuffer", "GetInterfaceSlot"};
  static const char *const type[] = {"GetDesc", "GetMemberTypeByIndex", "GetMemberTypeByName", "GetMemberTypeName", "IsEqual", "GetSubType", "GetBaseClass",
    "GetNumInterfaces", "GetInterfaceByIndex", "IsOfType", "ImplementsInterface"};
  vt_refl = rt_com_vtable("d3dcompiler_47", "Reflect_", refl, sizeof refl / sizeof *refl);
  vt_cb = rt_com_vtable("d3dcompiler_47", "ReflectCB_", cb, sizeof cb / sizeof *cb);
  vt_var = rt_com_vtable("d3dcompiler_47", "ReflectVar_", var, sizeof var / sizeof *var);
  vt_type = rt_com_vtable("d3dcompiler_47", "ReflectType_", type, sizeof type / sizeof *type);
  null_cb.vtbl = vt_cb; null_var.vtbl = vt_var; null_type.vtbl = vt_type;
}
static void vtables(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, make_vtables); }
static Refl *refl(u64 p) { Refl *r = (Refl *)GP(p); return p && r->magic == MAGIC ? r : 0; }
// a constant buffer, variable or type: `self`, and its reflection `rf` (0 for a null object)
#define SELF(T) T *self = (T *)GP(ARG(0)); Refl *rf = self->r

// A type object: one for each RDEF type and the offset it has as a member, made when first asked for
static Type *type_of(Refl *r, u32 off, u32 member_offset) {
  pthread_mutex_lock(&r->lock);
  Type *t = r->types;
  while (t && !(t->off == off && t->member_offset == member_offset)) t = t->next;
  if (!t) {
    DxType d;
    if (dx_type(&r->d, off, &d)) { t = calloc(1, sizeof *t); t->vtbl = vt_type; t->r = r; t->off = off; t->member_offset = member_offset; t->t = d; t->next = r->types; r->types = t; }
  }
  pthread_mutex_unlock(&r->lock);
  return t ? t : &null_type;
}

static const u8 iid_unknown[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46};
static const u8 iid_reflect11[16] = {0xA1, 0x6C, 0x53, 0x8D, 0xCA, 0x0C, 0x56, 0x49, 0xA8, 0x37, 0x78, 0x69, 0x63, 0x75, 0x55, 0x84};   // 8d536ca1-0cca-4956-a837-786963755584
static const u8 iid_reflect12[16] = {0x7D, 0x79, 0x58, 0x5A, 0x2C, 0xA7, 0x8D, 0x47, 0x8B, 0xA2, 0xEF, 0xC6, 0xB0, 0xEF, 0xE8, 0x8E};   // 5a58797d-a72c-478d-8ba2-efc6b0efe88e

IMP(d3dcompiler_47, D3DReflect) { // (code, size, riid, &reflector)
  vtables();
  u64 data = ARG(0), size = ARG(1), riid = ARG(2), out = ARG(3);
  if (out) MP(out) = 0;
  if (!data || size < 32 || M32(data + 24) != size) { RET(D3DERR_INVALIDCALL); return; }
  int d3d12 = riid && !memcmp((void *)GP(riid), iid_reflect12, 16);
  if (!riid || (!d3d12 && memcmp((void *)GP(riid), iid_reflect11, 16))) { RET(E_INVALIDARG); return; }
  Refl *r = calloc(1, sizeof *r);
  r->blob = malloc(size); memcpy(r->blob, (void *)GP(data), size);
  int bad = dx_parse(&r->d, r->blob, size);
  if (bad || (r->d.dxil && !r->d.rdef)) {
    rt_log("d3dcompiler_47: D3DReflect: %s", bad ? "not a DXBC container that reads" : "a DXIL shader (shader model 6): only DXBC is reflected");
    dx_free(&r->d); free(r->blob); free(r); RET(E_FAIL); return;
  }
  r->vtbl = vt_refl; r->magic = MAGIC; r->refs = 1; r->d3d12 = d3d12; pthread_mutex_init(&r->lock, 0);
  r->cbs = calloc(r->d.ncb ? r->d.ncb : 1, sizeof *r->cbs); r->vars = calloc(r->d.ncb ? r->d.ncb : 1, sizeof *r->vars);
  for (u32 i = 0; i < r->d.ncb; i++) {
    r->cbs[i] = (CBuf){vt_cb, r, i};
    r->vars[i] = calloc(r->d.cb[i].nvars ? r->d.cb[i].nvars : 1, sizeof **r->vars);
    for (u32 v = 0; v < r->d.cb[i].nvars; v++) r->vars[i][v] = (Var){vt_var, r, i, v};
  }
  if (rt_trace) rt_log("d3dcompiler_47: D3DReflect: version %08x, %u constant buffers, %u resources, %u inputs, %u outputs", r->d.version, r->d.ncb, r->d.nbind, r->d.nin, r->d.nout);
  if (out) MP(out) = (uptr)r;
  RET(S_OK);
}

// ---- ID3D11ShaderReflection ----
IMP(d3dcompiler_47, Reflect_QueryInterface) { // IUnknown, and the interface it was made as
  Refl *r = refl(ARG(0)); u64 riid = ARG(1), out = ARG(2);
  if (!r || !out || !riid || (memcmp((void *)GP(riid), iid_unknown, 16) && memcmp((void *)GP(riid), r->d3d12 ? iid_reflect12 : iid_reflect11, 16))) {
    if (out) MP(out) = 0;
    RET(E_NOINTERFACE); return;
  }
  __atomic_add_fetch(&r->refs, 1, __ATOMIC_RELAXED); MP(out) = ARG(0); RET(S_OK);
}
IMP(d3dcompiler_47, Reflect_AddRef) { Refl *r = refl(ARG(0)); RET(r ? __atomic_add_fetch(&r->refs, 1, __ATOMIC_RELAXED) : 0); }
IMP(d3dcompiler_47, Reflect_Release) {
  Refl *r = refl(ARG(0)); if (!r) { RET(0); return; }
  u32 n = __atomic_sub_fetch(&r->refs, 1, __ATOMIC_ACQ_REL);
  if (!n) {
    for (Type *t = r->types, *next; t; t = next) { next = t->next; free(t); }
    for (u32 i = 0; i < r->d.ncb; i++) free(r->vars[i]);
    free(r->vars); free(r->cbs); dx_free(&r->d); free(r->blob); r->magic = 0; pthread_mutex_destroy(&r->lock); free(r);
  }
  RET(n);
}
// D3D11_SHADER_DESC (160 bytes): version, creator (+8), flags (+16), then 35 counts and kinds, STAT's as Wine reads them:
// ConstantBuffers, BoundResources, InputParameters, OutputParameters, InstructionCount, TempRegisterCount,
// TempArrayCount, DefCount, DclCount, the five texture instruction counts, Float, Int, Uint, StaticFlowControl,
// DynamicFlowControl, Macro, Array, Cut, Emit, GSOutputTopology, GSMaxOutputVertexCount, InputPrimitive,
// PatchConstantParameters, cGSInstanceCount, cControlPoints, HSOutputPrimitive, HSPartitioning, TessellatorDomain,
// cBarrierInstructions, cInterlockedInstructions, cTextureStoreInstructions
IMP(d3dcompiler_47, Reflect_GetDesc) {
  Refl *r = refl(ARG(0)); u64 d = ARG(1);
  if (!r || !d) { RET(E_FAIL); return; }
  const u32 *s = r->d.stat; memset((void *)GP(d), 0, 160);
  M32(d) = r->d.version; MP(d + 8) = (uptr)r->d.creator; M32(d + 16) = r->d.flags;
  const u32 f[35] = {r->d.ncb, r->d.nbind, r->d.nin, r->d.nout, s[0], s[1], s[10], s[2], s[3], s[14], s[15], s[16], s[17], s[18], s[4], s[5], s[6], s[7], s[8],
                     s[9], s[11], s[12], s[13], s[24], s[25], s[23], r->d.npc, 0, s[30], s[31], s[32], s[33], 0, 0, 0};
  for (int i = 0; i < 35; i++) M32(d + 20 + 4 * i) = f[i];
  RET(S_OK);
}
IMP(d3dcompiler_47, Reflect_GetConstantBufferByIndex) { Refl *r = refl(ARG(0)); u32 i = (u32)ARG(1); RET(r && i < r->d.ncb ? (uptr)&r->cbs[i] : (uptr)&null_cb); }
IMP(d3dcompiler_47, Reflect_GetConstantBufferByName) {
  Refl *r = refl(ARG(0)); const char *n = ARG(1) ? GSTR(ARG(1)) : 0;
  for (u32 i = 0; r && n && i < r->d.ncb; i++) if (!strcmp(r->d.cb[i].name, n)) { RET((uptr)&r->cbs[i]); return; }
  RET((uptr)&null_cb);
}
// D3D11_SHADER_INPUT_BIND_DESC (40 bytes): name, type (+8), bind point, bind count, flags, return type, dimension,
// samples; Direct3D 12's (48) adds the space and the id
static void bind_desc(Refl *r, const DxBind *b, u64 d) {
  memset((void *)GP(d), 0, r->d3d12 ? 48 : 40);
  MP(d) = (uptr)b->name; M32(d + 8) = b->type; M32(d + 12) = b->bind; M32(d + 16) = b->count; M32(d + 20) = b->flags; M32(d + 24) = b->ret; M32(d + 28) = b->dim; M32(d + 32) = b->samples;
  if (r->d3d12) { M32(d + 36) = b->space; M32(d + 40) = b->id; }
}
IMP(d3dcompiler_47, Reflect_GetResourceBindingDesc) {
  Refl *r = refl(ARG(0)); u32 i = (u32)ARG(1); u64 d = ARG(2);
  if (!r || !d || i >= r->d.nbind) { RET(E_INVALIDARG); return; }
  bind_desc(r, &r->d.bind[i], d); RET(S_OK);
}
IMP(d3dcompiler_47, Reflect_GetResourceBindingDescByName) {
  Refl *r = refl(ARG(0)); const char *n = ARG(1) ? GSTR(ARG(1)) : 0; u64 d = ARG(2);
  for (u32 i = 0; r && n && d && i < r->d.nbind; i++) if (!strcmp(r->d.bind[i].name, n)) { bind_desc(r, &r->d.bind[i], d); RET(S_OK); return; }
  RET(E_INVALIDARG);
}
// D3D11_SIGNATURE_PARAMETER_DESC (40 bytes): semantic name, index (+8), register, system value, component type, mask
// (+24), read-write mask (+25), stream (+28), minimum precision (+32)
static u32 sig_desc(const DxSig *s, u32 n, u32 i, u64 d) {
  if (!d || i >= n) return E_INVALIDARG;
  const DxSig *e = &s[i]; memset((void *)GP(d), 0, 40);
  MP(d) = (uptr)e->name; M32(d + 8) = e->index; M32(d + 12) = e->reg; M32(d + 16) = e->sysval; M32(d + 20) = e->comp;
  M8(d + 24) = (u8)e->mask; M8(d + 25) = (u8)e->rw; M32(d + 28) = e->stream; M32(d + 32) = e->minprec;
  return S_OK;
}
IMP(d3dcompiler_47, Reflect_GetInputParameterDesc) { Refl *r = refl(ARG(0)); RET(r ? sig_desc(r->d.in, r->d.nin, (u32)ARG(1), ARG(2)) : E_INVALIDARG); }
IMP(d3dcompiler_47, Reflect_GetOutputParameterDesc) { Refl *r = refl(ARG(0)); RET(r ? sig_desc(r->d.out, r->d.nout, (u32)ARG(1), ARG(2)) : E_INVALIDARG); }
IMP(d3dcompiler_47, Reflect_GetPatchConstantParameterDesc) { Refl *r = refl(ARG(0)); RET(r ? sig_desc(r->d.pc, r->d.npc, (u32)ARG(1), ARG(2)) : E_INVALIDARG); }
IMP(d3dcompiler_47, Reflect_GetVariableByName) {
  Refl *r = refl(ARG(0)); const char *n = ARG(1) ? GSTR(ARG(1)) : 0;
  for (u32 i = 0; r && n && i < r->d.ncb; i++) for (u32 v = 0; v < r->d.cb[i].nvars; v++) if (!strcmp(r->d.cb[i].vars[v].name, n)) { RET((uptr)&r->vars[i][v]); return; }
  RET((uptr)&null_var);
}
IMP(d3dcompiler_47, Reflect_GetMovInstructionCount) { Refl *r = refl(ARG(0)); RET(r ? r->d.stat[19] : 0); }
IMP(d3dcompiler_47, Reflect_GetMovcInstructionCount) { RET(0); }
IMP(d3dcompiler_47, Reflect_GetConversionInstructionCount) { Refl *r = refl(ARG(0)); RET(r ? r->d.stat[21] : 0); }
IMP(d3dcompiler_47, Reflect_GetBitwiseInstructionCount) { RET(0); }
IMP(d3dcompiler_47, Reflect_GetGSInputPrimitive) { Refl *r = refl(ARG(0)); RET(r ? r->d.stat[23] : 0); }
IMP(d3dcompiler_47, Reflect_IsSampleFrequencyShader) { RET(0); }
IMP(d3dcompiler_47, Reflect_GetNumInterfaceSlots) { RET(0); }
// (&level): the lowest D3D_FEATURE_LEVEL the shader model runs on: 11_0 for 5.x, 10_1 for 4.1, 10_0 for 4.0
IMP(d3dcompiler_47, Reflect_GetMinFeatureLevel) {
  Refl *r = refl(ARG(0)); u64 l = ARG(1);
  if (!r || !l) { RET(E_INVALIDARG); return; }
  u32 major = r->d.version >> 4 & 0xF, minor = r->d.version & 0xF;
  M32(l) = major >= 5 ? 0xB000 : minor ? 0xA100 : 0xA000; RET(S_OK);
}
// (&x, &y, &z): a compute shader's thread group, and its product; 0 for other shaders
IMP(d3dcompiler_47, Reflect_GetThreadGroupSize) {
  Refl *r = refl(ARG(0)); u32 g[3] = {0, 0, 0}; if (r) memcpy(g, r->d.tg, sizeof g);
  for (int i = 0; i < 3; i++) if (ARG(1 + i)) M32(ARG(1 + i)) = g[i];
  RET(g[0] * g[1] * g[2]);
}
IMP(d3dcompiler_47, Reflect_GetRequiresFlags) { Refl *r = refl(ARG(0)); RET(r ? r->d.requires : 0); }

// ---- ID3D11ShaderReflectionConstantBuffer ----
// D3D11_SHADER_BUFFER_DESC (24 bytes): name, type (+8), variables, size, flags
IMP(d3dcompiler_47, ReflectCB_GetDesc) {
  SELF(CBuf); u64 d = ARG(1);
  if (!rf || !d) { RET(E_FAIL); return; }
  const DxCB *b = &rf->d.cb[self->i];
  memset((void *)GP(d), 0, 24); MP(d) = (uptr)b->name; M32(d + 8) = b->type; M32(d + 12) = b->nvars; M32(d + 16) = b->size; M32(d + 20) = b->flags;
  RET(S_OK);
}
IMP(d3dcompiler_47, ReflectCB_GetVariableByIndex) { SELF(CBuf); u32 i = (u32)ARG(1); RET(rf && i < rf->d.cb[self->i].nvars ? (uptr)&rf->vars[self->i][i] : (uptr)&null_var); }
IMP(d3dcompiler_47, ReflectCB_GetVariableByName) {
  SELF(CBuf); const char *n = ARG(1) ? GSTR(ARG(1)) : 0;
  for (u32 v = 0; rf && n && v < rf->d.cb[self->i].nvars; v++) if (!strcmp(rf->d.cb[self->i].vars[v].name, n)) { RET((uptr)&rf->vars[self->i][v]); return; }
  RET((uptr)&null_var);
}

// ---- ID3D11ShaderReflectionVariable ----
// D3D11_SHADER_VARIABLE_DESC (48 bytes): name, start offset (+8), size, flags, default value (+24), start texture
// (+32), texture size, start sampler, sampler size
IMP(d3dcompiler_47, ReflectVar_GetDesc) {
  SELF(Var); u64 d = ARG(1);
  if (!rf || !d) { RET(E_FAIL); return; }
  const DxVar *v = &rf->d.cb[self->cb].vars[self->v];
  memset((void *)GP(d), 0, 48); MP(d) = (uptr)v->name; M32(d + 8) = v->start; M32(d + 12) = v->size; M32(d + 16) = v->flags; MP(d + 24) = (uptr)v->deflt;
  M32(d + 32) = v->tex_start; M32(d + 36) = v->tex_size; M32(d + 40) = v->samp_start; M32(d + 44) = v->samp_size;
  RET(S_OK);
}
IMP(d3dcompiler_47, ReflectVar_GetType) { SELF(Var); RET(rf ? (uptr)type_of(rf, rf->d.cb[self->cb].vars[self->v].type, 0) : (uptr)&null_type); }
IMP(d3dcompiler_47, ReflectVar_GetBuffer) { SELF(Var); RET(rf ? (uptr)&rf->cbs[self->cb] : (uptr)&null_cb); }
IMP(d3dcompiler_47, ReflectVar_GetInterfaceSlot) { RET(0); }

// ---- ID3D11ShaderReflectionType ----
// D3D11_SHADER_TYPE_DESC (40 bytes): class, type, rows, columns, elements, members, offset (in the struct it is a
// member of), name (+32)
IMP(d3dcompiler_47, ReflectType_GetDesc) {
  SELF(Type); u64 d = ARG(1);
  if (!rf || !d) { RET(E_FAIL); return; }
  const DxType *t = &self->t;
  memset((void *)GP(d), 0, 40);
  M32(d) = t->cls; M32(d + 4) = t->type; M32(d + 8) = t->rows; M32(d + 12) = t->cols; M32(d + 16) = t->elems; M32(d + 20) = t->members; M32(d + 24) = self->member_offset;
  MP(d + 32) = (uptr)t->name;
  RET(S_OK);
}
IMP(d3dcompiler_47, ReflectType_GetMemberTypeByIndex) {
  SELF(Type); const char *n; u32 type, off;
  RET(rf && dx_member(&rf->d, &self->t, (u32)ARG(1), &n, &type, &off) ? (uptr)type_of(rf, type, off) : (uptr)&null_type);
}
IMP(d3dcompiler_47, ReflectType_GetMemberTypeByName) {
  SELF(Type); const char *want = ARG(1) ? GSTR(ARG(1)) : 0, *n; u32 type, off;
  for (u32 i = 0; rf && want && i < self->t.members; i++) if (dx_member(&rf->d, &self->t, i, &n, &type, &off) && !strcmp(n, want)) { RET((uptr)type_of(rf, type, off)); return; }
  RET((uptr)&null_type);
}
IMP(d3dcompiler_47, ReflectType_GetMemberTypeName) { // the member's name; 0 past the last; "$Invalid" for the null type
  SELF(Type); const char *n; u32 type, off;
  if (!rf) { static const char invalid[] = "$Invalid"; RET((uptr)invalid); return; }
  RET(dx_member(&rf->d, &self->t, (u32)ARG(1), &n, &type, &off) ? (uptr)n : 0);
}
IMP(d3dcompiler_47, ReflectType_IsEqual) {
  SELF(Type); Type *o = ARG(1) ? (Type *)GP(ARG(1)) : 0;
  if (!rf || !o || !o->r) { RET(E_INVALIDARG); return; }
  RET(o->r == rf && o->off == self->off ? S_OK : S_FALSE);
}
IMP(d3dcompiler_47, ReflectType_GetSubType) { RET(0); }
IMP(d3dcompiler_47, ReflectType_GetBaseClass) { RET(0); }
IMP(d3dcompiler_47, ReflectType_GetNumInterfaces) { RET(0); }
IMP(d3dcompiler_47, ReflectType_GetInterfaceByIndex) { RET((uptr)&null_type); }
IMP(d3dcompiler_47, ReflectType_IsOfType) { RET(E_NOTIMPL); }
IMP(d3dcompiler_47, ReflectType_ImplementsInterface) { RET(E_NOTIMPL); }

// D3DGetInputSignatureBlob(code, size, &blob): a DXBC container with the shader's input signature alone (its ISGN or ISG1
// chunk), which is all CreateInputLayout reads. D3DERR_INVALIDCALL for what is no container; E_FAIL without a signature.
// Its checksum is left zero: nothing here reads it
u64 rt_blob_new(const void *data, u64 size);
IMP(d3dcompiler_47, D3DGetInputSignatureBlob) {
  const u8 *p = (const u8 *)GP(ARG(0)); u64 size = ARG(1);
  if (!ARG(2)) { RET(0x8876086Cu); return; }
  M64(ARG(2)) = 0;
  if (!ARG(0) || size < 32 || memcmp(p, "DXBC", 4) || dx_u32(p + 24) > size) { RET(0x8876086Cu); return; }
  u32 n = dx_u32(p + 28);
  for (u32 i = 0; i < n && 32 + 4ull * i + 4 <= size; i++) {
    u32 at = dx_u32(p + 32 + 4 * i);
    if (at > size - 8 || (memcmp(p + at, "ISGN", 4) && memcmp(p + at, "ISG1", 4)) || dx_u32(p + at + 4) > size - at - 8) continue;
    u32 chunk = 8 + dx_u32(p + at + 4), all = 36 + chunk; u8 *b = calloc(1, all);
    u32 head[4] = {1, all, 1, 36};   // the version, the size, one chunk, where it is
    memcpy(b, "DXBC", 4); memcpy(b + 20, head, 16); memcpy(b + 36, p + at, chunk);
    M64(ARG(2)) = rt_blob_new(b, all); free(b); RET(0); return;
  }
  RET(0x80004005u);
}
