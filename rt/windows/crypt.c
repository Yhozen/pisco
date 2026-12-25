// SPDX-License-Identifier: GPL-2.0-or-later
// advapi32's CryptoAPI hashes, for both Windows runtimes: MD5, SHA-1 and SHA-256 (Microsoft's d3dcompiler_47.dll
// hashes with them), and its random bytes. A provider is a token; a hash is a slot in a table, its handle 0x5000 + 4 *
// slot. Keys, encryption and signatures are not answered (NTE_BAD_ALGID for another algorithm).
#include "../rt.h"
#include "../hash.h"

#define NTE_BAD_ALGID 0x80090008u
#define NTE_BAD_HASH 0x80090002u
#define HASH_BASE 0x5000u
static Hash *hashes[64];
static pthread_mutex_t crypt_lock = PTHREAD_MUTEX_INITIALIZER;
static Hash *hash_of(u64 h) { u64 i = (h - HASH_BASE) / 4; return h >= HASH_BASE && (h - HASH_BASE) % 4 == 0 && i < 64 ? hashes[i] : 0; }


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
  Hash *s = hashes[i] = calloc(1, sizeof *s); s->alg = alg; hash_start(s);
  pthread_mutex_unlock(&crypt_lock);
  MP(ARG(4)) = HASH_BASE + 4 * i; RET(1);
}
IMP(advapi32, CryptHashData) { // (hash, data, length, flags)
  Hash *s = hash_of(ARG(0)); if (!s || s->done) { SET_LAST_ERROR(NTE_BAD_HASH); RET(0); return; }
  hash_update(s, (const u8 *)GP(ARG(1)), (u32)ARG(2)); RET(1);
}
IMP(advapi32, CryptGetHashParam) { // (hash, HP_ALGID 1 / HP_HASHVAL 2 / HP_HASHSIZE 4, data, &length, flags)
  Hash *s = hash_of(ARG(0)); u32 param = (u32)ARG(1); u64 data = ARG(2), len = ARG(3);
  if (!s) { SET_LAST_ERROR(NTE_BAD_HASH); RET(0); return; }
  u8 tmp[32]; u32 n;
  if (param == 1) { n = 4; memcpy(tmp, &s->alg, 4); }
  else if (param == 4) { n = 4; u32 z = hash_size(s->alg); memcpy(tmp, &z, 4); }
  else if (param == 2) { hash_finish(s); n = hash_size(s->alg); memcpy(tmp, s->out, n); }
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
