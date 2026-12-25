// SPDX-License-Identifier: GPL-2.0-or-later
// Random numbers as Windows Vista and later give them (bcrypt.dll), and the certificate stores of a PC whose stores are
// empty (crypt32.dll): every store opens and holds nothing, so a program that wants the system's root certificates gets none.
#include "../rt.h"
enum { STATUS_INVALID_HANDLE = (int)0xC0000008u, STATUS_INVALID_PARAMETER = (int)0xC000000Du };

u32 rt_random32(void);   // rt/ucrt.c
// (algorithm or 0, buffer, bytes, flags): from the base's generator (rt_random32), as RtlGenRandom's. No algorithm needs
// BCRYPT_USE_SYSTEM_PREFERRED_RNG (2). BCRYPT_RNG_ALG_HANDLE (0x81) is the only one there is: no provider is ever opened
IMP(bcrypt, BCryptGenRandom) {
  u64 p = ARG(1); u32 n = (u32)ARG(2);
  if (ARG(0) ? ARG(0) != 0x81 : !((u32)ARG(3) & 2)) { RET((u32)STATUS_INVALID_HANDLE); return; }
  if (!p && n) { RET((u32)STATUS_INVALID_PARAMETER); return; }
  for (u32 i = 0; i < n; i += 4) { u32 v = rt_random32(); memcpy((void *)GP(p + i), &v, n - i < 4 ? n - i : 4); }
  RET(0);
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
