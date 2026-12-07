// SPDX-License-Identifier: GPL-2.0-or-later
// The title's window: the ntuser and DWM functions a 64-bit title (console or desktop) uses. Shared by the Xbox Series
// and Windows x64 runtimes: on the console it is the screen, on the desktop the window DXGI presents to.
#include <strings.h>
#include "gdk.h"
#include "input.h"

// ---- the title's window: on the console the screen, a hidden 1920x1080 frameless tool window; on the desktop the
// window DXGI presents to, the size it was created with (its client area: there is no frame, AdjustWindowRect leaves
// a rectangle as it is). Classes keep their window procedure; a queue holds posted messages (WM_QUIT), which
// PeekMessageW / GetMessageW hand out and DispatchMessageW passes to the procedure. Nothing is sent at creation:
// the titles seen hand every message but WM_CLOSE to DefWindowProc. ----
typedef struct { u32 magic; u32 style, exstyle; u64 proc; s32 w, h; char *title; u64 user, id; s32 x, y; } Window;
typedef struct { u16 atom; char name[64]; u64 proc; } WinClass;
static WinClass classes[32]; static int nclasses;
static pthread_mutex_t win_lock = PTHREAD_MUTEX_INITIALIZER;
static u64 main_window; // the first window created: the foreground one
static u16 class_add(const char *name, u64 proc) {
  pthread_mutex_lock(&win_lock);
  u16 atom = 0;
  for (int i = 0; i < nclasses; i++) if (!strcasecmp(classes[i].name, name)) { atom = classes[i].atom; classes[i].proc = proc; }
  if (!atom && nclasses < 32) { WinClass *k = &classes[nclasses++]; k->atom = (u16)(0xC000 + nclasses); snprintf(k->name, sizeof k->name, "%s", name); k->proc = proc; atom = k->atom; }
  pthread_mutex_unlock(&win_lock);
  return atom ? atom : 0xC000;
}
static u64 class_proc(u64 name, int wide) { // a class by its atom (below 0x10000) or name
  char *n = name < 0x10000 ? 0 : wide ? rt_narrow(GWSTR(name)) : strdup(GSTR(name)); u64 proc = 0;
  pthread_mutex_lock(&win_lock);
  for (int i = 0; i < nclasses; i++) if (n ? !strcasecmp(classes[i].name, n) : classes[i].atom == (u16)name) proc = classes[i].proc;
  pthread_mutex_unlock(&win_lock);
  free(n); return proc;
}
// WNDCLASS(EX)W: the procedure at +8 (+8 in both: cbSize and style, or style and padding), the name at +64 (EX) or +64
IMP(user32, RegisterClassW) { u64 k = ARG(0); char *n = M64(k + 64) >= 0x10000 ? rt_narrow(GWSTR(M64(k + 64))) : strdup("#"); RET(class_add(n, M64(k + 8))); free(n); }
IMP(user32, RegisterClassExW) { u64 k = ARG(0); char *n = M64(k + 64) >= 0x10000 ? rt_narrow(GWSTR(M64(k + 64))) : strdup("#"); RET(class_add(n, M64(k + 8))); free(n); }
IMP(user32, RegisterClassA) { u64 k = ARG(0); RET(class_add(M64(k + 64) >= 0x10000 ? GSTR(M64(k + 64)) : "#", M64(k + 8))); }
IMP(user32, UnregisterClassW) { RET(1); }
static u64 make_window(Cpu *c, int wide) { // (exstyle, class, title, style, x, y, w, h, parent, menu, instance, param)
  Window *w = calloc(1, sizeof *w); w->magic = 0x57494E44u; w->style = 0x90000000u; w->exstyle = 0x80;
  w->proc = class_proc(ARG(1), wide);
  s32 cw = (s32)ARG(6), ch = (s32)ARG(7);
  w->w = cw > 0 && cw != (s32)0x80000000 ? cw : 1920; w->h = ch > 0 && cw != (s32)0x80000000 ? ch : 1080;
  if (ARG(2)) w->title = wide ? rt_narrow(GWSTR(ARG(2))) : strdup(GSTR(ARG(2)));
  if (ARG(3) || ARG(0)) { w->style = (u32)ARG(3); w->exstyle = (u32)ARG(0); }
  if (!main_window) main_window = (uptr)w;
  return (uptr)w;
}
static Window *window(u64 h) { Window *w = (Window *)GP(h); return h && w->magic == 0x57494E44u ? w : 0; }
void rt_window_size(u64 h, u32 *w, u32 *ht) { Window *x = window(h); *w = x ? (u32)x->w : 1920; *ht = x ? (u32)x->h : 1080; } // a swap chain's size when its description says 0
IMP(user32, CreateWindowExW) { RET(make_window(c, 1)); }
IMP(user32, CreateWindowExA) { RET(make_window(c, 0)); }
// ---- the message queue: posted messages, for every window of the title ----
// A key message also carries the character TranslateMessage makes of it (ch), worked out when the key went down.
typedef struct { u64 hwnd; u32 msg; u64 wp, lp; u32 ch; } Msg;
static Msg queue[256], last; static u32 q_head, q_tail;   // last: the message taken last
void rt_window_post_key(u64 hwnd, u32 msg, u64 wp, u64 lp, u32 ch) {
  pthread_mutex_lock(&win_lock);
  if (q_tail - q_head < 256) queue[q_tail++ % 256] = (Msg){hwnd, msg, wp, lp, ch};
  pthread_mutex_unlock(&win_lock);
}
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp) { rt_window_post_key(hwnd, msg, wp, lp, 0); }
// The desktop's keyboard and mouse (rt/windows-x64/desktop.c): what the host's devices did since the last look,
// posted to the window as Windows posts it (raw input's WM_INPUT, WM_KEYDOWN, WM_MOUSEMOVE...) before the queue is
// read. The console has no such function: its titles read GameInput.
__attribute__((weak)) void rt_window_input(u64 foreground);
void rt_window_origin(u64 h, s32 *x, s32 *y) { Window *w = window(h); *x = w ? w->x : 0; *y = w ? w->y : 0; }
static int take(u64 out, int remove) { // MSG: hwnd, message, wParam (+16), lParam (+24), time (+32), pt (+36)
  if (rt_window_input) rt_window_input(main_window);
  pthread_mutex_lock(&win_lock);
  int got = q_head != q_tail;
  if (got) {
    Msg m = queue[q_head % 256]; if (remove) q_head++;
    last = m;
    memset((void *)GP(out), 0, 48); M64(out) = m.hwnd; M32(out + 8) = m.msg; M64(out + 16) = m.wp; M64(out + 24) = m.lp;
    M32(out + 32) = (u32)(rt_uptime_us() / 1000);
  }
  pthread_mutex_unlock(&win_lock);
  return got;
}
IMP(user32, PeekMessageW) { RET(take(ARG(0), (u32)ARG(4) & 1)); } // (msg, hwnd, min, max, PM_REMOVE 1)
IMP(user32, PeekMessageA) { RET(take(ARG(0), (u32)ARG(4) & 1)); }
IMP(user32, GetMessageW) { RET(take(ARG(0), 1) && M32(ARG(0) + 8) != 0x12); } // nothing queued: 0, as for WM_QUIT (a title would wait for ever)
// TranslateMessage: WM_KEYDOWN that makes a character posts WM_CHAR (WM_SYSKEYDOWN, WM_SYSCHAR) to its window, with
// the character in wParam and the key's lParam. It goes first in the queue: posted messages come before the input
// still waiting, so the character comes right after its key. The character is the one worked out when the key went
// down (the Shift and Ctrl of that moment); a MSG the app made itself gets the keys' state now. Nonzero for the four
// key messages, translated or not, as the documentation says; 0 for any other.
IMP(user32, TranslateMessage) {
  u64 m = ARG(0); u32 msg = M32(m + 8); u64 hwnd = M64(m), wp = M64(m + 16), lp = M64(m + 24);
  if (msg < 0x100 || msg > 0x105 || msg == 0x102 || msg == 0x103) { RET(0); return; }
  if (msg == 0x100 || msg == 0x104) {
    pthread_mutex_lock(&win_lock);
    u32 ch;
    if (last.hwnd == hwnd && last.msg == msg && last.wp == wp && last.lp == lp) ch = last.ch;
    else { const u8 *k = input_keys(); ch = input_char_of((lp >> 16 & 0x7F) | (lp & 1u << 24 ? 0x80 : 0), k[0x2A] || k[0x36], k[0x1D] || k[0x9D]); }
    if (ch && q_tail - q_head < 256) { q_head--; queue[q_head % 256] = (Msg){hwnd, msg == 0x104 ? 0x106u : 0x102u, ch, lp, 0}; }
    pthread_mutex_unlock(&win_lock);
  }
  RET(1);
}
static u64 send(Cpu *c, u64 hwnd, u32 msg, u64 wp, u64 lp) { Window *w = window(hwnd); return w && w->proc ? rt_guest_call(c, w->proc, hwnd, msg, wp, lp) : 0; }
IMP(user32, DispatchMessageW) { u64 m = ARG(0); RET(M32(m + 8) == 0x12 ? 0 : send(c, M64(m), M32(m + 8), M64(m + 16), M64(m + 24))); }
IMP(user32, DispatchMessageA) { u64 m = ARG(0); RET(M32(m + 8) == 0x12 ? 0 : send(c, M64(m), M32(m + 8), M64(m + 16), M64(m + 24))); }
IMP(user32, PostQuitMessage) { rt_window_post(0, 0x12, (u32)ARG(0), 0); } // WM_QUIT
IMP(user32, PostMessageW) { rt_window_post(ARG(0), (u32)ARG(1), ARG(2), ARG(3)); RET(1); }
IMP(user32, SendMessageW) { RET(send(c, ARG(0), (u32)ARG(1), ARG(2), ARG(3))); }
IMP(user32, DestroyWindow) { u64 h = ARG(0); send(c, h, 0x2, 0, 0); if (h == main_window) main_window = 0; RET(1); } // WM_DESTROY
IMP(user32, ShowWindow) { RET(1); }
IMP(user32, UpdateWindow) { RET(1); }
IMP(user32, DefWindowProcW) { RET(0); }
IMP(user32, DefWindowProcA) { RET(0); }
// GWL_STYLE -16, GWL_EXSTYLE -20, GWLP_WNDPROC -4, GWLP_USERDATA -21, GWLP_ID -12: kept; Set returns the old value
static u64 *long_of(Window *w, s32 i) { return i == -4 ? &w->proc : i == -21 ? &w->user : i == -12 ? &w->id : 0; }
static u64 get_long(u64 h, s32 i) { Window *w = window(h); u64 *v; return !w ? 0 : i == -16 ? w->style : i == -20 ? w->exstyle : (v = long_of(w, i)) ? *v : 0; }
static u64 set_long(u64 h, s32 i, u64 n) {
  Window *w = window(h); u64 old = get_long(h, i), *v;
  if (!w) return 0;
  if (i == -16) w->style = (u32)n; else if (i == -20) w->exstyle = (u32)n; else if ((v = long_of(w, i))) *v = n;
  return old;
}
IMP(user32, GetWindowLongW) { RET((u32)get_long(ARG(0), (s32)ARG(1))); }
IMP(user32, SetWindowLongW) { RET((u32)set_long(ARG(0), (s32)ARG(1), (u32)ARG(2))); }
IMP(user32, GetWindowLongPtrW) { RET(get_long(ARG(0), (s32)ARG(1))); }
IMP(user32, SetWindowLongPtrW) { RET(set_long(ARG(0), (s32)ARG(1), ARG(2))); }
// (hwnd, after, x, y, w, h, flags): SWP_NOSIZE 1, SWP_NOMOVE 2. The size is the client area's (there is no frame);
// the picture keeps the swap chain's size until it is resized.
IMP(user32, SetWindowPos) {
  Window *w = window(ARG(0)); u32 f = (u32)ARG(6);
  if (w && !(f & 2)) { w->x = (s32)ARG(2); w->y = (s32)ARG(3); }
  if (w && !(f & 1) && (s32)ARG(4) > 0 && (s32)ARG(5) > 0) { w->w = (s32)ARG(4); w->h = (s32)ARG(5); }
  RET(1);
}
// Focus, activation and capture: the title's window has them all, always; each returns the window that had it
IMP(user32, SetForegroundWindow) { RET(1); }
IMP(user32, SetFocus) { RET(main_window); }
IMP(user32, GetFocus) { RET(main_window); }
IMP(user32, SetActiveWindow) { RET(main_window); }
IMP(user32, SetCapture) { RET(0); }
IMP(user32, ReleaseCapture) { RET(1); }
IMP(user32, GetCapture) { RET(0); }
IMP(user32, IsWindowVisible) { RET(window(ARG(0)) != 0); }
IMP(user32, IsWindow) { RET(window(ARG(0)) != 0); }
// (hwnd, POINT *): the client area starts at the window's place
IMP(user32, ClientToScreen) { Window *w = window(ARG(0)); if (w) { M32(ARG(1)) += (u32)w->x; M32(ARG(1) + 4) += (u32)w->y; } RET(w != 0); }
IMP(user32, ScreenToClient) { Window *w = window(ARG(0)); if (w) { M32(ARG(1)) -= (u32)w->x; M32(ARG(1) + 4) -= (u32)w->y; } RET(w != 0); }
IMP(user32, GetDpiForWindow) { RET(96); }
IMP(user32, LoadIconW) { RET(0x10001); }   // icons, cursors and brushes: handles nothing draws
IMP(user32, LoadIconA) { RET(0x10001); }
IMP(user32, LoadCursorW) { RET(0x10002); }
IMP(user32, LoadCursorA) { RET(0x10002); }
IMP(user32, GetSysColorBrush) { RET(0x10100 + ((u32)ARG(0) & 0xff)); }
IMP(user32, AdjustWindowRect) { RET(1); }  // no frame: the rect stays
IMP(user32, AdjustWindowRectEx) { RET(1); }
static void rect(u64 h, u64 r, int screen) {
  Window *w = window(h); s32 x = w && screen ? w->x : 0, y = w && screen ? w->y : 0;
  M32(r) = (u32)x; M32(r + 4) = (u32)y; M32(r + 8) = (u32)(x + (w ? w->w : 1920)); M32(r + 12) = (u32)(y + (w ? w->h : 1080));
}
IMP(user32, GetClientRect) { rect(ARG(0), ARG(1), 0); RET(1); }
IMP(user32, GetWindowRect) { rect(ARG(0), ARG(1), 1); RET(1); }
// The title's window is the one in front, never minimised. On the console the cursor rests at its centre; on the
// desktop it is where the mouse's motion took it (rt/windows-x64/desktop.c)
__attribute__((weak)) void rt_window_cursor(s32 *x, s32 *y);
IMP(user32, GetForegroundWindow) { RET(main_window); }
IMP(user32, GetActiveWindow) { RET(main_window); }
IMP(user32, IsIconic) { RET(0); }
IMP(user32, GetCursorPos) { if (rt_window_cursor) { s32 x, y; rt_window_cursor(&x, &y); M32(ARG(0)) = (u32)x; M32(ARG(0) + 4) = (u32)y; RET(1); return; } Window *w = window(main_window); M32(ARG(0)) = w ? (u32)(w->w / 2) : 960; M32(ARG(0) + 4) = w ? (u32)(w->h / 2) : 540; RET(1); }
// The window's title: kept, and each new one logged ("window title: ..."), for a title that shows its state there
IMP(user32, SetWindowTextW) {
  Window *w = window(ARG(0)); char *t = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup("");
  if (w && (!w->title || strcmp(w->title, t))) { rt_log("window title: %s", t); free(w->title); w->title = t; } else free(t);
  RET(1);
}
IMP(dwmapi, DwmGetWindowAttribute) { if ((u32)ARG(1) == 14 && ARG(3) >= 4) { M32(ARG(2)) = 1; RET(S_OK); return; } RET(E_INVALIDARG); } // DWMWA_CLOAKED
// The keyboard: the desktop titles' one input state (rt/input.c: the page's keys, a session's), by virtual key.
// The high bit says the key is down; the low bit (pressed since the last call) is not kept, as on current Windows
// where it is not reliable either.
IMP(user32, GetAsyncKeyState) { input_poll(); int s = input_scan_of_vk((u32)ARG(0) & 0xff); RET(s >= 0 && input_keys()[s] ? 0x8000 : 0); }
IMP(user32, GetKeyState) { input_poll(); int s = input_scan_of_vk((u32)ARG(0) & 0xff); RET(s >= 0 && input_keys()[s] ? 0xFF80 : 0); }
