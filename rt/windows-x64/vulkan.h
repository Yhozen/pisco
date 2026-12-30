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
// a buffer: a GPU_R_RESOURCE buffer once bound, its backing (and GPU address) its range of the memory; host: that
// memory is the app's to map (what the app writes there is in the backing by its submit); when not, the memory is
// the GPU's (GPU_RESOURCE_WRITE_ONLY) and what the GPU writes there stays on the GPU
typedef struct { VHdr h; u32 id, usage, host; u64 size, addr; } VBuffer;
// an image: a GPU_R_RESOURCE texture once bound. vk: its VkFormat; dxgi: the ring's format (0: none)
typedef struct { VHdr h; u32 id, type, vk, dxgi, width, height, depth, layers, mips, samples, usage, flags, tiling; } VImage;
// views: the words of a descriptor (rt/d3d12_cmd.h): an image view's are a shader resource view's of its range, a
// buffer view's those of a typed buffer view
typedef struct { VHdr h; VImage *image; u32 w[8]; u32 aspect, type; } VImageView;
typedef struct { VHdr h; VBuffer *buffer; u32 w[8]; } VBufferView;
typedef struct VCmd VCmd;
typedef struct { VHdr h; VCmd *first; } VPool;
// a command buffer: its words (GPU_L_ ops), and the bytes vkCmdUpdateBuffer gave and the copies of descriptor sets with
// dynamic offsets (guest memory, freed when it resets); st: what it has bound; fix: its indexed draws' vertex buffer
// sizes, known only when it is submitted (vulkan_cmd.c)
typedef struct VState VState;
typedef struct VFix VFix;
struct VCmd { VHdr h; VPool *pool; VCmd *next; u32 *w; u32 n, cap; void **stash; u32 n_stash, cap_stash; VState *st;
  VFix *fix; u32 n_fix, cap_fix; };
// fences, semaphores and events: the back end writes `completed` (GPU_FENCE_VALUE bytes in). A fence is signalled
// once completed >= want; a submission with it signals `next` and makes that the value wanted. A timeline
// semaphore's value is `completed`. An event's state is `status` (VK_EVENT_SET or VK_EVENT_RESET), written by the
// host or by the queue (GPU_L_MEM_WRITE).
typedef struct { VHdr h; u32 timeline, status; u64 next, want; u64 completed; } VSync;
_Static_assert(__builtin_offsetof(VSync, completed) == GPU_FENCE_VALUE, "sync layout");
struct VQueue { VHdr h; u32 id; VDevice *device; VSync *idle; };

// ---- shaders, descriptors, pipelines, passes, queries (vulkan.c makes them; vulkan_cmd.c records with them) ----
enum { VO_SHADER = 0x200, VO_SAMPLER, VO_SET_LAYOUT, VO_PIPE_LAYOUT, VO_DESC_POOL, VO_SET, VO_PIPELINE, VO_RENDER_PASS, VO_FRAMEBUFFER,
  VO_QUERY_POOL, VO_PIPE_CACHE, VO_UPDATE_TEMPLATE, VO_YCBCR, VO_ACCEL };
