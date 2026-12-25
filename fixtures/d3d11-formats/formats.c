// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/d3d11-formats/formats.c: what a Direct3D 11 game of 2016 showed to be missing between "frames are
// presented" and "the menu is drawn", as a 32-bit Windows program of our own, marked large-address-aware. Its
// shaders are written here (../d3d11-many/sm4.h): no shader compiler, no game file.
// The memory: it reserves 512 MiB at a time until a region is above 2 GiB, as a game with 4 GiB does, then starts a
// thread. The thread sleeps, waits for an event that never comes, reads the clock, and reads files into memory above
// 2 GiB: one named on the system drive (C:\WINDOWS\system32\formats.txt), and bytes of one larger than 64 MiB
// (formats.big beside the exe), a few at a time, across the places a host cuts it at, then 1,000 short reads in a
// row as a game reads an archive. The host takes every address
// of these calls: in a page, an address above 2 GiB came as a negative number.
// The picture, 64 x 64:
//   - a render target of signed bytes (R8G8B8A8_SNORM), cleared to negative values, its left half drawn with others;
//     then shown in the left half of the back buffer as value / 2 + 1/2
//   - a texture of alpha only (A8_UNORM), four texels, shown in the right half added to a colour: a pixel shader
//     reads it as (0, 0, 0, alpha)
//   - a block-compressed texture (BC3_UNORM) of 2048 x 4096, 8 MiB from initial data (two records of the GPU ring),
//     shown in the top left corner added to the same colour: its rows are rows of blocks, a quarter of its height
// Then textures read one texel at a time, each into a small target read back (texel_of):
//   - the last layer of an array of 1,020 (six faces of 170 cubes, what a game of 2016 has for its reflections)
//   - a block-compressed texture's levels of 2 x 2 and 1 x 1, copied one level at a time (CopySubresourceRegion) and all at
//     once (CopyResource): a copy of such a level is a whole block
// The back buffer is read back and six of its pixels are printed (" gpu ": Node's null back end draws nothing).
// The display: the sizes the DXGI output offers. Built with display/recipe.toml, which names a display of 1300x760,
// they are the listed sizes that fit it and its own (" display:").
// --frames N (default 8).
// --list: only lists a folder, into memory above 2 GiB, and ends
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../d3d11-many/sm4.h"

