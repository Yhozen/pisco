// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/bink: a 64-bit program of ours that plays a movie through the user's own bink2w64.dll, with its sound
// through DirectSound, as Rise of the Tomb Raider asks for it: BinkSetSoundSystem(BinkOpenDirectSound, 0), the sound
// tracks by their ids, BinkOpen, then a frame at a time when BinkWait says it is due (tests/run.sh bink).
//   bink.exe <movie> [frames, default 150] [track id ..., default: the movie's own choice]
// Declared here is what those calls take; no header of Bink's.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { unsigned width, height, frames, frame; } Bink;   // the start of what BinkOpen gives
#define BINKSNDTRACK 0x4000u   // open the tracks BinkSetSoundTrack named
extern void *BinkOpenDirectSound(void *);
extern int BinkSetSoundSystem(void *(*open)(void *), void *param);
extern void BinkSetSoundTrack(unsigned count, const unsigned *ids);
extern Bink *BinkOpen(const char *name, unsigned flags);
extern const char *BinkGetError(void);
extern int BinkDoFrame(Bink *);
extern void BinkNextFrame(Bink *);
extern int BinkWait(Bink *);
extern void BinkClose(Bink *);

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc < 2) { printf("bink.exe <movie> [frames] [track id ...]\n"); return 2; }
  unsigned want = argc > 2 ? (unsigned)atoi(argv[2]) : 150, ids[8], n = 0;
  for (int i = 3; i < argc && n < 8; i++) ids[n++] = (unsigned)atoi(argv[i]);
  printf("dsound.dll before: %s\n", GetModuleHandleA("dsound.dll") ? "loaded" : "not loaded");
  printf("BinkSetSoundSystem: %d\n", BinkSetSoundSystem(BinkOpenDirectSound, NULL));
  printf("dsound.dll after: %s\n", GetModuleHandleA("dsound.dll") ? "loaded" : "not loaded");
  if (n) BinkSetSoundTrack(n, ids);
  Bink *b = BinkOpen(argv[1], n ? BINKSNDTRACK : 0);
  if (!b) { printf("BinkOpen: %s\n", BinkGetError()); return 1; }
  printf("movie: %u x %u, %u frames\n", b->width, b->height, b->frames);
  if (want > b->frames) want = b->frames;
  DWORD start = timeGetTime(); unsigned waits = 0;
  for (unsigned i = 0; i < want; i++) {
    BinkDoFrame(b);
    while (BinkWait(b)) { Sleep(1); waits++; }
    if (i + 1 < want) BinkNextFrame(b);
  }
  printf("time: %u frames in %lu ms, %s\n", want, timeGetTime() - start, waits ? "each when it was due" : "no wait");
  BinkClose(b);
  printf("the end\n");
  return 0;
}
