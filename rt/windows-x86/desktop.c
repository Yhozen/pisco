// SPDX-License-Identifier: GPL-2.0-or-later
// What a 32-bit desktop program asks of the system around its window, beside what user32.c has: the monitor in the wide
// form, the keyboard's state and characters, notices of devices, rectangles, whether the machine may sleep, a console it
// does not have. SDL 2 asks nearly all of it before its first frame (VVVVVV). The window itself, its messages and the
// display's modes are user32.c's, raw input rawinput.c's; the 64-bit runtime answers the same things in rt/windows-x64/
// (desktop.c, user32.c, system.c), its structures being larger.
#include "win32.h"
#include "../input.h"
#include "../pad.h"

enum { HMONITOR1 = 0x00010001 };   // user32.c's: MonitorFromWindow gives it
static u32 fail(Cpu *c, u32 e) { SET_LAST_ERROR(e); return 0; }
static void put_wide(u64 to, const char *s) { u32 i = 0; for (; s[i]; i++) M16(to + 2 * i) = (u8)s[i]; M16(to + 2 * i) = 0; }

// ---- the monitor: one, the screen (user32.c: win32_screen_size) ----
static void screen_rect(u64 r) { s32 w, h; win32_screen_size(&w, &h); M32(r) = M32(r + 4) = 0; M32(r + 8) = (u32)w; M32(r + 12) = (u32)h; }
// (monitor, MONITORINFO (40 bytes) or MONITORINFOEXW (104) *): its rectangle (+4), the work area (+20: all of it, there
// is no task bar), MONITORINFOF_PRIMARY (+36), the device's name (+40)
IMP(user32, GetMonitorInfoW) {
  u64 m = ARG(1); u32 size = m ? M32(m) : 0;
  if ((u32)ARG(0) != HMONITOR1) { RET(fail(c, 1461)); return; }   // ERROR_INVALID_MONITOR_HANDLE
  if (size != 40 && size != 104) { RET(fail(c, 87)); return; }
  screen_rect(m + 4); screen_rect(m + 20); M32(m + 36) = 1;
  if (size == 104) put_wide(m + 40, "\\\\.\\DISPLAY1");
  RET(1);
}

// ---- the keyboard: one layout, US English (rt/input.c's) ----
static u32 generic_vk(u32 scan) { u32 vk = input_vk_of_scan(scan); return vk == 0xA0 || vk == 0xA1 ? 0x10 : vk == 0xA2 || vk == 0xA3 ? 0x11 : vk == 0xA4 || vk == 0xA5 ? 0x12 : vk; }
// (BYTE[256]): each virtual key's state, 0x80 when it is down (the toggles' low bits are not kept)
IMP(user32, GetKeyboardState) {
  if (!ARG(0)) { RET(fail(c, 998)); return; }   // ERROR_NOACCESS
  input_poll(); const u8 *k = input_keys(), *b = input_mouse_buttons(); u8 *out = (u8 *)GP(ARG(0)); memset(out, 0, 256);
  for (u32 s = 0; s < 256; s++) if (k[s]) { u32 vk = input_vk_of_scan(s); if (vk) { out[vk] = 0x80; out[generic_vk(s)] = 0x80; } }   // VK_LSHIFT and VK_SHIFT
  for (u32 i = 0; i < 5; i++) if (b[i]) out[i < 2 ? i + 1 : i + 2] = 0x80;   // VK_LBUTTON 1, RBUTTON 2, MBUTTON 4, XBUTTON1 5, XBUTTON2 6
  RET(1);
}
// (virtual key, scan code, BYTE[256] key state, buffer, characters, flags): the character the key makes with that
// state's Shift, Ctrl and Caps Lock: 1, or 0 for none (a US keyboard has no dead keys). A key going up (0x8000) makes none
IMP(user32, ToUnicode) {
  u32 vk = (u32)ARG(0) & 0xFF; const u8 *ks = (const u8 *)GP(ARG(2)); u64 to = ARG(3); s32 n = (s32)ARG(4);
  int s = input_scan_of_vk(vk == 0x10 ? 0xA0 : vk == 0x11 ? 0xA2 : vk == 0x12 ? 0xA4 : vk);
  if (s < 0 || ((u32)ARG(1) & 0x8000) || !ARG(2) || n <= 0) { RET(0); return; }
  int shift = ((ks[0x10] | ks[0xA0] | ks[0xA1]) & 0x80) != 0, ctrl = ((ks[0x11] | ks[0xA2] | ks[0xA3]) & 0x80) != 0;
  if ((ks[0x14] & 1) && vk >= 'A' && vk <= 'Z') shift = !shift;   // Caps Lock: letters only
  u32 ch = input_char_of((u32)s, shift, ctrl); if (!ch) { RET(0); return; }
  M16(to) = (u16)ch; if (n > 1) M16(to + 2) = 0;
  RET(1);
}
IMP(user32, GetClipCursor) { if (!ARG(0)) { RET(fail(c, 998)); return; } s32 r[4]; win32_clip_rect(r); for (int i = 0; i < 4; i++) M32(ARG(0) + 4 * i) = (u32)r[i]; RET(1); }
// (hook, procedure, module, thread): kept, never called, as SetWindowsHookExA's
void imp_user32_SetWindowsHookExA(Cpu *c);
IMP(user32, SetWindowsHookExW) { imp_user32_SetWindowsHookExA(c); }

