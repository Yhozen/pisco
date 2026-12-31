// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/sdl64/sdl64.c: what SDL2, SDL2_mixer and mingw's C library ask of a 64-bit Windows program's processor and system before a
// game on them opens its window or plays a sound. expected.txt holds what an x86-64 processor
// leaves (built for another system than Windows, this file prints those lines alone: tests/sdl64.sh asks the machine's own) and what Microsoft documents.
//   flags    pushfq and popfq: the ID flag toggles, so there is CPUID; the carry goes through both
//   x87      fsin, fcos and fsincos, which mingw's sin and cos are in 64-bit code too (libvorbis' tables); rcr by one with a carry
//   hid      hid.dll by its name, every function SDL's hidapi looks up; a handle that is no device's
//   place    psapi.dll by its name, and the program's own path from it, as SDL_GetBasePath asks
//   opengl   opengl32.dll by its name, and a pixel format: here only with the library `opengl32`
//   sound    WASAPI at 44.1 kHz with AUDCLNT_STREAMFLAGS_RATEADJUST: taken with the mixer's channels, refused without the flag
#ifdef _WIN32
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#endif
#include <stdio.h>

static unsigned long long flags(void) { unsigned long long v; __asm__ volatile("pushfq\n popq %0" : "=r"(v)); return v; }
static void processor(void) {
  unsigned long long before = flags(), after, carry;
  __asm__ volatile("pushfq\n popq %%rax\n xorq $0x200000, %%rax\n pushq %%rax\n popfq\n pushfq\n popq %0\n xorq $0x200000, %%rax\n pushq %%rax\n popfq" : "=r"(after) : : "rax", "cc");
  __asm__ volatile("pushfq\n popq %%rax\n orq $1, %%rax\n pushq %%rax\n popfq\n movl $0, %%eax\n adcq $0, %%rax\n movq %%rax, %0" : "=r"(carry) : : "rax", "cc");
  printf("flags: ID toggles %d, the carry %llu\n", ((before ^ after) & 0x200000) != 0, carry);
  static const double at[] = {0.5, 1.0, -2.25, 100.0};
  for (int i = 0; i < 4; i++) {
    double s, c, s2, c2; __asm__("fsin" : "=t"(s) : "0"(at[i])); __asm__("fcos" : "=t"(c) : "0"(at[i])); __asm__("fsincos" : "=t"(c2), "=u"(s2) : "0"(at[i]));
    printf("x87: %g: sine %.12f, cosine %.12f, both at once %d\n", at[i], s, c, s == s2 && c == c2);
  }
  unsigned r = 5, out; __asm__("stc\n rcrl $1, %0\n setc %b1" : "+r"(r), "=&q"(out) : "1"(0) : "cc"); printf("rcr: %08x, the carry %u\n", r, out & 255);
}
#ifndef _WIN32
int main(void) { processor(); return 0; }
#else
static void libraries(void) {
  static const char *const names[] = {"HidD_GetAttributes", "HidD_GetSerialNumberString", "HidD_GetManufacturerString", "HidD_GetProductString", "HidD_SetFeature", "HidD_GetFeature", "HidD_GetIndexedString",
    "HidD_GetPreparsedData", "HidD_FreePreparsedData", "HidP_GetCaps", "HidD_SetNumInputBuffers", "HidD_SetOutputReport"};
  HMODULE m = LoadLibraryA("hid.dll"); int found = 0; for (int i = 0; i < 12; i++) found += m && GetProcAddress(m, names[i]) != 0;
  BOOLEAN (WINAPI *attributes)(HANDLE, void *) = m ? (void *)GetProcAddress(m, "HidD_GetAttributes") : 0; ULONG a[3] = {12};
  SetLastError(0); int got = attributes ? attributes(INVALID_HANDLE_VALUE, a) : -1; DWORD e = GetLastError();
  printf("hid: found %d of 12; no device: %d, error %lu; hidapi.dll %d\n", found, got, e, LoadLibraryA("hidapi.dll") != 0);
  HMODULE ps = LoadLibraryW(L"psapi.dll"); DWORD (WINAPI *place)(HANDLE, HMODULE, WCHAR *, DWORD) = ps ? (void *)GetProcAddress(ps, "GetModuleFileNameExW") : 0; WCHAR at[300], own[300];
  DWORD n = place ? place(GetCurrentProcess(), NULL, at, 300) : 0, k = GetModuleFileNameW(NULL, own, 300);
  printf("place: psapi.dll %d, the program's own path %d\n", ps != 0, n && n == k && !lstrcmpW(at, own));
  HMODULE gl = LoadLibraryA("OPENGL32.DLL"); PIXELFORMATDESCRIPTOR p = {sizeof p, 1};
  printf("opengl: %d, wglGetProcAddress %d, a pixel format %d\n", gl != 0, gl && GetProcAddress(gl, "wglGetProcAddress") != 0, ChoosePixelFormat(GetDC(NULL), &p) != 0);
}
static HRESULT open_at(IMMDevice *dev, DWORD more, int channels) {   // the mixer's format at 44.1 kHz, as SDL 2.0.9 asks
  IAudioClient *ac; WAVEFORMATEX *f; HRESULT r = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&ac); if (r) return r;
  IAudioClient_GetMixFormat(ac, &f); f->nSamplesPerSec = 44100; if (channels) { f->nChannels = (WORD)channels; f->nBlockAlign = (WORD)(channels * f->wBitsPerSample / 8); } f->nAvgBytesPerSec = 44100 * f->nBlockAlign;
  r = IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | more, 0, 0, f, NULL);
  if (!r) { UINT32 size = 0; IAudioClient_GetBufferSize(ac, &size); if (size < 441) r = E_FAIL; }
  CoTaskMemFree(f); IAudioClient_Release(ac); return r;
}
int main(void) {
  processor(); libraries();
  IMMDeviceEnumerator *en; IMMDevice *dev; CoInitializeEx(NULL, COINIT_MULTITHREADED);
  if (CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&en) || IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &dev)) { printf("sound: no device\n"); return 1; }
  printf("sound: 44.1 kHz with RATEADJUST 0x%08lx, without 0x%08lx, with it in one channel 0x%08lx\n", (unsigned long)open_at(dev, AUDCLNT_STREAMFLAGS_RATEADJUST, 0), (unsigned long)open_at(dev, 0, 0), (unsigned long)open_at(dev, AUDCLNT_STREAMFLAGS_RATEADJUST, 1));
  return 0;
}
#endif
