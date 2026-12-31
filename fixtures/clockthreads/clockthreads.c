// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/clockthreads: a 64-bit Windows program with threads that sleep while its main thread presents frames
// (tests/run.sh clockthreads). Before anything else it starts a thread that calls Sleep(10) in a loop (as Tracy's
// thread does in ezEngine), and after the first frame three more: one waits for a go, then waits 500 ms on an event
// nobody sets and sleeps 250 ms and signals the main thread's event, one calls Sleep(0) in a loop, one calls Sleep(0)
// until it is given a job, then computes it and reads the clock as it does (as ezEngine's workers and its profiler
// do). The main thread presents 120 frames of a Direct3D 11 swap chain, reads the performance counter 1,000 times
// a frame and prints it every ten frames. Between frames it waits for the second thread (twice), for the worker's
// job, sleeps 100 ms, calls Sleep(0) until a thread that sleeps 300 ms sets a flag (as ezEngine's main thread
// waits for FMOD's), and waits 40 ms on an event nobody sets. At the end it stops the threads and waits for them.
// On a virtual clock (SW_CLOCK=16667) the times it prints are the frames times 16.667 ms, plus what the main thread
// waited and slept: fixtures/clockthreads/expected.txt. The job, the reads and the first thread's sleeps before
// the first frame add nothing.
// Then, each time beside a thread that waits for 2^31 - 1 ms on an event (a wait that stands for ever), the main thread
// waits for another: one that computes for more than a second of the host's time, which adds nothing; one that reads the
// clock until it has moved 2 ms; one that does so and calls Sleep(0) between two reads; and one that looks at a flag in
// memory, which a thread that sleeps 500 ms sets. Last it calls Sleep(0) itself until the clock has moved 2 ms (as a
// program that holds its frames to a rate does). And once more beside a wait of an hour.
// At the end the same with a waitable timer whose time is changed while a thread waits for it.
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <stdio.h>

static LARGE_INTEGER t0, freq;
static HANDLE ev, go, never, done;
static volatile LONG stop, ticks, job, spins, late_flag;

static double ms(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (double)(t.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart; }
static void out(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); fflush(stdout); }

static DWORD WINAPI ticker(void *p) { (void)p; while (!stop) { InterlockedIncrement(&ticks); Sleep(10); } return 0; }
static DWORD WINAPI signaller(void *p) {
  (void)p;
  for (;;) {
    WaitForSingleObject(go, INFINITE);
    if (stop) return 0;
    WaitForSingleObject(never, 500);   // times out
    Sleep(250);
    SetEvent(ev);
  }
}
static DWORD WINAPI spinner(void *p) { (void)p; while (!stop) Sleep(0); return 0; }
static DWORD WINAPI worker(void *p) {
  (void)p;
  while (!stop) {
    if (!job) { InterlockedIncrement(&spins); Sleep(0); continue; }
    volatile unsigned x = 0; LARGE_INTEGER t;
    for (int i = 0; i < 300; i++) { QueryPerformanceCounter(&t); for (int k = 0; k < 100000; k++) x += (unsigned)k; }
    job = 0; SetEvent(done);
  }
  return 0;
}
static DWORD WINAPI late(void *p) { (void)p; Sleep(300); late_flag = 1; return 0; }

static volatile unsigned long long sink; static volatile LONG flag;
static DWORD WINAPI far_wait(void *p) { WaitForSingleObject(never, (DWORD)(ULONG_PTR)p); return 0; }
// (each step needs the one before it: 1.5 thousand million of them take over a second on any CPU of today)
static DWORD WINAPI computes(void *p) {
  unsigned long long x = (unsigned long long)(ULONG_PTR)p + 88172645463325252ull;
  for (unsigned i = 0; i < 1500000000u; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; }
  sink = x; SetEvent(done); return 0;
}
static DWORD WINAPI reads(void *p) { (void)p; double s = ms(); while (ms() < s + 2) {} SetEvent(done); return 0; }
static DWORD WINAPI yields(void *p) { (void)p; double s = ms(); while (ms() < s + 2) Sleep(0); SetEvent(done); return 0; }
static DWORD WINAPI sleeps(void *p) { (void)p; Sleep(500); flag = 1; return 0; }
static DWORD WINAPI looks(void *p) { (void)p; CloseHandle(CreateThread(0, 0, sleeps, 0, 0, 0)); while (!flag) {} SetEvent(done); return 0; }
// a timer set again while a thread waits for it: from two hours to 10 ms, beside a thread that looks at the waiter's flag;
// and from no time to 24 days, beside one that computes
static HANDLE timer; static volatile LONG rang;
static void set(LONGLONG ms_from_now) { LARGE_INTEGER t; t.QuadPart = -ms_from_now * 10000; SetWaitableTimer(timer, &t, 0, 0, 0, FALSE); }
static DWORD WINAPI waits_for_it(void *p) { (void)p; WaitForSingleObject(timer, INFINITE); rang = 1; return 0; }
static DWORD WINAPI looks_at_it(void *p) { (void)p; while (!rang) {} SetEvent(done); return 0; }
static void a_timer_set_again(const char *what, LONGLONG first, LONGLONG then, LPTHREAD_START_ROUTINE f) {
  timer = CreateWaitableTimerW(0, TRUE, 0); rang = 0; if (first) set(first);
  HANDLE w = CreateThread(0, 0, waits_for_it, 0, 0, 0), never = CreateEventW(0, TRUE, FALSE, 0);
  WaitForSingleObject(never, 1); CloseHandle(never);   // (the clock moves only when the waiter waits too: it is there by now)
  set(then);
  double s = ms(); CloseHandle(CreateThread(0, 0, f, 0, 0, 0)); DWORD r = WaitForSingleObject(done, INFINITE); double took = ms() - s;
  out("a timer set again, %s (%lu): %.3f ms\n", what, r, took);
  set(1); WaitForSingleObject(w, INFINITE); CloseHandle(w); CloseHandle(timer);
}
static void beside_a_far_wait(DWORD length, const char *what, LPTHREAD_START_ROUTINE f) {   // (f 0: the main thread's own loop)
  HANDLE far_one = CreateThread(0, 0, far_wait, (void *)(ULONG_PTR)length, 0, 0);
  Sleep(1);   // (the clock moves: what another thread read of it before counts no more)
  double s = ms(); DWORD r = 0;
  if (f) { CloseHandle(CreateThread(0, 0, f, 0, 0, 0)); r = WaitForSingleObject(done, INFINITE); }
  else while (ms() < s + 2) Sleep(0);
  double took = ms() - s;
  out("beside a wait of %s, %s (%lu): %.3f ms\n", length == 3600000 ? "an hour" : "24 days", what, r, took);
  SetEvent(never); WaitForSingleObject(far_one, INFINITE); CloseHandle(far_one); ResetEvent(never);
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcW(w, m, wp, lp); }

