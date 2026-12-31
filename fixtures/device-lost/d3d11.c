// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/device-lost/d3d11.c: a Direct3D 11 program of our own that goes on when its device is lost while a texture
// is read back (tests/gfx/device-lost.sh loses it: the page ends the device at the second texture read back). It
// clears a target, copies it into a staging texture and maps that: the first time with the device there. Then again,
// and it waits in one of three ways: --map in the Map; --query for an event query ended after the read back was asked
// for; --drain in the CreateQuery of the first timestamp, before which the runtime waits for all that was sent. After that it asks what a program can ask, and ends.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <string.h>
#define N 64
#define STILL ((HRESULT)0x887A000A)
#define check(hr, what) do { HRESULT h_ = (hr); if (FAILED(h_)) { printf("lost: %s failed: 0x%08lx\n", what, (unsigned long)h_); fflush(stdout); ExitProcess(1); } } while (0)
static ID3D11Device *dev; static ID3D11DeviceContext *ctx; static IDXGISwapChain *swap; static ID3D11Texture2D *back, *staging; static ID3D11RenderTargetView *view;
static void targets(void) {
  check(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &view), "CreateRenderTargetView");
}
static void draw(float red) { const float c[4] = {red, 0, 1, 1}; ID3D11DeviceContext_ClearRenderTargetView(ctx, view, c); ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)back); }
static HRESULT read(UINT flags, unsigned *px) {
  D3D11_MAPPED_SUBRESOURCE m = {0}; HRESULT hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, flags, &m);
  if (hr == S_OK) { memcpy(px, m.pData, 4); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0); }
  return hr;
}
int main(int argc, char **argv) {
  const char *how = argc > 1 ? argv[1] : "--map"; unsigned px = 0; HRESULT hr;
  WNDCLASSA wc = {0}; wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "devicelost"; RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "devicelost", "lost", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 200, 200, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0}; sd.BufferDesc.Width = sd.BufferDesc.Height = N; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  check(D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &swap, &dev, 0, &ctx), "D3D11CreateDeviceAndSwapChain");
  targets();
  D3D11_TEXTURE2D_DESC td; ID3D11Texture2D_GetDesc(back, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; check(ID3D11Device_CreateTexture2D(dev, &td, 0, &staging), "CreateTexture2D");
  D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0}; ID3D11Query *event; check(ID3D11Device_CreateQuery(dev, &qd, &event), "CreateQuery");

  draw(1); check(read(0, &px), "Map"); printf("lost: before: %08x, the device %08lx\n", px, (unsigned long)ID3D11Device_GetDeviceRemovedReason(dev)); fflush(stdout);
  if (!strcmp(how, "--map")) {   // (until the device is lost: a GPU process that crashes does so some reads later)
    for (int i = 0; i < 2000; i++) { draw(0); if ((hr = read(0, &px)) != S_OK) break; Sleep(5); }
    printf("lost: Map: %08lx\n", (unsigned long)hr);
  }
  else {
    draw(0); read(D3D11_MAP_FLAG_DO_NOT_WAIT, &px);
    if (!strcmp(how, "--query")) {
      const float c[4] = {0, 1, 0, 1}; ID3D11DeviceContext_ClearRenderTargetView(ctx, view, c); ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)event);
      BOOL done = 0; while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)event, &done, sizeof done, 0)) == S_FALSE) Sleep(1);
      printf("lost: GetData of an event: an answer\n");
    } else {
      D3D11_QUERY_DESC td2 = {D3D11_QUERY_TIMESTAMP, 0}; ID3D11Query *time; hr = ID3D11Device_CreateQuery(dev, &td2, &time);
      printf("lost: CreateQuery of the first timestamp: an answer\n");
    }
    fflush(stdout);
    while ((hr = read(D3D11_MAP_FLAG_DO_NOT_WAIT, &px)) == STILL) Sleep(1);
    printf("lost: Map without waiting, in the end: %08lx\n", (unsigned long)hr);
  }
  fflush(stdout);
  hr = read(0, &px); printf("lost: Map once more: %08lx, the device %08lx\n", (unsigned long)hr, (unsigned long)ID3D11Device_GetDeviceRemovedReason(dev));
  ID3D11Device *again = 0; hr = D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &again, 0, 0); printf("lost: a new device: %08lx, %s\n", (unsigned long)hr, again ? "one" : "none");
  for (int i = 0; i < 5; i++) { draw(0); IDXGISwapChain_Present(swap, 0, 0); }
  printf("lost: five frames more, done\n"); fflush(stdout);
  return 0;
}
