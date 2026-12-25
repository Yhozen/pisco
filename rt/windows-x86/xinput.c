// SPDX-License-Identifier: GPL-2.0-or-later
// xinput1_3.dll (the DirectX SDK's XInput, June 2010) for a 32-bit app: no controller is connected. Every one of
// the four user indices answers ERROR_DEVICE_NOT_CONNECTED, which is what XInput says on a PC with no pad plugged
// in, and an app then goes on with its keyboard and mouse. An index past 3, or a null pointer, is
// ERROR_BAD_ARGUMENTS. Apps import these by ordinal: 2 XInputGetState, 3 XInputSetState, 4 XInputGetCapabilities,
// 5 XInputEnable (the DLL's export table).
// xinput9_1_0.dll (Windows Vista's and later, which a program needs no DirectX set-up for) has the host's first gamepad,
// from the host's input block, as the 64-bit runtime's has (rt/windows-x64/xinput.c); no rumble.
// Not done: the same for xinput1_3.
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

// ---- xinput9_1_0.dll ----
// The host's input block (docs/spec/host.md): word 0 is odd while the host writes, 18 says a gamepad is there, 19 its
// buttons (GameInput's bits), 20 to 25 its triggers and sticks (floats). Opened when the app first asks for a gamepad
HOST("input_open") void host_input_open(uptr block);
static u32 *pad_block;
static void pad_snapshot(u32 snap[32]) {
  static pthread_mutex_t opening = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&opening);
  if (!pad_block) { u32 *b = aligned_alloc(64, 128); memset(b, 0, 128); host_input_open((uptr)b); pad_block = b; }
  pthread_mutex_unlock(&opening);
  for (int tries = 0; tries < 8; tries++) {
    u32 before = __atomic_load_n(&pad_block[0], __ATOMIC_ACQUIRE);
    memcpy(snap, pad_block, 128); __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (!(before & 1) && __atomic_load_n(&pad_block[0], __ATOMIC_ACQUIRE) == before) return;
    sched_yield();
  }
}
static s16 axis(float v) { if (!(v > -1)) v = -1; if (v > 1) v = 1; return (s16)(v < 0 ? v * 32768 : v * 32767); }
static u8 trigger(float v) { if (!(v > 0)) v = 0; if (v > 1) v = 1; return (u8)(v * 255 + 0.5f); }
// (user index, XINPUT_STATE *): the packet number, then XINPUT_GAMEPAD: buttons, triggers, sticks
IMP(xinput9_1_0, XInputGetState) {
  static const u16 bits[14] = {0x0010, 0x0020, 0x1000, 0x2000, 0x4000, 0x8000, 0x0001, 0x0002, 0x0004, 0x0008, 0x0100, 0x0200, 0x0040, 0x0080};
  u32 user = (u32)ARG(0), st = (u32)ARG(1), snap[32]; if (user > 3 || !st) { RET(ERROR_BAD_ARGUMENTS); return; }
  if (user) { RET(ERROR_DEVICE_NOT_CONNECTED); return; }
  pad_snapshot(snap); if (!snap[18]) { RET(ERROR_DEVICE_NOT_CONNECTED); return; }
  float f[6]; memcpy(f, &snap[20], sizeof f); u16 b = 0; for (int i = 0; i < 14; i++) if (snap[19] >> i & 1) b |= bits[i];
  M32(st) = snap[0] >> 1; M16(st + 4) = b; M8(st + 6) = trigger(f[0]); M8(st + 7) = trigger(f[1]);
  for (int i = 0; i < 4; i++) M16(st + 8 + 2 * i) = (u16)axis(f[2 + i]);
  RET(0);
}
