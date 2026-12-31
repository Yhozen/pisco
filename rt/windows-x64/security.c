// SPDX-License-Identifier: GPL-2.0-or-later
// Random numbers as Windows Vista and later give them (bcrypt.dll), the security descriptors a program makes for its own
// objects (advapi32.dll), and the certificate stores of a PC whose stores are
// empty (crypt32.dll): every store opens and holds nothing, so a program that wants the system's root certificates gets none.
#include "../rt.h"
enum { STATUS_INVALID_HANDLE = (int)0xC0000008u, STATUS_INVALID_PARAMETER = (int)0xC000000Du };

u32 rt_random32(void);   // rt/ucrt.c
// (algorithm or 0, buffer, bytes, flags): from the base's generator (rt_random32), as RtlGenRandom's. No algorithm needs
// BCRYPT_USE_SYSTEM_PREFERRED_RNG (2). An algorithm is BCRYPT_RNG_ALG_HANDLE (0x81) or the provider of "RNG", RNG_PROVIDER
#define STATUS_NOT_FOUND 0xC0000225u
enum { RNG_PROVIDER = 0x5E900010 };
// (&provider, algorithm's name, implementation, flags): "RNG" only, whose provider is one for all
IMP(bcrypt, BCryptOpenAlgorithmProvider) {
  if (!ARG(0) || !ARG(1)) { RET((u32)STATUS_INVALID_PARAMETER); return; }
  char *n = rt_narrow(GWSTR(ARG(1))); int rng = !strcmp(n, "RNG");
  if (!rng) rt_log("bcrypt: algorithm %s is not answered", n);
  free(n); M64(ARG(0)) = rng ? RNG_PROVIDER : 0; RET(rng ? 0 : STATUS_NOT_FOUND);
}
IMP(bcrypt, BCryptCloseAlgorithmProvider) { RET(ARG(0) == RNG_PROVIDER ? 0 : (u32)STATUS_INVALID_HANDLE); }
IMP(bcrypt, BCryptGenRandom) {
  u64 p = ARG(1); u32 n = (u32)ARG(2);
  if (ARG(0) ? ARG(0) != 0x81 && ARG(0) != RNG_PROVIDER : !((u32)ARG(3) & 2)) { RET((u32)STATUS_INVALID_HANDLE); return; }
  if (!p && n) { RET((u32)STATUS_INVALID_PARAMETER); return; }
  for (u32 i = 0; i < n; i += 4) { u32 v = rt_random32(); memcpy((void *)GP(p + i), &v, n - i < 4 ? n - i : 4); }
  RET(0);
}

