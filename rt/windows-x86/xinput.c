// SPDX-License-Identifier: GPL-2.0-or-later
// xinput1_3.dll (the DirectX SDK's XInput, June 2010) for a 32-bit app: the first controller is the host's first gamepad
// (rt/pad.c: the browser's, or the page's touch controls), as in the 64-bit runtime (rt/windows-x64/xinput.c). The other
// three are never connected, and neither is the first while the host has none: ERROR_DEVICE_NOT_CONNECTED, and an app
// goes on with its keyboard and mouse. An index past 3, or a null pointer, is ERROR_BAD_ARGUMENTS. Vibration is accepted
// and not played. Apps import these by name or by ordinal: 2 XInputGetState, 3 XInputSetState, 4 XInputGetCapabilities,
// 5 XInputEnable, 6 XInputGetDSoundAudioDeviceGuids, 7 XInputGetBatteryInformation, 8 XInputGetKeystroke (the DLL's export
// table).
#include "../rt.h"
#include "../pad.h"
#define ERROR_DEVICE_NOT_CONNECTED 1167
#define ERROR_BAD_ARGUMENTS 160

// GameInputGamepadButtons (the block's word 19) to XINPUT_GAMEPAD's buttons, bit for bit: Menu START, View BACK, A, B, X,
// Y, the d-pad's up, down, left, right, the shoulders, the sticks pressed
static const u16 xbuttons[14] = {0x0010, 0x0020, 0x1000, 0x2000, 0x4000, 0x8000, 0x0001, 0x0002, 0x0004, 0x0008, 0x0100, 0x0200, 0x0040, 0x0080};
static s16 axis(float v) { if (!(v > -1)) v = -1; if (v > 1) v = 1; return (s16)(v < 0 ? v * 32768 : v * 32767); }
static u8 trigger(float v) { if (!(v > 0)) v = 0; if (v > 1) v = 1; return (u8)(v * 255 + 0.5f); }
static u32 disabled;   // XInputEnable(FALSE): until it is turned on again a connected controller is at rest
static u32 pad(u32 user, u32 snap[32]) { if (user > 3) return ERROR_BAD_ARGUMENTS; if (user) return ERROR_DEVICE_NOT_CONNECTED; rt_pad_snapshot(snap); return snap[18] ? 0 : ERROR_DEVICE_NOT_CONNECTED; }

// (user index, XINPUT_STATE *): the packet number (+0, changes when the state does), then XINPUT_GAMEPAD (+4):
// buttons, the triggers (0..255), the sticks (-32768..32767, up positive)
IMP(xinput1_3, XInputGetState) {
  u32 snap[32], e = ARG(1) ? pad((u32)ARG(0), snap) : ERROR_BAD_ARGUMENTS; u64 st = ARG(1);
  if (e) { RET(e); return; }
  float f[6]; memcpy(f, &snap[20], sizeof f);
  u16 b = 0; for (int i = 0; i < 14; i++) if (snap[19] & (1u << i)) b |= xbuttons[i];
  M32(st) = snap[0] >> 1; M16(st + 4) = b; M8(st + 6) = trigger(f[0]); M8(st + 7) = trigger(f[1]);
  for (int i = 0; i < 4; i++) M16(st + 8 + 2 * i) = (u16)axis(f[2 + i]);
  if (__atomic_load_n(&disabled, __ATOMIC_RELAXED)) memset((void *)GP(st + 4), 0, 12);
  RET(0);
}
// (user index, XINPUT_VIBRATION *)
IMP(xinput1_3, XInputSetState) { u32 snap[32]; RET(ARG(1) ? pad((u32)ARG(0), snap) : ERROR_BAD_ARGUMENTS); }
// (user index, flags: 0 or XINPUT_FLAG_GAMEPAD 1, XINPUT_CAPABILITIES *, 20 bytes): a gamepad (type 1, subtype 1) with every
// button and the full range of its triggers and sticks; no rumble (its two motors 0)
IMP(xinput1_3, XInputGetCapabilities) {
  u64 p = ARG(2); u32 snap[32], e = (u32)ARG(1) > 1 || !p ? ERROR_BAD_ARGUMENTS : pad((u32)ARG(0), snap);
  if (e) { RET(e); return; }
  memset((void *)GP(p), 0, 20); M8(p) = 1; M8(p + 1) = 1; M16(p + 4) = 0xF3FF; M8(p + 6) = M8(p + 7) = 0xFF;
  for (int i = 0; i < 4; i++) M16(p + 8 + 2 * i) = 0xFFC0;   // (the sticks' resolution, as Windows gives it)
  RET(0);
}
IMP(xinput1_3, XInputEnable) { __atomic_store_n(&disabled, ARG(0) == 0, __ATOMIC_RELAXED); }   // (BOOL enable)
// (user, 0 the gamepad or 1 the headset, XINPUT_BATTERY_INFORMATION *): the gamepad's is not known (0xFF, level 0); there is no headset (0)
IMP(xinput1_3, XInputGetBatteryInformation) {
  u64 p = ARG(2); u32 snap[32], e = (u8)ARG(1) > 1 || !p ? ERROR_BAD_ARGUMENTS : pad((u32)ARG(0), snap);
  if (e) { RET(e); return; }
  M8(p) = (u8)ARG(1) ? 0 : 0xFF; M8(p + 1) = 0; RET(0);
}
// (user or 0xFF for any, reserved, XINPUT_KEYSTROKE *): the buttons are not made into keystrokes: none waits, ERROR_EMPTY
IMP(xinput1_3, XInputGetKeystroke) { u32 snap[32], user = (u32)ARG(0), e = !ARG(2) ? ERROR_BAD_ARGUMENTS : pad(user == 0xFF ? 0 : user, snap); RET(e ? e : 4306); }
// (user, GUID *playing, GUID *recording): the controller has no headset: GUID_NULL for both
IMP(xinput1_3, XInputGetDSoundAudioDeviceGuids) {
  u32 snap[32], e = !ARG(1) || !ARG(2) ? ERROR_BAD_ARGUMENTS : pad((u32)ARG(0), snap);
  if (!e) { memset((void *)GP(ARG(1)), 0, 16); memset((void *)GP(ARG(2)), 0, 16); }
  RET(e);
}
ALIAS(xinput1_3, "#2", XInputGetState, 8);
ALIAS(xinput1_3, "#3", XInputSetState, 8);
ALIAS(xinput1_3, "#4", XInputGetCapabilities, 12);
ALIAS(xinput1_3, "#5", XInputEnable, 4);
ALIAS(xinput1_3, "#6", XInputGetDSoundAudioDeviceGuids, 12);
ALIAS(xinput1_3, "#7", XInputGetBatteryInformation, 12);
ALIAS(xinput1_3, "#8", XInputGetKeystroke, 12);

// ---- xinput9_1_0.dll: Windows Vista's and later, for which a program needs no DirectX set-up. The same four functions, by name ----
IMP(xinput9_1_0, XInputGetState) { imp_xinput1_3_XInputGetState(c); }
IMP(xinput9_1_0, XInputSetState) { imp_xinput1_3_XInputSetState(c); }
IMP(xinput9_1_0, XInputGetCapabilities) { imp_xinput1_3_XInputGetCapabilities(c); }
IMP(xinput9_1_0, XInputGetDSoundAudioDeviceGuids) { imp_xinput1_3_XInputGetDSoundAudioDeviceGuids(c); }
