// SPDX-License-Identifier: GPL-2.0-or-later
// The writer of the GPU ring (rt/d3d12_cmd.h): what the graphics front ends share. rt/gdk/d3d12.c (the console's
// Direct3D 12) and rt/windows-x86/d3d9_gpu.c (Direct3D 9 for Windows desktop titles) both append records here; one
// back end reads them (web/gpu/backend.js on the page, web/gpu/null.js in Node).
#pragma once
#include "rt.h"
#include "d3d12_cmd.h"

extern u32 *rt_gpu_ring;                    // the header words, then the records; null until rt_gpu_open
void rt_gpu_open(void);                     // makes the ring and tells the host, once
// Room for a record of `payload` bytes (zeroed): the caller fills it and ends it. Waits for the back end when the
// ring is full. The ring's lock is held from begin to end.
u8 *rt_gpu_rec_begin(u32 op, u32 payload);
void rt_gpu_rec_end(void);                  // publishes the record and wakes the back end
// Publishes without waking: for a run of small records (a frame's draws). The back end reads on once it is
// awake; rt_gpu_kick, any rt_gpu_rec_end, a full ring and rt_gpu_drain wake it.
void rt_gpu_rec_end_quiet(void);
void rt_gpu_kick(void);
void rt_gpu_rec_words(u32 op, const u32 *w, u32 n);
// GPU_R_PRESENT, then waits while more than two frames are in flight
void rt_gpu_present(u32 resource, u64 token, u32 interval);
// returns once the back end has consumed every record and written what they ask of guest memory (nothing if the ring was never opened)
void rt_gpu_drain(void);
u32 rt_gpu_features(void);                 // the word of them (GPU_H_FEATURES)
int rt_gpu_can(u32 feature);                // whether the back end's device has it (GPU_FEATURE_...); asks once, and may wait for the back end to begin
// the same for what is in the ring now, when the process ends: it gives up after 10 s where no back end has begun (a page
// without WebGPU), and after 60 s in which one that has got no further (it may have stopped)
void rt_gpu_finish(void);
int rt_gpu_lost(void);                      // the back end's device is lost (GPU_H_LOST): what is read back from now on does not come
u32 rt_gpu_settled(void);                   // the position in the ring up to which it has (GPU_H_SETTLED)
u32 rt_gpu_head(void);                      // the position after the records so far
int rt_gpu_settled_past(u32 at);            // ... is at or past `at`, a position the head had
void rt_gpu_wait_settled(u32 at);           // returns once it is
// An answer asked for again and again (Direct3D 11's GetData in a loop): zeroed when it came, or is asked for anew
typedef struct { u32 n; double since; } GpuAsks;
int rt_gpu_asked_again(GpuAsks *a, u32 at); // not there yet, `at` as above; 1: the thread slept for it, look again
void rt_gpu_wait_read(u32 at);              // returns once the back end has read the records up to `at` (GPU_H_TAIL)
int rt_gpu_refresh(u32 n);                  // waits for the display to have shown n frames more (GPU_H_REFRESHES); 0: the host does not say
int rt_gpu_refresh_paced(u32 *seen, u32 n); // the same since *seen, and 0 too while the count is not about 60 a second (rt_clock_vblank_wait)