// ---- security descriptors: made as Windows lays them out, and never looked at: no object here refuses anyone ----
// a SID: revision 1, the count of its numbers, the authority (6 bytes), the numbers
IMP(advapi32, AllocateAndInitializeSid) { // (authority, count of 1 to 8, eight numbers, &SID)
  u32 n = (u8)ARG(1); if (!ARG(0) || !ARG(10) || n < 1 || n > 8) { SET_LAST_ERROR(ARG(0) && ARG(10) ? 1337 : 87); RET(0); return; }   // ERROR_INVALID_SID
  u8 *s = calloc(1, 8 + 4 * n); s[0] = 1; s[1] = (u8)n; memcpy(s + 2, GP(ARG(0)), 6);
  for (u32 i = 0; i < n; i++) { u32 v = (u32)ARG(2 + i); memcpy(s + 8 + 4 * i, &v, 4); }
  M64(ARG(10)) = (uptr)s; RET(1);
}
IMP(advapi32, FreeSid) { free((void *)GP(ARG(0))); RET(0); }
// (descriptor, revision 1): the absolute form, 40 bytes: revision, control (+2), owner (+8), group (+16), audit list (+24), access list (+32)
IMP(advapi32, InitializeSecurityDescriptor) {
  if (!ARG(0) || (u32)ARG(1) != 1) { SET_LAST_ERROR(1305); RET(0); return; }   // ERROR_UNKNOWN_REVISION
  memset((void *)GP(ARG(0)), 0, 40); M8(ARG(0)) = 1; RET(1);
}
IMP(advapi32, SetSecurityDescriptorDacl) { // (descriptor, is there a list, the list, was it a default): SE_DACL_PRESENT 4, SE_DACL_DEFAULTED 8
  u64 d = ARG(0); if (!d || M8(d) != 1) { SET_LAST_ERROR(1305); RET(0); return; }
  if (M16(d + 2) & 0x8000) { SET_LAST_ERROR(1338); RET(0); return; }   // self-relative: ERROR_INVALID_SECURITY_DESCR
  M16(d + 2) = (u16)((M16(d + 2) & ~12) | ((u32)ARG(1) ? 4 : 0) | ((u32)ARG(1) && (u32)ARG(3) ? 8 : 0)); M64(d + 32) = (u32)ARG(1) ? ARG(2) : 0; RET(1);
}
// (count, EXPLICIT_ACCESS_A *, old list, &new list): the list (8 bytes: revision 2, its bytes, its entries), given to LocalFree. An entry
// (48 bytes) is the access, GRANT 1, SET 2 or DENY 3, the inheritance (+8), and whom: a SID (form 0 at +28, the pointer at +40). Denied
// ones come first, then the granted, then the old list's. Names, revoked and audited access are not answered
IMP(advapi32, SetEntriesInAclA) {
  u32 n = ARG(1) ? (u32)ARG(0) : 0; u64 e = ARG(1), old = ARG(2); if (!ARG(3)) { RET(87); return; }
  u32 size = old ? M16(old + 2) : 8, count = old ? M16(old + 4) : 0;
  for (u32 i = 0; i < n; i++) {
    u64 x = e + 48 * i; u32 mode = M32(x + 4);
    if (mode < 1 || mode > 3 || M32(x + 28) || !M64(x + 40)) { rt_log("advapi32: SetEntriesInAcl: mode %u for a trustee of form %u is not answered", mode, M32(x + 28)); RET(87); return; }
    size += 16 + 4 * M8(M64(x + 40) + 1);
  }
  u8 *l = calloc(1, size); u32 at = 8; l[0] = 2; l[2] = (u8)size; l[3] = (u8)(size >> 8); l[4] = (u8)(count + n); l[5] = (u8)((count + n) >> 8);
  for (int deny = 1; deny >= 0; deny--) for (u32 i = 0; i < n; i++) {
    u64 x = e + 48 * i, sid = M64(x + 40); if ((M32(x + 4) == 3) != deny) continue;
    u32 b = 16 + 4 * M8(sid + 1), mask = M32(x); l[at] = (u8)deny; l[at + 1] = (u8)M32(x + 8); l[at + 2] = (u8)b; memcpy(l + at + 4, &mask, 4); memcpy(l + at + 8, GP(sid), b - 8); at += b;
  }
  if (old) memcpy(l + at, GP(old + 8), M16(old + 2) - 8u);
  M64(ARG(3)) = (uptr)l; RET(0);
}

