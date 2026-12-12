// SPDX-License-Identifier: GPL-2.0-or-later
// vulkan-1.dll's objects (rt/windows-x64/vulkan.c: the instance, devices, memory, resources, synchronization, queues;
// vulkan_cmd.c: command buffers and what they record). The loader and the driver are one here: a dispatchable handle
// (VkInstance, VkPhysicalDevice, VkDevice, VkQueue, VkCommandBuffer) and a non-dispatchable one are both the guest
// address of one of these structures.
#pragma once
#include "rt.h"
#include "d3d12_cmd.h"
#include "gpu_ring.h"
#include "vulkan_layout.gen.h"

// what each structure is (the word after the magic)
enum { VO_INSTANCE = 1, VO_PHYSICAL, VO_DEVICE, VO_QUEUE, VO_MEMORY, VO_BUFFER, VO_IMAGE, VO_IMAGE_VIEW, VO_BUFFER_VIEW,
  VO_POOL, VO_CMD, VO_FENCE, VO_SEMAPHORE, VO_EVENT };
#define VMAGIC 0x564B4F42u
typedef struct { u32 magic, kind; } VHdr;
typedef struct { VHdr h; u32 api; } VInstance;
typedef struct VQueue VQueue;
typedef struct { VHdr h; VQueue *queue; } VDevice;
// memory the app allocates: guest memory, made when something needs its bytes (a map, a buffer bound to it); an
// image's memory has none (textures are the GPU's)
typedef struct { VHdr h; u32 type; u64 size, addr; } VMemory;
// a buffer: a GPU_R_RESOURCE buffer once bound, its backing (and GPU address) its range of the memory
typedef struct { VHdr h; u32 id, usage; u64 size, addr; } VBuffer;
// an image: a GPU_R_RESOURCE texture once bound. vk: its VkFormat; dxgi: the ring's format (0: none)
typedef struct { VHdr h; u32 id, type, vk, dxgi, width, height, depth, layers, mips, samples, usage, flags, tiling; } VImage;
// views: the words of a descriptor (rt/d3d12_cmd.h): an image view's are a shader resource view's of its range, a
// buffer view's those of a typed buffer view
typedef struct { VHdr h; VImage *image; u32 w[8]; u32 aspect, type; } VImageView;
typedef struct { VHdr h; VBuffer *buffer; u32 w[8]; } VBufferView;
typedef struct VCmd VCmd;
typedef struct { VHdr h; VCmd *first; } VPool;
// a command buffer: its words (GPU_L_ ops), and the bytes vkCmdUpdateBuffer gave (guest memory, freed when it resets)
struct VCmd { VHdr h; VPool *pool; VCmd *next; u32 *w; u32 n, cap; void **stash; u32 n_stash, cap_stash; };
// fences, semaphores and events: the back end writes `completed` (GPU_FENCE_VALUE bytes in). A fence is signalled
// once completed >= want; a submission with it signals `next` and makes that the value wanted. A timeline
// semaphore's value is `completed`. An event's state is `status` (VK_EVENT_SET or VK_EVENT_RESET), written by the
// host or by the queue (GPU_L_MEM_WRITE).
typedef struct { VHdr h; u32 timeline, status; u64 next, want; u64 completed; } VSync;
_Static_assert(__builtin_offsetof(VSync, completed) == GPU_FENCE_VALUE, "sync layout");
struct VQueue { VHdr h; u32 id; VDevice *device; VSync *idle; };

#define VOBJ(T, kind_, a) ((T *)vk_obj(a, kind_))
void *vk_obj(u64 a, u32 kind);                 // the structure at guest address a if it is of that kind, else 0
// a VkFormat: the ring's DXGI format (0: none), its texel block's side (1, or 4 compressed) and bytes
u32 vk_dxgi(u32 vk, u32 *block, u32 *bytes);
u32 vk_new_id(void);                           // a resource id on the ring, apart from the other front ends'
// what WebGPU lets a texture of a format do without optional features (texture-compression-bc aside: desktop GPUs and
// SwiftShader have it): sampled, filtered, drawn into, blended, depth, storage, a vertex attribute; integer, signed
enum { F_S = 1, F_F = 2, F_R = 4, F_B = 8, F_D = 16, F_U = 32, F_V = 64, F_INT = 128, F_SIGNED = 256 };
u32 vk_format_caps(u32 vk);
void vk_signal_rec(u32 op, VSync *s, u64 value);   // GPU_R_SIGNAL or GPU_R_WAIT on a fence or timeline semaphore
void vk_queue_idle(VQueue *q);                     // returns once the work submitted to q so far has run