typedef struct { VHdr h; u32 size; u8 *code; } VShader;        // a SPIR-V module's bytes, as the app gave them
typedef struct { VHdr h; u32 w[8]; } VSampler;                 // its GPU_D_SAMPLER descriptor words
// A descriptor set is guest memory of 32-byte descriptors (rt/d3d12_cmd.h): first the CBV/SRV/UAV table, n_res of them,
// then the sampler table, n_smp. A binding's descriptors are at slot `res` of the first and `smp` of the second (~0:
// none there; a combined image sampler has both); `dyn`: the index of its first dynamic offset. Immutable samplers are
// in the sampler table from the set's allocation on.
typedef struct { u32 binding, type, count, res, smp, dyn; u32 (*immutable)[8]; } VBinding;
typedef struct { VHdr h; u32 refs, n, n_res, n_smp, n_dyn; VBinding *b; } VSetLayout;
// A pipeline layout is a root signature (GPU_R_ROOTSIG): parameter 0 the push constants (root constants at space
// GPU_PUSH_SPACE), then for set s the CBV/SRV/UAV table (parameter 1 + 2s) and the sampler table (2 + 2s)
#define VSETS_MAX 8
typedef struct { VHdr h; u32 root, n_sets, push_words; VSetLayout *sets[VSETS_MAX]; } VPipeLayout;
typedef struct VSet VSet;
typedef struct { VHdr h; VSet *first; } VDescPool;
struct VSet { VHdr h; VSetLayout *layout; VDescPool *pool; VSet *next; u32 *words; };
void vk_write_set(VSet *s, u64 write);           // one VkWriteDescriptorSet of the app's, at guest address `write`, into s
u32 vk_binding_at(VSetLayout *l, u32 binding);   // the index of a binding in the layout's list (l->n: none)
// a render pass: its attachments (`first`: the subpass that uses it first, where a CLEAR load clears it) and subpasses
// (attachment indices; VK_ATTACHMENT_UNUSED: none)
typedef struct { u32 vk, dxgi, samples, load, stencil_load, first; } VAttach;
typedef struct { u32 n_color, color[8], resolve[8], depth; } VSubpass;
typedef struct { VHdr h; u32 n_att, n_sub; VAttach *att; VSubpass *sub; } VRenderPass;
typedef struct { VHdr h; u32 n, width, height, layers; VImageView **views; } VFramebuffer;
// a pipeline: its GPU_R_PSO's id, and what a command buffer says about it when it is bound or draws (bind 0 graphics, 1
// compute; topology GPU_L_TOPOLOGY's; dyn: which states are dynamic, by bit (VkDynamicState); the static viewport,
// scissor, blend constants and stencil reference; strides of its vertex buffers, and which step per instance (inst, by
// bit); nodraw: rasterizer discard)
typedef struct { VHdr h; u32 id, bind, root, n_sets, push_words, topo, nodraw, dyn, n_vb, stride[16], inst, bias_on, stencil_ref, has_vp, has_sc;
  float vp[6], blend[4]; s32 sc[4]; } VPipeline;
// a query pool: a guest buffer of results (u64 each; a GPU_R_RESOURCE buffer for occlusion, which the queue resolves
// into) and after them a u64 for each, nonzero when the result is there
typedef struct { VHdr h; u32 type, count, id; u64 words; } VQueryPool;

// an acceleration structure (vulkan_rays.c): `addr`, where the app put it in its buffer, is the address the back end knows it by
// (GPU_L_RAYS_BUILD). The structure itself is the back end's
typedef struct { VHdr h; u32 type; u64 size, addr; } VAccel;
int vk_can(u32 feature);                       // whether the back end's device has it (GPU_FEATURE_...)
int vk_rays(void);                             // whether the back end's device has ray queries (GPU_FEATURE_RAYS)
u32 *vk_emit(VCmd *cm, u32 op, u32 n);         // room for a list op's n words in a command buffer, zeroed

#define VOBJ(T, kind_, a) ((T *)vk_obj(a, kind_))
void *vk_obj(u64 a, u32 kind);                 // the structure at guest address a if it is of that kind, else 0
// a VkFormat: the ring's DXGI format (0: none), its texel block's side (1, or 4 compressed) and bytes
u32 vk_dxgi(u32 vk, u32 *block, u32 *bytes);
void vk_said_once(const char *what);         // logs "vulkan: <what>" the first time it is given that text
u32 vk_new_id(void);                           // a resource id on the ring, apart from the other front ends'
// what WebGPU lets a texture of a format do without optional features (texture-compression-bc aside: desktop GPUs and
// SwiftShader have it): sampled, filtered, drawn into, blended, depth, storage, a vertex attribute; integer, signed
enum { F_S = 1, F_F = 2, F_R = 4, F_B = 8, F_D = 16, F_U = 32, F_V = 64, F_INT = 128, F_SIGNED = 256 };
u32 vk_format_caps(u32 vk);
void vk_signal_rec(u32 op, VSync *s, u64 value);   // GPU_R_SIGNAL or GPU_R_WAIT on a fence or timeline semaphore
void vk_queue_idle(VQueue *q);                     // returns once the work submitted to q so far has run
// for the surface and swap chain (vulkan_wsi.c): a new structure of a kind (zeroed, its header set) and its end; an
// image bound (its GPU_R_RESOURCE texture made, as vkBindImageMemory makes it)
void *vk_new(u32 kind, size_t size);
void vk_free(void *p);
s32 vk_bind_image(VImage *im, VMemory *m);
// the window's surfaces and swap chains, and VK_EXT_debug_utils' messengers (kinds apart from the enum above's)
enum { VO_SURFACE = 0x100, VO_SWAPCHAIN, VO_MESSENGER };
// rt/windows/dxgi_swapchain.c: a desktop app's frame shown (rt_gpu_present, SW_EXIT_FRAMES, input, the session,
// the frame's time)
void rt_desktop_present(u32 resource, u64 frame, u32 interval);
