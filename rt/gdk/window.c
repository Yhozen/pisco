// SPDX-License-Identifier: GPL-2.0-or-later
// The title's window: the ntuser and DWM functions a 64-bit title (console or desktop) uses. Shared by the Xbox Series
// and Windows x64 runtimes: on the console it is the screen, on the desktop the window DXGI presents to.
#include <strings.h>
#include "gdk.h"
#include "input.h"

// ---- the title's window: on the console the screen, a hidden 1920x1080 frameless tool window; on the desktop the
// window DXGI and Vulkan present to, the size it was created with until SetWindowPos, MoveWindow or ShowWindow changes
// it (its client area: there is no frame, AdjustWindowRect leaves a rectangle as it is). Classes keep their window
// procedure; a queue holds posted messages (WM_QUIT), which PeekMessageW / GetMessageW hand out and DispatchMessageW
// passes to the procedure. A window created with a parameter is
// sent WM_NCCREATE and WM_CREATE, where its procedure takes it; without one nothing is sent at creation: the titles seen
// hand every message but WM_CLOSE to DefWindowProc. Changing the window's place, size, visibility or style sends what Windows sends (below). ----
// (paint: a WM_PAINT the program asked for is due (rt_window_paint); normal: the rectangle a maximised window is restored to; born: created visible, so nothing need show it;
// thread: the id of the one that created it, which reads its messages; parent: of a child, or the owner of another; atom: its class's)
typedef struct { u32 magic; u32 style, exstyle; u64 proc; s32 w, h; char *title; u64 user, id, instance; s32 x, y; s32 normal[4]; int born, paint; u32 thread; u64 parent; u16 atom; } Window;
typedef struct { u16 atom; char name[64]; u64 proc; } WinClass;
static WinClass classes[32]; static int nclasses;
static pthread_mutex_t win_lock = PTHREAD_MUTEX_INITIALIZER;
static u64 main_window; // the window in front: the one shown last (activate), before that the first created
static u16 class_add(const char *name, u64 proc) {
  pthread_mutex_lock(&win_lock);
  u16 atom = 0;
  for (int i = 0; i < nclasses; i++) if (!strcasecmp(classes[i].name, name)) { atom = classes[i].atom; classes[i].proc = proc; }
  if (!atom && nclasses < 32) { WinClass *k = &classes[nclasses++]; k->atom = (u16)(0xC000 + nclasses); snprintf(k->name, sizeof k->name, "%s", name); k->proc = proc; atom = k->atom; }
  pthread_mutex_unlock(&win_lock);
  return atom ? atom : 0xC000;
}
static u64 class_proc(u64 name, int wide, u16 *atom) { // a class by its atom (below 0x10000) or name: its procedure, and its atom
  char *n = name < 0x10000 ? 0 : wide ? rt_narrow(GWSTR(name)) : strdup(GSTR(name)); u64 proc = 0;
  pthread_mutex_lock(&win_lock);
  for (int i = 0; i < nclasses; i++) if (n ? !strcasecmp(classes[i].name, n) : classes[i].atom == (u16)name) { proc = classes[i].proc; *atom = classes[i].atom; }
  pthread_mutex_unlock(&win_lock);
  free(n); return proc;
}
// WNDCLASS(EX)W: the procedure at +8 (+8 in both: cbSize and style, or style and padding), the name at +64 (EX) or +64
IMP(user32, RegisterClassW) { u64 k = ARG(0); char *n = M64(k + 64) >= 0x10000 ? rt_narrow(GWSTR(M64(k + 64))) : strdup("#"); RET(class_add(n, M64(k + 8))); free(n); }
IMP(user32, RegisterClassExW) { u64 k = ARG(0); char *n = M64(k + 64) >= 0x10000 ? rt_narrow(GWSTR(M64(k + 64))) : strdup("#"); RET(class_add(n, M64(k + 8))); free(n); }
IMP(user32, RegisterClassExA) { u64 k = ARG(0); RET(class_add(M64(k + 64) >= 0x10000 ? GSTR(M64(k + 64)) : "#", M64(k + 8))); }
IMP(user32, RegisterClassA) { u64 k = ARG(0); RET(class_add(M64(k + 64) >= 0x10000 ? GSTR(M64(k + 64)) : "#", M64(k + 8))); }
IMP(user32, UnregisterClassW) { RET(1); }
IMP(user32, UnregisterClassA) { RET(1); }
IMP(user32, GetClassInfoExW) { // (instance, class, WNDCLASSEXW *, 80 bytes): the procedure and the name are what is kept. ERROR_CLASS_DOES_NOT_EXIST for none
  u16 atom = 0; u64 proc = ARG(1) ? class_proc(ARG(1), 1, &atom) : 0, k = ARG(2); if (!proc || !k) { SET_LAST_ERROR(1411); RET(0); return; }
  memset((void *)GP(k + 4), 0, 76); M64(k + 8) = proc; M64(k + 24) = ARG(0); M64(k + 64) = ARG(1); RET(1);
}
static u64 make_window(Cpu *c, int wide) { // (exstyle, class, title, style, x, y, w, h, parent, menu, instance, param)
  Window *w = calloc(1, sizeof *w); w->magic = 0x57494E44u; w->style = 0x90000000u; w->exstyle = 0x80;
  w->proc = class_proc(ARG(1), wide, &w->atom);
  s32 cw = (s32)ARG(6), ch = (s32)ARG(7);
  w->w = cw > 0 && cw != (s32)0x80000000 ? cw : 1920; w->h = ch > 0 && cw != (s32)0x80000000 ? ch : 1080;
  if (ARG(2)) w->title = wide ? rt_narrow(GWSTR(ARG(2))) : strdup(GSTR(ARG(2)));
  w->instance = ARG(10);
  if (ARG(3) || ARG(0)) { w->style = (u32)ARG(3); w->exstyle = (u32)ARG(0); }
  w->thread = THREAD(c)->id; w->parent = ARG(8) == ~2ull ? 0 : ARG(8);   // (HWND_MESSAGE, -3)
  w->born = (w->style & 0x10000000u) != 0;
  if (!main_window) main_window = (uptr)w;
  if (!ARG(11) || !w->proc) return (uptr)w;
  // CREATESTRUCT: the parameter, instance, menu, parent, height, width, y, x, style, title, class, extended style
  u64 h = (uptr)w, s = (uptr)calloc(1, 80);
  M64(s) = ARG(11); M64(s + 8) = ARG(10); M64(s + 16) = ARG(9); M64(s + 24) = ARG(8); M32(s + 32) = (u32)w->h; M32(s + 36) = (u32)w->w;
  M32(s + 48) = w->style; M64(s + 56) = ARG(2); M64(s + 64) = ARG(1); M32(s + 72) = w->exstyle;
  int made = (u32)rt_guest_call(c, w->proc, h, 0x81, 0, s) && (s32)rt_guest_call(c, w->proc, h, 1, 0, s) != -1;   // WM_NCCREATE: FALSE refuses, WM_CREATE: -1
  free((void *)GP(s));
  if (!made) { if (main_window == h) main_window = 0; w->magic = 0; free(w->title); free(w); return 0; }
  return h;
}
static Window *window(u64 h) { Window *w = (Window *)GP(h); return h && w->magic == 0x57494E44u ? w : 0; }
void rt_window_size(u64 h, u32 *w, u32 *ht) { Window *x = window(h); *w = x ? (u32)x->w : 1920; *ht = x ? (u32)x->h : 1080; } // a swap chain's size when its description says 0
IMP(user32, CreateWindowExW) { RET(make_window(c, 1)); }
IMP(user32, CreateWindowExA) { RET(make_window(c, 0)); }
// ---- the message queue: posted messages, for every window of the title. On the desktop a thread sees only what is
// for it: the messages of the windows it created, and those posted to the thread itself (PostThreadMessage,
// PostQuitMessage). On the console any thread reads them all, as its titles have been run. ----
// A key message also carries the character TranslateMessage makes of it (ch), worked out when the key went down.
typedef struct { u64 hwnd; u32 msg; u64 wp, lp; u32 ch, thread; } Msg;   // thread: whose it is, 0 for whoever reads first
static Msg queue[256], last; static u32 q_head, q_tail;   // last: the message taken last
static void post(u32 thread, u64 hwnd, u32 msg, u64 wp, u64 lp, u32 ch) {
  pthread_mutex_lock(&win_lock);
  if (q_tail - q_head < 256) queue[q_tail++ % 256] = (Msg){hwnd, msg, wp, lp, ch, thread};
  pthread_mutex_unlock(&win_lock);
}
void rt_window_post_key(u64 hwnd, u32 msg, u64 wp, u64 lp, u32 ch) { Window *w = window(hwnd); post(w ? w->thread : 0, hwnd, msg, wp, lp, ch); }
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp) { rt_window_post_key(hwnd, msg, wp, lp, 0); }
void rt_thread_post(u32 thread, u32 msg, u64 wp, u64 lp) { post(thread, 0, msg, wp, lp, 0); }   // (winmm's to a thread)
// The desktop's keyboard and mouse (rt/windows-x64/desktop.c): what the host's devices did since the last look,
// posted to the window as Windows posts it (raw input's WM_INPUT, WM_KEYDOWN, WM_MOUSEMOVE...) before the queue is
// read. The console has no such function: its titles read GameInput.
__attribute__((weak)) void rt_window_input(u64 foreground);
void rt_window_origin(u64 h, s32 *x, s32 *y) { Window *w = window(h); *x = w ? w->x : 0; *y = w ? w->y : 0; }
static u64 active;   // the window that was told it is active
// A WM_PAINT a program asked for (RedrawWindow with RDW_INTERNALPAINT: winit draws its frames in it), handed out once the
// thread has no posted message, as Windows does; asked for twice before that, it comes once. `paints`: how many are due
static u32 paints; static u64 painted[16];   // the windows of those
void rt_window_paint(u64 h, int on) {
  pthread_mutex_lock(&win_lock);
  Window *w = window(h);
  if (w && w->paint != on) {
    if (on && paints < 16) { w->paint = 1; painted[paints++] = h; }
    else if (!on) { w->paint = 0; u32 i = 0; while (i < paints && painted[i] != h) i++; if (i < paints) { paints--; memmove(&painted[i], &painted[i + 1], (paints - i) * sizeof painted[0]); } }
  }
  pthread_mutex_unlock(&win_lock);
}
static u64 paint_due(u32 thread, int remove) {   // (win_lock is held) a visible window of the thread's
  for (u32 i = 0; i < paints; i++) {
    Window *w = window(painted[i]); u64 h = painted[i];
    if (!w || w->thread != thread || !(w->style & 0x10000000u)) continue;
    if (remove) { w->paint = 0; paints--; memmove(&painted[i], &painted[i + 1], (paints - i) * sizeof painted[0]); }
    return h;
  }
  return 0;
}
static void activate(Cpu *c, u64 h);
static int take(Cpu *c, u64 out, int remove) { // MSG: hwnd, message, wParam (+16), lParam (+24), time (+32), pt (+36)
  u32 me = THREAD(c)->id;
  if (!active && main_window && window(main_window)->born && window(main_window)->thread == me) activate(c, main_window);   // created visible, and never shown
  if (rt_window_input) rt_window_input(main_window);
  pthread_mutex_lock(&win_lock);
  u32 at = q_head;
  if (rt_window_input) while (at != q_tail && queue[at % 256].thread && queue[at % 256].thread != me) at++;
  int got = at != q_tail;
  if (got) {
    Msg m = queue[at % 256];
    if (remove) { for (; at != q_head; at--) queue[at % 256] = queue[(at - 1) % 256]; q_head++; }   // the others' stay in order
    last = m;
    memset((void *)GP(out), 0, 48); M64(out) = m.hwnd; M32(out + 8) = m.msg; M64(out + 16) = m.wp; M64(out + 24) = m.lp;
    M32(out + 32) = (u32)(rt_uptime_us() / 1000);
  } else if (paints) {
    u64 h = paint_due(me, remove);
    if (h) { got = 1; memset((void *)GP(out), 0, 48); M64(out) = h; M32(out + 8) = 0xF; M32(out + 32) = (u32)(rt_uptime_us() / 1000); }
  }
  pthread_mutex_unlock(&win_lock);
  return got;
}
IMP(user32, PeekMessageW) { RET(take(c, ARG(0), (u32)ARG(4) & 1)); } // (msg, hwnd, min, max, PM_REMOVE 1)
IMP(user32, PeekMessageA) { RET(take(c, ARG(0), (u32)ARG(4) & 1)); }
// GetMessage waits for a message of the thread's, and answers 0 for WM_QUIT. A game's thread that reads the window's
// messages ends at that 0, and with it the keys and the mouse. The queue and the devices are looked at every
// millisecond, as MsgWaitForMultipleObjects does. On the console an empty queue is answered 0 as well, at once.
static void a_millisecond(void) { if (rt_clock_virtual()) rt_clock_sleep(1000); else nanosleep(&(struct timespec){0, 1000000}, 0); }
static u64 get_message(Cpu *c, u64 out) {
  int got; while (!(got = take(c, out, 1)) && rt_window_input) a_millisecond();
  return got && M32(out + 8) != 0x12;
}
IMP(user32, GetMessageW) { RET(get_message(c, ARG(0))); }
IMP(user32, GetMessageA) { RET(get_message(c, ARG(0))); }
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
    if (ch && q_tail - q_head < 256) { q_head--; queue[q_head % 256] = (Msg){hwnd, msg == 0x104 ? 0x106u : 0x102u, ch, lp, 0, THREAD(c)->id}; }
    pthread_mutex_unlock(&win_lock);
  }
  RET(1);
}
static u64 send(Cpu *c, u64 hwnd, u32 msg, u64 wp, u64 lp) { Window *w = window(hwnd); return w && w->proc ? rt_guest_call(c, w->proc, hwnd, msg, wp, lp) : 0; }
IMP(user32, DispatchMessageW) { u64 m = ARG(0); RET(M32(m + 8) == 0x12 ? 0 : send(c, M64(m), M32(m + 8), M64(m + 16), M64(m + 24))); }
IMP(user32, DispatchMessageA) { u64 m = ARG(0); RET(M32(m + 8) == 0x12 ? 0 : send(c, M64(m), M32(m + 8), M64(m + 16), M64(m + 24))); }
IMP(user32, PostQuitMessage) { post(THREAD(c)->id, 0, 0x12, (u32)ARG(0), 0, 0); } // WM_QUIT
// (thread id, message, wParam, lParam): a message with no window. ERROR_INVALID_THREAD_ID for no thread
Object *rt_thread_object(u32 id);   // rt/process.c
static u64 post_thread(Cpu *c) {
  if (!rt_thread_object((u32)ARG(0))) { SET_LAST_ERROR(1444); return 0; }
  post((u32)ARG(0), 0, (u32)ARG(1), ARG(2), ARG(3), 0); return 1;
}
IMP(user32, PostThreadMessageW) { RET(post_thread(c)); }
IMP(user32, PostThreadMessageA) { RET(post_thread(c)); }
IMP(user32, PostMessageW) { if (ARG(0)) rt_window_post(ARG(0), (u32)ARG(1), ARG(2), ARG(3)); else post(THREAD(c)->id, 0, (u32)ARG(1), ARG(2), ARG(3), 0); RET(1); }
IMP(user32, SendMessageW) { RET(send(c, ARG(0), (u32)ARG(1), ARG(2), ARG(3))); }
IMP(user32, SendMessageA) { RET(send(c, ARG(0), (u32)ARG(1), ARG(2), ARG(3))); }
__attribute__((weak)) void gdi_window_gone(u64 window);   // rt/windows-x64/gdi32.c, in the bases that have it: the window's DC is free
static void destroy(Cpu *c, u64 h) { rt_window_paint(h, 0); send(c, h, 0x2, 0, 0); if (h == active) active = 0; if (h == main_window) main_window = 0; if (gdi_window_gone) gdi_window_gone(h); } // WM_DESTROY
IMP(user32, DestroyWindow) { destroy(c, ARG(0)); RET(1); }
IMP(user32, UpdateWindow) { RET(1); }

