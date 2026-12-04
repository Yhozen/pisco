// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/doom: -probe, what a test reads of the game's own state instead of its pictures. Included by both
// platform layers (doom_xbox.c, doom_native.c), so the two print the same lines from the same play:
//   probe <frame> tic <n> state <gamestate> ammo <n> weapon <w> psp <s> attack <0|1> angle <hex> x <n> y <n> health <n>
//     after a frame was drawn, when any of it changed since the line before (psp: the state of the weapon's sprite,
//     an index in Doom's states[]; x and y in map units)
//   input <call> key <down> <doom key> | input <call> mouse <buttons> <dx> <dy>
//     the events the platform layer gave Doom, numbered by the DG_GetKey call that gave them (doom_xbox.c prints
//     them; doom_native.c's -events <file> gives the same ones at the same calls, so native plays the same game)
#pragma once
#include <stdio.h>
#include <string.h>
#include "doomstat.h"
#include "d_player.h"
#include "d_items.h"
#include "info.h"

static int probe_on;
static void probe_args(int argc, char **argv) { for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "-probe")) probe_on = 1; }
static void probe_frame(unsigned frame) {
  static char last[200];
  if (!probe_on) return;
  char line[200]; player_t *p = &players[consoleplayer];
  if (gamestate == GS_LEVEL && p->mo) {
    int ammo_type = weaponinfo[p->readyweapon].ammo;
    snprintf(line, sizeof line, "tic %d state %d ammo %d weapon %d psp %d attack %d angle %08x x %d y %d health %d", leveltime, (int)gamestate,
             ammo_type < NUMAMMO ? p->ammo[ammo_type] : -1, (int)p->readyweapon, p->psprites[ps_weapon].state ? (int)(p->psprites[ps_weapon].state - states) : -1,
             p->attackdown, (unsigned)p->mo->angle, p->mo->x >> 16, p->mo->y >> 16, p->health);
  } else snprintf(line, sizeof line, "state %d", (int)gamestate);
  if (strcmp(line, last)) { printf("probe %u %s\n", frame, line); strcpy(last, line); }
}
