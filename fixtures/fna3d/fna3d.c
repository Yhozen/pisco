// SPDX-License-Identifier: GPL-2.0-or-later
// A program of our own on SDL2 and FNA3D (Direct3D 11), the libraries a 32-bit FNA-style game stands on
// (docs/super-hexagon.md): a window, FNA3D's device, an effect whose shaders MojoShader writes as HLSL and
// Microsoft's (or Wine's) d3dcompiler_47.dll compiles at run time, a texture, a dynamic vertex buffer, SDL's sound
// device and its events. It prints what it is given, reads its picture back, and ends after 60 frames.
//   fna3d.exe [effect.fxb [pass]]   default: FNA's SpriteEffect.fxb beside the exe, pass 0 of its first technique
//   fna3d.exe --box          SDL's message box, its answer printed
// 0: every line printed; 1: a call failed (it says which).
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include "FNA3D.h"
#include "mojoshader.h"
#include "mojoshader_effects.h"

#define CHECK(x) do { if (!(x)) { printf("fna3d: failed: %s: %s\n", #x, SDL_GetError()); fflush(stdout); return 1; } } while (0)
typedef struct { float x, y, z; Uint8 color[4]; float u, v; } Vertex;
enum { W = 640, H = 360, SIDES = 6, FRAMES = 60 };
static SDL_atomic_t heard;
static void SDLCALL sound(void *user, Uint8 *out, int n) {
  static double at; float *f = (float *)out;
  for (int i = 0; i < n / 8; i++, at += 440.0 / 48000) f[2 * i] = f[2 * i + 1] = 0.2f * (float)SDL_sin(at * 2 * 3.14159265358979);
  SDL_AtomicAdd(&heard, n / 8);
}
static void SDLCALL said(void *user, int category, SDL_LogPriority p, const char *text) { printf("fna3d: log: %s\n", text); fflush(stdout); }
static void SDLCALL told(const char *text) { said(0, 0, 0, text); }