// ---- the window's place, size, visibility and style, changed as Windows changes them (Wine's dlls/win32u/window.c
// and defwnd.c give the order): each message is sent to the window's procedure before the call returns.
// - SetWindowPos (and MoveWindow): WM_WINDOWPOSCHANGING with the WINDOWPOS asked for (unless SWP_NOSENDCHANGING),
//   whose procedure may change it; the window takes what is left there; then WM_WINDOWPOSCHANGED, when anything
//   changed. DefWindowProc answers WM_WINDOWPOSCHANGING of a framed window (WS_THICKFRAME, or neither WS_POPUP nor
//   WS_CHILD) by sending WM_GETMINMAXINFO and keeping the size within its tracking sizes, and WM_WINDOWPOSCHANGED by
//   sending WM_MOVE (the client area moved) and WM_SIZE (it changed size, or the window was maximised or restored).
//   That is how SDL learns a size it asked for.
// - ShowWindow: WM_SHOWWINDOW when the visibility changes (not when maximising), then SetWindowPos with
//   SWP_SHOWWINDOW or SWP_HIDEWINDOW. Maximising (command 3) fills the screen (WM_GETMINMAXINFO's maximised place and
//   size) and restoring (1, 4, 9, 10) gives back the rectangle before; the window is never minimised (the minimising commands show it).
// - A window that is shown, or changed by SetWindowPos without SWP_NOACTIVATE while it is visible, comes to the front
//   (activate, below). One created visible does so when the first message is asked for: nothing is sent at creation.
// - SetWindowLong(GWL_STYLE or GWL_EXSTYLE): WM_STYLECHANGING (the procedure may change the new style), the style
//   set, WM_STYLECHANGED. A style changes no size here (there is no frame); full screen is the app's SetWindowPos
//   to the monitor's rectangle after it.
// The windows have no order among themselves: of SetWindowPos's z order only HWND_TOPMOST and HWND_NOTOPMOST do
// something (WS_EX_TOPMOST). No WM_NCCALCSIZE: the client area is the window. SW_TRACE logs each message sent. ----
enum { WM_MOVE = 3, WM_SIZE = 5, WM_ACTIVATE = 6, WM_SETFOCUS = 7, WM_KILLFOCUS = 8, WM_CLOSE = 0x10, WM_ACTIVATEAPP = 0x1C, WM_NCACTIVATE = 0x86,
       WM_SHOWWINDOW = 0x18, WM_GETMINMAXINFO = 0x24, WM_WINDOWPOSCHANGING = 0x46,
       WM_WINDOWPOSCHANGED = 0x47, WM_STYLECHANGING = 0x7C, WM_STYLECHANGED = 0x7D };
