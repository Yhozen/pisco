// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/longest-frame/frames.c: the time an app reads between two presented frames, as a 32-bit Windows program
// of our own. It presents frames with Direct3D 11 and reads four clocks around each: QueryPerformanceCounter,
// GetTickCount, timeGetTime and GetSystemTimeAsFileTime. Six frames are long:
//   - before the first frame: a wait of 300 ms for another thread
//   - a frame in which the frame thread waits, with no time-out, for a thread that sleeps 300 ms: time the app did
//     not ask for on that thread, as when the host stalls. The other thread reads the clock around its sleep
//   - the same with a thread that waits 300 ms in a select on a socket to which nothing is sent: a time-out is the
//     host's, so the select ends though the frames' clock stands
//   - a frame in which the frame thread sleeps 200 ms
//   - one in which it waits 200 ms for an event that never comes
//   - one in which it reads the clock in a loop until 120 ms have passed
// Without a quirk every clock moves by all of each. Built with held/recipe.toml ([quirks] longest_frame = 50), the
// second and the third are 50 ms on every clock, for both threads; the others pass in full, and no clock ever goes back.
// A time is printed as what it should be when it is close to it, as its number otherwise.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <math.h>
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdio.h>

static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("frames: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
// the four clocks, in milliseconds
typedef struct { double v[4]; } Clocks;
static const char *names[4] = {"QueryPerformanceCounter", "GetTickCount", "timeGetTime", "GetSystemTimeAsFileTime"};
static LARGE_INTEGER freq; static Clocks before; static int went_back, read_once;
static double qpc_ms(void) { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (double)q.QuadPart * 1000.0 / (double)freq.QuadPart; }
static Clocks read_clocks(void) {
  Clocks c; FILETIME ft;
  // (the four at one moment: read again when more than a millisecond passed between the first and the last, as on
  // a busy machine that takes the processor away in between)
  for (int i = 0; i < 50; i++) {
    c.v[0] = qpc_ms(); c.v[1] = GetTickCount(); c.v[2] = timeGetTime();
    GetSystemTimeAsFileTime(&ft); c.v[3] = (double)(((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000.0;
    if (qpc_ms() - c.v[0] < 1.0) break;
  }
  if (read_once) for (int i = 0; i < 4; i++) if (c.v[i] < before.v[i]) went_back = 1;
  before = c; read_once = 1;
  return c;
}
// `ms` as the time it should be: "all 300 ms" when the whole of `all` passed (or more: a busy host adds what it
// likes, a second to start a thread was seen), "50 ms" when the held 50 did (5 less to 30 more: the two reads are
// not at the frames' ends to the microsecond), else the number
static const char *about(double ms, int all) {
  static char s[8][40]; static int n; char *o = s[n++ & 7];
  if (ms >= all - 2) snprintf(o, 40, "all %d ms", all);
  else if (ms >= 45 && ms <= 80) snprintf(o, 40, "50 ms");
  else snprintf(o, 40, "%.1f ms (not %d, not 50)", ms, all);
  return o;
}
static void say(const char *what, Clocks a, Clocks b, int all) {
  printf("frames: %s:", what);
  for (int i = 0; i < 4; i++) printf(" %s %s%s", names[i], about(b.v[i] - a.v[i], all), i < 3 ? "," : "\n");
  fflush(stdout);
}

static HANDLE go, done, never; static double other_saw; static SOCKET quiet; static int by_select, select_said;
static DWORD WINAPI sleeper(void *arg) {
  (void)arg;
  for (;;) {
    WaitForSingleObject(go, INFINITE);
    double a = qpc_ms(); if (by_select) { fd_set f; FD_ZERO(&f); FD_SET(quiet, &f); struct timeval t = {0, 300000}; select_said = select(0, &f, 0, 0, &t); } else Sleep(300);
    other_saw = qpc_ms() - a;
    SetEvent(done);
  }
}

int main(void) {
  QueryPerformanceFrequency(&freq);
  go = CreateEventA(0, FALSE, FALSE, 0); done = CreateEventA(0, FALSE, FALSE, 0); never = CreateEventA(0, TRUE, FALSE, 0);
  DWORD tid; CloseHandle(CreateThread(0, 0, sleeper, 0, 0, &tid));

  // before the first frame no clock is held
  Clocks first = read_clocks(), a = first;
  SetEvent(go); WaitForSingleObject(done, INFINITE);
  say("before the first frame, a wait of 300 ms for another thread", a, read_clocks(), 300);

  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "longestframe";
  RegisterClassA(&wc);
  RECT r = {0, 0, 64, 64}; AdjustWindowRect(&r, WS_POPUP, FALSE);
  HWND hwnd = CreateWindowExA(0, "longestframe", "frames", WS_POPUP | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
  D3D_FEATURE_LEVEL level = 0; ID3D11Device *dev; ID3D11DeviceContext *ctx;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  IDXGIDevice *xdev; IDXGIAdapter *adapter; IDXGIFactory2 *factory; IDXGISwapChain1 *swap;
  check(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&xdev), "QueryInterface (IDXGIDevice)");
  check(IDXGIDevice_GetAdapter(xdev, &adapter), "GetAdapter");
  check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory), "GetParent (IDXGIFactory2)");
  DXGI_SWAP_CHAIN_DESC1 sd = {0}; sd.Width = 64; sd.Height = 64; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1;
  check(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)dev, hwnd, &sd, 0, 0, &swap), "CreateSwapChainForHwnd");
  ID3D11Texture2D *back; ID3D11RenderTargetView *rtv;
  check(IDXGISwapChain1_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv), "CreateRenderTargetView");
  static const float grey[4] = {0.5f, 0.5f, 0.5f, 1.0f};
