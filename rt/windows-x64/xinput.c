// SPDX-License-Identifier: GPL-2.0-or-later
// xinput9_1_0.dll and xinput1_4.dll: the first controller is the host's first gamepad, the one GameInput reads (rt/gdk/gameinput.c:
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
// ---- xinput1_4.dll (Windows 8's and later): the same controller. Programs look its functions up by name or by number: 2 XInputGetState,
// 3 XInputSetState, 4 XInputGetCapabilities, 5 XInputEnable, 7 XInputGetBatteryInformation, 8 XInputGetKeystroke, 10
// XInputGetAudioDeviceIds, and 100, XInputGetState that also has the Guide button, which no host tells of ----
// XInputEnable(FALSE): until it is turned on again a connected controller is at rest
static u32 disabled;
static u32 connected(u32 user) { u32 snap[32]; if (user > 3) return ERROR_BAD_ARGUMENTS; if (user) return ERROR_DEVICE_NOT_CONNECTED; rt_pad_snapshot(snap); return snap[18] ? 0 : ERROR_DEVICE_NOT_CONNECTED; }
IMP(xinput1_4, XInputEnable) { __atomic_store_n(&disabled, ARG(0) == 0, __ATOMIC_RELAXED); }
IMP(xinput1_4, XInputGetState) {
  u64 st = ARG(1); imp_xinput9_1_0_XInputGetState(c);
  if (!R[RAX] && __atomic_load_n(&disabled, __ATOMIC_RELAXED)) memset((void *)GP(st + 4), 0, 12);
}
IMP(xinput1_4, XInputSetState) { imp_xinput9_1_0_XInputSetState(c); }
// (user, flags: 0 or XINPUT_FLAG_GAMEPAD 1, XINPUT_CAPABILITIES *, 20 bytes): a gamepad (type 1, subtype 1) with every button and
// the full range of its triggers and sticks; no rumble (its two motors 0)
IMP(xinput1_4, XInputGetCapabilities) {
  u64 p = ARG(2); u32 e = (u32)ARG(1) > 1 || !p ? ERROR_BAD_ARGUMENTS : connected((u32)ARG(0));
  if (e) { RET(e); return; }
  memset((void *)GP(p), 0, 20); M8(p) = 1; M8(p + 1) = 1; M16(p + 4) = 0xF3FF; M8(p + 6) = M8(p + 7) = 0xFF;
  for (int i = 0; i < 4; i++) M16(p + 8 + 2 * i) = 0xFFC0;   // (the sticks' resolution, as Windows gives it)
  RET(0);
}
// (user, 0 the gamepad or 1 the headset, XINPUT_BATTERY_INFORMATION *): the gamepad's is not known (0xFF, level 0); there is no headset (0)
IMP(xinput1_4, XInputGetBatteryInformation) {
  u64 p = ARG(2); u32 e = (u8)ARG(1) > 1 || !p ? ERROR_BAD_ARGUMENTS : connected((u32)ARG(0));
  if (e) { RET(e); return; }
  M8(p) = (u8)ARG(1) ? 0 : 0xFF; M8(p + 1) = 0; RET(0);
}
// (user or XUSER_INDEX_ANY 0xFF, reserved, XINPUT_KEYSTROKE *): no keystrokes are made of the buttons: ERROR_EMPTY
IMP(xinput1_4, XInputGetKeystroke) { u32 user = (u32)ARG(0), e = !ARG(2) ? ERROR_BAD_ARGUMENTS : connected(user == 0xFF ? 0 : user); RET(e ? e : 4306); }
// (user, output's id, &its characters, input's id, &its characters): no headset: empty names
IMP(xinput1_4, XInputGetAudioDeviceIds) {
  u32 e = connected((u32)ARG(0)); if (e) { RET(e); return; }
  if (ARG(1) && ARG(2) && M32(ARG(2))) M16(ARG(1)) = 0;
  if (ARG(3) && ARG(4) && M32(ARG(4))) M16(ARG(3)) = 0;
  if (ARG(2)) M32(ARG(2)) = 0; if (ARG(4)) M32(ARG(4)) = 0; RET(0);
}
ALIAS(xinput1_4, "#2", XInputGetState, -1);
ALIAS(xinput1_4, "#3", XInputSetState, -1);
ALIAS(xinput1_4, "#4", XInputGetCapabilities, -1);
ALIAS(xinput1_4, "#5", XInputEnable, -1);
ALIAS(xinput1_4, "#7", XInputGetBatteryInformation, -1);
ALIAS(xinput1_4, "#8", XInputGetKeystroke, -1);
ALIAS(xinput1_4, "#10", XInputGetAudioDeviceIds, -1);
ALIAS(xinput1_4, "#100", XInputGetState, -1);
