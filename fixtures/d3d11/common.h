// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11: what the four Direct3D 11 programs share. A window of W x H, the command line (--frames N: how
// many frames to present, --save: read the last frame back and write <name>.png), the frame read back through a
// staging texture (its checksum and a few pixels printed), and a stop on any failed call.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "shaders.h"   // made by build.sh: each shader's DXBC, compiled from the .hlsl files

#define W 320
#define H 240

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("%s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static HWND make_window(const char *title) {
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11fixture"; wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
  RegisterClassA(&wc);
  RECT r = {0, 0, W, H}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
  HWND h = CreateWindowExA(0, "d3d11fixture", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  if (!h) { printf("CreateWindowExA failed: %lu\n", GetLastError()); ExitProcess(1); }
  return h;
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

static int frames_arg(int argc, char **argv, int def) { for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], "--frames")) return atoi(argv[i + 1]); return def; }
static int save_arg(int argc, char **argv) { for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--save")) return 1; return 0; }

static DXGI_SWAP_CHAIN_DESC swap_desc(HWND hwnd) {
  DXGI_SWAP_CHAIN_DESC d = {0};
  d.BufferDesc.Width = W; d.BufferDesc.Height = H; d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  d.BufferDesc.RefreshRate.Numerator = 60; d.BufferDesc.RefreshRate.Denominator = 1;
  d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 1;
  d.OutputWindow = hwnd; d.Windowed = TRUE; d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  return d;
}

static void png_chunk(FILE *f, const char *type, const unsigned char *data, unsigned n) {
  unsigned char be[4] = {n >> 24, n >> 16, n >> 8, n}; fwrite(be, 1, 4, f); fwrite(type, 1, 4, f); if (n) fwrite(data, 1, n, f);
  unsigned crc = 0xFFFFFFFFu;
  for (unsigned i = 0; i < 4 + n; i++) { crc ^= i < 4 ? (unsigned char)type[i] : data[i - 4]; for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1)); }
  crc = ~crc; unsigned char c[4] = {crc >> 24, crc >> 16, crc >> 8, crc}; fwrite(c, 1, 4, f);
}
// a 2D RGBA8 texture's level 0 read back: its checksum (FNV-1a over the rows' RGBA bytes), five pixels, and with
// `save` the picture as <name>.png beside the program
static void read_back(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const char *name, int save) {
  D3D11_TEXTURE2D_DESC d; ID3D11Texture2D_GetDesc(tex, &d);
  d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0; d.MipLevels = 1; d.ArraySize = 1;
  ID3D11Texture2D *staging; check(ID3D11Device_CreateTexture2D(dev, &d, 0, &staging), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)tex);
  D3D11_MAPPED_SUBRESOURCE m; check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
  const unsigned char *p = m.pData; unsigned hash = 2166136261u;
  for (unsigned y = 0; y < d.Height; y++) for (unsigned x = 0; x < 4 * d.Width; x++) hash = (hash ^ p[y * m.RowPitch + x]) * 16777619u;
  printf("%s: %ux%u checksum %08x", name, d.Width, d.Height, hash);
  const unsigned at[5][2] = {{d.Width / 2, d.Height / 2}, {2, 2}, {d.Width - 3, 2}, {2, d.Height - 3}, {d.Width / 4, d.Height / 3}};
  for (int i = 0; i < 5; i++) { const unsigned char *q = p + at[i][1] * m.RowPitch + 4 * at[i][0]; printf(" (%u,%u)=%u,%u,%u,%u", at[i][0], at[i][1], q[0], q[1], q[2], q[3]); }
  printf("\n");
  if (save) { // an 8-bit RGB PNG, its rows in stored (uncompressed) deflate blocks
    unsigned row = 1 + 3 * d.Width, raw = row * d.Height;
    unsigned char *z = malloc(raw), *zl = malloc(raw + raw / 65535 * 5 + 16), *at = zl;
    for (unsigned y = 0; y < d.Height; y++) { z[y * row] = 0; for (unsigned x = 0; x < d.Width; x++) memcpy(z + y * row + 1 + 3 * x, p + y * m.RowPitch + 4 * x, 3); }
    *at++ = 0x78; *at++ = 1;
    for (unsigned off = 0; off < raw;) {
      unsigned n = raw - off > 65535 ? 65535 : raw - off;
      *at++ = off + n == raw; *at++ = n & 255; *at++ = n >> 8; *at++ = ~n & 255; *at++ = (~n >> 8) & 255;
      memcpy(at, z + off, n); at += n; off += n;
    }
    unsigned a = 1, b = 0; for (unsigned i = 0; i < raw; i++) { a = (a + z[i]) % 65521; b = (b + a) % 65521; }
    unsigned adler = b << 16 | a; *at++ = adler >> 24; *at++ = adler >> 16; *at++ = adler >> 8; *at++ = adler;
    char path[64]; snprintf(path, sizeof path, "%s.png", name);
    FILE *f = fopen(path, "wb");
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    unsigned char ihdr[13] = {d.Width >> 24, d.Width >> 16, d.Width >> 8, d.Width, d.Height >> 24, d.Height >> 16, d.Height >> 8, d.Height, 8, 2, 0, 0, 0};
    png_chunk(f, "IHDR", ihdr, 13); png_chunk(f, "IDAT", zl, (unsigned)(at - zl)); png_chunk(f, "IEND", 0, 0);
    fclose(f); free(z); free(zl);
  }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
  ID3D11Texture2D_Release(staging);
  fflush(stdout);
}
