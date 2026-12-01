// SPDX-License-Identifier: GPL-2.0-or-later
// The Atari 800XL platform's oracle (tools/oracle-atari800/oracle.py runs this against libatari800): an Atari 800XL
// with the AltirraOS (atari800's own, built in: no Atari ROM), a cartridge, and one line of stdin a frame, "<stick> <trigger> <console>"
// (the stick's directions active high: 1 up, 2 down, 4 left, 8 right; the trigger 1 when pressed; the console keys
// active high: 1 START, 2 SELECT, 4 OPTION). After each frame it writes the RAM below the cartridge ($0000-$7FFF)
// to <out>/ram.raw and the screen (384x240 colour bytes) to <out>/frames.raw.
//   harness <cartridge> <cartridge type> <out dir>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libatari800.h"
void POKEY_SetRandomCounter(unsigned int value);   /* (pokey.c) */

int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: harness <cartridge> <type> <out dir>\n"); return 2; }
  char *args[] = { "atari800", "-config", "/dev/null", "-xl", "-xl-rev", "altirra", "-nobasic", "-ntsc", "-nopatchall", "-cart-type", argv[2], "-cart", argv[1], NULL };
  if (!libatari800_init(sizeof args / sizeof *args - 1, args)) { fprintf(stderr, "libatari800_init failed: %s\n", libatari800_error_message()); return 1; }
  // POKEY's random numbers start from the wall clock's seconds in atari800 (POKEY_Initialise): from 0, so that
  // two runs are the same
  POKEY_SetRandomCounter(0);
  char path[4096];
  snprintf(path, sizeof path, "%s/ram.raw", argv[3]); FILE *ram = fopen(path, "wb");
  snprintf(path, sizeof path, "%s/frames.raw", argv[3]); FILE *fr = fopen(path, "wb");
  if (!ram || !fr) { perror(argv[3]); return 1; }
  input_template_t in;
  int stick, trig, console;
  while (scanf("%d %d %d", &stick, &trig, &console) == 3) {
    libatari800_clear_input_array(&in);
    in.joy0 = (unsigned char)stick; in.trig0 = (unsigned char)trig;
    in.start = console & 1; in.select = (console >> 1) & 1; in.option = (console >> 2) & 1;
    libatari800_next_frame(&in);
    // (libatari800 calls a frame whose display list address is still 0 an error: the OS has not set one yet at power-on)
    if (libatari800_error_code && libatari800_error_code != LIBATARI800_DLIST_ERROR) { fprintf(stderr, "libatari800: %s\n", libatari800_error_message()); return 1; }
    fwrite(libatari800_get_main_memory_ptr(), 1, 0x8000, ram);
    fwrite(libatari800_get_screen_ptr(), 1, 384 * 240, fr);
  }
  fclose(ram); fclose(fr);
  libatari800_exit();
  return 0;
}