#define W 64
#define H 64
static void check(HRESULT hr, const char *what) {
  if (FAILED(hr)) { printf("formats: %s failed: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); ExitProcess(1); }
}
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }

// ---- the memory ----
static unsigned char *high;   // 1 MiB above 2 GiB
static HANDLE never;
static char said[4][200];     // what the thread found, printed by the main thread in order
// `n` bytes of a file at `at`, into memory above 2 GiB: how many were read
static DWORD read_at(const char *name, LONG at, unsigned char *to, DWORD n) {
  HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); DWORD got = 0;
  if (f == INVALID_HANDLE_VALUE) return 0;
  SetFilePointer(f, at, 0, FILE_BEGIN);
  if (!ReadFile(f, to, n, &got, 0)) got = 0;
  CloseHandle(f);
  return got;
}
static DWORD WINAPI worker(void *arg) {
  int local = 0; (void)arg;
  DWORD t0 = GetTickCount(); Sleep(20);
  DWORD waited = WaitForSingleObject(never, 30), t1 = GetTickCount();
  LARGE_INTEGER q; QueryPerformanceCounter(&q);
  snprintf(said[0], sizeof said[0], "a thread: its stack is %s 2 GiB; a sleep of 20 ms and a wait of 30 ms that ends by its time-out (%s) took 50 ms or more: %d",
           (UINT_PTR)&local >= 0x80000000u ? "above" : "below", waited == WAIT_TIMEOUT ? "it did" : "it did not", t1 - t0 >= 50);
  // a file of the system drive: C:\WINDOWS\system32 is a folder of the image, or of the folder the app runs from
  DWORD n = read_at("C:\\WINDOWS\\system32\\formats.txt", 0, high, 100);
  while (n && (high[n - 1] == '\n' || high[n - 1] == '\r')) n--;
  snprintf(said[1], sizeof said[1], "a file of the system drive read above 2 GiB: %lu bytes, \"%.*s\"", (unsigned long)n, (int)n, (char *)high);
  // a file larger than 64 MiB: 8 bytes at its start, 16 across the end of its first MiB, 8 at 64 MiB + 100, and what is left at its end
  static const LONG at[4] = {0, (1 << 20) - 8, (64 << 20) + 100, (65 << 20) - 4};
  static const DWORD len[4] = {8, 16, 8, 100};
  char line[160]; int o = 0;
  for (int i = 0; i < 4; i++) {
    DWORD got = read_at("formats.big", at[i], high + 4096, len[i]);
    o += snprintf(line + o, sizeof line - (size_t)o, "%s%lu \"%.*s\"", i ? ", " : "", (unsigned long)got, (int)got, (char *)high + 4096);
  }
  snprintf(said[2], sizeof said[2], "a file of 65 MiB read in four places: %s", line);
  // and as a game reads an archive: 1,000 reads of 64 bytes, one after the other, across the end of the first MiB
  HANDLE f = CreateFileA("formats.big", GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); DWORD all = 0, got = 0, marks = 0;
  SetFilePointer(f, (1 << 20) - 32000, 0, FILE_BEGIN);
  for (int i = 0; i < 1000 && ReadFile(f, high + 8192, 64, &got, 0) && got; i++) { all += got; for (DWORD k = 0; k < got; k++) marks += high[8192 + k] != 0; }
  CloseHandle(f);
  snprintf(said[3], sizeof said[3], "and 1,000 reads of 64 bytes in a row: %lu bytes, %lu of them not zero", (unsigned long)all, (unsigned long)marks);
  return 7;
}

// --list: a folder's names, once the heap has no free block of 64 bytes or more below 2 GiB (blocks are taken, and kept, until
// 64 in a row lie above): the block the runtime has the host write them into lies above it then, as the two of its
// size taken here do. In Node the address came as a negative number
static int list(void) {
  HANDLE heap = GetProcessHeap(); int above = 0;
  for (DWORD size = 64 << 10; size >= 64; size /= 2)
    for (int i = 0, run = 0; i < 65536 && run < 64; i++) { void *b = HeapAlloc(heap, 0, size); if (!b) break; run = (UINT_PTR)b >= 0x80000000u ? run + 1 : 0; }
  for (int i = 0; i < 2; i++) above += (UINT_PTR)HeapAlloc(heap, 0, 5 * 201 + 1) >= 0x80000000u;
  WIN32_FIND_DATAA found; int names = 0, whole = 0; HANDLE l = FindFirstFileA("listed\\*", &found);
  if (l != INVALID_HANDLE_VALUE) { do if (found.cFileName[0] != '.') { names++; whole += strlen(found.cFileName) == 200; } while (FindNextFileA(l, &found)); FindClose(l); }
  printf("formats: a folder listed: %d names, %d of them of 200 letters; blocks of the list's size above 2 GiB: %d of 2\n", names, whole, above);
  return 0;
}

