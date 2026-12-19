// SPDX-License-Identifier: GPL-2.0-or-later
// comctl32 for 32-bit desktop apps: what a game's start asks of it. The common controls themselves (list views,
// tool bars, status bars: window classes) are not here, so a window of one of them is not created
// (CreateWindowEx answers ERROR_CANNOT_FIND_WND_CLASS).
#include "../rt.h"

// InitCommonControls(), ordinal 17: registers the control classes on Windows; nothing to register here
IMP(comctl32, InitCommonControls) {}
ALIAS(comctl32, "#17", InitCommonControls, 0);
// (INITCOMMONCONTROLSEX *): FALSE, the classes asked for are not registered
IMP(comctl32, InitCommonControlsEx) { RET(0); }
// (TRACKMOUSEEVENT *: cbSize, dwFlags, hwndTrack, dwHoverTime): asks for WM_MOUSELEAVE and WM_MOUSEHOVER. The
// host's pointer is the one window's while it has it, and the runtime posts neither message: the request is taken
// (TRUE) and never answered, as on Windows while the pointer stays inside and keeps moving. TME_QUERY (0x40000000)
// reads the request back: none.
IMP(comctl32, _TrackMouseEvent) {
  u64 p = ARG(0); if (!p || M32(p) < 16) { SET_LAST_ERROR(87); RET(0); return; }
  if (M32(p + 4) & 0x40000000) { M32(p + 4) = 0; M32(p + 8) = 0; M32(p + 12) = 0; }
  RET(1);
}
