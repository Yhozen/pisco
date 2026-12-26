// SPDX-License-Identifier: GPL-2.0-or-later
// libSystem.Security.Cryptography.Native.OpenSsl, the C functions under .NET's System.Security.Cryptography on Unix, as
// much as hashing takes: MD5, SHA-1 and SHA-256, their HMACs, and random bytes. .NET's own build for WASI has no
// hashing at all, so the base ships Microsoft's assembly for Linux instead (docs/dotnet.md#hashing). SHA-384, SHA-512,
// SHA-3, ciphers, keys and certificates are not answered: .NET throws there.
#include "dotnet.h"
#include "../hash.h"
// (OPENSSL: that library's long name, as tools/gen-dotnet-natives.mjs reads it)
void SystemNative_GetNonCryptographicallySecureRandomBytes(u8 *p, int n);
typedef struct { Hash h; u8 key[64]; } Mac;
static const u32 md5 = CALG_MD5, sha1 = CALG_SHA1, sha256 = CALG_SHA_256;   // an EVP_MD is one's address
static void begin(Hash *h, u32 alg) { memset(h, 0, sizeof *h); h->alg = alg; hash_start(h); }
static int end(Hash h, u8 *out, u32 *n) { hash_finish(&h); u32 k = hash_size(h.alg); memcpy(out, h.out, k); if (n) *n = k; return 1; }   // (a copy: the hash goes on)
static void mac_begin(Mac *m) { u8 pad[64]; for (int i = 0; i < 64; i++) pad[i] = m->key[i] ^ 0x36; begin(&m->h, m->h.alg); hash_update(&m->h, pad, 64); }
static void mac_key(Mac *m, u32 alg, const u8 *key, int n) {
  memset(m, 0, sizeof *m); if (n > 64) { Hash h; begin(&h, alg); hash_update(&h, key, (u64)n); end(h, m->key, 0); } else if (n > 0) memcpy(m->key, key, (size_t)n);
  m->h.alg = alg; mac_begin(m);
}
static int mac_end(const Mac *m, u8 *out, u32 *n) { u8 in[32], pad[64]; u32 k; end(m->h, in, &k); for (int i = 0; i < 64; i++) pad[i] = m->key[i] ^ 0x5C; Hash h; begin(&h, m->h.alg); hash_update(&h, pad, 64); hash_update(&h, in, k); return end(h, out, n); }

NATIVE(OPENSSL, int, CryptoNative_EnsureOpenSslInitialized, (void)) { return 0; }
NATIVE(OPENSSL, s64, CryptoNative_OpenSslVersionNumber, (void)) { return 0x30000000; }
NATIVE(OPENSSL, int, CryptoNative_GetMaxMdSize, (void)) { return 64; }
NATIVE(OPENSSL, s64, CryptoNative_ErrClearError, (void)) { return 0; }
NATIVE(OPENSSL, s64, CryptoNative_ErrPeekLastError, (void)) { return 0; }
NATIVE(OPENSSL, int, CryptoNative_GetRandomBytes, (u8 *p, int n)) { SystemNative_GetNonCryptographicallySecureRandomBytes(p, n); return 1; }
NATIVE(OPENSSL, void *, CryptoNative_EvpMd5, (void)) { return (void *)&md5; }
NATIVE(OPENSSL, void *, CryptoNative_EvpSha1, (void)) { return (void *)&sha1; }
NATIVE(OPENSSL, void *, CryptoNative_EvpSha256, (void)) { return (void *)&sha256; }
NATIVE(OPENSSL, void *, CryptoNative_EvpSha384, (void)) { return 0; }
NATIVE(OPENSSL, void *, CryptoNative_EvpSha512, (void)) { return 0; }
NATIVE(OPENSSL, int, CryptoNative_EvpMdSize, (const u32 *md)) { return md ? (int)hash_size(*md) : -1; }
NATIVE(OPENSSL, void *, CryptoNative_EvpMdCtxCreate, (const u32 *md)) { if (!md) return 0; Hash *h = malloc(sizeof *h); begin(h, *md); return h; }
NATIVE(OPENSSL, void, CryptoNative_EvpMdCtxDestroy, (Hash *h)) { free(h); }
NATIVE(OPENSSL, int, CryptoNative_EvpDigestReset, (Hash *h, const u32 *md)) { begin(h, *md); return 1; }
NATIVE(OPENSSL, int, CryptoNative_EvpDigestUpdate, (Hash *h, const u8 *p, int n)) { hash_update(h, p, (u64)n); return 1; }
NATIVE(OPENSSL, int, CryptoNative_EvpDigestFinalEx, (Hash *h, u8 *out, u32 *n)) { return end(*h, out, n); }
NATIVE(OPENSSL, int, CryptoNative_EvpDigestCurrent, (Hash *h, u8 *out, u32 *n)) { return end(*h, out, n); }
NATIVE(OPENSSL, int, CryptoNative_EvpDigestOneShot, (const u32 *md, const u8 *p, int size, u8 *out, u32 *n)) { if (!md) return 0; Hash h; begin(&h, *md); hash_update(&h, p, (u64)size); return end(h, out, n); }
NATIVE(OPENSSL, void *, CryptoNative_HmacCreate, (const u8 *key, int n, const u32 *md)) { if (!md) return 0; Mac *m = malloc(sizeof *m); mac_key(m, *md, key, n); return m; }
NATIVE(OPENSSL, void, CryptoNative_HmacDestroy, (Mac *m)) { free(m); }
NATIVE(OPENSSL, int, CryptoNative_HmacReset, (Mac *m)) { mac_begin(m); return 1; }
NATIVE(OPENSSL, int, CryptoNative_HmacUpdate, (Mac *m, const u8 *p, int n)) { hash_update(&m->h, p, (u64)n); return 1; }
NATIVE(OPENSSL, int, CryptoNative_HmacFinal, (Mac *m, u8 *out, u32 *n)) { return mac_end(m, out, n); }
NATIVE(OPENSSL, int, CryptoNative_HmacCurrent, (Mac *m, u8 *out, u32 *n)) { return mac_end(m, out, n); }
NATIVE(OPENSSL, int, CryptoNative_HmacOneShot, (const u32 *md, const u8 *key, int keys, const u8 *p, int size, u8 *out, u32 *n)) { if (!md) return 0; Mac m; mac_key(&m, *md, key, keys); hash_update(&m.h, p, (u64)size); return mac_end(&m, out, n); }