// ---- stores. A handle is a small number of ours; what a store of a file or of a message would hold cannot be read ----
#define CRYPT_E_NOT_FOUND 0x80092004u
enum { HCERTSTORE0 = 0x5E800000, STORES = 64 };
static u8 stores[STORES]; static pthread_mutex_t store_lock = PTHREAD_MUTEX_INITIALIZER;
static int is_store(u64 h) { return h > HCERTSTORE0 && h < HCERTSTORE0 + STORES && stores[h - HCERTSTORE0]; }
static u64 store_new(Cpu *c) {
  pthread_mutex_lock(&store_lock); u32 i = 1; while (i < STORES && stores[i]) i++;
  if (i < STORES) stores[i] = 1;
  pthread_mutex_unlock(&store_lock);
  if (i == STORES) { SET_LAST_ERROR(8); return 0; }
  return HCERTSTORE0 + i;
}
// (provider: a number or a name, encoding, 0, flags, parameter): memory (2), the system's (9, 10, 13) and collections (11). Another
// provider: ERROR_FILE_NOT_FOUND
IMP(crypt32, CertOpenStore) {
  u64 p = ARG(0); if (p != 2 && p != 9 && p != 10 && p != 11 && p != 13) { SET_LAST_ERROR(2); RET(0); return; }
  RET(store_new(c));
}
IMP(crypt32, CertOpenSystemStoreA) { if (!ARG(1)) { SET_LAST_ERROR(87); RET(0); return; } RET(store_new(c)); }   // (provider, name: "ROOT", "CA", "MY")
IMP(crypt32, CertOpenSystemStoreW) { if (!ARG(1)) { SET_LAST_ERROR(87); RET(0); return; } RET(store_new(c)); }
IMP(crypt32, CertCloseStore) { // (store or 0, flags)
  if (!ARG(0)) { RET(1); return; }
  pthread_mutex_lock(&store_lock); int ok = is_store(ARG(0)); if (ok) stores[ARG(0) - HCERTSTORE0] = 0; pthread_mutex_unlock(&store_lock);
  if (!ok) SET_LAST_ERROR(87);
  RET(ok);
}
// nothing is in a store: the end of its list, and nothing found
IMP(crypt32, CertEnumCertificatesInStore) { SET_LAST_ERROR(is_store(ARG(0)) ? CRYPT_E_NOT_FOUND : 87); RET(0); }   // (store, the one before or 0)
IMP(crypt32, CertFindCertificateInStore) { SET_LAST_ERROR(is_store(ARG(0)) ? CRYPT_E_NOT_FOUND : 87); RET(0); }
// No certificate ever comes from here, so what is asked of one has no answer: freeing none is TRUE, as documented
IMP(crypt32, CertFreeCertificateContext) { RET(1); }
IMP(crypt32, CertDuplicateCertificateContext) { RET(ARG(0)); }
IMP(crypt32, CertGetCertificateContextProperty) { SET_LAST_ERROR(CRYPT_E_NOT_FOUND); RET(0); }
IMP(crypt32, CertGetEnhancedKeyUsage) { SET_LAST_ERROR(CRYPT_E_NOT_FOUND); RET(0); }
IMP(crypt32, CertGetIntendedKeyUsage) { SET_LAST_ERROR(0); RET(0); }   // (0 with no error: the certificate does not say)
IMP(crypt32, CertGetNameStringW) { if (ARG(4) && (u32)ARG(5)) M16(ARG(4)) = 0; RET(1); }   // (.., name, characters): an empty name, its zero counted

// ---- signing in to a server with Windows' own names (secur32.dll, SSPI): libcurl takes the table at its start and fails
// without it. The table is there, version 1, with the places Windows 11 leaves empty empty (measured); no server is ever
// reached to sign in to, so each of its functions stops by its name ----
IMP(secur32, InitSecurityInterfaceA) {
  static const char *const names[27] = {[1] = "EnumerateSecurityPackagesA", "QueryCredentialsAttributesA", "AcquireCredentialsHandleA", "FreeCredentialsHandle",
    [6] = "InitializeSecurityContextA", "AcceptSecurityContext", "CompleteAuthToken", "DeleteSecurityContext", "ApplyControlToken", "QueryContextAttributesA",
    "ImpersonateSecurityContext", "RevertSecurityContext", "MakeSignature", "VerifySignature", "FreeContextBuffer", "QuerySecurityPackageInfoA", "EncryptMessage",
    "DecryptMessage", "ExportSecurityContext", "ImportSecurityContextA", "AddCredentialsA", [24] = "QuerySecurityContextToken", "EncryptMessage", "DecryptMessage"};
  static u64 table; static pthread_mutex_t once = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&once);
  if (!table) {   // {version, functions[29]}
    u64 made = rt_com_vtable("secur32", "", names, 27), t = (uptr)calloc(30, 8); memcpy((void *)t, (void *)made, 27 * 8);
    M64(t) = 1; M64(t + 5 * 8) = M64(t + 23 * 8) = 0; table = t;
  }
  pthread_mutex_unlock(&once); RET(table);
}