enum { SWP_NOSIZE = 1, SWP_NOMOVE = 2, SWP_NOZORDER = 4, SWP_NOREDRAW = 8, SWP_NOACTIVATE = 0x10, SWP_FRAMECHANGED = 0x20,
       SWP_SHOWWINDOW = 0x40, SWP_HIDEWINDOW = 0x80, SWP_NOSENDCHANGING = 0x400, SWP_NOCLIENTSIZE = 0x800,
       SWP_NOCLIENTMOVE = 0x1000, SWP_STATECHANGED = 0x8000,
       SWP_NOCHANGE = SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE,
       SWP_STATUS = SWP_NOCHANGE | SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_HIDEWINDOW };
#define WS_VISIBLE 0x10000000u
#define WS_MINIMIZE 0x20000000u
#define WS_MAXIMIZE 0x01000000u
#define WS_THICKFRAME 0x00040000u
#define WS_POPUP 0x80000000u
#define WS_CHILD 0x40000000u
#define WS_EX_TOPMOST 0x8u
// The desktop's screen (rt/windows-x64/desktop.c): where a window is maximised, and the largest a framed window
// becomes. The console has none: a window is maximised to 1920x1080 and limited by nothing.
__attribute__((weak)) void rt_window_screen(s32 *w, s32 *h);
static const char *message_name(u32 m) {
  switch (m) {
  case WM_MOVE: return "WM_MOVE"; case WM_SIZE: return "WM_SIZE"; case WM_SHOWWINDOW: return "WM_SHOWWINDOW";
  case WM_GETMINMAXINFO: return "WM_GETMINMAXINFO"; case WM_WINDOWPOSCHANGING: return "WM_WINDOWPOSCHANGING";
  case WM_WINDOWPOSCHANGED: return "WM_WINDOWPOSCHANGED"; case WM_STYLECHANGING: return "WM_STYLECHANGING";
  case WM_STYLECHANGED: return "WM_STYLECHANGED"; case WM_ACTIVATEAPP: return "WM_ACTIVATEAPP"; case WM_NCACTIVATE: return "WM_NCACTIVATE";
  case WM_ACTIVATE: return "WM_ACTIVATE"; case WM_SETFOCUS: return "WM_SETFOCUS"; case WM_KILLFOCUS: return "WM_KILLFOCUS"; default: return "?";
  }
}
// a message the window's changes send (logged with SW_TRACE, with what it carries)
static u64 tell(Cpu *c, u64 h, u32 msg, u64 wp, u64 lp) {
  if (rt_trace) {
    if (msg == WM_WINDOWPOSCHANGING || msg == WM_WINDOWPOSCHANGED)
      rt_log("window 0x%llx: %s %d,%d %dx%d flags 0x%x", (unsigned long long)h, message_name(msg), (s32)M32(lp + 16), (s32)M32(lp + 20), (s32)M32(lp + 24), (s32)M32(lp + 28), M32(lp + 32));
    else if (msg == WM_STYLECHANGING || msg == WM_STYLECHANGED)
      rt_log("window 0x%llx: %s %s 0x%x to 0x%x", (unsigned long long)h, message_name(msg), (s32)wp == -16 ? "GWL_STYLE" : "GWL_EXSTYLE", M32(lp), M32(lp + 4));
    else if (msg == WM_MOVE || msg == WM_SIZE)
      rt_log("window 0x%llx: %s %llu %d,%d", (unsigned long long)h, message_name(msg), (unsigned long long)wp, (s16)(u16)lp, (s16)(u16)(lp >> 16));
    else rt_log("window 0x%llx: %s 0x%llx 0x%llx", (unsigned long long)h, message_name(msg), (unsigned long long)wp, (unsigned long long)lp);
  }
  return send(c, h, msg, wp, lp);
}
// MINMAXINFO (40 bytes): reserved, ptMaxSize (+8), ptMaxPosition (+16), ptMinTrackSize (+24), ptMaxTrackSize (+32).
// Ours: maximised the screen at 0,0; no smallest size (there is no caption to keep); on the desktop no larger than the
// screen. The procedure may change them (WM_GETMINMAXINFO).
static void min_max(Cpu *c, u64 h, s32 out[8]) {
  Window *w = window(h); s32 sw = 1920, sh = 1080, limit = rt_window_screen != 0;
  if (rt_window_screen) rt_window_screen(&sw, &sh);
  u64 m = (uptr)calloc(1, 40);
  M32(m) = (u32)w->x; M32(m + 4) = (u32)w->y; M32(m + 8) = (u32)sw; M32(m + 12) = (u32)sh;
  M32(m + 32) = limit ? (u32)sw : 0x7FFFFFFFu; M32(m + 36) = limit ? (u32)sh : 0x7FFFFFFFu;
  tell(c, h, WM_GETMINMAXINFO, 0, m);
  for (int i = 0; i < 8; i++) out[i] = (s32)M32(m + 8 + 4 * i);
  if (out[6] < out[4]) out[6] = out[4];   // the largest tracking size is at least the smallest
  if (out[7] < out[5]) out[7] = out[5];
  free((void *)GP(m));
}
// A window shown without SWP_NOACTIVATE comes to the front: it is told that its program is active, that it is, and that
// it has the keyboard, and the window that was active is told that it no longer is (Wine's set_active_window). A game
// that never hears it takes itself for one in the background: it stands still and reads no keys. The host shows one
// program, so WM_ACTIVATEAPP comes once, and never says the opposite.
static void activate(Cpu *c, u64 h) {
  static int told;   // the program was told that it is the active one
  Window *w = window(h); u64 was = active;
  if (!w || w->style & WS_CHILD || was == h) return;
  main_window = active = h;
  if (was) { tell(c, was, WM_NCACTIVATE, 0, 0); tell(c, was, WM_ACTIVATE, 0, h); }
  else if (!told) { told = 1; tell(c, h, WM_ACTIVATEAPP, 1, 0); }
  tell(c, h, WM_NCACTIVATE, 1, 0); tell(c, h, WM_ACTIVATE, 1, was);
  if (was) tell(c, was, WM_KILLFOCUS, h, 0);
  tell(c, h, WM_SETFOCUS, was, 0);
}
// SetWindowPos's work, after its flags say what does not change (Wine's fixup_swp_flags). 0 for no window.
static int set_pos(Cpu *c, u64 h, u64 after, s32 x, s32 y, s32 cx, s32 cy, u32 f) {
  Window *w = window(h); if (!w) return 0;
  if (cx < 0) cx = 0; if (cy < 0) cy = 0;
  if (w->style & WS_VISIBLE) f &= ~SWP_SHOWWINDOW; else { f &= ~SWP_HIDEWINDOW; if (!(f & SWP_SHOWWINDOW)) f |= SWP_NOREDRAW; }
  if (w->w == cx && w->h == cy) f |= SWP_NOSIZE;
  if (w->x == x && w->y == y) f |= SWP_NOMOVE;
  int top = after == (u64)-1 ? 1 : after == (u64)-2 ? 0 : -1;   // HWND_TOPMOST, HWND_NOTOPMOST, any other place
  if (top < 0 || top == ((w->exstyle & WS_EX_TOPMOST) != 0)) f |= SWP_NOZORDER;
  // WINDOWPOS (40 bytes): hwnd, insert after (+8), x (+16), y, cx, cy, flags (+32)
  u64 p = (uptr)calloc(1, 40);
  M64(p) = h; M64(p + 8) = after; M32(p + 16) = (u32)x; M32(p + 20) = (u32)y; M32(p + 24) = (u32)cx; M32(p + 28) = (u32)cy; M32(p + 32) = f;
  if (!(f & SWP_NOSENDCHANGING)) {
    tell(c, h, WM_WINDOWPOSCHANGING, 0, p);
    x = (s32)M32(p + 16); y = (s32)M32(p + 20); cx = (s32)M32(p + 24); cy = (s32)M32(p + 28); f = M32(p + 32);
    if (cx < 0) cx = 0; if (cy < 0) cy = 0;
  }
  s32 ox = w->x, oy = w->y, ow = w->w, oh = w->h;
  if (!(f & SWP_NOSIZE)) { w->w = cx; w->h = cy; }
  if (!(f & SWP_NOMOVE)) { w->x = x; w->y = y; }
  f |= SWP_NOCLIENTMOVE | SWP_NOCLIENTSIZE;
  if (w->x != ox || w->y != oy) f &= ~SWP_NOCLIENTMOVE;
  if (w->w != ow || w->h != oh) f &= ~SWP_NOCLIENTSIZE;
  if (!(f & SWP_NOZORDER)) w->exstyle = top ? w->exstyle | WS_EX_TOPMOST : w->exstyle & ~WS_EX_TOPMOST;
  if (f & SWP_SHOWWINDOW) w->style |= WS_VISIBLE; else if (f & SWP_HIDEWINDOW) w->style &= ~WS_VISIBLE;
  if (rt_trace && !(f & SWP_NOCLIENTSIZE)) rt_log("window 0x%llx: client area %dx%d", (unsigned long long)h, w->w, w->h);
  if (w->style & WS_VISIBLE && !(f & SWP_NOACTIVATE)) activate(c, h);
  if ((f & SWP_STATUS) != SWP_NOCHANGE) {   // sent even with SWP_NOSENDCHANGING, with the window's new rectangle
    M32(p + 16) = (u32)w->x; M32(p + 20) = (u32)w->y; M32(p + 24) = (u32)w->w; M32(p + 28) = (u32)w->h; M32(p + 32) = f;
    tell(c, h, WM_WINDOWPOSCHANGED, 0, p);
  }
  free((void *)GP(p));
  return 1;
}
// The client area made w x h where the window is (IDXGISwapChain::ResizeTarget: rt/windows/dxgi_swapchain.c), with
// SetWindowPos's messages. 0: no such window
int rt_window_resize(Cpu *c, u64 hwnd, u32 w, u32 h) { return set_pos(c, hwnd, 0, 0, 0, (s32)w, (s32)h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); }
// (hwnd, after, x, y, w, h, flags). The size is the client area's (there is no frame).
IMP(user32, SetWindowPos) { RET(set_pos(c, ARG(0), ARG(1), (s32)ARG(2), (s32)ARG(3), (s32)ARG(4), (s32)ARG(5), (u32)ARG(6))); }
// (hwnd, x, y, w, h, repaint)
IMP(user32, MoveWindow) { RET(set_pos(c, ARG(0), 0, (s32)ARG(1), (s32)ARG(2), (s32)ARG(3), (s32)ARG(4), SWP_NOZORDER | SWP_NOACTIVATE | (ARG(5) ? 0 : SWP_NOREDRAW))); }
// (hwnd, SW_* command): whether the window was visible before
static int show_window(Cpu *c, u64 h, u32 cmd) {
  Window *w = window(h);
  if (!w) return 0;
  int was = (w->style & WS_VISIBLE) != 0, show = cmd != 0;   // SW_HIDE 0
  u32 f = SWP_NOSIZE | SWP_NOMOVE; s32 r[4] = {w->x, w->y, w->w, w->h};
  switch (cmd) {
  case 0: if (!was) return 0; f |= SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOZORDER; break;
  case 3: {   // maximised: the place and size WM_GETMINMAXINFO says
    if ((w->style & WS_MAXIMIZE) && was) return 1;
    s32 mm[8]; min_max(c, h, mm);
    if (!(w->style & WS_MAXIMIZE)) { memcpy(w->normal, r, sizeof r); w->style |= WS_MAXIMIZE; f = SWP_STATECHANGED; }
    else f = 0;
    r[0] = mm[2]; r[1] = mm[3]; r[2] = mm[0]; r[3] = mm[1];
    f |= SWP_FRAMECHANGED | (was ? 0 : SWP_SHOWWINDOW);
    break;
  }
  case 1: case 4: case 9: case 10:   // normal, normal not activated, restore, default: a maximised window restored
    if (cmd == 4) f |= SWP_NOACTIVATE | SWP_NOZORDER;
    if (w->style & WS_MAXIMIZE) { w->style &= ~WS_MAXIMIZE; memcpy(r, w->normal, sizeof r); f = (f & ~(SWP_NOSIZE | SWP_NOMOVE)) | SWP_STATECHANGED | SWP_FRAMECHANGED; }
    else if (was) return 1;
    if (!was) f |= SWP_SHOWWINDOW;
    break;
  case 8: f |= SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW; break;   // shown not activated
  default:   // shown (5); the minimising ones (2, 6, 7, 11): shown, as it is
    if (was) return 1;
    f |= SWP_SHOWWINDOW | (cmd == 5 ? 0 : SWP_NOACTIVATE | SWP_NOZORDER);
    break;
  }
  if ((show != was || cmd == 8) && cmd != 3 && !(f & SWP_STATECHANGED)) {
    tell(c, h, WM_SHOWWINDOW, (u64)show, 0);
    // (its procedure may have moved the window: SDL makes a window full screen when it is shown)
    if ((f & SWP_NOSIZE) && (f & SWP_NOMOVE)) { r[0] = w->x; r[1] = w->y; r[2] = w->w; r[3] = w->h; }
  }
  set_pos(c, h, 0, r[0], r[1], r[2], r[3], f);
  return was;
}
IMP(user32, ShowWindow) { RET(show_window(c, ARG(0), (u32)ARG(1))); }
// SetWindowPlacement(hwnd, WINDOWPLACEMENT *: its size 44, flags, show command (+8), minimised and maximised places
// (+12, +20), normal rectangle (+28)): the normal rectangle becomes where a maximised window is restored to, or the
// window's place and size now; then the show command acts, as ShowWindow's (Wine's WINPOS_SetPlacement). There are
// no minimised or maximised places to keep: a window here is never minimised, and maximised it takes what
// WM_GETMINMAXINFO says. A size other than 44: ERROR_INVALID_PARAMETER, as the structure's documentation says
IMP(user32, SetWindowPlacement) {
  u64 h = ARG(0), p = ARG(1); Window *w = window(h);
  if (!w) { SET_LAST_ERROR(1400); RET(0); return; }   // ERROR_INVALID_WINDOW_HANDLE
  if (!p || M32(p) != 44) { SET_LAST_ERROR(87); RET(0); return; }
  s32 l = (s32)M32(p + 28), t = (s32)M32(p + 32), r = (s32)M32(p + 36), b = (s32)M32(p + 40);
  if (w->style & WS_MAXIMIZE) { w->normal[0] = l; w->normal[1] = t; w->normal[2] = r - l; w->normal[3] = b - t; }
  else set_pos(c, h, 0, l, t, r - l, b - t, SWP_NOZORDER | SWP_NOACTIVATE);
  show_window(c, h, M32(p + 8));
  RET(1);
}
// WINDOWPLACEMENT: the show command is maximised (3) or normal (1); the minimised and maximised places are not set (-1)
IMP(user32, GetWindowPlacement) {
  u64 p = ARG(1); Window *w = window(ARG(0));
  if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!p || M32(p) != 44) { SET_LAST_ERROR(87); RET(0); return; }
  int big = (w->style & WS_MAXIMIZE) != 0; s32 r[4] = {w->x, w->y, w->w, w->h}; if (big) memcpy(r, w->normal, sizeof r);
  M32(p + 4) = 0; M32(p + 8) = big ? 3 : 1; for (int i = 0; i < 4; i++) M32(p + 12 + 4 * i) = 0xFFFFFFFFu;
  M32(p + 28) = (u32)r[0]; M32(p + 32) = (u32)r[1]; M32(p + 36) = (u32)(r[0] + r[2]); M32(p + 40) = (u32)(r[1] + r[3]);
  RET(1);
}
// WINDOWINFO (60 bytes; its size, +0, is the caller's and stays): the window's rectangle (+4), its client area (+20), style (+36), extended style (+40), whether it is active
// (+44), its borders (+48, +52: none), its class's atom (+56), the Windows it was made for (+58: 0x0500 or later)
IMP(user32, GetWindowInfo) {
  u64 p = ARG(1); Window *w = window(ARG(0));
  int desk = !w && ARG(0) == 0x10010;   // GetDesktopWindow's (rt/windows-x64/desktop.c): the screen, WS_POPUP, WS_VISIBLE, WS_CLIPSIBLINGS, WS_CLIPCHILDREN
  if (!w && !desk) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!p) { SET_LAST_ERROR(87); RET(0); return; }
  if (M32(p) != 60) SET_LAST_ERROR(87);   // (and it is filled all the same)
  memset((void *)GP(p + 4), 0, 56); M16(p + 58) = 0x0A00;
  if (desk) { M32(p + 12) = M32(p + 28) = 1920; M32(p + 16) = M32(p + 32) = 1080; M32(p + 36) = 0x96000000u; RET(1); return; }
  s32 x = w->x, y = w->y;   // (a child's place is kept within its parent)
  Window *up = w; for (int i = 0; i < 16 && up->style & WS_CHILD && (up = window(up->parent)); i++) { x += up->x; y += up->y; }
  for (int k = 0; k < 2; k++) { u64 r = p + 4 + 16 * k; M32(r) = (u32)x; M32(r + 4) = (u32)y; M32(r + 8) = (u32)(x + w->w); M32(r + 12) = (u32)(y + w->h); }
  M32(p + 36) = w->style; M32(p + 40) = w->exstyle; M32(p + 44) = active == ARG(0); M16(p + 56) = w->atom; RET(1);
}
// (window, enable): the window it was disabled in before. WS_DISABLED, told by WM_ENABLE
IMP(user32, EnableWindow) {
  u64 h = ARG(0); Window *w = window(h); if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  int off = (w->style & 0x08000000u) != 0, on = (u32)ARG(1) != 0;
  w->style = on ? w->style & ~0x08000000u : w->style | 0x08000000u; if (off == on) send(c, h, 0x0A, (u64)on, 0);
  RET(off);
}
IMP(user32, IsWindowEnabled) { Window *w = window(ARG(0)); RET(w && !(w->style & 0x08000000u)); }
// a child's parent, the owner of a window that is WS_POPUP, 0 for any other
IMP(user32, GetParent) { Window *w = window(ARG(0)); if (!w) SET_LAST_ERROR(1400); RET(w && w->style & (WS_CHILD | WS_POPUP) ? w->parent : 0); }
IMP(user32, IsChild) { Window *w = window(ARG(1)); int yes = 0; for (int i = 0; w && w->style & WS_CHILD && !yes && i < 64; i++) { yes = w->parent == ARG(0); w = window(w->parent); } RET(ARG(0) && yes); }   // (parent, window)