// ---- notices of devices: the one that comes and goes is the host's gamepad. A window that asked for it (for every class
// of device, or for HID's or XInput's) is told with WM_DEVICECHANGE (0x219), which its program answers by looking at
// XInput again (SDL 2 looks at no other time). A window that asked for another class is told nothing ----
enum { NOTICES = 8, HDEVNOTIFY0 = 0x00060000 };
// said: the DEV_BROADCAST_DEVICEINTERFACE_W a message carries, in guest memory. A slot keeps it for good: a message still in
// the queue when the notice is given up points at it. told: whether the gamepad was there when the window was last told, so
// that a full queue delays one window's notice and does not repeat another's
static struct { u32 hwnd, told; int used, pads; u64 said; } notices[NOTICES];
static pthread_mutex_t notice_lock = PTHREAD_MUTEX_INITIALIZER; static u32 pad_there, notices_behind;   // both written with the lock: the last look's gamepad, and whether a window is not told of it yet
static const u8 hid_class[16] = {0xB2, 0x55, 0x1E, 0x4D, 0x6F, 0xF1, 0xCF, 0x11, 0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30};    // GUID_DEVINTERFACE_HID
static const u8 xusb_class[16] = {0xE3, 0xF1, 0x87, 0xEC, 0x3B, 0xC1, 0x00, 0x41, 0xB5, 0xF7, 0x8B, 0x84, 0xD5, 0x42, 0x60, 0xCB};   // XInput's own
// (window, DEV_BROADCAST_HDR *: size, type, reserved, then the interface's class GUID (+12); flags: a window 0, every class 4)
IMP(user32, RegisterDeviceNotificationW) {
  u64 f = ARG(1); int all = ((u32)ARG(2) & 4) != 0; int k = 0;
  if (!f || M32(f) < 12 || ((u32)ARG(2) & 1)) { RET(fail(c, 87)); return; }   // (a service's handle, 1: no service is here)
  int interface = M32(f + 4) == 5 && M32(f) >= 28; const u8 *of = interface ? (const u8 *)GP(f + 12) : 0;   // DBT_DEVTYP_DEVICEINTERFACE
  pthread_mutex_lock(&notice_lock);
  while (k < NOTICES && notices[k].used) k++;
  if (k < NOTICES) {
    u64 d = notices[k].said; if (!d) d = notices[k].said = (uptr)calloc(1, 32);
    M32(d) = 32; M32(d + 4) = 5; memcpy((void *)GP(d + 12), interface && !all ? of : hid_class, 16);   // (with an empty name)
    notices[k].hwnd = (u32)ARG(0); notices[k].told = pad_there; notices[k].used = 1; notices[k].pads = interface && (all || !memcmp(of, hid_class, 16) || !memcmp(of, xusb_class, 16));
  }
  pthread_mutex_unlock(&notice_lock);
  if (k < NOTICES) rt_pad_block();   // (opened: from now on the host says whether there is one)
  RET(k < NOTICES ? HDEVNOTIFY0 + 4 * (u32)(k + 1) : fail(c, 8));
}
IMP(user32, UnregisterDeviceNotification) {
  u32 k = ((u32)ARG(0) - HDEVNOTIFY0) / 4 - 1; int had = 0;
  pthread_mutex_lock(&notice_lock); if (k < NOTICES && notices[k].used) { had = 1; notices[k].used = 0; } pthread_mutex_unlock(&notice_lock);
  RET(had ? 1 : fail(c, 6));
}
void win32_look_at_devices(void) {   // user32.c, whenever it looks for messages
  if (!rt_pad_opened()) return;
  u32 there = __atomic_load_n(&rt_pad_block()[18], __ATOMIC_ACQUIRE) != 0;
  if (there == __atomic_load_n(&pad_there, __ATOMIC_RELAXED) && !__atomic_load_n(&notices_behind, __ATOMIC_RELAXED)) return;
  pthread_mutex_lock(&notice_lock);   // (read again: another thread may have told of it)
  there = __atomic_load_n(&rt_pad_block()[18], __ATOMIC_ACQUIRE) != 0;
  if (there != pad_there && rt_trace) rt_log("user32: the gamepad is %s", there ? "there" : "gone");
  int behind = 0;
  for (int k = 0; !behind && k < NOTICES; k++) {
    if (!notices[k].used || !notices[k].pads || notices[k].told == there) continue;
    if (win32_post(notices[k].hwnd, 0x219, there ? 0x8000 : 0x8004, (u32)notices[k].said)) notices[k].told = there;   // DBT_DEVICEARRIVAL, DBT_DEVICEREMOVECOMPLETE
    else behind = 1;   // no room in the queue: this one and those after it at the next look
  }
  __atomic_store_n(&pad_there, there, __ATOMIC_RELAXED); __atomic_store_n(&notices_behind, behind, __ATOMIC_RELAXED);
  pthread_mutex_unlock(&notice_lock);
}

