// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64mega: message sends and virtual calls through one site that sees 4 or 64 targets, as objc_msgSend's
// br x17 does in an app. With msgsend.S of fixtures/a64bench (objc_msgSend, a dyld stub and _start). The 64
// methods and the 64 virtual functions are written out, each with its own multiplier
typedef unsigned char u8; typedef unsigned int u32; typedef unsigned long long u64;
struct bucket { u64 sel; u64 (*imp)(void *, u64, u64); };
struct cls { u64 isa, super; struct bucket *b; u32 mask, pad; };
struct obj { struct cls *isa; u64 v; };
u64 msg(void *o, u64 sel, u64 a);
static u64 m0(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 3u + a; }
static u64 m1(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 5u + a; }
static u64 m2(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 7u + a; }
static u64 m3(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 9u + a; }
static u64 m4(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 11u + a; }
static u64 m5(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 13u + a; }
static u64 m6(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 15u + a; }
static u64 m7(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 17u + a; }
static u64 m8(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 19u + a; }
static u64 m9(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 21u + a; }
static u64 m10(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 23u + a; }
static u64 m11(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 25u + a; }
static u64 m12(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 27u + a; }
static u64 m13(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 29u + a; }
static u64 m14(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 31u + a; }
static u64 m15(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 33u + a; }
static u64 m16(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 35u + a; }
static u64 m17(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 37u + a; }
static u64 m18(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 39u + a; }
static u64 m19(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 41u + a; }
static u64 m20(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 43u + a; }
static u64 m21(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 45u + a; }
static u64 m22(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 47u + a; }
static u64 m23(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 49u + a; }
static u64 m24(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 51u + a; }
static u64 m25(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 53u + a; }
static u64 m26(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 55u + a; }
static u64 m27(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 57u + a; }
static u64 m28(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 59u + a; }
static u64 m29(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 61u + a; }
static u64 m30(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 63u + a; }
static u64 m31(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 65u + a; }
static u64 m32(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 67u + a; }
static u64 m33(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 69u + a; }
static u64 m34(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 71u + a; }
static u64 m35(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 73u + a; }
static u64 m36(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 75u + a; }
static u64 m37(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 77u + a; }
static u64 m38(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 79u + a; }
static u64 m39(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 81u + a; }
static u64 m40(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 83u + a; }
static u64 m41(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 85u + a; }
static u64 m42(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 87u + a; }
static u64 m43(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 89u + a; }
static u64 m44(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 91u + a; }
static u64 m45(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 93u + a; }
static u64 m46(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 95u + a; }
static u64 m47(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 97u + a; }
static u64 m48(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 99u + a; }
static u64 m49(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 101u + a; }
static u64 m50(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 103u + a; }
static u64 m51(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 105u + a; }
static u64 m52(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 107u + a; }
static u64 m53(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 109u + a; }
static u64 m54(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 111u + a; }
static u64 m55(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 113u + a; }
static u64 m56(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 115u + a; }
static u64 m57(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 117u + a; }
static u64 m58(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 119u + a; }
static u64 m59(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 121u + a; }
static u64 m60(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 123u + a; }
static u64 m61(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 125u + a; }
static u64 m62(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 127u + a; }
static u64 m63(void *o, u64 s, u64 a) { struct obj *p = o; return p->v = p->v * 129u + a; }
static u64 (*const ms[64])(void *, u64, u64) = {m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21, m22, m23, m24, m25, m26, m27, m28, m29, m30, m31, m32, m33, m34, m35, m36, m37, m38, m39, m40, m41, m42, m43, m44, m45, m46, m47, m48, m49, m50, m51, m52, m53, m54, m55, m56, m57, m58, m59, m60, m61, m62, m63};
static struct bucket caches[64][4]; static struct cls cl[64]; static struct obj os[64];
__attribute__((noinline)) u64 sends(u32 n, u32 w) {
  _Pragma("clang loop vectorize(disable) interleave(disable)") for (int i = 0; i < 64; i++) { cl[i].b = caches[i]; cl[i].mask = 3; caches[i][1].sel = 0x1001; caches[i][1].imp = ms[i]; os[i].isa = &cl[i]; os[i].v = i; }
  u64 acc = 0; for (u32 k = 0; k < n; k++) acc += msg(&os[(k * 7) & (w - 1)], 0x1001, k); return acc;
}
struct shape { u64 (*const *vt)(struct shape *, u64); u64 a; };
static u64 f0(struct shape *s, u64 k) { return s->a = s->a * 5u ^ k; }
static u64 f1(struct shape *s, u64 k) { return s->a = s->a * 7u ^ k; }
static u64 f2(struct shape *s, u64 k) { return s->a = s->a * 9u ^ k; }
static u64 f3(struct shape *s, u64 k) { return s->a = s->a * 11u ^ k; }
static u64 f4(struct shape *s, u64 k) { return s->a = s->a * 13u ^ k; }
static u64 f5(struct shape *s, u64 k) { return s->a = s->a * 15u ^ k; }
static u64 f6(struct shape *s, u64 k) { return s->a = s->a * 17u ^ k; }
static u64 f7(struct shape *s, u64 k) { return s->a = s->a * 19u ^ k; }
static u64 f8(struct shape *s, u64 k) { return s->a = s->a * 21u ^ k; }
static u64 f9(struct shape *s, u64 k) { return s->a = s->a * 23u ^ k; }
static u64 f10(struct shape *s, u64 k) { return s->a = s->a * 25u ^ k; }
static u64 f11(struct shape *s, u64 k) { return s->a = s->a * 27u ^ k; }
static u64 f12(struct shape *s, u64 k) { return s->a = s->a * 29u ^ k; }
static u64 f13(struct shape *s, u64 k) { return s->a = s->a * 31u ^ k; }
static u64 f14(struct shape *s, u64 k) { return s->a = s->a * 33u ^ k; }
static u64 f15(struct shape *s, u64 k) { return s->a = s->a * 35u ^ k; }
static u64 f16(struct shape *s, u64 k) { return s->a = s->a * 37u ^ k; }
static u64 f17(struct shape *s, u64 k) { return s->a = s->a * 39u ^ k; }
static u64 f18(struct shape *s, u64 k) { return s->a = s->a * 41u ^ k; }
static u64 f19(struct shape *s, u64 k) { return s->a = s->a * 43u ^ k; }
static u64 f20(struct shape *s, u64 k) { return s->a = s->a * 45u ^ k; }
static u64 f21(struct shape *s, u64 k) { return s->a = s->a * 47u ^ k; }
static u64 f22(struct shape *s, u64 k) { return s->a = s->a * 49u ^ k; }
static u64 f23(struct shape *s, u64 k) { return s->a = s->a * 51u ^ k; }
static u64 f24(struct shape *s, u64 k) { return s->a = s->a * 53u ^ k; }
static u64 f25(struct shape *s, u64 k) { return s->a = s->a * 55u ^ k; }
static u64 f26(struct shape *s, u64 k) { return s->a = s->a * 57u ^ k; }
static u64 f27(struct shape *s, u64 k) { return s->a = s->a * 59u ^ k; }
static u64 f28(struct shape *s, u64 k) { return s->a = s->a * 61u ^ k; }
static u64 f29(struct shape *s, u64 k) { return s->a = s->a * 63u ^ k; }
static u64 f30(struct shape *s, u64 k) { return s->a = s->a * 65u ^ k; }
static u64 f31(struct shape *s, u64 k) { return s->a = s->a * 67u ^ k; }
static u64 f32(struct shape *s, u64 k) { return s->a = s->a * 69u ^ k; }
static u64 f33(struct shape *s, u64 k) { return s->a = s->a * 71u ^ k; }
static u64 f34(struct shape *s, u64 k) { return s->a = s->a * 73u ^ k; }
static u64 f35(struct shape *s, u64 k) { return s->a = s->a * 75u ^ k; }
static u64 f36(struct shape *s, u64 k) { return s->a = s->a * 77u ^ k; }
static u64 f37(struct shape *s, u64 k) { return s->a = s->a * 79u ^ k; }
static u64 f38(struct shape *s, u64 k) { return s->a = s->a * 81u ^ k; }
static u64 f39(struct shape *s, u64 k) { return s->a = s->a * 83u ^ k; }
static u64 f40(struct shape *s, u64 k) { return s->a = s->a * 85u ^ k; }
static u64 f41(struct shape *s, u64 k) { return s->a = s->a * 87u ^ k; }
static u64 f42(struct shape *s, u64 k) { return s->a = s->a * 89u ^ k; }
static u64 f43(struct shape *s, u64 k) { return s->a = s->a * 91u ^ k; }
static u64 f44(struct shape *s, u64 k) { return s->a = s->a * 93u ^ k; }
static u64 f45(struct shape *s, u64 k) { return s->a = s->a * 95u ^ k; }
static u64 f46(struct shape *s, u64 k) { return s->a = s->a * 97u ^ k; }
static u64 f47(struct shape *s, u64 k) { return s->a = s->a * 99u ^ k; }
static u64 f48(struct shape *s, u64 k) { return s->a = s->a * 101u ^ k; }
static u64 f49(struct shape *s, u64 k) { return s->a = s->a * 103u ^ k; }
static u64 f50(struct shape *s, u64 k) { return s->a = s->a * 105u ^ k; }
static u64 f51(struct shape *s, u64 k) { return s->a = s->a * 107u ^ k; }
static u64 f52(struct shape *s, u64 k) { return s->a = s->a * 109u ^ k; }
static u64 f53(struct shape *s, u64 k) { return s->a = s->a * 111u ^ k; }
static u64 f54(struct shape *s, u64 k) { return s->a = s->a * 113u ^ k; }
static u64 f55(struct shape *s, u64 k) { return s->a = s->a * 115u ^ k; }
static u64 f56(struct shape *s, u64 k) { return s->a = s->a * 117u ^ k; }
static u64 f57(struct shape *s, u64 k) { return s->a = s->a * 119u ^ k; }
static u64 f58(struct shape *s, u64 k) { return s->a = s->a * 121u ^ k; }
static u64 f59(struct shape *s, u64 k) { return s->a = s->a * 123u ^ k; }
static u64 f60(struct shape *s, u64 k) { return s->a = s->a * 125u ^ k; }
static u64 f61(struct shape *s, u64 k) { return s->a = s->a * 127u ^ k; }
static u64 f62(struct shape *s, u64 k) { return s->a = s->a * 129u ^ k; }
static u64 f63(struct shape *s, u64 k) { return s->a = s->a * 131u ^ k; }
static u64 (*const fs[64])(struct shape *, u64) = {f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28, f29, f30, f31, f32, f33, f34, f35, f36, f37, f38, f39, f40, f41, f42, f43, f44, f45, f46, f47, f48, f49, f50, f51, f52, f53, f54, f55, f56, f57, f58, f59, f60, f61, f62, f63};
static struct shape sh[64];
__attribute__((noinline)) u64 vcalls(u32 n, u32 w) {
  _Pragma("clang loop vectorize(disable) interleave(disable)") for (int i = 0; i < 64; i++) { sh[i].vt = &fs[i]; sh[i].a = i; }
  u64 acc = 0; for (u32 k = 0; k < n; k++) { struct shape *p = &sh[(k * 7) & (w - 1)]; acc += (*p->vt)(p, k); } return acc;
}
u64 work(u64 k) {
  switch (k) {
  case 0: return sends(20000000, 4);
  case 1: return sends(20000000, 64);
  case 2: return vcalls(50000000, 4);
  case 3: return vcalls(50000000, 64);
  // a frame's worth of the same: about 2 to 10 ms each in wasm (tools/aotjit/live.sh's frames)
  case 4: return sends(200000, 4);
  case 5: return sends(200000, 64);
  case 6: return vcalls(500000, 4);
  case 7: return vcalls(500000, 64);
  }
  return ~0ull;
}
