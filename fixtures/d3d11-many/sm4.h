// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-many/sm4.h: Direct3D shaders of shader model 4.0 written by the program that draws with them, so
// that it needs no shader compiler and no shader of anyone else's: the instructions' words (Sm4), and the DXBC
// container Direct3D takes them in (dxbc_build: the input and output signatures, the code, and the container's
// checksum, without which Direct3D refuses it).
// The words are those of the Windows SDK's d3d10tokenizedprogramformat.hpp: an instruction is its opcode with its
// length in bits 24 to 30, then its operands; an operand is a word (how many components, how they are chosen, the
// register's kind, how many indices) and its indices.
#include <string.h>

typedef struct { unsigned w[512]; unsigned n, at; } Sm4;   // (the longest here has 322 words)
enum { T_TEMP = 0, T_IN = 1, T_OUT = 2, T_SAMPLER = 6, T_TEXTURE = 7, T_CB = 8 };
enum { OP_ADD = 0, OP_DISCARD = 13, OP_LT = 49, OP_MAD = 50, OP_MOV = 54, OP_MUL = 56, OP_RET = 62, OP_SAMPLE = 69, OP_SAMPLE_L = 72,
       DCL_TEXTURE = 88, DCL_CB = 89, DCL_SAMPLER = 90, DCL_INPUT = 95, DCL_INPUT_PS = 98, DCL_INPUT_PS_SIV = 100, DCL_OUTPUT = 101, DCL_OUTPUT_SIV = 103, DCL_TEMPS = 104 };
#define SWZ(a, b, c, d) ((a) | (b) << 2 | (c) << 4 | (d) << 6)   // a source's four components, each 0 (x) to 3 (w)
#define XYZW SWZ(0, 1, 2, 3)
#define XYXX SWZ(0, 1, 0, 0)

// a vertex or a pixel shader of version 4.0 begins; sm4_op begins an instruction (and ends the one before);
// sm4_end ends the last and writes the length
static inline void sm4_close(Sm4 *s) { if (s->at) s->w[s->at] |= (s->n - s->at) << 24; }
static inline void sm4_begin(Sm4 *s, int vertex) { s->n = 0; s->at = 0; s->w[s->n++] = (vertex ? 0x10000u : 0) | 0x40; s->w[s->n++] = 0; }
static inline void sm4_op(Sm4 *s, unsigned opcode) { sm4_close(s); s->at = s->n; s->w[s->n++] = opcode; }
static inline void sm4_end(Sm4 *s) { sm4_close(s); s->w[1] = s->n; }
static inline void sm4_word(Sm4 *s, unsigned v) { s->w[s->n++] = v; }
// operands: a destination's components by mask (x 1, y 2, z 4, w 8); a source's by swizzle; one component of a
// source (0 to 3); a register without components (a sampler, a texture in its declaration); an element of a
// constant buffer; four floats; one float
static inline void sm4_dst(Sm4 *s, unsigned type, unsigned reg, unsigned mask) { s->w[s->n++] = 0x00100002u | mask << 4 | type << 12; s->w[s->n++] = reg; }
static inline void sm4_src(Sm4 *s, unsigned type, unsigned reg, unsigned swz) { s->w[s->n++] = 0x00100006u | swz << 4 | type << 12; s->w[s->n++] = reg; }
static inline void sm4_one(Sm4 *s, unsigned type, unsigned reg, unsigned comp) { s->w[s->n++] = 0x0010000Au | comp << 4 | type << 12; s->w[s->n++] = reg; }
static inline void sm4_reg(Sm4 *s, unsigned type, unsigned reg) { s->w[s->n++] = 0x00100000u | type << 12; s->w[s->n++] = reg; }
static inline void sm4_cb(Sm4 *s, unsigned reg, unsigned elem, unsigned swz) { s->w[s->n++] = 0x00200006u | swz << 4 | T_CB << 12; s->w[s->n++] = reg; s->w[s->n++] = elem; }
static inline void sm4_float(Sm4 *s, float f) { memcpy(&s->w[s->n++], &f, 4); }
static inline void sm4_imm4(Sm4 *s, float a, float b, float c, float d) { s->w[s->n++] = 0x00004002u; sm4_float(s, a); sm4_float(s, b); sm4_float(s, c); sm4_float(s, d); }
static inline void sm4_imm1(Sm4 *s, float a) { s->w[s->n++] = 0x00004001u; sm4_float(s, a); }
// declarations
static inline void sm4_dcl_cb(Sm4 *s, unsigned reg, unsigned elems) { sm4_op(s, DCL_CB); sm4_cb(s, reg, elems, XYZW); }
static inline void sm4_dcl_sampler(Sm4 *s, unsigned reg) { sm4_op(s, DCL_SAMPLER); sm4_reg(s, T_SAMPLER, reg); }
static inline void sm4_dcl_texture2d(Sm4 *s, unsigned reg) { sm4_op(s, DCL_TEXTURE | 3 << 11); sm4_reg(s, T_TEXTURE, reg); sm4_word(s, 0x5555); }   // four floats
static inline void sm4_dcl_input(Sm4 *s, unsigned reg, unsigned mask) { sm4_op(s, DCL_INPUT); sm4_dst(s, T_IN, reg, mask); }
static inline void sm4_dcl_input_ps(Sm4 *s, unsigned reg, unsigned mask) { sm4_op(s, DCL_INPUT_PS | 2 << 11); sm4_dst(s, T_IN, reg, mask); }   // linear
static inline void sm4_dcl_output(Sm4 *s, unsigned reg, unsigned mask) { sm4_op(s, DCL_OUTPUT); sm4_dst(s, T_OUT, reg, mask); }
static inline void sm4_dcl_position(Sm4 *s, unsigned reg) { sm4_op(s, DCL_OUTPUT_SIV); sm4_dst(s, T_OUT, reg, 15); sm4_word(s, 1); }
static inline void sm4_dcl_temps(Sm4 *s, unsigned n) { sm4_op(s, DCL_TEMPS); sm4_word(s, n); }

