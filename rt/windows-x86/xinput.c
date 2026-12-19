// SPDX-License-Identifier: GPL-2.0-or-later
// xinput1_3.dll (the DirectX SDK's XInput, June 2010) for a 32-bit app: no controller is connected. Every one of
// the four user indices answers ERROR_DEVICE_NOT_CONNECTED, which is what XInput says on a PC with no pad plugged
// in, and an app then goes on with its keyboard and mouse. An index past 3, or a null pointer, is
// ERROR_BAD_ARGUMENTS. Apps import these by ordinal: 2 XInputGetState, 3 XInputSetState, 4 XInputGetCapabilities,
// 5 XInputEnable (the DLL's export table).
// Not done: the host's gamepad, which the 64-bit runtime's xinput9_1_0 reads from the input block (rt/windows-x64/xinput.c).
#include "../rt.h"
#define ERROR_DEVICE_NOT_CONNECTED 1167
#define ERROR_BAD_ARGUMENTS 160

// (user index, XINPUT_STATE *)
IMP(xinput1_3, XInputGetState) { RET((u32)ARG(0) > 3 || !ARG(1) ? ERROR_BAD_ARGUMENTS : ERROR_DEVICE_NOT_CONNECTED); }
// (user index, XINPUT_VIBRATION *)
IMP(xinput1_3, XInputSetState) { RET((u32)ARG(0) > 3 || !ARG(1) ? ERROR_BAD_ARGUMENTS : ERROR_DEVICE_NOT_CONNECTED); }
// (user index, flags, XINPUT_CAPABILITIES *): flags 0 or XINPUT_FLAG_GAMEPAD (1)
IMP(xinput1_3, XInputGetCapabilities) { RET((u32)ARG(0) > 3 || (u32)ARG(1) > 1 || !ARG(2) ? ERROR_BAD_ARGUMENTS : ERROR_DEVICE_NOT_CONNECTED); }
// (BOOL enable): nothing to turn on or off
IMP(xinput1_3, XInputEnable) {}
ALIAS(xinput1_3, "#2", XInputGetState, 8);
ALIAS(xinput1_3, "#3", XInputSetState, 8);
ALIAS(xinput1_3, "#4", XInputGetCapabilities, 12);
ALIAS(xinput1_3, "#5", XInputEnable, 4);
