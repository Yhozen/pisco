// SPDX-License-Identifier: GPL-2.0-or-later
// GameInput (v0): the keyboard, the mouse and the gamepad, as readings.
#include "gdk.h"
#include "input.h"

// ---- GameInput: an IGameInput whose methods are runtime functions; slots follow GameInput's v0 interface order.
// The keyboard and the mouse are the app's one keyboard and mouse state (rt/input.c: the page's events under Pointer
// Lock, or a session's steps), the one DirectInput and user32 read too. The gamepad is the host's input block in
// shared memory (below; libScePad reads its keys, rt/ps5/pad.c). A reading is a snapshot: what GetCurrentReading
// saw, kept until it is released. ----
HOST("input_open") void host_input_open(uptr block);   // the host writes the first gamepad and the keys held into this block of 32 words: 0 a sequence, odd while the host writes, 1 the number of keys, 2..17 the keys (virtual key | scan code << 8), 18 gamepad connected, 19 its buttons (GameInputGamepadButtons), 20..25 floats (left trigger, right trigger, left x, left y, right x, right y)
static u32 *input_block;
static u64 gameinput, vt_reading;
#define KIND_KEYBOARD 0x10u
#define KIND_MOUSE 0x20u
#define KIND_GAMEPAD 0x40000u
#define READING_NOT_FOUND 0x838A0003u   // GAMEINPUT_E_READING_NOT_FOUND
enum { MAX_KEYS = 32 };
typedef struct {
  u64 vtbl; u32 magic, kind, seq, refs; u64 time;
  u32 keys; u8 scan[MAX_KEYS];                       // the keyboard: DirectInput scan codes of the keys down
  u32 buttons; s64 x, y, wheel_x, wheel_y;           // the mouse (GameInputMouseState v0); the gamepad's buttons
  u32 pad[6];                                        // the gamepad's triggers and sticks (floats)
} Reading;
static Reading *reading(u64 p) { Reading *r = (Reading *)GP(p); return p && r->magic == 0x52454144u ? r : 0; }

// The mouse's position is the sum of every motion (GameInputMouseState: an app takes the difference of two
// readings); rt/input.c keeps it in 32 bits, widened here so that it never wraps
static pthread_mutex_t mouse_lock = PTHREAD_MUTEX_INITIALIZER;
static s64 wide(s64 *acc, s32 *last, s32 now) { *acc += (s32)((u32)now - (u32)*last); *last = now; return *acc; }
static void mouse_snapshot(Reading *r) {
  static s64 x, y, wheel; static s32 lx, ly, lw;
  const u8 *b = input_mouse_buttons();
  pthread_mutex_lock(&mouse_lock);   // (the position read inside: two readers in turn widen it in order)
  s32 nx, ny, nw; input_mouse_position(&nx, &ny, &nw);
  r->x = wide(&x, &lx, nx); r->y = wide(&y, &ly, ny); r->wheel_y = wide(&wheel, &lw, nw); r->wheel_x = 0;
  pthread_mutex_unlock(&mouse_lock);
  // GameInputMouseButtons: left 1, right 2, middle 4, button 4 8, button 5 0x10 (rt/input.c: 0 left, 1 right, 2 middle, 3, 4)
  r->buttons = 0; for (int i = 0; i < 5; i++) if (b[i]) r->buttons |= 1u << i;
}
// The block, opened once for the app: GameInput and XInput (rt/windows-x64/xinput.c) read the same one
u32 *rt_pad_block(void) {
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&lock);
  if (!input_block) { u32 *b = aligned_alloc(64, 128); memset(b, 0, 128); host_input_open((uptr)b); __atomic_store_n(&input_block, b, __ATOMIC_RELEASE); }
  pthread_mutex_unlock(&lock);
  return input_block;
}
// The gamepad's words, whole: a copy the host did not write into while it was taken
void rt_pad_snapshot(u32 snap[32]) {
  if (!input_block) rt_pad_block();
  for (int tries = 0; tries < 8; tries++) {
    u32 s0 = __atomic_load_n(&input_block[0], __ATOMIC_ACQUIRE);
    memcpy(snap, input_block, 32 * 4);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (!(s0 & 1) && __atomic_load_n(&input_block[0], __ATOMIC_ACQUIRE) == s0) return;
    sched_yield();
  }   // a host that keeps writing: the last copy
}

