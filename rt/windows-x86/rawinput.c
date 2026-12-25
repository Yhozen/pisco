// SPDX-License-Identifier: GPL-2.0-or-later
// user32's raw input for 32-bit desktop apps: RegisterRawInputDevices keeps which usages of the generic desktop page a
// window asked for (the mouse 2, the keyboard 6). Each key, and each motion, button or wheel of the mouse, is then a
// record (RAWINPUT at 32-bit Windows' layout) posted as WM_INPUT (wParam RIM_INPUT, lParam the record's handle) to the
// window that asked, or the one in front; GetRawInputData reads it. The legacy messages come after it, unless the
// usage was registered with RIDEV_NOLEGACY. user32.c calls it for each event, on the thread that reads the queue.
// (The 64-bit runtime's, with a queue for each thread, is rt/windows-x64/desktop.c.)
#include "win32.h"

void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp);
enum { RIDEV_REMOVE = 1, RIDEV_EXCLUDE = 0x10, RIDEV_PAGEONLY = 0x20, RIDEV_NOLEGACY = 0x30, RIDEV_MODE = 0x30 };
enum { RIM_TYPEMOUSE = 0, RIM_TYPEKEYBOARD = 1, RID_INPUT = 0x10000003, RID_HEADER = 0x10000005, WM_INPUT = 0xFF };
enum { HDEVICE_MOUSE = 0x10041, HDEVICE_KEYBOARD = 0x10043, HEADER = 16 };
static pthread_mutex_t raw_lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct { u16 page, usage; u32 flags, target; } RawDevice;
static RawDevice raw_devices[16]; static u32 raw_count;

