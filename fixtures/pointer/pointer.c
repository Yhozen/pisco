// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/pointer/pointer.c: when the page draws the mouse pointer, as a 32-bit Windows program of our own
// (tests/pointer.sh). A window in front, and each thing that shows or hides the cursor: before the first SetCursor, a cursor
// set, ShowCursor's count, no cursor, a place outside the window, and inside again. Prints what the calls answer; the
// runtime's log, with SW_TRACE=1, says "the pointer is drawn" and "the pointer is not drawn" where that changes.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

static void step(const char *name) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m); fflush(stdout); fprintf(stderr, "step: %s\n", name); fflush(stderr); }
int main(void) {
  WNDCLASSA k = {0}; k.lpfnWndProc = DefWindowProcA; k.hInstance = GetModuleHandleA(0); k.lpszClassName = "pointer"; k.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
  RegisterClassA(&k);
  HWND w = CreateWindowExA(0, "pointer", "pointer", WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, 0, 0, k.hInstance, 0);
  HCURSOR arrow = LoadCursorA(0, (LPCSTR)IDC_ARROW), cross = LoadCursorA(0, (LPCSTR)IDC_CROSS); POINT p;
  SetForegroundWindow(w); SetCursorPos(100, 100); step("a window, no cursor set yet");
  HCURSOR first = SetCursor(arrow); step("SetCursor of the arrow");
  int hidden = ShowCursor(FALSE); step("ShowCursor(FALSE)");
  int shown = ShowCursor(TRUE); step("ShowCursor(TRUE)");
  SetCursorPos(400, 100); step("SetCursorPos outside the window");
  SetCursorPos(20, 30); GetCursorPos(&p); step("SetCursorPos inside again");
  HCURSOR was = SetCursor(0); step("SetCursor of none");
  HCURSOR none = SetCursor(cross); step("SetCursor of the cross");
  DestroyWindow(w); step("the window destroyed");
  printf("before the first cursor: none %d; ShowCursor %d, then %d; the cursor at %ld,%ld; before none: the arrow %d; before the cross: none %d\n",
         first == 0, hidden, shown, p.x, p.y, was == arrow, none == 0);
  return 0;
}