IMP(gameinput, IGameInput_QueryInterface) { M64(ARG(2)) = ARG(0); RET(S_OK); }
IMP(gameinput, IGameInput_AddRef) { RET(2); }
IMP(gameinput, IGameInput_Release) { RET(1); }
IMP(gameinput, IGameInput_GetCurrentTimestamp) { RET(now_us()); }
IMP(gameinput, IGameInput_GetCurrentReading) { // (kind, device, &reading): the gamepad's, the keyboard's or the mouse's, the first the kind asks for
  u32 kind = (u32)ARG(1); u64 out = ARG(3);
  if (out) M64(out) = 0;
  if (!input_block || !out) { RET(READING_NOT_FOUND); return; }
  u32 snap[32]; rt_pad_snapshot(snap);
  u32 k = kind & KIND_GAMEPAD && snap[18] ? KIND_GAMEPAD : kind & KIND_KEYBOARD ? KIND_KEYBOARD : kind & KIND_MOUSE ? KIND_MOUSE : 0;
  if (!k) { RET(READING_NOT_FOUND); return; }
  Reading *r = aligned_alloc(16, sizeof(Reading)); memset(r, 0, sizeof *r);
  r->vtbl = vt_reading; r->magic = 0x52454144u; r->kind = k; r->refs = 1; r->time = now_us();
  if (k == KIND_GAMEPAD) { r->seq = snap[0] >> 1; r->buttons = snap[19]; memcpy(r->pad, &snap[20], sizeof r->pad); }
  else {
    input_poll();   // what the page sent since
    r->seq = input_event_count();
    if (k == KIND_KEYBOARD) { const u8 *keys = input_keys(); for (u32 s = 1; s < 256 && r->keys < MAX_KEYS; s++) if (keys[s]) r->scan[r->keys++] = (u8)s; }
    else mouse_snapshot(r);
  }
  M64(out) = (uptr)r; RET(S_OK);
}
IMP(gameinput, IGameInput_RegisterDeviceCallback) { // (device, kind, status filter, enumeration, context, callback, &token): no devices are announced
  u64 tok = ARG(7); if (tok) M64(tok) = 1; RET(S_OK);
}
IMP(gameinput, IGameInput_RegisterReadingCallback) { u64 tok = ARG(6); if (tok) M64(tok) = 2; RET(S_OK); }
IMP(gameinput, IGameInput_RegisterSystemButtonCallback) { u64 tok = ARG(5); if (tok) M64(tok) = 3; RET(S_OK); }
IMP(gameinput, IGameInput_RegisterKeyboardLayoutCallback) { u64 tok = ARG(4); if (tok) M64(tok) = 4; RET(S_OK); }
IMP(gameinput, IGameInput_StopCallback) {}
IMP(gameinput, IGameInput_UnregisterCallback) { RET(1); }
IMP(gameinput, IGameInput_SetFocusPolicy) {}
IMP(gameinput, IGameInput_Stub) { RET(E_NOTIMPL); }
IMP(gameinput, Reading_QueryInterface) { M64(ARG(2)) = ARG(0); RET(S_OK); }
IMP(gameinput, Reading_AddRef) { Reading *r = reading(ARG(0)); RET(r ? ++r->refs : 1); }
IMP(gameinput, Reading_Release) { Reading *r = reading(ARG(0)); if (!r) { RET(0); return; } u32 n = --r->refs; if (!n) { r->magic = 0; free(r); } RET(n); }
IMP(gameinput, Reading_GetInputKind) { Reading *r = reading(ARG(0)); RET(r ? r->kind : 0); }
IMP(gameinput, Reading_GetSequenceNumber) { Reading *r = reading(ARG(0)); RET(r ? r->seq : 0); }
IMP(gameinput, Reading_GetTimestamp) { Reading *r = reading(ARG(0)); RET(r ? r->time : 0); }
IMP(gameinput, Reading_GetDevice) { if (ARG(1)) M64(ARG(1)) = 0; }
IMP(gameinput, Reading_Zero) { RET(0); }
IMP(gameinput, Reading_GetKeyCount) { Reading *r = reading(ARG(0)); RET(r && r->kind == KIND_KEYBOARD ? r->keys : 0); }
// (max count, GameInputKeyState[]) -> count. A key state (12 bytes): the scan code (0xE0xx for an extended key), the
// code point of the key's glyph, the virtual key (left and right Shift, Ctrl and Alt apart: rt/input.c; 0 for a key
// that table does not name), dead or not
IMP(gameinput, Reading_GetKeyState) {
  Reading *r = reading(ARG(0)); u32 max = (u32)ARG(1), n = 0; u64 out = ARG(2);
  if (r && r->kind == KIND_KEYBOARD && out) for (; n < r->keys && n < max; n++) {
    u32 s = r->scan[n], vk = input_vk_of_scan(s); u64 e = out + 12ull * n;
    M32(e) = s & 0x80 ? 0xE000 | (s & 0x7F) : s;
    M32(e + 4) = vk >= 'A' && vk <= 'Z' ? vk + 32 : (vk >= '0' && vk <= '9') || vk == ' ' ? vk : 0;
    M8(e + 8) = (u8)vk; M8(e + 9) = 0;
  }
  RET(n);
}
IMP(gameinput, Reading_GetMouseState) { // (GameInputMouseState*) -> bool; v0: buttons, then positionX, positionY, wheelX, wheelY (int64)
  Reading *r = reading(ARG(0)); u64 m = ARG(1);
  if (!m) { RET(0); return; }
  memset((void *)GP(m), 0, 40);
  if (!r || r->kind != KIND_MOUSE) { RET(0); return; }
  M32(m) = r->buttons; M64(m + 8) = (u64)r->x; M64(m + 16) = (u64)r->y; M64(m + 24) = (u64)r->wheel_x; M64(m + 32) = (u64)r->wheel_y;
  RET(1);
}
IMP(gameinput, Reading_GetGamepadState) { // (GameInputGamepadState*) -> bool
  Reading *r = reading(ARG(0)); u64 g = ARG(1);
  if (!g) { RET(0); return; }
  memset((void *)GP(g), 0, 28);
  if (!r || r->kind != KIND_GAMEPAD) { RET(0); return; }
  M32(g) = r->buttons; for (int i = 0; i < 6; i++) M32(g + 4 + 4 * i) = r->pad[i];
  RET(1);
}
static u64 vt_of(const char *const *names, unsigned n, unsigned total, const char *rest) {
  u64 vt = (uptr)calloc(total, 8);
  for (unsigned i = 0; i < total; i++) M64(vt + 8 * i) = rt_dynamic_import("gameinput", i < n && names[i] ? names[i] : rest);
  return vt;
}
IMP(gameinput, GameInputCreate) {
  if (!gameinput) {
    static const char *const slots[] = {"IGameInput_QueryInterface", "IGameInput_AddRef", "IGameInput_Release", "IGameInput_GetCurrentTimestamp", "IGameInput_GetCurrentReading",
      0, 0, 0, "IGameInput_RegisterReadingCallback", "IGameInput_RegisterDeviceCallback", "IGameInput_RegisterSystemButtonCallback", "IGameInput_RegisterKeyboardLayoutCallback",
      "IGameInput_StopCallback", "IGameInput_UnregisterCallback", 0, 0, 0, 0, 0, 0, 0, "IGameInput_SetFocusPolicy"};
    // IGameInputReading v0: ... 14 GetKeyCount, 15 GetKeyState, 16 GetMouseState, 17 GetTouchCount, ..., 22 GetGamepadState
    static const char *const rslots[] = {"Reading_QueryInterface", "Reading_AddRef", "Reading_Release", "Reading_GetInputKind", "Reading_GetSequenceNumber", "Reading_GetTimestamp", "Reading_GetDevice",
      0, 0, 0, 0, 0, 0, 0, "Reading_GetKeyCount", "Reading_GetKeyState", "Reading_GetMouseState", 0, 0, 0, 0, 0, "Reading_GetGamepadState"};
    u64 vt = vt_of(slots, sizeof slots / sizeof *slots, 64, "IGameInput_Stub");
    vt_reading = vt_of(rslots, sizeof rslots / sizeof *rslots, 32, "Reading_Zero");
    gameinput = (uptr)calloc(1, 16); M64(gameinput) = vt;
    rt_pad_block();
    input_poll();   // opens the keyboard's and the mouse's event ring: the page sends them from now on
  }
  M64(ARG(0)) = gameinput; RET(S_OK);
}
