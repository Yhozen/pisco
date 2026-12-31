// SPDX-License-Identifier: GPL-2.0-or-later
// user32's window station, for Windows desktop apps of either width: OpenSSL asks whether a user is there to see a
// message box before it seeds its random numbers.
#include "../rt.h"

static u64 fail(Cpu *c, u32 e) { SET_LAST_ERROR(e); return 0; }
// The session's window station: a user's, visible (UOI_FLAGS 1: 12 bytes), by the name Windows has for it (UOI_NAME 2, UOI_TYPE 3)
IMP(user32, GetProcessWindowStation) { RET(0x10020); }
IMP(user32, GetUserObjectInformationW) { // (object, what, buffer, bytes, &bytes needed)
  u32 what = (u32)ARG(1), n; const char *t = what == 2 ? "WinSta0" : "WindowStation"; if (ARG(0) != 0x10020) { RET(fail(c, 6)); return; }
  if (what < 1 || what > 3) { RET(fail(c, 87)); return; }
  n = what == 1 ? 12 : 2 * ((u32)strlen(t) + 1); if (ARG(4)) M32(ARG(4)) = n;
  if (!ARG(2) || (u32)ARG(3) < n) { RET(fail(c, 122)); return; }
  if (what == 1) { M32(ARG(2)) = 0; M32(ARG(2) + 4) = 0; M32(ARG(2) + 8) = 1; } else for (u32 i = 0; i < n / 2; i++) M16(ARG(2) + 2 * i) = (u8)t[i];
  RET(1);
}