// (RAWINPUTDEVICE[], count, its size: 12): usage page, usage, RIDEV_* flags, target window. A usage registered again
// takes the new flags and window; RIDEV_REMOVE (with no window) takes it away.
IMP(user32, RegisterRawInputDevices) {
  u64 p = ARG(0); u32 n = (u32)ARG(1);
  if ((u32)ARG(2) != 12 || (n && !p)) { SET_LAST_ERROR(87); RET(0); return; }   // ERROR_INVALID_PARAMETER
  for (u32 i = 0; i < n; i++) if ((M32(p + 12 * i + 4) & RIDEV_REMOVE) && M32(p + 12 * i + 8)) { SET_LAST_ERROR(87); RET(0); return; }
  pthread_mutex_lock(&raw_lock);
  for (u32 i = 0; i < n; i++) {
    RawDevice d = {M16(p + 12 * i), M16(p + 12 * i + 2), M32(p + 12 * i + 4), M32(p + 12 * i + 8)};
    u32 k = 0; while (k < raw_count && (raw_devices[k].page != d.page || raw_devices[k].usage != d.usage)) k++;
    if (rt_trace) rt_log("RegisterRawInputDevices: page %u usage %u flags 0x%x window 0x%x", d.page, d.usage, d.flags, d.target);
    if (d.flags & RIDEV_REMOVE) { if (k < raw_count) raw_devices[k] = raw_devices[--raw_count]; }
    else if (k < 16) { raw_devices[k] = d; if (k == raw_count) raw_count++; }
  }
  pthread_mutex_unlock(&raw_lock);
  RET(1);
}
// Whether a usage of the generic desktop page sends raw input, and how: its own registration (unless that one
// excludes it), or the page's (RIDEV_PAGEONLY). Called with raw_lock held.
static int raw_wanted(u16 usage, RawDevice *out) {
  const RawDevice *page = 0;
  for (u32 i = 0; i < raw_count; i++) {
    const RawDevice *d = &raw_devices[i];
    if (d->page != 1) continue;
    if (d->usage == usage) { if ((d->flags & RIDEV_MODE) == RIDEV_EXCLUDE) return 0; *out = *d; return 1; }
    if (!d->usage && (d->flags & RIDEV_MODE) == RIDEV_PAGEONLY) page = d;
  }
  if (page) *out = *page;
  return page != 0;
}
// The records WM_INPUT carries, the last 256: a record's handle is its number, which GetRawInputData checks
enum { RECORDS = 256, HRAWINPUT0 = 0x52000000 };
typedef struct { u32 serial, size; u8 data[40]; } RawRecord;
static RawRecord records[RECORDS]; static u32 record_count;
// an event of a usage for the window in front (0: none): its record sent if it was asked for; whether the legacy message goes too
static int raw_send(u16 usage, u32 type, const void *body, u32 n, u32 front) {
  RawDevice d; u32 h = 0;
  pthread_mutex_lock(&raw_lock);
  int raw = raw_wanted(usage, &d); u32 target = raw && d.target ? d.target : front;
  if (raw && target) {
    // RAWINPUTHEADER (16 bytes): type, the record's size, the device, wParam (RIM_INPUT 0); the body after it
    RawRecord *r = &records[++record_count % RECORDS]; memset(r, 0, sizeof *r);
    r->serial = record_count; r->size = HEADER + n;
    u32 head[4] = {type, r->size, type == RIM_TYPEMOUSE ? HDEVICE_MOUSE : HDEVICE_KEYBOARD, 0};
    memcpy(r->data, head, HEADER); memcpy(r->data + HEADER, body, n);
    h = HRAWINPUT0 + (record_count & 0xFFFFFF);
  }
  pthread_mutex_unlock(&raw_lock);
  if (h) rt_window_post(target, WM_INPUT, 0, h);
  return !raw || (d.flags & RIDEV_MODE) != RIDEV_NOLEGACY;
}
// RAWKEYBOARD: MakeCode, Flags (RI_KEY_BREAK 1, RI_KEY_E0 2), Reserved, VKey, Message, ExtraInformation
int win32_raw_key(u32 scan, u32 vk, u32 msg, int down, u32 front) {
  u16 k[8] = {(u16)(scan & 0x7F), (u16)((down ? 0 : 1) | (scan & 0x80 ? 2 : 0)), 0, (u16)vk, (u16)msg, 0, 0, 0};
  return raw_send(6, RIM_TYPEKEYBOARD, k, 16, front);
}
// RAWMOUSE: usFlags (MOUSE_MOVE_RELATIVE 0), usButtonFlags (+4), usButtonData (+6), ulRawButtons, lLastX (+12), lLastY
// (+16), ulExtraInformation
int win32_raw_mouse(u32 flags, u32 data, s32 dx, s32 dy, u32 front) {
  u8 m[24] = {0}; u16 f = (u16)flags, d = (u16)data;
  memcpy(m + 4, &f, 2); memcpy(m + 6, &d, 2); memcpy(m + 12, &dx, 4); memcpy(m + 16, &dy, 4);
  return raw_send(2, RIM_TYPEMOUSE, m, 24, front);
}
// (HRAWINPUT, RID_INPUT or RID_HEADER, buffer or 0, &size, the header's size: 16): with no buffer, the size needed
// (32 for a key, 40 for the mouse, 16 for the header) and 0; else the bytes copied, or -1 for a buffer too small
IMP(user32, GetRawInputData) {
  u32 h = (u32)ARG(0), cmd = (u32)ARG(1); u64 to = ARG(2), size = ARG(3);
  if ((u32)ARG(4) != HEADER || !size || (cmd != RID_INPUT && cmd != RID_HEADER)) { SET_LAST_ERROR(87); RET(~0u); return; }
  pthread_mutex_lock(&raw_lock);
  const RawRecord *r = &records[(h - HRAWINPUT0) % RECORDS];
  int there = h >= HRAWINPUT0 && h - HRAWINPUT0 <= 0xFFFFFF && r->serial && (r->serial & 0xFFFFFF) == h - HRAWINPUT0;
  u32 need = cmd == RID_HEADER ? HEADER : r->size; u8 copy[40]; memcpy(copy, r->data, sizeof copy);
  pthread_mutex_unlock(&raw_lock);
  if (!there) { SET_LAST_ERROR(6); RET(~0u); return; }   // ERROR_INVALID_HANDLE
  if (!to) { M32(size) = need; RET(0); return; }
  if (M32(size) < need) { SET_LAST_ERROR(122); RET(~0u); return; }   // ERROR_INSUFFICIENT_BUFFER
  memcpy((void *)GP(to), copy, need); RET(need);
}
// The two raw input devices (RAWINPUTDEVICELIST: the device, its type; 8 bytes): the mouse and the keyboard
IMP(user32, GetRawInputDeviceList) { // (list or 0, &count, its size)
  u64 list = ARG(0), count = ARG(1);
  if ((u32)ARG(2) != 8 || !count) { SET_LAST_ERROR(87); RET(~0u); return; }
  if (!list) { M32(count) = 2; RET(0); return; }
  if (M32(count) < 2) { M32(count) = 2; SET_LAST_ERROR(122); RET(~0u); return; }
  M32(list) = HDEVICE_MOUSE; M32(list + 4) = RIM_TYPEMOUSE; M32(list + 8) = HDEVICE_KEYBOARD; M32(list + 12) = RIM_TYPEKEYBOARD;
  RET(2);
}
// (device, RIDI_DEVICENAME 0x20000007 or RIDI_DEVICEINFO 0x2000000b, buffer or 0, &size): the name (characters, with its
// terminator) of a HID device with no vendor, or RID_DEVICE_INFO (32 bytes: size, type, then the mouse's id, buttons,
// sample rate and horizontal wheel, or the keyboard's type, subtype, mode, function keys, indicators, keys)
IMP(user32, GetRawInputDeviceInfoA) {
  u32 h = (u32)ARG(0), cmd = (u32)ARG(1); u64 to = ARG(2), size = ARG(3);
  if (h != HDEVICE_MOUSE && h != HDEVICE_KEYBOARD) { SET_LAST_ERROR(6); RET(~0u); return; }
  if (!size) { SET_LAST_ERROR(998); RET(~0u); return; }
  u32 d[8] = {32, h == HDEVICE_MOUSE ? RIM_TYPEMOUSE : RIM_TYPEKEYBOARD}; const void *from; u32 need;
  if (h == HDEVICE_MOUSE) { d[2] = 0x100; d[3] = 5; }   // WHEELMOUSE_HID_HARDWARE, five buttons
  else { d[2] = 4; d[4] = 1; d[5] = 12; d[6] = 3; d[7] = 101; }   // the enhanced 101-key keyboard: 12 function keys, 3 lights
  if (cmd == 0x20000007) {
    from = h == HDEVICE_MOUSE ? "\\\\?\\HID#VID_0000&PID_0000&MI_01#7&0&0&0000#{378de44c-56ef-11d1-bc8c-00a0c91405dd}"
                              : "\\\\?\\HID#VID_0000&PID_0000&MI_00#7&0&0&0000#{884b96c3-56ef-11d1-bc8c-00a0c91405dd}";
    need = (u32)strlen(from) + 1;
  } else if (cmd == 0x2000000b) { from = d; need = 32; }
  else { SET_LAST_ERROR(87); RET(~0u); return; }
  if (!to) { M32(size) = need; RET(0); return; }
  if (M32(size) < need) { M32(size) = need; SET_LAST_ERROR(122); RET(~0u); return; }
  memcpy((void *)GP(to), from, need); RET(need);
}