// ---- the shaders ----
static const Sig vs_in[] = {{"POSITION", 0, 0, 0, 3, 3}, {"TEXCOORD", 0, 0, 1, 3, 3}};
static const Sig vs_out[] = {{"SV_Position", 0, 1, 0, 15, 15}, {"TEXCOORD", 0, 0, 1, 3, 3}};
static const Sig ps_in[] = {{"SV_Position", 0, 1, 0, 15, 0}, {"TEXCOORD", 0, 0, 1, 3, 3}};
static const Sig ps_out[] = {{"SV_Target", 0, 0, 0, 15, 15}};
// the vertex's position at depth 0, its texture coordinate
static unsigned make_vs(unsigned char *out) {
  Sm4 s; sm4_begin(&s, 1);
  sm4_dcl_input(&s, 0, 3); sm4_dcl_input(&s, 1, 3);
  sm4_dcl_position(&s, 0); sm4_dcl_output(&s, 1, 3);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 3); sm4_src(&s, T_IN, 0, XYXX);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 12); sm4_imm4(&s, 0, 0, 0, 1);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 1, 3); sm4_src(&s, T_IN, 1, XYXX);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, vs_in, 2, vs_out, 2, &s);
}
// four numbers
static unsigned make_ps_colour(unsigned char *out, const float c[4]) {
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_output(&s, 0, 15);
  sm4_op(&s, OP_MOV); sm4_dst(&s, T_OUT, 0, 15); sm4_imm4(&s, c[0], c[1], c[2], c[3]);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, ps_in, 2, ps_out, 1, &s);
}
// t0 through s0, times `scale`, plus `add`
static unsigned make_ps_texture(unsigned char *out, float scale, const float add[4]) {
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_sampler(&s, 0); sm4_dcl_texture2d(&s, 0);
  sm4_dcl_input_ps(&s, 1, 3); sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_SAMPLE); sm4_dst(&s, T_TEMP, 0, 15); sm4_src(&s, T_IN, 1, XYXX); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 0);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_imm4(&s, scale, scale, scale, scale); sm4_imm4(&s, add[0], add[1], add[2], add[3]);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, ps_in, 2, ps_out, 1, &s);
}

// one texel of t0, a texture or (layers) an array of them, through s0: the same for every pixel
static unsigned make_ps_texel(unsigned char *out, int layers, float u, float v, float layer, float level, float scale, float add) {
  Sm4 s; sm4_begin(&s, 0);
  sm4_dcl_sampler(&s, 0); sm4_op(&s, DCL_TEXTURE | (layers ? 8 : 3) << 11); sm4_reg(&s, T_TEXTURE, 0); sm4_word(&s, 0x5555);
  sm4_dcl_output(&s, 0, 15); sm4_dcl_temps(&s, 1);
  sm4_op(&s, OP_SAMPLE_L); sm4_dst(&s, T_TEMP, 0, 15); sm4_imm4(&s, u, v, layer, 0); sm4_src(&s, T_TEXTURE, 0, XYZW); sm4_reg(&s, T_SAMPLER, 0); sm4_imm1(&s, level);
  sm4_op(&s, OP_MAD); sm4_dst(&s, T_OUT, 0, 15); sm4_src(&s, T_TEMP, 0, XYZW); sm4_imm4(&s, scale, scale, scale, scale); sm4_imm4(&s, add, add, add, add);
  sm4_op(&s, OP_RET); sm4_end(&s);
  return dxbc_build(out, ps_in, 2, ps_out, 1, &s);
}

static ID3D11Device *dev; static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *texture(UINT w, UINT h, DXGI_FORMAT format, UINT bind, const void *data, UINT pitch) {
  D3D11_TEXTURE2D_DESC d = {0}; d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = format; d.SampleDesc.Count = 1; d.BindFlags = bind;
  D3D11_SUBRESOURCE_DATA init = {data, pitch, 0}; ID3D11Texture2D *t;
  check(ID3D11Device_CreateTexture2D(dev, &d, data ? &init : 0, &t), "CreateTexture2D");
  return t;
}
static void viewport(UINT w, UINT h) { D3D11_VIEWPORT v = {0, 0, (float)w, (float)h, 0, 1}; ID3D11DeviceContext_RSSetViewports(ctx, 1, &v); }