int main(void) {
  QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&t0);
  HANDLE th[4] = {0};
  th[0] = CreateThread(0, 0, ticker, 0, 0, 0);
  while (!ticks) SwitchToThread();   // it runs, and sleeps: before the first frame too, that moves nothing
  WNDCLASSEXW wc = {sizeof wc}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(0); wc.lpszClassName = L"clockthreads";
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowExW(0, L"clockthreads", L"clockthreads", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 320, 240, 0, 0, wc.hInstance, 0);
  DXGI_SWAP_CHAIN_DESC sd = {0};
  sd.BufferDesc.Width = 320; sd.BufferDesc.Height = 240; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1; sd.OutputWindow = hwnd; sd.Windowed = TRUE;
  IDXGISwapChain *sc; ID3D11Device *dev; ID3D11DeviceContext *ctx;
  HRESULT hr = D3D11CreateDeviceAndSwapChain(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, 0, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, 0, &ctx);
  if (FAILED(hr)) { out("D3D11CreateDeviceAndSwapChain failed: 0x%08lx\n", (unsigned long)hr); return 1; }
  ID3D11Texture2D *back; IDXGISwapChain_GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&back);
  ID3D11RenderTargetView *rtv; ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &rtv);
  const float clear[4] = {0.1f, 0.2f, 0.3f, 1};
  ev = CreateEventW(0, FALSE, FALSE, 0); go = CreateEventW(0, FALSE, FALSE, 0); never = CreateEventW(0, TRUE, FALSE, 0);
  done = CreateEventW(0, FALSE, FALSE, 0);
  for (int frame = 1; frame <= 120; frame++) {
    MSG m; while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    if (frame == 30 || frame == 100) {
      SetEvent(go);
      DWORD r = WaitForSingleObject(ev, frame == 30 ? INFINITE : 5000);
      out("before frame %d, waited for the second thread (%lu): %.3f ms\n", frame, r, ms());
    }
    if (frame == 45) {
      LONG s = spins; while (spins < s + 200) {}   // the worker has slept 0 many times since the last frame
      job = 1; DWORD r = WaitForSingleObject(done, INFINITE);
      out("before frame %d, waited for the worker's job (%lu): %.3f ms\n", frame, r, ms());
    }
    if (frame == 75) {
      HANDLE h = CreateThread(0, 0, late, 0, 0, 0);
      while (!late_flag) Sleep(0);
      out("before frame %d, slept 0 until a thread that slept 300 ms said so: %.3f ms\n", frame, ms());
      WaitForSingleObject(h, INFINITE); CloseHandle(h);
    }
    if (frame == 60) { Sleep(100); out("before frame %d, slept 100 ms: %.3f ms\n", frame, ms()); }
    if (frame == 90) { DWORD r = WaitForSingleObject(never, 40); out("before frame %d, waited 40 ms (%lu): %.3f ms\n", frame, r, ms()); }
    { LARGE_INTEGER t; for (int i = 0; i < 1000; i++) QueryPerformanceCounter(&t); }   // a profiler's reads
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
    IDXGISwapChain_Present(sc, 1, 0);
    if (frame == 1) {
      out("frame 1: %.3f ms\n", ms());
      th[1] = CreateThread(0, 0, signaller, 0, 0, 0); th[2] = CreateThread(0, 0, spinner, 0, 0, 0); th[3] = CreateThread(0, 0, worker, 0, 0, 0);
    }
    if (frame % 10 == 0) out("frame %d: %.3f ms\n", frame, ms());
  }
  stop = 1; SetEvent(go);
  DWORD r = WaitForMultipleObjects(4, th, TRUE, INFINITE);
  out("the threads ended (%lu)\n", r);
  beside_a_far_wait(0x7fffffff, "waited for a thread that computes", computes);
  beside_a_far_wait(0x7fffffff, "waited for a thread that reads the clock for 2 ms", reads);
  beside_a_far_wait(0x7fffffff, "waited for a thread that reads it and sleeps 0", yields);
  beside_a_far_wait(0x7fffffff, "waited for a thread that looks at a flag set after 500 ms", looks);
  beside_a_far_wait(0x7fffffff, "slept 0 until the clock had moved 2 ms", 0);
  beside_a_far_wait(3600000, "waited for a thread that reads it and sleeps 0", yields);
  a_timer_set_again("from two hours to 10 ms", 7200000, 10, looks_at_it);
  a_timer_set_again("from never to 24 days, beside a thread that computes", 0, 0x7fffffff, computes);
  return 0;
}
