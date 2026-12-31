// SPDX-License-Identifier: GPL-2.0-or-later
// secur32.dll for 32-bit desktop apps: the security support providers' interface (SSPI) of a PC with no security package.
// A program gets the table of functions (InitSecurityInterfaceA), as libcurl does when it starts, and is then told of every
// package it names that there is none (SEC_E_SECPKG_NOT_FOUND): no secure connection is made, and there is no network here.
#include "../rt.h"

#define SEC_E_SECPKG_NOT_FOUND 0x80090305u
#define SEC_E_INVALID_HANDLE 0x80090301u
void rt_import_set_pop(u64 addr, int bytes);            // process.c
u64 rt_method_import(const char *dll, const char *name);

IMP(secur32, EnumerateSecurityPackagesA) { if (ARG(0)) M32(ARG(0)) = 0; if (ARG(1)) M32(ARG(1)) = 0; RET(0); }   // (&count, &packages)
IMP(secur32, AcquireCredentialsHandleA) { RET(SEC_E_SECPKG_NOT_FOUND); }
IMP(secur32, QuerySecurityPackageInfoA) { if (ARG(1)) M32(ARG(1)) = 0; RET(SEC_E_SECPKG_NOT_FOUND); }
IMP(secur32, FreeContextBuffer) { RET(0); }
// what takes credentials or a context: nobody was given any
IMP(secur32, QueryCredentialsAttributesA) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, FreeCredentialsHandle) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, InitializeSecurityContextA) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, AcceptSecurityContext) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, CompleteAuthToken) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, DeleteSecurityContext) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, ApplyControlToken) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, QueryContextAttributesA) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, ImpersonateSecurityContext) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, RevertSecurityContext) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, MakeSignature) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, VerifySignature) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, ExportSecurityContext) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, ImportSecurityContextA) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, AddCredentialsA) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, QuerySecurityContextToken) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, EncryptMessage) { RET(SEC_E_INVALID_HANDLE); }
IMP(secur32, DecryptMessage) { RET(SEC_E_INVALID_HANDLE); }

// SecurityFunctionTableA, version 1: a number, then the functions in this order (0: a reserved place)
IMP(secur32, InitSecurityInterfaceA) {
  static const struct { const char *name; int bytes; } f[26] = {
    {"EnumerateSecurityPackagesA", 8}, {"QueryCredentialsAttributesA", 12}, {"AcquireCredentialsHandleA", 36}, {"FreeCredentialsHandle", 4}, {0, 0},
    {"InitializeSecurityContextA", 48}, {"AcceptSecurityContext", 36}, {"CompleteAuthToken", 8}, {"DeleteSecurityContext", 4}, {"ApplyControlToken", 8},
    {"QueryContextAttributesA", 12}, {"ImpersonateSecurityContext", 4}, {"RevertSecurityContext", 4}, {"MakeSignature", 16}, {"VerifySignature", 16},
    {"FreeContextBuffer", 4}, {"QuerySecurityPackageInfoA", 8}, {0, 0}, {0, 0}, {"ExportSecurityContext", 16}, {"ImportSecurityContextA", 16},
    {"AddCredentialsA", 32}, {0, 0}, {"QuerySecurityContextToken", 8}, {"EncryptMessage", 16}, {"DecryptMessage", 16}};
  static u32 table[27]; static pthread_mutex_t once = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&once);
  if (!table[0]) {
    for (int i = 0; i < 26; i++) if (f[i].name) { u64 a = rt_method_import("secur32", f[i].name); if (!a) rt_fatal("secur32.dll: no %s", f[i].name); rt_import_set_pop(a, f[i].bytes); table[1 + i] = (u32)a; }
    table[0] = 1;
  }
  pthread_mutex_unlock(&once); RET((u32)(uptr)table);
}