// ---- the container ----
// MD5's rounds on one block of 64 bytes
static inline void dxbc_md5(unsigned st[4], const unsigned char *blk) {
  static const unsigned char shift[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
  static const unsigned k[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
  unsigned m[16], a = st[0], b = st[1], c = st[2], d = st[3];
  memcpy(m, blk, 64);
  for (unsigned i = 0; i < 64; i++) {
    unsigned f, g, r = shift[(i >> 4) * 4 + (i & 3)];
    if (i < 16) { f = (b & c) | (~b & d); g = i; }
    else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
    else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
    else { f = c ^ (b | ~d); g = (7 * i) & 15; }
    f += a + k[i] + m[g]; a = d; d = c; c = b; b += f << r | f >> (32 - r);
  }
  st[0] += a; st[1] += b; st[2] += c; st[3] += d;
}
// a container's checksum, over all that follows it (from byte 20): MD5's rounds with another end. The last block
// has the count of bits first, then the bytes left, 0x80 and zeros, and (the count of bits >> 2) | 1 last; when the
// bytes left are 56 or more they fill a block of their own first.
static inline void dxbc_checksum(const unsigned char *p, unsigned size, unsigned char sum[16]) {
  unsigned st[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476}, n = size - 20, bits = n * 8, last = bits >> 2 | 1, rest = n & 63;
  unsigned char blk[64];
  p += 20;
  for (unsigned i = 0; i + 64 <= n; i += 64) dxbc_md5(st, p + i);
  p += n - rest;
  memset(blk, 0, 64);
  if (rest >= 56) { memcpy(blk, p, rest); blk[rest] = 0x80; dxbc_md5(st, blk); memset(blk, 0, 64); }
  else { memcpy(blk + 4, p, rest); blk[4 + rest] = 0x80; }
  memcpy(blk, &bits, 4); memcpy(blk + 60, &last, 4);
  dxbc_md5(st, blk);
  memcpy(sum, st, 16);
}
// one element of a signature: its semantic's name and index, its system value (1: the position; 0: none), its
// register, the components it has (a mask) and those of them the shader reads (an input's) or writes (an output's)
typedef struct { const char *name; unsigned index, sysval, reg, mask, used; } Sig;
// a signature chunk ("ISGN", "OSGN") at p: the count, the offset of the elements (8), the elements (24 bytes each:
// name offset, semantic index, system value, component type (3: float), register, the mask, and in the next byte the
// components an input reads or an output never writes),
// then the names. Its size with its header.
static inline unsigned dxbc_signature(unsigned char *p, const char *tag, const Sig *s, unsigned n, int output) {
  unsigned at = 8 + 24 * n, w[6];
  memcpy(p, tag, 4);
  w[0] = n; w[1] = 8; memcpy(p + 8, w, 8);
  for (unsigned i = 0; i < n; i++) {
    unsigned len = (unsigned)strlen(s[i].name) + 1;
    w[0] = at; w[1] = s[i].index; w[2] = s[i].sysval; w[3] = 3; w[4] = s[i].reg; w[5] = s[i].mask | (output ? ~s[i].used & 15 : s[i].used) << 8;
    memcpy(p + 16 + 24 * i, w, 24);
    memcpy(p + 8 + at, s[i].name, len); at += len;
  }
  while (at & 3) p[8 + at++] = 0;
  memcpy(p + 4, &at, 4);
  return 8 + at;
}
// the container of one shader at `out` (room for 1024 + the code's bytes is enough): its size
static inline unsigned dxbc_build(unsigned char *out, const Sig *in, unsigned n_in, const Sig *o, unsigned n_out, const Sm4 *code) {
  unsigned at = 32 + 4 * 3, off[3], w[3], bytes = 4 * code->n;
  off[0] = at; at += dxbc_signature(out + at, "ISGN", in, n_in, 0);
  off[1] = at; at += dxbc_signature(out + at, "OSGN", o, n_out, 1);
  off[2] = at; memcpy(out + at, "SHDR", 4); memcpy(out + at + 4, &bytes, 4); memcpy(out + at + 8, code->w, bytes); at += 8 + bytes;
  memcpy(out, "DXBC", 4);
  w[0] = 1; w[1] = at; w[2] = 3; memcpy(out + 20, w, 12); memcpy(out + 32, off, 12);
  dxbc_checksum(out, at, out + 4);
  return at;
}
