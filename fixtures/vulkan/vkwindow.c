// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkwindow.c: a program in a window (tests/gfx/window.sh, docs/native-host.md). It shows one picture, a
// quarter of it red, green, blue and grey, and says what its window is told: keys by scan code, the mouse's buttons, wheel
// and motion (the sum since the last thing said, before what comes next), and that it is to close, which it leaves to
// DefWindowProc (--deaf: which it takes no notice of). It ends when its window is gone. What it prints is the same on Windows with the same input
// (window-expected.txt), but for the screen's size, which goes to stderr with the device's name.
#include "common.h"
static int moved_x, moved_y, at_x = -1, at_y, over, deaf;
static void moved(void) { if (moved_x || moved_y) printf("%s: moved %d %d\n", prog, moved_x, moved_y); moved_x = moved_y = 0; }
static void said(const char *what, int n, const char *how) { moved(); printf("%s: %s %d %s\n", prog, what, n, how); fflush(stdout); }
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
  case WM_KEYDOWN: case WM_KEYUP: said("key", (int)(lp >> 16 & 0x1FF), m == WM_KEYDOWN ? "down" : "up"); return 0;
  case WM_LBUTTONDOWN: case WM_LBUTTONUP: said("button", 1, m == WM_LBUTTONDOWN ? "down" : "up"); return 0;
  case WM_RBUTTONDOWN: case WM_RBUTTONUP: said("button", 2, m == WM_RBUTTONDOWN ? "down" : "up"); return 0;
  case WM_MBUTTONDOWN: case WM_MBUTTONUP: said("button", 3, m == WM_MBUTTONDOWN ? "down" : "up"); return 0;
  case WM_MOUSEWHEEL: said("wheel", (short)(wp >> 16), ""); return 0;
  case WM_MOUSEMOVE: {
    int x = (short)lp, y = (short)(lp >> 16);
    if (at_x >= 0) { moved_x += x - at_x; moved_y += y - at_y; }
    at_x = x; at_y = y; return 0; }
  case WM_CLOSE: if (deaf) return 0; moved(); printf("%s: asked to close\n", prog); fflush(stdout); break;
  case WM_DESTROY: printf("%s: gone\n", prog); fflush(stdout); over = 1; return 0;
  }
  return DefWindowProcA(w, m, wp, lp);
}
int main(int argc, char **argv) {
  setvbuf(stdout, 0, _IONBF, 0); deaf = flag_arg(argc, argv, "--deaf");
  SetProcessDPIAware(); vk_init("vkwindow", 1);
  SetWindowLongPtrA(vk.hwnd, GWLP_WNDPROC, (LONG_PTR)proc);
  fprintf(stderr, "[%s] screen %dx%d\n", prog, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
  Buf b = make_buffer(4 * W * H, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1); unsigned char *p = b.map;
  static const unsigned char quarter[4][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {128, 128, 128, 255}};
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++, p += 4) memcpy(p, quarter[(y >= H / 2) * 2 + (x >= W / 2)], 4);
  Img pic = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  VkCommandBuffer cb = cmd_once();
  image_barrier(cb, pic.img, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy c = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
  vkCmdCopyBufferToImage(cb, b.buf, pic.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
  image_barrier(cb, pic.img, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  cmd_run(cb); present_init();
  printf("%s: shown\n", prog);
  while (!over) { present(&pic); Sleep(5); }   // (present reads the messages)
  printf("%s: end\n", prog); return 0;
}
