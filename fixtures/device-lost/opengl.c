// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/device-lost/opengl.c: an OpenGL program of our own that goes on when the GPU's device is lost while pixels
// are read back (tests/gfx/device-lost.sh: the page ends the device at the second read). No C runtime of its own.
// As a 64-bit program without glGetTexImage, which our OpenGL for those does not have.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
__declspec(dllimport) int sprintf(char *, const char *, ...);
static char line[256];
static void out(void) { DWORD n = 0, w; while (line[n]) n++; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, n, &w, 0); }
static unsigned read(float red) { unsigned px = 0x11111111; glClearColor(red, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT); glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &px); return px; }
void start(void) {   // (the entry point: build.sh)
  WNDCLASSA wc = {0}; wc.style = CS_OWNDC; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "devicelost"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "devicelost", "lost", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, 0, 0, wc.hInstance, 0); HDC dc = GetDC(hwnd);
  PIXELFORMATDESCRIPTOR pfd = {0}; pfd.nSize = sizeof pfd; pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32;
  int format = ChoosePixelFormat(dc, &pfd); HGLRC rc = format && SetPixelFormat(dc, format, &pfd) ? wglCreateContext(dc) : 0; if (!rc || !wglMakeCurrent(dc, rc)) { sprintf(line, "lost: no context\n"); out(); ExitProcess(1); }
  unsigned px = read(1), e = glGetError(); sprintf(line, "lost: before: %08x, error %x\n", px, e); out();
  for (int i = 0; i < 2000; i++) { px = read(0); if ((e = glGetError())) break; Sleep(5); }   // (until the device is lost)
  sprintf(line, "lost: glReadPixels: %08x, error %x, then %x\n", px, e, (unsigned)glGetError()); out();
#ifndef _WIN64
  unsigned t, texels[4] = {1, 2, 3, 4}; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
  texels[0] = 0x11111111; glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels); e = glGetError(); sprintf(line, "lost: glGetTexImage: %08x, error %x, then %x\n", texels[0], e, (unsigned)glGetError()); out();
#endif
  for (int i = 0; i < 5; i++) { glClear(GL_COLOR_BUFFER_BIT); SwapBuffers(dc); }
  sprintf(line, "lost: five frames more, done\n"); out(); ExitProcess(0);
}