#define FRAME() do { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m); \
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, grey); check(IDXGISwapChain1_Present(swap, 0, 0), "Present"); } while (0)
  for (int i = 0; i < 3; i++) FRAME();

  // each clock is read just after a frame and just after the next: what passed in between is that frame's time
  // (five times, and the one nearest 50 ms is said, which is the shortest when none is held: on a busy machine a
  // read may come late after its frame, the first read making the time shorter and the second longer; of what the
  // other thread read, the most: it may start its sleep late)
  WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa); quiet = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  struct sockaddr_in here = {0}; here.sin_family = AF_INET; here.sin_addr.s_addr = htonl(INADDR_LOOPBACK); bind(quiet, (struct sockaddr *)&here, sizeof here);
  for (by_select = 0; by_select < 2; by_select++) {
    Clocks b = a; double other = 0;
    for (int i = 0; i < 5; i++) {
      FRAME(); Clocks a1 = read_clocks();
      SetEvent(go); WaitForSingleObject(done, INFINITE);
      FRAME(); Clocks b1 = read_clocks();
      if (!i || fabs(b1.v[0] - a1.v[0] - 50) < fabs(b.v[0] - a.v[0] - 50)) { a = a1; b = b1; }
      if (other_saw > other) other = other_saw;
    }
    say(by_select ? "the same for a thread that waits 300 ms in a select" : "a frame in which the frame thread waits, with no time-out, for a thread that sleeps 300 ms", a, b, 300);
    printf("frames: ... and the thread that %s the 300 ms read %s around them", by_select ? "waited" : "slept", other >= 15 && other <= 51 ? "50 ms or a little less" : about(other, 300));
    if (by_select) printf("; the select said %d", select_said);
    printf("\n");
  }

  FRAME(); a = read_clocks();
  Sleep(200);
  FRAME(); say("a frame in which the frame thread sleeps 200 ms", a, read_clocks(), 200);

  FRAME(); a = read_clocks();
  DWORD w = WaitForSingleObject(never, 200);
  FRAME(); say(w == WAIT_TIMEOUT ? "a frame in which it waits 200 ms for an event that never comes" : "a wait that did not end by its time-out", a, read_clocks(), 200);

  FRAME(); a = read_clocks();
  double t0 = qpc_ms();
  while (qpc_ms() - t0 < 120) {}
  FRAME(); say("a frame in which it reads the clock in a loop until 120 ms have passed", a, read_clocks(), 120);

  Clocks last = read_clocks(); double d0 = last.v[0] - first.v[0]; int same = 1;
  for (int i = 1; i < 4; i++) { double d = last.v[i] - first.v[i] - d0; if (d < -3 || d > 3) same = 0; }
  printf("frames: over the run the four clocks moved by the same time, to 3 ms: %s; a clock went back: %s\n", same ? "yes" : "no", went_back ? "yes" : "no");
  fflush(stdout);
  return 0;
}
