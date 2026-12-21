// SPDX-License-Identifier: GPL-2.0-or-later
// advapi32's CryptoAPI hashes, for both Windows runtimes: MD5, SHA-1 and SHA-256 (Microsoft's d3dcompiler_47.dll
// hashes with them), and its random bytes. A provider is a token; a hash is a slot in a table, its handle 0x5000 + 4 *
// slot. Keys, encryption and signatures are not answered (NTE_BAD_ALGID for another algorithm).
#include "../rt.h"

typedef struct { u32 alg, used; u64 len; u32 h[8]; u8 buf[64]; int done; u8 out[32]; } Hash;
enum { CALG_MD5 = 0x8003, CALG_SHA1 = 0x8004, CALG_SHA_256 = 0x800c };
#define NTE_BAD_ALGID 0x80090008u
#define NTE_BAD_HASH 0x80090002u
#define HASH_BASE 0x5000u
static Hash *hashes[64];
static pthread_mutex_t crypt_lock = PTHREAD_MUTEX_INITIALIZER;
static Hash *hash_of(u64 h) { u64 i = (h - HASH_BASE) / 4; return h >= HASH_BASE && (h - HASH_BASE) % 4 == 0 && i < 64 ? hashes[i] : 0; }
static u32 size_of(u32 alg) { return alg == CALG_MD5 ? 16 : alg == CALG_SHA1 ? 20 : 32; }

