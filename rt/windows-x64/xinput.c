// SPDX-License-Identifier: GPL-2.0-or-later
// xinput9_1_0.dll: the first controller is the host's first gamepad, the one GameInput reads (rt/gdk/gameinput.c:
// the host's input block, written by the page from the browser's gamepads or its touch controls). The other three
// are never connected. Vibration is accepted and not played: the host has no rumble.
#include "rt.h"

u32 *rt_pad_block(void);
void rt_pad_snapshot(u32 snap[32]);
#define ERROR_DEVICE_NOT_CONNECTED 1167
#define ERROR_BAD_ARGUMENTS 160

// GameInputGamepadButtons (the block's word 19) to XINPUT_GAMEPAD's buttons, bit for bit
static const u16 xbuttons[14] = {
  0x0010, 0x0020,           // Menu: START, View: BACK
  0x1000, 0x2000, 0x4000, 0x8000,   // A, B, X, Y
  0x0001, 0x0002, 0x0004, 0x0008,   // the d-pad: up, down, left, right
  0x0100, 0x0200,           // the shoulders: left, right
  0x0040, 0x0080};          // the sticks pressed: left, right
static s16 axis(float v) { if (!(v > -1)) v = -1; if (v > 1) v = 1; return (s16)(v < 0 ? v * 32768 : v * 32767); }
static u8 trigger(float v) { if (!(v > 0)) v = 0; if (v > 1) v = 1; return (u8)(v * 255 + 0.5f); }

// (user index, XINPUT_STATE *): the packet number (+0, changes when the state does), then XINPUT_GAMEPAD (+4):
// buttons, the triggers (0..255), the sticks (-32768..32767, up positive)
IMP(xinput9_1_0, XInputGetState) {
  u32 user = (u32)ARG(0); u64 st = ARG(1);
  if (user > 3 || !st) { RET(ERROR_BAD_ARGUMENTS); return; }
  if (user) { RET(ERROR_DEVICE_NOT_CONNECTED); return; }
  u32 snap[32]; rt_pad_snapshot(snap);
  if (!snap[18]) { RET(ERROR_DEVICE_NOT_CONNECTED); return; }
  float f[6]; memcpy(f, &snap[20], sizeof f);
  u16 b = 0; for (int i = 0; i < 14; i++) if (snap[19] & (1u << i)) b |= xbuttons[i];
  M32(st) = snap[0] >> 1; M16(st + 4) = b; M8(st + 6) = trigger(f[0]); M8(st + 7) = trigger(f[1]);
  M16(st + 8) = (u16)axis(f[2]); M16(st + 10) = (u16)axis(f[3]); M16(st + 12) = (u16)axis(f[4]); M16(st + 14) = (u16)axis(f[5]);
  RET(0);
}
// (user index, XINPUT_VIBRATION *): accepted for a connected controller
IMP(xinput9_1_0, XInputSetState) {
  u32 user = (u32)ARG(0);
  if (user > 3 || !ARG(1)) { RET(ERROR_BAD_ARGUMENTS); return; }
  u32 snap[32]; rt_pad_snapshot(snap);
  RET(!user && snap[18] ? 0 : ERROR_DEVICE_NOT_CONNECTED);
}