// what a pixel shader gives for a view, drawn over a target of four bytes with the vertices bound, and read back
static ID3D11Texture2D *small_tex, *small_staging; static ID3D11RenderTargetView *small_rtv;
static const unsigned char *drawn_with(const unsigned char *code, unsigned n, ID3D11ShaderResourceView *srv) {
  static unsigned char px[4]; ID3D11PixelShader *ps; D3D11_MAPPED_SUBRESOURCE m; ID3D11ShaderResourceView *none = 0;
  if (!small_tex) {
    small_tex = texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, 0, 0);
    check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)small_tex, 0, &small_rtv), "CreateRenderTargetView (4 x 4)");
    D3D11_TEXTURE2D_DESC d; ID3D11Texture2D_GetDesc(small_tex, &d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(ID3D11Device_CreateTexture2D(dev, &d, 0, &small_staging), "CreateTexture2D (4 x 4, staging)");
  }
  check(ID3D11Device_CreatePixelShader(dev, code, n, 0, &ps), "CreatePixelShader (a texel)");
  ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &small_rtv, 0); viewport(4, 4);
  ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv);
  ID3D11DeviceContext_Draw(ctx, 4, 0); ID3D11DeviceContext_Draw(ctx, 4, 4);
  ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &none);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)small_staging, (ID3D11Resource *)small_tex);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)small_staging, 0, D3D11_MAP_READ, 0, &m), "Map (4 x 4)");
  memcpy(px, (const char *)m.pData + m.RowPitch + 4, 4); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)small_staging, 0);
  ID3D11PixelShader_Release(ps);
  return px;
}
static unsigned char texel_code[2048];
static const unsigned char *texel_of(ID3D11Texture2D *t, int layers, float u, float v, float layer, float level, float scale, float add) {
  ID3D11ShaderResourceView *srv; check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, 0, &srv), "CreateShaderResourceView (a texel's)");
  const unsigned char *px = drawn_with(texel_code, make_ps_texel(texel_code, layers, u, v, layer, level, scale, add), srv);
  ID3D11ShaderResourceView_Release(srv); return px;
}
static ID3D11Texture2D *texture_of(D3D11_TEXTURE2D_DESC *d, const D3D11_SUBRESOURCE_DATA *init, const char *what) {
  ID3D11Texture2D *t; d->SampleDesc.Count = 1; check(ID3D11Device_CreateTexture2D(dev, d, init, &t), what); return t;
}
// an array of 1,020 layers of 4 x 4, each of one colour: its number in red and green, blue 77
static void many_layers(void) {
  enum { N = 1020 }; static unsigned px[N][16]; static D3D11_SUBRESOURCE_DATA init[N];
  for (unsigned l = 0; l < N; l++) { for (int k = 0; k < 16; k++) px[l][k] = 0xFF000000u | 77u << 16 | l; init[l].pSysMem = px[l]; init[l].SysMemPitch = 16; }
  D3D11_TEXTURE2D_DESC d = {0}; d.Width = d.Height = 4; d.MipLevels = 1; d.ArraySize = N; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  ID3D11Texture2D *t = texture_of(&d, init, "CreateTexture2D (1,020 layers)");
  printf("formats: gpu an array of 1,020 layers: layers 3, 255, 256 and 1019 are");
  static const int at[4] = {3, 255, 256, 1019};
  for (int i = 0; i < 4; i++) { const unsigned char *p = texel_of(t, 1, 0.5f, 0.5f, (float)at[i], 0, 1, 0); printf(" %u%s", p[2] == 77 ? p[0] | (unsigned)p[1] << 8 : 9999, i < 3 ? "," : "\n"); }
  ID3D11Texture2D_Release(t);
}
// BC1, 8 x 8 and its three smaller levels, each of one colour: red, green, blue, white
static void small_levels(void) {
  static const unsigned short colour[4] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
  static unsigned short blocks[4][4][4]; D3D11_SUBRESOURCE_DATA init[4];
  for (int m = 0; m < 4; m++) { for (int b = 0; b < 4; b++) blocks[m][b][0] = blocks[m][b][1] = colour[m]; init[m].pSysMem = blocks[m]; init[m].SysMemPitch = m ? 8 : 16; init[m].SysMemSlicePitch = 0; }
  D3D11_TEXTURE2D_DESC d = {0}; d.Width = d.Height = 8; d.MipLevels = 4; d.ArraySize = 1; d.Format = DXGI_FORMAT_BC1_UNORM; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  ID3D11Texture2D *from = texture_of(&d, init, "CreateTexture2D (BC1)"), *one = texture_of(&d, 0, "CreateTexture2D (BC1)"), *all = texture_of(&d, 0, "CreateTexture2D (BC1)");
  for (UINT m = 0; m < 4; m++) ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)one, m, 0, 0, 0, (ID3D11Resource *)from, m, 0);
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)all, (ID3D11Resource *)from);
  for (int k = 0; k < 2; k++) {
    printf("formats: gpu a block-compressed texture's levels of 8, 4, 2 and 1, copied %s:", k ? "at once" : "one by one");
    for (int m = 0; m < 4; m++) { const unsigned char *p = texel_of(k ? all : one, 0, 0.5f, 0.5f, 0, (float)m, 1, 0); printf(" %u %u %u%s", p[0], p[1], p[2], m < 3 ? "," : "\n"); }
  }
  ID3D11Texture2D_Release(from); ID3D11Texture2D_Release(one); ID3D11Texture2D_Release(all);
}

