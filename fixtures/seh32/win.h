// SPDX-License-Identifier: GPL-2.0-or-later
// What the fixtures use of Windows and of the C runtime DLL, declared by hand: no Windows SDK, no Microsoft header.
#ifndef SEH32_WIN_H
#define SEH32_WIN_H
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned long DWORD;
typedef struct EXCEPTION_RECORD {
  DWORD ExceptionCode, ExceptionFlags; struct EXCEPTION_RECORD *ExceptionRecord; void *ExceptionAddress;
  DWORD NumberParameters, ExceptionInformation[15];
} EXCEPTION_RECORD;
typedef struct CONTEXT {   // the 32-bit one, 0x2CC bytes
  DWORD ContextFlags, Dr[6], Float[28], SegGs, SegFs, SegEs, SegDs, Edi, Esi, Ebx, Edx, Ecx, Eax, Ebp, Eip, SegCs, EFlags, Esp, SegSs;
  unsigned char Extended[512];
} CONTEXT;
typedef struct EXCEPTION_POINTERS { EXCEPTION_RECORD *ExceptionRecord; CONTEXT *ContextRecord; } EXCEPTION_POINTERS;
#define EXCEPTION_EXECUTE_HANDLER 1
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define EXCEPTION_NONCONTINUABLE 1
#define IMPORT __declspec(dllimport)
IMPORT void __stdcall RaiseException(DWORD code, DWORD flags, DWORD count, const DWORD *arguments);
IMPORT void __stdcall RtlUnwind(void *frame, void *ip, EXCEPTION_RECORD *record, void *value);
IMPORT void *__stdcall SetUnhandledExceptionFilter(long (__stdcall *filter)(EXCEPTION_POINTERS *));
IMPORT char *__stdcall GetCommandLineA(void);
IMPORT void *__stdcall CreateThread(void *security, DWORD stack, DWORD (__stdcall *start)(void *), void *parameter, DWORD flags, DWORD *id);
IMPORT DWORD __stdcall WaitForSingleObject(void *handle, DWORD ms);
IMPORT int __stdcall CloseHandle(void *handle);
IMPORT int __cdecl printf(const char *format, ...);
IMPORT void __cdecl exit(int code);
IMPORT char *__cdecl strstr(const char *s, const char *sub);
IMPORT void __cdecl qsort(void *base, unsigned count, unsigned size, int (__cdecl *compare)(const void *, const void *));
typedef int jmp_buf[16];
IMPORT int __cdecl _setjmp3(jmp_buf, int count, ...) __attribute__((returns_twice));
IMPORT void __cdecl longjmp(jmp_buf, int value) __attribute__((noreturn));
#define setjmp(b) _setjmp3((b), 0)
#ifdef __cplusplus
}
#endif
#endif