int main(int argc, char **argv) {
  SDL_SetMainReady();
  setvbuf(stdout, NULL, _IONBF, 0);   // (a run cut short still says how far it came)
  if (argc > 1 && !strcmp(argv[1], "--box")) {
    int r = SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "A title", "The first line\nand the second", NULL);
    printf("fna3d: box %d%s%s\n", r, r ? " " : "", r ? SDL_GetError() : ""); return 0;
  }
  SDL_LogSetOutputFunction(said, 0);
  FNA3D_HookLogFunctions(told, told, told);
  CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) == 0);
  printf("fna3d: video %s, audio %s, %d joysticks\n", SDL_GetCurrentVideoDriver(), SDL_GetCurrentAudioDriver(), SDL_NumJoysticks());
  SDL_AudioSpec want = {0}, got; want.freq = 48000; want.format = AUDIO_F32SYS; want.channels = 2; want.samples = 1024; want.callback = sound;
  SDL_AudioDeviceID dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
  if (!dev) printf("fna3d: no sound device: %s\n", SDL_GetError());   // (a machine without one still draws)
  else printf("fna3d: sound %d Hz, format 0x%x, %d channels\n", got.freq, got.format, got.channels);
  Uint32 flags = FNA3D_PrepareWindowAttributes();
  SDL_Window *w = SDL_CreateWindow("fna3d", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H, flags | SDL_WINDOW_RESIZABLE);
  CHECK(w);
  FNA3D_PresentationParameters pp = {0};
  pp.backBufferWidth = W; pp.backBufferHeight = H; pp.backBufferFormat = FNA3D_SURFACEFORMAT_COLOR; pp.deviceWindowHandle = w;
  pp.depthStencilFormat = FNA3D_DEPTHFORMAT_NONE; pp.presentationInterval = FNA3D_PRESENTINTERVAL_ONE;
  FNA3D_Device *d = FNA3D_CreateDevice(&pp, 0);
  CHECK(d);
  char path[1024]; char *base = SDL_GetBasePath();
  SDL_snprintf(path, sizeof path, "%s", argc > 1 ? argv[1] : "");
  if (argc < 2) SDL_snprintf(path, sizeof path, "%sSpriteEffect.fxb", base ? base : "");
  size_t size = 0; Uint8 *code = SDL_LoadFile(path, &size);
  CHECK(code);
  FNA3D_Effect *effect = 0; MOJOSHADER_effect *data = 0;
  FNA3D_CreateEffect(d, code, (uint32_t)size, &effect, &data);
  CHECK(effect && data && !data->error_count);
  int pass = argc > 2 ? SDL_atoi(argv[2]) : 0, passes = (int)data->techniques[0].pass_count;
  printf("fna3d: effect: %d parameters, %d techniques, %d passes in the first\n", data->param_count, data->technique_count, passes);
  CHECK(pass >= 0 && pass < passes);
  for (int i = 0; i < data->param_count; i++)   // XNA's sprite projection: left to right, top to bottom
    if (!strcmp(data->params[i].value.name, "MatrixTransform")) {
      const float m[16] = {2.0f / W, 0, 0, -1, 0, -2.0f / H, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1};
      memcpy(data->params[i].value.values, m, sizeof m);
    }
  FNA3D_SetEffectTechnique(d, effect, &data->techniques[0]);
  Uint8 texels[16]; memset(texels, 255, sizeof texels); memset(texels + 4, 128, 4);   // 2 x 2: the second is half as bright
  FNA3D_Texture *t = FNA3D_CreateTexture2D(d, FNA3D_SURFACEFORMAT_COLOR, 2, 2, 1, 0);
  CHECK(t);
  FNA3D_SetTextureData2D(d, t, 0, 0, 2, 2, 0, texels, sizeof texels);
  FNA3D_Buffer *vb = FNA3D_GenVertexBuffer(d, 1, FNA3D_BUFFERUSAGE_WRITEONLY, 3 * SIDES * sizeof(Vertex));
  CHECK(vb);
  FNA3D_VertexElement el[] = {{0, FNA3D_VERTEXELEMENTFORMAT_VECTOR3, FNA3D_VERTEXELEMENTUSAGE_POSITION, 0},
    {12, FNA3D_VERTEXELEMENTFORMAT_COLOR, FNA3D_VERTEXELEMENTUSAGE_COLOR, 0},
    {16, FNA3D_VERTEXELEMENTFORMAT_VECTOR2, FNA3D_VERTEXELEMENTUSAGE_TEXTURECOORDINATE, 0}};
  FNA3D_VertexBufferBinding bind = {vb, {sizeof(Vertex), 3, el}, 0, 0};
  FNA3D_BlendState blend = {0}; blend.colorSourceBlend = blend.alphaSourceBlend = FNA3D_BLEND_ONE; blend.colorDestinationBlend = blend.alphaDestinationBlend = FNA3D_BLEND_ZERO;
  blend.colorWriteEnable = blend.colorWriteEnable1 = blend.colorWriteEnable2 = blend.colorWriteEnable3 = FNA3D_COLORWRITECHANNELS_ALL; blend.multiSampleMask = -1;
  FNA3D_DepthStencilState depth = {0}; FNA3D_RasterizerState raster = {0}; raster.cullMode = FNA3D_CULLMODE_NONE; raster.multiSampleAntiAlias = 1;
  FNA3D_SamplerState smp = {0}; smp.filter = FNA3D_TEXTUREFILTER_POINT; smp.addressU = smp.addressV = smp.addressW = FNA3D_TEXTUREADDRESSMODE_CLAMP; smp.maxAnisotropy = 4;
  if (dev) SDL_PauseAudioDevice(dev, 0);
  static const Uint8 colours[SIDES][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {0, 255, 255}, {255, 0, 255}};
  int clip = data->param_count < 3;   // an effect with no matrix takes clip coordinates
  static Uint8 pixels[W * H * 4];
  for (int frame = 0; frame < FRAMES; frame++) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) printf("fna3d: key %s %s\n", SDL_GetKeyName(e.key.keysym.sym), e.type == SDL_KEYDOWN ? "down" : "up");
    Vertex v[3 * SIDES];
    for (int i = 0; i < 3 * SIDES; i++) {
      int s = i / 3, corner = i % 3; double a = (s + (corner == 2)) * 2 * 3.14159265358979 / SIDES, r = corner ? 150 : 0;
      float x = (float)(W / 2 + r * SDL_cos(a)), y = (float)(H / 2 - r * SDL_sin(a));
      v[i] = (Vertex){clip ? x * 2 / W - 1 : x, clip ? 1 - y * 2 / H : y, 0, {colours[s][0], colours[s][1], colours[s][2], 255}, s & 1 ? 0.75f : 0.25f, 0.25f};   // (every other side reads the second texel)
    }
    FNA3D_Vec4 back = {0.25f, 0.25f, 0.25f, 1}; FNA3D_Viewport port = {0, 0, W, H, 0, 1}; MOJOSHADER_effectStateChanges changes = {0};
    FNA3D_SetVertexBufferData(d, vb, 0, v, 3 * SIDES, sizeof(Vertex), sizeof(Vertex), FNA3D_SETDATAOPTIONS_DISCARD);
    FNA3D_Clear(d, FNA3D_CLEAROPTIONS_TARGET, &back, 1, 0);
    FNA3D_SetViewport(d, &port); FNA3D_SetBlendState(d, &blend); FNA3D_SetDepthStencilState(d, &depth); FNA3D_ApplyRasterizerState(d, &raster);
    FNA3D_VerifySampler(d, 0, t, &smp);
    FNA3D_ApplyEffect(d, effect, (uint32_t)pass, &changes);
    FNA3D_ApplyVertexBufferBindings(d, &bind, 1, 1, 0);
    FNA3D_DrawPrimitives(d, FNA3D_PRIMITIVETYPE_TRIANGLELIST, 0, SIDES);
    if (frame == FRAMES - 1) FNA3D_ReadBackbuffer(d, 0, 0, W, H, pixels, sizeof pixels);
    FNA3D_SwapBuffers(d, NULL, NULL, w);
  }
  for (int s = 0; s <= SIDES; s++) {   // the middle of each side's triangle, then a corner
    double a = (s + 0.5) * 2 * 3.14159265358979 / SIDES; int x = s < SIDES ? (int)(W / 2 + 80 * SDL_cos(a)) : 4, y = s < SIDES ? (int)(H / 2 - 80 * SDL_sin(a)) : 4;
    const Uint8 *p = pixels + 4 * (y * W + x); printf("fna3d: pixel %d: %3d %3d %3d %3d\n", s, p[0], p[1], p[2], p[3]);
  }
  printf("fna3d: sound asked for: %s\n", SDL_AtomicGet(&heard) > 0 ? "yes" : "no");
  if (dev) SDL_CloseAudioDevice(dev);
  FNA3D_AddDisposeVertexBuffer(d, vb); FNA3D_AddDisposeTexture(d, t); FNA3D_AddDisposeEffect(d, effect); FNA3D_DestroyDevice(d);
  SDL_DestroyWindow(w); SDL_Quit();
  printf("fna3d: done\n");
  return 0;
}