int main(int argc, char **argv) {
  int frames = 8;
  for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[i + 1]);

  // ---- the memory ----
  unsigned char *region = 0; int regions = 0;
  while (regions < 8 && (UINT_PTR)region < 0x80000000u) { region = VirtualAlloc(0, 512u << 20, MEM_RESERVE, PAGE_READWRITE); if (!region) break; regions++; }
  high = region ? VirtualAlloc(region, 1 << 20, MEM_COMMIT, PAGE_READWRITE) : 0;
  printf("formats: memory: 512 MiB reserved at a time until a region is above 2 GiB: %s, and its first MiB can be written: %d\n",
         (UINT_PTR)region >= 0x80000000u ? "there is one" : "there is none", high ? (high[0] = 1, high[(1 << 20) - 1] = 2, high[0] + high[(1 << 20) - 1] == 3) : 0);
  if (!high) high = VirtualAlloc(0, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (argc > 1 && !strcmp(argv[1], "--list")) return list();
  never = CreateEventA(0, TRUE, FALSE, 0);
  DWORD tid = 0, code = 0; HANDLE th = CreateThread(0, 1 << 20, worker, 0, 0, &tid);
  WaitForSingleObject(th, INFINITE); GetExitCodeThread(th, &code); CloseHandle(th);
  for (int i = 0; i < 4; i++) printf("formats: memory: %s\n", said[i]);
  printf("formats: memory: the thread ended with %lu\n", (unsigned long)code);
  fflush(stdout);

  // ---- the device ----
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "d3d11formats";
  RegisterClassA(&wc);
  RECT r = {0, 0, W, H}; AdjustWindowRect(&r, WS_POPUP, FALSE);
  HWND hwnd = CreateWindowExA(0, "d3d11formats", "formats", WS_POPUP | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
  D3D_FEATURE_LEVEL level = 0;
  check(D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, levels, 1, D3D11_SDK_VERSION, &dev, &level, &ctx), "D3D11CreateDevice");
  IDXGIDevice *xdev; IDXGIAdapter *adapter; IDXGIFactory2 *factory; IDXGISwapChain1 *swap;
  check(ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&xdev), "QueryInterface (IDXGIDevice)");
  check(IDXGIDevice_GetAdapter(xdev, &adapter), "GetAdapter");
  check(IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void **)&factory), "GetParent (IDXGIFactory2)");
  // the display: the sizes the output offers, and the closest to 1920x1200 (the largest, where none is as large)
  IDXGIOutput *output; UINT modes = 0;
  if (SUCCEEDED(IDXGIAdapter_EnumOutputs(adapter, 0, &output))) {
    check(IDXGIOutput_GetDisplayModeList(output, DXGI_FORMAT_R8G8B8A8_UNORM, 0, &modes, 0), "GetDisplayModeList (the count)");
    DXGI_MODE_DESC *list = calloc(modes, sizeof *list), ask = {0}, closest = {0}; char sizes[400]; int o = 0;
    check(IDXGIOutput_GetDisplayModeList(output, DXGI_FORMAT_R8G8B8A8_UNORM, 0, &modes, list), "GetDisplayModeList");
    for (UINT i = 0; i < modes; i++) o += snprintf(sizes + o, sizeof sizes - (size_t)o, " %ux%u", list[i].Width, list[i].Height);
    ask.Width = 1920; ask.Height = 1200; ask.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    check(IDXGIOutput_FindClosestMatchingMode(output, &ask, &closest, 0), "FindClosestMatchingMode");
    printf("formats: display: %u sizes:%s; the closest to 1920x1200 is %ux%u\n", modes, sizes, closest.Width, closest.Height);
    free(list); IDXGIOutput_Release(output);
  }
  DXGI_SWAP_CHAIN_DESC1 sd = {0}; sd.Width = W; sd.Height = H; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1;
  check(IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)dev, hwnd, &sd, 0, 0, &swap), "CreateSwapChainForHwnd");
  ID3D11Texture2D *back; ID3D11RenderTargetView *back_rtv, *signed_rtv; ID3D11ShaderResourceView *signed_srv, *alpha_srv;
  check(IDXGISwapChain1_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back), "GetBuffer");
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, 0, &back_rtv), "CreateRenderTargetView (the back buffer)");

  // ---- what is drawn with ----
  // the signed target, 8 x 8; the alpha-only texture, 2 x 2: 0, 85, 170, 255
  ID3D11Texture2D *signed_tex = texture(8, 8, DXGI_FORMAT_R8G8B8A8_SNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0);
  check(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)signed_tex, 0, &signed_rtv), "CreateRenderTargetView (R8G8B8A8_SNORM)");
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)signed_tex, 0, &signed_srv), "CreateShaderResourceView (R8G8B8A8_SNORM)");
  static const unsigned char alphas[4] = {0, 85, 170, 255};
  ID3D11Texture2D *alpha_tex = texture(2, 2, DXGI_FORMAT_A8_UNORM, D3D11_BIND_SHADER_RESOURCE, alphas, 2);
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)alpha_tex, 0, &alpha_srv), "CreateShaderResourceView (A8_UNORM)");
  D3D11_TEXTURE2D_DESC got; ID3D11Texture2D_GetDesc(signed_tex, &got);
  printf("formats: a render target of R8G8B8A8_SNORM (format %u) and a texture of A8_UNORM are made\n", (unsigned)got.Format);
  { static const DXGI_FORMAT ask[] = {DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32_SINT, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_BC3_UNORM, DXGI_FORMAT_D24_UNORM_S8_UINT};
    printf("formats: what a writable view may do, by format:");
    for (int i = 0; i < 6; i++) {
      D3D11_FEATURE_DATA_FORMAT_SUPPORT a = {ask[i], 0}; D3D11_FEATURE_DATA_FORMAT_SUPPORT2 b = {ask[i], 0};
      check(ID3D11Device_CheckFeatureSupport(dev, D3D11_FEATURE_FORMAT_SUPPORT, &a, sizeof a), "FORMAT_SUPPORT"); check(ID3D11Device_CheckFeatureSupport(dev, D3D11_FEATURE_FORMAT_SUPPORT2, &b, sizeof b), "FORMAT_SUPPORT2");
      printf(" %u %s 0x%x%s", (unsigned)a.InFormat, a.InFormat == b.InFormat && a.OutFormatSupport & D3D11_FORMAT_SUPPORT_TEXTURE2D ? "a texture" : "none", (unsigned)b.OutFormatSupport2, i < 5 ? "," : "\n");
    }
    D3D11_FEATURE_DATA_D3D10_X_HARDWARE_OPTIONS x = {FALSE}; check(ID3D11Device_CheckFeatureSupport(dev, D3D11_FEATURE_D3D10_X_HARDWARE_OPTIONS, &x, sizeof x), "D3D10_X_HARDWARE_OPTIONS");
    printf("formats: compute shaders of model 4: %d\n", (int)x.ComputeShaders_Plus_RawAndStructuredBuffers_Via_Shader_4_x); }
  // the block-compressed texture: 512 x 1024 blocks of 16 bytes {alpha 0, alpha 1, 6 bytes of indices, colour 0, colour 1
  // (5:6:5), 4 bytes of indices}, each of one colour and one alpha: red left and blue right, alpha 200 above and 100 below
  unsigned char *blocks = calloc(512 * 1024, 16);
  if (!blocks) { printf("formats: no memory for the blocks\n"); return 1; }
  for (int y = 0; y < 1024; y++) for (int x = 0; x < 512; x++) {
    unsigned char *b = blocks + ((size_t)y * 512 + x) * 16;
    b[0] = y < 512 ? 200 : 100; b[8] = x < 256 ? 0x00 : 0x1F; b[9] = x < 256 ? 0xF8 : 0x00;
  }
  ID3D11Texture2D *bc_tex = texture(2048, 4096, DXGI_FORMAT_BC3_UNORM, D3D11_BIND_SHADER_RESOURCE, blocks, 512 * 16);
  ID3D11ShaderResourceView *bc_srv;
  check(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)bc_tex, 0, &bc_srv), "CreateShaderResourceView (BC3_UNORM)");
  free(blocks); ID3D11Texture2D_GetDesc(bc_tex, &got);
  printf("formats: a block-compressed texture of %ux%u (BC3_UNORM, format %u) is made from 8 MiB\n", got.Width, got.Height, (unsigned)got.Format);
  // numbers a signed byte holds exactly (k / 127), whose shown values (k / 254 + 1/2) are not near a half of a 255th
  static const float cleared[4] = {-96 / 127.0f, 64 / 127.0f, -1, 1}, drawn[4] = {-64 / 127.0f, 96 / 127.0f, -96 / 127.0f, -1};
  static const float half[4] = {0.5f, 0.5f, 0.5f, 0.5f}, colour[4] = {0.2f, 0.4f, 0.6f, 0};
  static unsigned char code_vs[2048], code_ps[2048];
  ID3D11VertexShader *vs; ID3D11PixelShader *ps_drawn, *ps_signed, *ps_alpha; ID3D11InputLayout *layout;
  unsigned n = make_vs(code_vs);
  check(ID3D11Device_CreateVertexShader(dev, code_vs, n, 0, &vs), "CreateVertexShader");
  static const D3D11_INPUT_ELEMENT_DESC elems[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
  check(ID3D11Device_CreateInputLayout(dev, elems, 2, code_vs, n, &layout), "CreateInputLayout");
  n = make_ps_colour(code_ps, drawn); check(ID3D11Device_CreatePixelShader(dev, code_ps, n, 0, &ps_drawn), "CreatePixelShader (a colour)");
  n = make_ps_texture(code_ps, 0.5f, half); check(ID3D11Device_CreatePixelShader(dev, code_ps, n, 0, &ps_signed), "CreatePixelShader (the signed target)");
  n = make_ps_texture(code_ps, 1, colour); check(ID3D11Device_CreatePixelShader(dev, code_ps, n, 0, &ps_alpha), "CreatePixelShader (the alpha)");
  // three quads as strips: the left half of the target, the right half, and its top left corner (a quarter of its
  // side), each with the whole of a texture
  static const float quads[3][4][4] = {{{-1, 1, 0, 0}, {0, 1, 1, 0}, {-1, -1, 0, 1}, {0, -1, 1, 1}}, {{0, 1, 0, 0}, {1, 1, 1, 0}, {0, -1, 0, 1}, {1, -1, 1, 1}},
                                       {{-1, 1, 0, 0}, {-0.5f, 1, 1, 0}, {-1, 0.5f, 0, 1}, {-0.5f, 0.5f, 1, 1}}};
  D3D11_BUFFER_DESC bd = {0}; bd.ByteWidth = sizeof quads; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.Usage = D3D11_USAGE_IMMUTABLE;
  D3D11_SUBRESOURCE_DATA init = {quads, 0, 0}; ID3D11Buffer *vb;
  check(ID3D11Device_CreateBuffer(dev, &bd, &init, &vb), "CreateBuffer");
  D3D11_SAMPLER_DESC smp = {0}; smp.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; smp.MaxLOD = D3D11_FLOAT32_MAX;
  ID3D11SamplerState *point; check(ID3D11Device_CreateSamplerState(dev, &smp, &point), "CreateSamplerState");

  // ---- the frames ----
  static const float black[4] = {0, 0, 0, 1}; UINT stride = 16, zero = 0; ID3D11ShaderResourceView *no_srv = 0;
  for (int f = 0; f < frames; f++) {
    pump();
    ID3D11DeviceContext_IASetInputLayout(ctx, layout); ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &zero);
    ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0); ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &point);
    // the signed target: cleared, its left half drawn
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &signed_rtv, 0); viewport(8, 8);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, signed_rtv, cleared);
    ID3D11DeviceContext_PSSetShader(ctx, ps_drawn, 0, 0); ID3D11DeviceContext_Draw(ctx, 4, 0);
    // the back buffer: the signed target in its left half, the alpha in its right half, the blocks in its corner
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &back_rtv, 0); viewport(W, H);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, back_rtv, black);
    ID3D11DeviceContext_PSSetShader(ctx, ps_signed, 0, 0); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &signed_srv); ID3D11DeviceContext_Draw(ctx, 4, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps_alpha, 0, 0); ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &alpha_srv); ID3D11DeviceContext_Draw(ctx, 4, 4);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &bc_srv); ID3D11DeviceContext_Draw(ctx, 4, 8);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &no_srv);
    if (f + 1 < frames) check(IDXGISwapChain1_Present(swap, 1, 0), "Present");
  }
  // ---- the last frame read back ----
  D3D11_TEXTURE2D_DESC td; ID3D11Texture2D *staging; D3D11_MAPPED_SUBRESOURCE m;
  ID3D11Texture2D_GetDesc(back, &td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  check(ID3D11Device_CreateTexture2D(dev, &td, 0, &staging), "CreateTexture2D (staging)");
  ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)back);
  check(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map (staging)");
#define PX(x, y) ((const unsigned char *)m.pData + (y) * m.RowPitch + (x) * 4)
  const unsigned char *a = PX(8, 32), *b = PX(24, 32);
  printf("formats: gpu the signed target: drawn %u %u %u %u (63 224 31 0), cleared %u %u %u %u (31 192 0 255)\n", a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
  printf("formats: gpu the alpha-only texture over 51 102 153:");
  for (int i = 0; i < 4; i++) { const unsigned char *p = PX(40 + 16 * (i & 1), 16 + 32 * (i >> 1)); printf(" %u %u %u %u%s", p[0], p[1], p[2], p[3], i < 3 ? "," : "\n"); }
  printf("formats: gpu the block-compressed texture over 51 102 153:");
  for (int i = 0; i < 4; i++) { const unsigned char *p = PX(4 + 8 * (i & 1), 4 + 8 * (i >> 1)); printf(" %u %u %u %u%s", p[0], p[1], p[2], p[3], i < 3 ? "," : "\n"); }
  ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
  // ---- textures read a texel at a time ----
  many_layers();
  small_levels();
  check(IDXGISwapChain1_Present(swap, 1, 0), "Present");
  printf("formats: %d frames\n", frames);
  fflush(stdout);
  return 0;
}
