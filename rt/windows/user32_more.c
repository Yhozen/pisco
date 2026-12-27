// SPDX-License-Identifier: GPL-2.0-or-later
// user32's small functions both Windows desktop runtimes answer the same way: made cursors, a rectangle, the caret,
// input a program makes.
#include "../rt.h"

// ---- cursors a program makes. No picture is kept: the page draws one arrow for any cursor. What is kept is whether the
// cursor is blank (every AND bit 1, every XOR bit 0), as programs make one to hide the pointer. ----
#define CURSORS 0x00080002u   // CreateCursor's handles, and a blank one's of CreateIconIndirect's: CURSORS + 4 n, n from 1. No icon has one: theirs (rt/windows-x86/user32.c) are multiples of 4
enum { MADE = 1, BLANK = 2, CURSOR_MOST = 0x3FFF };
static u8 cursors[CURSOR_MOST + 1]; static pthread_mutex_t cursor_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 made_cursor(u32 h) { u32 n = (h - CURSORS) / 4; return h > CURSORS && (h & 3) == 2 && n <= CURSOR_MOST ? n : 0; }   // its place, 0 for another's handle
// A cursor of this table's that was destroyed: a handle of nothing
int win32_cursor_gone(u32 cursor) {
  u32 n = made_cursor(cursor); if (!n) return 0;
  pthread_mutex_lock(&cursor_lock); int gone = !cursors[n]; pthread_mutex_unlock(&cursor_lock);
  return gone;
}
int win32_cursor_shows(u32 cursor) {
  u32 n = made_cursor(cursor); if (!n) return cursor != 0;
  pthread_mutex_lock(&cursor_lock); int blank = cursors[n] == (MADE | BLANK); pthread_mutex_unlock(&cursor_lock);
  return !blank;
}
static u32 new_cursor(u8 as) { // its handle, 0 when there is no place. The places are taken in turn, so that a destroyed handle is not at once another's
  static u32 last; u32 n = 0;
  pthread_mutex_lock(&cursor_lock);
  for (u32 i = 0; i < CURSOR_MOST && !n; i++) { last = last % CURSOR_MOST + 1; if (!cursors[last]) n = last; }
  if (n) cursors[n] = as;
  pthread_mutex_unlock(&cursor_lock);
  return n ? CURSORS + 4 * n : 0;
}
u32 win32_cursor_blank(void) { return new_cursor(MADE | BLANK); }   // CreateIconIndirect's of a blank picture (rt/windows-x86/user32.c)
// CopyImage's work for a cursor or an icon: a made one has a copy with a life of its own; any other is itself, as it has none
u32 win32_cursor_copy(u32 cursor) {
  u32 n = made_cursor(cursor); if (!n) return cursor;
  pthread_mutex_lock(&cursor_lock); u8 as = cursors[n]; pthread_mutex_unlock(&cursor_lock);
  return as ? new_cursor(as) : 0;
}
// (instance, hot spot x, y, width, height, AND mask, XOR mask): a bit a pixel, the first the highest; a line takes whole 16 bits
IMP(user32, CreateCursor) {
  s32 w = (s32)ARG(3), h = (s32)ARG(4); u64 and = ARG(5), xor = ARG(6), line = ((u64)(u32)w + 15) / 16 * 2;
  if (w <= 0 || h <= 0 || !and || !xor) { if (w >= 0) SET_LAST_ERROR(87); RET(0); return; }   // (Windows says nothing of a width below 0; at a null mask the program ends there)
  int blank = 1;
  for (s32 y = 0; blank && y < h; y++) for (s32 x = 0; blank && x < w; x++) {
    u64 at = (u64)y * line + (u64)(x >> 3); int bit = 7 - (x & 7);
    if (!(M8(and + at) >> bit & 1) || (M8(xor + at) >> bit & 1)) blank = 0;
  }
  u32 made = new_cursor(blank ? MADE | BLANK : MADE);
  if (!made) { SET_LAST_ERROR(1158); RET(0); return; }   // ERROR_NO_MORE_USER_HANDLES
  if (rt_trace) rt_log("CreateCursor %dx%d: 0x%x%s", w, h, made, blank ? ", blank" : "");
  RET(made);
}
// A made one once; LoadCursor's are shared and stay. The pointer on the page stays as it is until the next SetCursor
IMP(user32, DestroyCursor) {
  u32 h = (u32)ARG(0), n = made_cursor(h); if (!n) { if (!h) SET_LAST_ERROR(1402); RET(h != 0); return; }   // ERROR_INVALID_CURSOR_HANDLE
  pthread_mutex_lock(&cursor_lock); int was = cursors[n] != 0; cursors[n] = 0; pthread_mutex_unlock(&cursor_lock);
  if (!was) SET_LAST_ERROR(1402);
  RET(was);
}
IMP(user32, DestroyIcon) { imp_user32_DestroyCursor(c); }   // (Windows takes either for both)

IMP(user32, OffsetRect) { // (RECT *, x, y)
  u64 r = ARG(0); if (!r) { RET(0); return; }
  M32(r) += (u32)ARG(1); M32(r + 4) += (u32)ARG(2); M32(r + 8) += (u32)ARG(1); M32(r + 12) += (u32)ARG(2); RET(1);
}
// (x, y): there is no caret here (no CreateCaret), and only the program that has one may move it
IMP(user32, SetCaretPos) {
  static int told; if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) rt_log("user32: SetCaretPos: there is no caret here");
  SET_LAST_ERROR(5); RET(0);
}
// (count, INPUTs, size): how many were inserted. None is: input is not made by the program here. Windows says
// ERROR_ACCESS_DENIED where another thread or a higher program holds input back
IMP(user32, SendInput) {
  static int told; u32 e = (u32)ARG(2) != (GUEST_BITS == 32 ? 28 : 40) || !(u32)ARG(0) ? 87 : !ARG(1) ? (GUEST_BITS == 32 ? 87 : 998) : 5;
  if (e == 5 && !__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) rt_log("user32: SendInput: input is not made by the program here");
  SET_LAST_ERROR(e); RET(0);
}
