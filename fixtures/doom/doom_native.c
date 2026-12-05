// SPDX-License-Identifier: GPL-2.0-or-later
// The reference for fixtures/doom: doomgeneric on Linux with no window, the same virtual time and the same frame
// hash as doom_xbox.c's -hashframes. ./doom -iwad freedoom1.wad -timedemo demo1 prints one line per frame.
// -probe -events <file> [-frames N, then exit]: the input lines doom_xbox.c printed with -probe (probe.h), given to Doom at the same
// DG_GetKey calls, and the same probe lines printed: the console build and this one playing the same game.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "doomgeneric.h"
#include "probe.h"
#include "d_event.h"
#include "m_controls.h"

char *dg_save_dir = ".";
static uint64_t virtual_ms;
static unsigned frames_drawn, frames_max;   // -frames N: exit after N frames

// -dumpframe N: the rows of frame N (a hash each, and the pixels of the rows the caller asks for with -dumprows a-b)
static int dump_frame = -1, dump_lo = -1, dump_hi = -1;
static void dump(unsigned n, const uint32_t *px) {
  if ((int)n != dump_frame) return;
  for (int y = 0; y < DOOMGENERIC_RESY; y++) {
    uint32_t h = 2166136261u;
    for (int x = 0; x < DOOMGENERIC_RESX; x++) { h = (h ^ (px[y * DOOMGENERIC_RESX + x] & 0xFFFFFF)) * 16777619u; }
    printf("row %d %08x\n", y, h);
    if (y >= dump_lo && y <= dump_hi) { printf("px %d", y); for (int x = 0; x < DOOMGENERIC_RESX; x += 2) printf(" %06x", px[y * DOOMGENERIC_RESX + x] & 0xFFFFFF); printf("\n"); }
  }
}
static void dump_args(int argc, char **argv) {
  for (int i = 1; i + 1 < argc; i++) { if (!strcmp(argv[i], "-dumpframe")) dump_frame = atoi(argv[i + 1]); if (!strcmp(argv[i], "-dumprows")) sscanf(argv[i + 1], "%d-%d", &dump_lo, &dump_hi); }
}
void DG_Init(void) {}
void DG_DrawFrame(void) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < DOOMGENERIC_RESX * DOOMGENERIC_RESY; i++) { uint32_t p = DG_ScreenBuffer[i]; h = (h ^ (p & 0xFF)) * 16777619u; h = (h ^ (p >> 8 & 0xFF)) * 16777619u; h = (h ^ (p >> 16 & 0xFF)) * 16777619u; }
  dump(frames_drawn, DG_ScreenBuffer);
  printf("frame %u %08x\n", frames_drawn, h);
  probe_frame(frames_drawn++);
  if (frames_max && frames_drawn >= frames_max) exit(0);
}
void DG_SleepMs(uint32_t ms) { virtual_ms += ms; }
uint32_t DG_GetTicksMs(void) { return (uint32_t)virtual_ms; }
// the events, each at its call: a key (pressed, Doom's key) or the mouse (buttons, motion)
typedef struct { int call, mouse, a, b, c; } Event;
static Event *script; static int script_n, script_at, calls;
static void load_events(const char *path) {
  FILE *f = fopen(path, "r"); if (!f) { perror(path); exit(1); }
  char line[200];
  while (fgets(line, sizeof line, f)) {
    Event e = {0}; char kind[8];
    if (sscanf(line, "input %d %7s %d %d %d", &e.call, kind, &e.a, &e.b, &e.c) < 4) continue;
    e.mouse = !strcmp(kind, "mouse");
    script = realloc(script, sizeof *script * (size_t)(script_n + 1)); script[script_n++] = e;
  }
  fclose(f);
}
int DG_GetKey(int *pressed, unsigned char *key) {
  calls++;
  while (script_at < script_n && script[script_at].call == calls && script[script_at].mouse) {
    event_t e = {ev_mouse, script[script_at].a, script[script_at].b, script[script_at].c, 0}; D_PostEvent(&e); script_at++;
  }
  if (script_at < script_n && script[script_at].call == calls) { *pressed = script[script_at].a; *key = (unsigned char)script[script_at].b; script_at++; return 1; }
  return 0;
}
void DG_SetWindowTitle(const char *title) { (void)title; }
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  dump_args(argc, argv); probe_args(argc, argv);
  int modern = 0;
  for (int i = 1; i < argc; i++) { if (!strcmp(argv[i], "-modern")) modern = 1; if (i + 1 < argc && !strcmp(argv[i], "-events")) load_events(argv[i + 1]); if (i + 1 < argc && !strcmp(argv[i], "-frames")) frames_max = (unsigned)atoi(argv[i + 1]); }
  doomgeneric_Create(argc, argv);
  if (modern) { key_up = 'w'; key_down = 's'; key_strafeleft = 'a'; key_straferight = 'd'; key_use = 'e'; }   // as doom_xbox.c's -modern
  for (;;) doomgeneric_Tick();
}