IMP(user32, IsZoomed) { Window *w = window(ARG(0)); RET(w && (w->style & WS_MAXIMIZE)); }
// DefWindowProc: what Windows does for the messages of a window's changes (above), and a WM_CLOSE destroys it; 0 for any other message
static u64 def_proc(Cpu *c, u64 h, u32 msg, u64 wp, u64 lp) {
  Window *w = window(h); (void)wp;
  if (!w) return 0;
  if (msg == 0x81) return 1;   // WM_NCCREATE: the window is made
  if (msg == WM_WINDOWPOSCHANGING) {
    u32 f = M32(lp + 32);
    if (!(f & SWP_NOSIZE) && ((w->style & WS_THICKFRAME) || !(w->style & (WS_POPUP | WS_CHILD)))) {
      s32 mm[8]; min_max(c, h, mm); s32 cx = (s32)M32(lp + 24), cy = (s32)M32(lp + 28);
      if (cx > mm[6]) cx = mm[6]; if (cy > mm[7]) cy = mm[7];
      if (cx < mm[4]) cx = mm[4]; if (cy < mm[5]) cy = mm[5];
      M32(lp + 24) = (u32)cx; M32(lp + 28) = (u32)cy;
    }
  } else if (msg == WM_WINDOWPOSCHANGED) {
    u32 f = M32(lp + 32);
    if (!(f & SWP_NOCLIENTMOVE)) tell(c, h, WM_MOVE, 0, (u16)w->x | (u32)(u16)w->y << 16);
    if (!(f & SWP_NOCLIENTSIZE) || (f & SWP_STATECHANGED)) tell(c, h, WM_SIZE, w->style & WS_MAXIMIZE ? 2 : 0, (u16)w->w | (u32)(u16)w->h << 16);   // SIZE_MAXIMIZED, SIZE_RESTORED
  } else if (msg == WM_CLOSE) destroy(c, h);
  return 0;
}
IMP(user32, DefWindowProcW) { RET(def_proc(c, ARG(0), (u32)ARG(1), ARG(2), ARG(3))); }
IMP(user32, DefWindowProcA) { RET(def_proc(c, ARG(0), (u32)ARG(1), ARG(2), ARG(3))); }
// GWL_STYLE -16, GWL_EXSTYLE -20, GWLP_WNDPROC -4, GWLP_USERDATA -21, GWLP_ID -12, GWLP_HINSTANCE -6: kept; Set returns the old value.
// A style is set between WM_STYLECHANGING and WM_STYLECHANGED (STYLESTRUCT: the old style, the new); WS_MINIMIZE
// stays.
static u64 *long_of(Window *w, s32 i) { return i == -4 ? &w->proc : i == -21 ? &w->user : i == -12 ? &w->id : i == -6 ? &w->instance : 0; }
static u64 get_long(u64 h, s32 i) { Window *w = window(h); u64 *v; return !w ? 0 : i == -16 ? w->style : i == -20 ? w->exstyle : (v = long_of(w, i)) ? *v : 0; }
static u64 set_long(Cpu *c, u64 h, s32 i, u64 n) {
  Window *w = window(h); u64 old = get_long(h, i), *v;
  if (!w) return 0;
  if (i == -16 || i == -20) {
    u64 s = (uptr)calloc(1, 8); M32(s) = (u32)old; M32(s + 4) = (u32)n;
    tell(c, h, WM_STYLECHANGING, (u64)(s64)i, s);
    n = M32(s + 4);
    if (i == -16) w->style = (u32)n | (w->style & WS_MINIMIZE); else w->exstyle = (u32)n;
    M32(s + 4) = i == -16 ? w->style : w->exstyle;
    tell(c, h, WM_STYLECHANGED, (u64)(s64)i, s);
    free((void *)GP(s));
  } else if ((v = long_of(w, i))) *v = n;
  return old;
}
IMP(user32, GetWindowLongW) { RET((u32)get_long(ARG(0), (s32)ARG(1))); }
IMP(user32, SetWindowLongW) { RET((u32)set_long(c, ARG(0), (s32)ARG(1), (u32)ARG(2))); }
IMP(user32, GetWindowLongPtrW) { RET(get_long(ARG(0), (s32)ARG(1))); }
IMP(user32, SetWindowLongPtrW) { RET(set_long(c, ARG(0), (s32)ARG(1), ARG(2))); }
IMP(user32, SetWindowLongPtrA) { RET(set_long(c, ARG(0), (s32)ARG(1), ARG(2))); }
// Focus, activation and capture: the window in front has the first two; asking for them changes nothing (only showing
// a window does). Each returns the window that had it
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
// LoadImageW(instance, name, IMAGE_BITMAP 0 / ICON 1 / CURSOR 2, width, height, LR_* flags): an icon or a cursor is a
// handle nothing draws, as LoadIcon's and LoadCursor's; from a file (LR_LOADFROMFILE) only when the file is there
// (else ERROR_FILE_NOT_FOUND). Bitmaps are not made here: 0, ERROR_CALL_NOT_IMPLEMENTED, and the first one logged
IMP(user32, LoadImageW) {
  u32 type = (u32)ARG(2);
  if ((ARG(5) & 0x10) && ARG(1)) {
    char *n = rt_narrow(GWSTR(ARG(1))); u64 size; u32 k = vfs_stat(n, &size); free(n);
    if (k != 1) { SET_LAST_ERROR(2); RET(0); return; }
  }
  if (type == 1 || type == 2) { RET(type == 1 ? 0x10001 : 0x10002); return; }
  static int told; if (!told) { told = 1; rt_log("LoadImageW: image type %u is not made here", type); }
  SET_LAST_ERROR(120); RET(0);
}
IMP(user32, GetSysColorBrush) { RET(0x10100 + ((u32)ARG(0) & 0xff)); }
IMP(user32, AdjustWindowRect) { RET(1); }  // no frame: the rect stays
IMP(user32, AdjustWindowRectEx) { RET(1); }
static void rect(u64 h, u64 r, int screen) {
  Window *w = window(h); s32 x = w && screen ? w->x : 0, y = w && screen ? w->y : 0;
  M32(r) = (u32)x; M32(r + 4) = (u32)y; M32(r + 8) = (u32)(x + (w ? w->w : 1920)); M32(r + 12) = (u32)(y + (w ? w->h : 1080));
}
// for DirectInput (rt/windows/dinput8.c), as the 32-bit base's user32 has it: 0 if there is no such window
int win32_client_size(u32 h, s32 *width, s32 *height) { Window *w = window(h); if (!w) return 0; *width = w->w; *height = w->h; return 1; }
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
static void set_title(Window *w, char *t) { if (w && (!w->title || strcmp(w->title, t))) { rt_log("window title: %s", t); free(w->title); w->title = t; } else free(t); }
IMP(user32, SetWindowTextW) { set_title(window(ARG(0)), ARG(1) ? rt_narrow(GWSTR(ARG(1))) : strdup("")); RET(1); }
IMP(user32, SetWindowTextA) { set_title(window(ARG(0)), strdup(ARG(1) ? GSTR(ARG(1)) : "")); RET(1); }
// (window, text, characters): the title, cut to the room there is; its length
IMP(user32, GetWindowTextW) {
  Window *w = window(ARG(0)); u64 out = ARG(1); s32 cap = (s32)ARG(2);
  if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!out || cap <= 0) { RET(0); return; }
  const char *t = w->title ? w->title : ""; size_t n = strlen(t); wchar16 *u = malloc(2 * (n + 1)); u32 k = (u32)rt_widen(t, u, n + 1);
  if (k > (u32)cap - 1) k = (u32)cap - 1;
  memcpy((void *)GP(out), u, 2ull * k); M16(out + 2ull * k) = 0; free(u); RET(k);
}
IMP(user32, GetWindowTextA) {
  Window *w = window(ARG(0)); s32 cap = (s32)ARG(2);
  if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  if (!ARG(1) || cap <= 0) { RET(0); return; }
  snprintf(GSTR(ARG(1)), (size_t)cap, "%s", w->title ? w->title : ""); RET(strlen(GSTR(ARG(1))));
}
IMP(user32, GetWindowTextLengthW) {
  Window *w = window(ARG(0)); if (!w) { SET_LAST_ERROR(1400); RET(0); return; }
  const char *t = w->title ? w->title : ""; size_t n = strlen(t); wchar16 *u = malloc(2 * (n + 1)); RET(rt_widen(t, u, n + 1)); free(u);
}
IMP(dwmapi, DwmGetWindowAttribute) { if ((u32)ARG(1) == 14 && ARG(3) >= 4) { M32(ARG(2)) = 1; RET(S_OK); return; } RET(E_INVALIDARG); } // DWMWA_CLOAKED
// The keyboard: the desktop titles' one input state (rt/input.c: the page's keys, a session's), by virtual key.
// The high bit says the key is down; the low bit (pressed since the last call) is not kept, as on current Windows
// where it is not reliable either.
IMP(user32, GetAsyncKeyState) { input_poll(); int s = input_scan_of_vk((u32)ARG(0) & 0xff); RET(s >= 0 && input_keys()[s] ? 0x8000 : 0); }
IMP(user32, GetKeyState) { input_poll(); int s = input_scan_of_vk((u32)ARG(0) & 0xff); RET(s >= 0 && input_keys()[s] ? 0xFF80 : 0); }