static u32 rol(u32 x, int n) { return x << n | x >> (32 - n); }
static u32 ror(u32 x, int n) { return x >> n | x << (32 - n); }
static void md5_block(u32 *h, const u8 *p) {
  static const u32 K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
  static const int SHIFT[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
  u32 m[16]; for (int i = 0; i < 16; i++) m[i] = (u32)p[4 * i] | (u32)p[4 * i + 1] << 8 | (u32)p[4 * i + 2] << 16 | (u32)p[4 * i + 3] << 24;
  u32 a = h[0], b = h[1], c = h[2], d = h[3];
  for (int i = 0; i < 64; i++) {
    u32 f; int g;
    if (i < 16) { f = (b & c) | (~b & d); g = i; } else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
    else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; } else { f = c ^ (b | ~d); g = (7 * i) % 16; }
    u32 t = d; d = c; c = b; b = b + rol(a + f + K[i] + m[g], SHIFT[(i / 16) * 4 + i % 4]); a = t;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}
static void sha1_block(u32 *h, const u8 *p) {
  u32 w[80]; for (int i = 0; i < 16; i++) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
  for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
  for (int i = 0; i < 80; i++) {
    u32 f, k;
    if (i < 20) { f = (b & c) | (~b & d); k = 0x5a827999; } else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; } else { f = b ^ c ^ d; k = 0xca62c1d6; }
    u32 t = rol(a, 5) + f + e + k + w[i]; e = d; d = c; c = rol(b, 30); b = a; a = t;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}
static void sha256_block(u32 *h, const u8 *p) {
  static const u32 K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  u32 w[64]; for (int i = 0; i < 16; i++) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
  for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
  u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
  for (int i = 0; i < 64; i++) {
    u32 t1 = k + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i], t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}
static void block(Hash *s, const u8 *p) { if (s->alg == CALG_MD5) md5_block(s->h, p); else if (s->alg == CALG_SHA1) sha1_block(s->h, p); else sha256_block(s->h, p); }
static void start(Hash *s) {
  static const u32 md5[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476}, sha1[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
  static const u32 sha256[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s->h, s->alg == CALG_MD5 ? md5 : s->alg == CALG_SHA1 ? sha1 : sha256, s->alg == CALG_MD5 ? 16 : s->alg == CALG_SHA1 ? 20 : 32);
}
static void update(Hash *s, const u8 *p, u64 n) {
  s->len += n;
  while (n) { u32 k = 64 - s->used; if (k > n) k = (u32)n; memcpy(s->buf + s->used, p, k); s->used += k; p += k; n -= k; if (s->used == 64) { block(s, s->buf); s->used = 0; } }
}
static void finish(Hash *s) {
  if (s->done) return;
  u64 bits = s->len * 8; u8 pad = 0x80; u64 len = s->len;
  update(s, &pad, 1); pad = 0; while (s->used != 56) update(s, &pad, 1);
  u8 l[8]; for (int i = 0; i < 8; i++) l[i] = (u8)(s->alg == CALG_MD5 ? bits >> (8 * i) : bits >> (56 - 8 * i));
  update(s, l, 8); s->len = len;
  u32 n = size_of(s->alg) / 4;
  for (u32 i = 0; i < n; i++) for (int j = 0; j < 4; j++) s->out[4 * i + j] = (u8)(s->alg == CALG_MD5 ? s->h[i] >> (8 * j) : s->h[i] >> (24 - 8 * j));
  s->done = 1;
}

// (&provider, container, provider name, type, flags)
static void acquire(Cpu *c) { if (ARG(0)) MP(ARG(0)) = 0x4F00; RET(1); }
IMP(advapi32, CryptAcquireContextW) { acquire(c); }
IMP(advapi32, CryptAcquireContextA) { acquire(c); }
IMP(advapi32, CryptReleaseContext) { RET(1); }
// Random bytes, from the base's one generator (rt/ucrt.c's rand_s), never the host's: repeatable by design, so a run
// can be repeated, and not for secrets (docs/spec/platforms/windows.md). RtlGenRandom (SystemFunction036: buffer,
// length) and CryptGenRandom(provider, length, buffer): TRUE; a provider CryptAcquireContext did not give, NTE_BAD_UID
u32 rt_random32(void);
static void random_bytes(u8 *p, u32 n) { for (u32 i = 0; i < n; i += 4) { u32 v = rt_random32(); memcpy(p + i, &v, n - i < 4 ? n - i : 4); } }
IMP(advapi32, SystemFunction036) { random_bytes((u8 *)GP(ARG(0)), (u32)ARG(1)); RET(1); }
IMP(advapi32, CryptGenRandom) {
  if (ARG(0) != 0x4F00) { SET_LAST_ERROR(0x80090001u); RET(0); return; }
  random_bytes((u8 *)GP(ARG(2)), (u32)ARG(1)); RET(1);
}
// (provider, algorithm, key, flags, &hash)
IMP(advapi32, CryptCreateHash) {
  u32 alg = (u32)ARG(1);
  if (alg != CALG_MD5 && alg != CALG_SHA1 && alg != CALG_SHA_256) { if (rt_trace) rt_log("crypt: algorithm %#x not answered", alg); SET_LAST_ERROR(NTE_BAD_ALGID); RET(0); return; }
  pthread_mutex_lock(&crypt_lock);
  u32 i = 0; while (i < 64 && hashes[i]) i++;
  if (i == 64) { pthread_mutex_unlock(&crypt_lock); SET_LAST_ERROR(8); RET(0); return; }
  Hash *s = hashes[i] = calloc(1, sizeof *s); s->alg = alg; start(s);
  pthread_mutex_unlock(&crypt_lock);
  MP(ARG(4)) = HASH_BASE + 4 * i; RET(1);
}
IMP(advapi32, CryptHashData) { // (hash, data, length, flags)
  Hash *s = hash_of(ARG(0)); if (!s || s->done) { SET_LAST_ERROR(NTE_BAD_HASH); RET(0); return; }
  update(s, (const u8 *)GP(ARG(1)), (u32)ARG(2)); RET(1);
}
IMP(advapi32, CryptGetHashParam) { // (hash, HP_ALGID 1 / HP_HASHVAL 2 / HP_HASHSIZE 4, data, &length, flags)
  Hash *s = hash_of(ARG(0)); u32 param = (u32)ARG(1); u64 data = ARG(2), len = ARG(3);
  if (!s) { SET_LAST_ERROR(NTE_BAD_HASH); RET(0); return; }
  u8 tmp[32]; u32 n;
  if (param == 1) { n = 4; memcpy(tmp, &s->alg, 4); }
  else if (param == 4) { n = 4; u32 z = size_of(s->alg); memcpy(tmp, &z, 4); }
  else if (param == 2) { finish(s); n = size_of(s->alg); memcpy(tmp, s->out, n); }
  else { SET_LAST_ERROR(0x80090027u); RET(0); return; }   // NTE_INVALID_PARAMETER
  if (!data) { M32(len) = n; RET(1); return; }
  if (M32(len) < n) { M32(len) = n; SET_LAST_ERROR(234); RET(0); return; }
  memcpy((void *)GP(data), tmp, n); M32(len) = n; RET(1);
}
IMP(advapi32, CryptDestroyHash) {
  pthread_mutex_lock(&crypt_lock);
  Hash *s = hash_of(ARG(0)); if (s) { hashes[(ARG(0) - HASH_BASE) / 4] = 0; free(s); }
  pthread_mutex_unlock(&crypt_lock);
  if (!s) SET_LAST_ERROR(NTE_BAD_HASH);
  RET(s != 0);
}