// ---- icons and cursors: handles nothing draws (user32.c's LoadIcon and CreateIconIndirect) ----
// (handle, IMAGE_BITMAP 0, ICON 1 or CURSOR 2, width, height, LR_*): an icon's copy is itself, and so is a
// cursor's but for one CreateCursor made, which may be destroyed beside its copy. A bitmap's is not made
void imp_user32_DestroyCursor(Cpu *c);
IMP(user32, CopyImage) {
  if ((u32)ARG(1) == 1 || (u32)ARG(1) == 2) {
    u32 was = (u32)ARG(0), flags = (u32)ARG(4);
    if (flags & 4 && !win32_cursor_gone(was)) { RET(was); return; }   // LR_COPYRETURNORG
    u32 copy = win32_cursor_copy(was); if (!copy) { RET(fail(c, 1402)); return; }   // ERROR_INVALID_CURSOR_HANDLE
    if (flags & 8 && copy != was) imp_user32_DestroyCursor(c);   // LR_COPYDELETEORG
    RET(copy); return;
  }
  rt_log("user32: CopyImage of a bitmap is not here"); RET(fail(c, 120));   // ERROR_CALL_NOT_IMPLEMENTED
}
IMP(user32, FlashWindowEx) { RET(1); }   // (FLASHWINFO *): there is no caption to flash; the window is the active one

// ---- rectangles ----
IMP(user32, IntersectRect) { // (RECT *out, RECT *a, RECT *b): what both cover; all zero and FALSE when they share nothing
  u64 o = ARG(0), a = ARG(1), b = ARG(2); s32 r[4]; if (!o || !a || !b) { RET(0); return; }
  for (int i = 0; i < 4; i++) { s32 p = (s32)M32(a + 4 * i), q = (s32)M32(b + 4 * i); r[i] = i < 2 ? (p > q ? p : q) : (p < q ? p : q); }
  int some = r[0] < r[2] && r[1] < r[3];
  for (int i = 0; i < 4; i++) M32(o + 4 * i) = some ? (u32)r[i] : 0;
  RET(some);
}

// ---- other programs and their icons ----
// (window, verb, file, parameters, folder, show): SE_ERR_FNF, as ShellExecuteA
IMP(shell32, ShellExecuteW) {
  char *v = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : 0, *f = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0;
  rt_log("shell32: ShellExecute %s \"%s\": other programs are not started", v ? v : "open", f ? f : ""); free(v); free(f); RET(2);
}
// (file, index, large icons, small icons, count): the program's icons are not read: none
IMP(shell32, ExtractIconExW) { if (ARG(2)) M32(ARG(2)) = 0; if (ARG(3)) M32(ARG(3)) = 0; RET(0); }

// ---- the machine: its screen does not sleep ----
// (ES_* flags): the state before; a continuous one (0x80000000) stays until another continuous one replaces it
IMP(kernel32, SetThreadExecutionState) {
  static u32 state = 0x80000000u; u32 f = (u32)ARG(0), old = state;
  if (f & 0x80000000u) state = f;
  RET(old);
}
// ---- the console: a windowed program has none, and none is made ----
IMP(kernel32, AllocConsole) { rt_log("kernel32: AllocConsole: there is no console window here"); RET(fail(c, 5)); }
// ---- devices: a file is none ----
IMP(kernel32, DeviceIoControl) { RET(fail(c, 1)); }   // ERROR_INVALID_FUNCTION
IMP(kernel32, CancelIo) { RET(fail(c, 6)); }
