// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// game-like work: entities updated with float math through function pointers, and a hash over bytes
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { float x, y, z, vx, vy, vz; unsigned flags, id; } Ent;
static Ent e[4096]; static unsigned char blob[1 << 16];
static void fall(Ent *p) { p->vy -= 0.0098f; p->x += p->vx * .016f; p->y += p->vy * .016f; p->z += p->vz * .016f; if (p->y < 0) { p->y = -p->y; p->vy = -p->vy * .9f; } }
static void spin(Ent *p) { float t = p->vx; p->vx = p->vx * .9995f - p->vz * .03f; p->vz = p->vz * .9995f + t * .03f; p->x += p->vx * .016f; p->z += p->vz * .016f; }
static void (*kind[2])(Ent *) = { fall, spin };
int main(int argc, char **argv) {
  int frames = argc > 1 ? atoi(argv[1]) : 2000, mode = argc > 2 ? atoi(argv[2]) : 3;  // 1 floats, 2 integers
  for (int i = 0; i < 4096; i++) { e[i] = (Ent){i % 97 * .1f, i % 53 * .2f, i % 31 * .3f, i % 7 - 3.f, 0, i % 5 - 2.f, i & 1, i}; }
  for (int i = 0; i < sizeof blob; i++) blob[i] = i * 31 + (i >> 7);
  unsigned h = 2166136261u; DWORD t0 = GetTickCount();
  for (int f = 0; f < frames; f++) {
    if (mode & 1) for (int i = 0; i < 4096; i++) kind[e[i].flags & 1](&e[i]);
    if (mode & 2) for (int i = f & 15; i < sizeof blob; i += 16) h = (h ^ blob[i]) * 16777619u;
  }
  DWORD t = GetTickCount() - t0;
  float s = 0; for (int i = 0; i < 4096; i++) s += e[i].x + e[i].y + e[i].z;
  printf("frames %d: %lu ms, hash %08x, sum %.1f\n", frames, t, h, s);
  return 0;
}
