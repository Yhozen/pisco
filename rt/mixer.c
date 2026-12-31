// SPDX-License-Identifier: GPL-2.0-or-later
// The sound output (mixer.h): sources mixed into one ring of 48 kHz stereo float frames that the host plays.
// Ring header (16 words, then the frames): [0] frames written (the host reads behind it), [1] the host's read
// position (nothing reads it yet), [2] capacity in frames, [3] rate, [4] channels, [5] 1 if the mix follows a virtual
// clock, [6] / [7] that clock (microseconds since it started, low / high word) at frame 0 of the ring: a recording
// made in the browser places the sound by it (web/browser/main.js). [8] frames to mix beyond the host's clock
// (signed), 0 until the host says otherwise: the sound card's clock is not the computer's, and only the host sees how
// far the two are apart (web/browser/audio-worklet.js).
// With the host's clock a thread mixes on wall-clock time a little ahead of now, so sound advances in real time
// even with no listener. With a virtual clock the app's thread mixes, each time the clock moves, exactly up to
// the clock: a run gives the same sound every time, however fast the host is. Under SW_AUDIO_WAV the host writes
// what is mixed to a file too, on either clock (Node: a 32-bit float WAV).
#include <time.h>
#include "mixer.h"

HOST("audio_open") void host_audio_open(uptr ring);
HOST("audio_dump") void host_audio_dump(const float *frames, u32 n);
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg);
u64 rt_clock_virtual_us(void);   // clock.c
u64 rt_clock_mono_us(void);      // clock.c: the host's monotonic clock, held as the app's clock is ([quirks] longest_frame)
#define RING_FRAMES 16384
#define LEAD 2400 // frames mixed ahead of the wall clock (50 ms)
#define LATE 48000 // frames behind it (1 s) that are not made up for
#define BLOCK 1024

// (recursive: a source calls the program back with it held, XAudio2's voice callbacks say, and there the program may
// call what takes it, SubmitSourceBuffer say. Before main, so before any thread but the first)
pthread_mutex_t mixer_lock = PTHREAD_MUTEX_INITIALIZER;
static __attribute__((constructor)) void mixer_lock_init(void) {
  pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
  pthread_mutex_init(&mixer_lock, &a); pthread_mutexattr_destroy(&a);
}
static struct { MixerSource fn; void *ctx; } sources[4]; static int source_count;
static u32 *ring; static float *ring_data;
static int started, virtual_mix, dump;
static u64 virtual_start_us, virtual_mixed;   // the clock when the mix started; frames mixed since

void mixer_add_source(MixerSource fn, void *ctx) {
  pthread_mutex_lock(&mixer_lock);
  if (source_count < 4) { sources[source_count].fn = fn; sources[source_count].ctx = ctx; source_count++; }
  pthread_mutex_unlock(&mixer_lock);
}
// `n` (at most BLOCK) frames of every source into the ring at write position w
static void mix_block(Cpu *c, u32 w, u32 n) {
  static float tmp[2 * BLOCK];
  memset(tmp, 0, sizeof(float) * 2 * n);
  for (int i = 0; i < source_count; i++) sources[i].fn(c, tmp, n, sources[i].ctx);
  for (u32 i = 0; i < n; i++) { u32 at = (w + i) % RING_FRAMES; ring_data[2 * at] = tmp[2 * i]; ring_data[2 * at + 1] = tmp[2 * i + 1]; }
  if (dump) host_audio_dump(tmp, n);
}
// What the mixer's thread does each time it wakes: mixes up to `lead` frames ahead of the clock.
// (the app's clock when a recipe holds it: while it stands nothing is mixed, the host plays what it has and then
// silence, and the sound goes on from where it was: it stays in step with what the app times by its clock)
// (a page the browser stops, for Back and Forward say, and a computer that sleeps come back minutes behind: nobody
// hears what would have been mixed, and an app cannot feed it. The sound goes on from where it was)
static u64 t0; static s64 mixed, skipped;   // (64 bits: the header's word begins again after a day)
static void mix_ahead(Cpu *c, s64 lead) {
  s64 target = (s64)((double)(rt_clock_mono_us() - t0) / 1e6 * MIXER_RATE) + lead + (s32)__atomic_load_n(&ring[8], __ATOMIC_RELAXED) - skipped;
  if (target - mixed > LATE) { skipped += target - mixed - lead; target = mixed + lead; }
  while (mixed < target) {
    u32 n = target - mixed > BLOCK ? BLOCK : (u32)(target - mixed);
    pthread_mutex_lock(&mixer_lock); mix_block(c, (u32)mixed, n); pthread_mutex_unlock(&mixer_lock);
    mixed += n; __atomic_store_n(&ring[0], (u32)mixed, __ATOMIC_RELEASE);
  }
}
static void mixer_main(Cpu *c, void *arg) {
  (void)arg;
  for (;;) { mix_ahead(c, LEAD); struct timespec ts = {0, 5000000}; nanosleep(&ts, 0); }
}
// A module without threads (rt/dotnet) has no mixer thread: it says so, and calls mixer_pump often while the app runs
__attribute__((weak)) const int mixer_no_thread = 0;
void mixer_pump(void) { if (started && !virtual_mix) mix_ahead(0, LEAD + LEAD / 2); }
// (one mix at a time: a source may call the program back, and that, or another thread where the source lets the lock go
// meanwhile, may move the clock again. The mix under way ends where it was going, and the clock's next move mixes the rest)
void mixer_clock_moved(void) {
  static int mixing;
  if (!started || !virtual_mix) return;
  u64 target = (rt_clock_virtual_us() - virtual_start_us) * MIXER_RATE / 1000000;
  pthread_mutex_lock(&mixer_lock);
  if (mixing) { pthread_mutex_unlock(&mixer_lock); return; }
  mixing = 1;
  while (virtual_mixed < target) {
    u32 n = target - virtual_mixed > BLOCK ? BLOCK : (u32)(target - virtual_mixed);
    mix_block(0, (u32)virtual_mixed, n);
    virtual_mixed += n; __atomic_store_n(&ring[0], (u32)virtual_mixed, __ATOMIC_RELEASE);
  }
  mixing = 0;
  pthread_mutex_unlock(&mixer_lock);
}
void mixer_start(void) {
  if (started) return;
  started = 1;
  ring = aligned_alloc(64, 64 + sizeof(float) * 2 * RING_FRAMES);
  memset(ring, 0, 64 + sizeof(float) * 2 * RING_FRAMES);
  ring[2] = RING_FRAMES; ring[3] = MIXER_RATE; ring[4] = 2;
  ring_data = (float *)(ring + 16);
  virtual_mix = rt_clock_virtual();
  const char *wav = getenv("SW_AUDIO_WAV"); dump = wav && *wav;
  if (virtual_mix) {
    virtual_start_us = rt_clock_virtual_us();
    ring[5] = 1; ring[6] = (u32)virtual_start_us; ring[7] = (u32)(virtual_start_us >> 32);
  }
  host_audio_open((uptr)ring);
  if (!virtual_mix) { t0 = rt_clock_mono_us(); if (!mixer_no_thread) rt_spawn_native(mixer_main, 0); }
}
