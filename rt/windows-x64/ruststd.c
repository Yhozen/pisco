// SPDX-License-Identifier: GPL-2.0-or-later
// What a Rust program on Windows asks for beyond the other files here: its standard library's imports (random numbers, names compared
// without regard to case, overlapped reads and writes with a completion routine), winit's (the window library's wait, characters of a
// layout), and the C runtime's fused multiply-add. First met in Horizon (docs/horizon.md).
#include "../rt.h"
#include <math.h>
#include <wctype.h>

u32 rt_random32(void);   // rt/ucrt.c
// (buffer, bytes): always TRUE. The base's generator, as BCryptGenRandom's
IMP(bcryptprimitives, ProcessPrng) {
  u64 p = ARG(0), n = ARG(1);
  for (u64 i = 0; i < n; i += 4) { u32 v = rt_random32(); memcpy((void *)GP(p + i), &v, n - i < 4 ? n - i : 4); }
  RET(1);
}
IMP(ucrtbase, fma) { DRET(fma(DA(0), DA(1), DA(2))); }
IMP(ucrtbase, fmaf) { FRET(fmaf(FA(0), FA(1), FA(2))); }

// (string, characters or -1, string, characters or -1, ignore case): CSTR_LESS_THAN 1, EQUAL 2, GREATER_THAN 3, by the
// UTF-16 units; without regard to case, by their upper-case forms, one unit at a time as the system's table has them
IMP(kernel32, CompareStringOrdinal) {
  u64 a = ARG(0), b = ARG(2); s64 n = (s32)ARG(1), m = (s32)ARG(3); int fold = (u32)ARG(4) != 0;
  if (!a || !b || n < -1 || m < -1) { SET_LAST_ERROR(87); RET(0); return; }
  if (n < 0) for (n = 0; M16(a + 2 * n);) n++;
  if (m < 0) for (m = 0; M16(b + 2 * m);) m++;
  for (s64 i = 0; i < n && i < m; i++) {
    u32 x = M16(a + 2 * i), y = M16(b + 2 * i);
    if (fold && x != y) {
      if (x >= 'a' && x <= 'z') x -= 32; else if (x > 127) x = (u32)towupper((wint_t)x) & 0xFFFF;
      if (y >= 'a' && y <= 'z') y -= 32; else if (y > 127) y = (u32)towupper((wint_t)y) & 0xFFFF;
    }
    if (x != y) { RET(x < y ? 1 : 3); return; }
  }
  RET(n < m ? 1 : n == m ? 2 : 3);
}

// (from, to, progress routine, its data, &cancel, flags): COPY_FILE_FAIL_IF_EXISTS 1. The routine is not called: it is
// how std::fs::copy learns the size, which it then has as 0
void imp_kernel32_CopyFileW(Cpu *c);
IMP(kernel32, CopyFileExW) {
  u64 routine = ARG(2), data = ARG(3), to = ARG(1), r8 = R[8]; u32 flags = (u32)ARG(5); (void)to;
  R[8] = flags & 1; imp_kernel32_CopyFileW(c); R[8] = r8;
  static int told; if (routine && data && R[RAX] && !told++) rt_log("kernel32: CopyFileEx: its progress routine is not called");
}
IMP(kernel32, UnlockFile) { if (!rt_handle_get(ARG(0))) { SET_LAST_ERROR(6); RET(0); return; } RET(1); }
void imp_kernel32_GetTimeZoneInformation(Cpu *c);
IMP(kernel32, GetTimeZoneInformationForYear) { // (year, the zone or 0, TIME_ZONE_INFORMATION): the zone's rule, the same for every year
  u64 rcx = R[RCX]; R[RCX] = ARG(2); imp_kernel32_GetTimeZoneInformation(c); R[RCX] = rcx; RET(1);
}

IMP(user32, IsProcessDPIAware) { RET(1); }
void imp_user32_InvalidateRect(Cpu *c);
IMP(user32, InvalidateRgn) { imp_user32_InvalidateRect(c); }
IMP(user32, CreateIcon) { RET(0x10001); }   // (as CreateIconIndirect's: no icon is shown)
void imp_user32_MapVirtualKeyW(Cpu *c); void imp_user32_ToUnicode(Cpu *c); void imp_user32_MsgWaitForMultipleObjects(Cpu *c);
IMP(user32, MapVirtualKeyExW) { imp_user32_MapVirtualKeyW(c); }   // (code, type, layout): there is one layout
IMP(user32, ToUnicodeEx) { imp_user32_ToUnicode(c); }             // (.., layout)
// (count, handles, milliseconds, QS_* mask, MWMO_WAITALL 1 | ALERTABLE 2 | INPUTAVAILABLE 4): MsgWaitForMultipleObjects' answers
IMP(user32, MsgWaitForMultipleObjectsEx) {
  u64 r8 = R[8], r9 = R[9], ms = ARG(2), mask = ARG(3), flags = ARG(4), sp = R[RSP];
  R[8] = flags & 1; R[9] = (u32)ms; u64 fifth = M64(sp + 40); M64(sp + 40) = (u32)mask;
  imp_user32_MsgWaitForMultipleObjects(c);
  M64(sp + 40) = fifth; R[8] = r8; R[9] = r9;
}
IMP(imm32, ImmAssociateContextEx) { RET(1); }   // (window, context, flags): there is no IME
IMP(dwmapi, DwmEnableBlurBehindWindow) { RET(0); }
IMP(shell32, DragQueryFileW) { RET(0); }        // nothing is dropped on the window
IMP(shell32, DragFinish) {}
IMP(oleaut32, SetErrorInfo) { RET(0); }
IMP(advapi32, ImpersonateAnonymousToken) { SET_LAST_ERROR(5); RET(0); }   // ERROR_ACCESS_DENIED
IMP(advapi32, RevertToSelf) { RET(1); }
IMP(ws2_32, WSADuplicateSocketW) { RET(~0u); }  // (SOCKET_ERROR: there is no other process to give one)
