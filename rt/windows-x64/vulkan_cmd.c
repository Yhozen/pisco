// SPDX-License-Identifier: GPL-2.0-or-later
// vulkan-1.dll's command pools and buffers (vulkan.h): a command buffer records GPU_L_ words (rt/d3d12_cmd.h), and
// vkQueueSubmit sends them as GPU_R_EXECUTE records between the waits and signals of its semaphores and fence, after a
// GPU_R_SUBMIT that says a submission begins.
// - Copies between buffers are GPU_L_COPY_BUFFER (GPU_L_MEM_COPY on the guest bytes when an offset or the size is not
//   a multiple of 4, which WebGPU's copies need); between buffers and images GPU_L_COPY_TEXTURE with a placed
//   footprint, one array layer each; between images GPU_L_COPY_TEXTURE of subresources.
// - vkCmdFillBuffer is GPU_L_MEM_FILL and vkCmdUpdateBuffer GPU_L_MEM_COPY from a copy of its bytes the command
//   buffer keeps: buffers' bytes are guest memory, which the back end uploads for the work after.
// - A buffer in memory the app cannot map (VBuffer gpu) keeps on the GPU what work wrote to it: its guest bytes are
//   old there. A command that reads them through guest memory, or writes part of a word of them, has them read back
//   first (home()); whole words written there are the back end's to take again (it homes a GPU_L_MEM_ operation's).
// - Clearing an image is clearing a render target or depth view of each level and layer (WebGPU clears in a pass).
// - Barriers are nothing (the back end runs the queue in order); events are a word the queue writes
//   (GPU_L_MEM_WRITE) and waits for (GPU_L_MEM_WAIT).
#include "vulkan.h"

#define RES(v) RET((u64)(s64)(s32)(v))
#define CMD(a) VOBJ(VCmd, VO_CMD, a)

static u32 *emit(VCmd *cm, u32 op, u32 n) {
  if (cm->n + n + 1 > cm->cap) { cm->cap = (cm->n + n + 1) * 2 + 64; cm->w = realloc(cm->w, 4ull * cm->cap); }
  u32 *p = cm->w + cm->n; p[0] = op | n << 16; cm->n += n + 1;
  memset(p + 1, 0, 4ull * n);
  return p + 1;
}
u32 *vk_emit(VCmd *cm, u32 op, u32 n) { return emit(cm, op, n); }
// an indexed draw's vertex buffers to size when it is submitted: the GPU_L_VB's words at `at` (the slots in `slots`)
// and the indices it reads (count of isz bytes from ix) with its vertex offset
struct VFix { u32 at, slots, count, isz; s32 base; u64 ix; };
static VFix *new_fix(VCmd *cm) {
  if (cm->n_fix == cm->cap_fix) { cm->cap_fix = cm->cap_fix * 2 + 16; cm->fix = realloc(cm->fix, sizeof *cm->fix * cm->cap_fix); }
  return &cm->fix[cm->n_fix++];
}
static void state_reset(VCmd *cm);
static void state_unknown(VState *s);
static VState *state(VCmd *cm);
static void cmd_reset(VCmd *cm) {
  cm->n = 0; cm->n_fix = 0; state_reset(cm);
  for (u32 i = 0; i < cm->n_stash; i++) free(cm->stash[i]);
  cm->n_stash = 0;
}
static void cmd_free(VCmd *cm) { cmd_reset(cm); free(cm->w); free(cm->stash); free(cm->st); free(cm->fix); cm->h.magic = 0; free(cm); }

// ---- pools and buffers ----
IMP(vulkan_1, vkCreateCommandPool) { // (device, info, allocator, &pool)
  VPool *p = aligned_alloc(16, sizeof *p); memset(p, 0, sizeof *p); p->h.magic = VMAGIC; p->h.kind = VO_POOL;
  M64(ARG(3)) = (uptr)p; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyCommandPool) {
  VPool *p = VOBJ(VPool, VO_POOL, ARG(1)); if (!p) return;
  for (VCmd *cm = p->first, *n; cm; cm = n) { n = cm->next; cmd_free(cm); }
  p->h.magic = 0; free(p);
}
IMP(vulkan_1, vkResetCommandPool) { VPool *p = VOBJ(VPool, VO_POOL, ARG(1)); if (p) for (VCmd *cm = p->first; cm; cm = cm->next) cmd_reset(cm); RES(VK_SUCCESS); }
IMP(vulkan_1, vkTrimCommandPool) {}
IMP(vulkan_1, vkAllocateCommandBuffers) { // (device, {pool, level, count}, buffers)
  u64 i = ARG(1); VPool *p = VOBJ(VPool, VO_POOL, M64(i + VKO_VkCommandBufferAllocateInfo_commandPool));
  if (!p) { RES(VK_ERROR_OUT_OF_HOST_MEMORY); return; }
  for (u32 k = 0; k < M32(i + VKO_VkCommandBufferAllocateInfo_commandBufferCount); k++) {
    VCmd *cm = aligned_alloc(16, sizeof *cm); memset(cm, 0, sizeof *cm); cm->h.magic = VMAGIC; cm->h.kind = VO_CMD;
    cm->pool = p; cm->next = p->first; p->first = cm;
    M64(ARG(2) + 8ull * k) = (uptr)cm;
  }
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkFreeCommandBuffers) { // (device, pool, count, buffers)
  VPool *p = VOBJ(VPool, VO_POOL, ARG(1)); if (!p) return;
  for (u32 k = 0; k < (u32)ARG(2); k++) {
    VCmd *cm = CMD(M64(ARG(3) + 8ull * k)); if (!cm) continue;
    for (VCmd **pc = &p->first; *pc; pc = &(*pc)->next) if (*pc == cm) { *pc = cm->next; break; }
    cmd_free(cm);
  }
}
IMP(vulkan_1, vkBeginCommandBuffer) { VCmd *cm = CMD(ARG(0)); if (cm) cmd_reset(cm); RES(VK_SUCCESS); }
IMP(vulkan_1, vkEndCommandBuffer) { RES(VK_SUCCESS); }
IMP(vulkan_1, vkResetCommandBuffer) { VCmd *cm = CMD(ARG(0)); if (cm) cmd_reset(cm); RES(VK_SUCCESS); }
// a secondary command buffer's words, in the primary's (its kept bytes stay its own)
IMP(vulkan_1, vkCmdExecuteCommands) { // (cb, count, buffers)
  VCmd *cm = CMD(ARG(0)); if (!cm) return;
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    VCmd *s = CMD(M64(ARG(2) + 8ull * k)); if (!s || !s->n) continue;
    if (cm->n + s->n > cm->cap) { cm->cap = (cm->n + s->n) * 2 + 64; cm->w = realloc(cm->w, 4ull * cm->cap); }
    for (u32 f = 0; f < s->n_fix; f++) { VFix *x = new_fix(cm); *x = s->fix[f]; x->at += cm->n; }
    memcpy(cm->w + cm->n, s->w, 4ull * s->n); cm->n += s->n;
    state_unknown(state(cm));   // (what the secondary bound is the queue's now)
  }
}

// ---- copies ----
static u64 buf_addr(VBuffer *b, u64 off) { return b->addr + off; }
static void mem_copy(VCmd *cm, u64 dst, u64 src, u64 n, u32 query) {
  u32 *p = emit(cm, GPU_L_MEM_COPY, 7); p[6] = query;
  p[0] = (u32)dst; p[1] = (u32)(dst >> 32); p[2] = (u32)src; p[3] = (u32)(src >> 32); p[4] = (u32)n; p[5] = (u32)(n >> 32);
}
// [off, off + n) of a buffer the GPU may hold: its guest bytes made what the GPU has (GPU_L_BUFFER_HOME, keep)
static void home(VCmd *cm, VBuffer *b, u64 off, u64 n) {
  if (b->host || off >= b->size) return;
  if (n > b->size - off) n = b->size - off;
  u32 *p = emit(cm, GPU_L_BUFFER_HOME, 6);
  p[0] = b->id; p[1] = (u32)off; p[2] = (u32)(off >> 32); p[3] = (u32)n; p[4] = (u32)(n >> 32); p[5] = 1;
}
IMP(vulkan_1, vkCmdCopyBuffer) { // (cb, src, dst, count, regions {src offset, dst offset, size})
  VCmd *cm = CMD(ARG(0)); VBuffer *s = VOBJ(VBuffer, VO_BUFFER, ARG(1)), *d = VOBJ(VBuffer, VO_BUFFER, ARG(2));
  if (!cm || !s || !d || !s->id || !d->id) return;
  for (u32 k = 0; k < (u32)ARG(3); k++) {
    u64 r = ARG(4) + (u64)VKS_VkBufferCopy * k;
    u64 so = M64(r + VKO_VkBufferCopy_srcOffset), dof = M64(r + VKO_VkBufferCopy_dstOffset), n = M64(r + VKO_VkBufferCopy_size);
    if ((so | dof | n) & 3) {
      // (the source's bytes, and the destination's words it writes part of)
      home(cm, s, so, n);
      if (dof & 3) home(cm, d, dof & ~3ull, 4);
      if ((dof + n) & 3) home(cm, d, (dof + n) & ~3ull, 4);
      mem_copy(cm, buf_addr(d, dof), buf_addr(s, so), n, 0); continue;
    }
    u32 *p = emit(cm, GPU_L_COPY_BUFFER, 8);
    p[0] = d->id; p[1] = (u32)dof; p[2] = (u32)(dof >> 32); p[3] = s->id; p[4] = (u32)so; p[5] = (u32)(so >> 32); p[6] = (u32)n; p[7] = (u32)(n >> 32);
  }
}
IMP(vulkan_1, vkCmdFillBuffer) { // (cb, buffer, offset, size, value)
  VCmd *cm = CMD(ARG(0)); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(1)); u64 off = ARG(2), n = ARG(3);
  if (!cm || !b || !b->id) return;
  if (n == VK_WHOLE_SIZE) n = (b->size - off) & ~3ull;
  u64 a = buf_addr(b, off); u32 *p = emit(cm, GPU_L_MEM_FILL, 5);
  p[0] = (u32)a; p[1] = (u32)(a >> 32); p[2] = (u32)n; p[3] = (u32)(n >> 32); p[4] = (u32)ARG(4);
}
IMP(vulkan_1, vkCmdUpdateBuffer) { // (cb, buffer, offset, size, data): the bytes as they are now
  VCmd *cm = CMD(ARG(0)); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(1)); u64 n = ARG(3);
  if (!cm || !b || !b->id || !n) return;
  void *keep = malloc(n); memcpy(keep, (void *)GP(ARG(4)), n);
  if (cm->n_stash == cm->cap_stash) { cm->cap_stash = cm->cap_stash * 2 + 8; cm->stash = realloc(cm->stash, sizeof(void *) * cm->cap_stash); }
  cm->stash[cm->n_stash++] = keep;
  mem_copy(cm, buf_addr(b, ARG(2)), (uptr)keep, n, 0);
}
static u32 subresource(VImage *im, u32 mip, u32 layer) { return mip + layer * im->mips; }   // D3D12's numbering
// a placed footprint: buffer id, type 1, (subresource), offset lo hi, format, width, height, depth, row pitch
static void footprint(u32 *p, VBuffer *b, u64 off, u32 dxgi, u32 w, u32 h, u32 d, u32 pitch) {
  p[0] = b->id; p[1] = 1; p[3] = (u32)off; p[4] = (u32)(off >> 32); p[5] = dxgi; p[6] = w; p[7] = h; p[8] = d; p[9] = pitch;
}
// a buffer <-> image copy (VkBufferImageCopy): one GPU_L_COPY_TEXTURE for each layer
static void buffer_image(VCmd *cm, VBuffer *b, VImage *im, u64 r, int to_image) {
  u64 sub = r + VKO_VkBufferImageCopy_imageSubresource, o = r + VKO_VkBufferImageCopy_imageOffset, e = r + VKO_VkBufferImageCopy_imageExtent;
  u32 x = M32(o + VKO_VkOffset3D_x), y = M32(o + VKO_VkOffset3D_y), z = M32(o + VKO_VkOffset3D_z);
  u32 w = M32(e + VKO_VkExtent3D_width), h = M32(e + VKO_VkExtent3D_height), d = M32(e + VKO_VkExtent3D_depth);
  u32 row = M32(r + VKO_VkBufferImageCopy_bufferRowLength), rows = M32(r + VKO_VkBufferImageCopy_bufferImageHeight);
  if (!row) row = w; if (!rows) rows = h;
  u32 block, bytes; vk_dxgi(im->vk, &block, &bytes);
  u32 pitch = (row + block - 1) / block * bytes; u64 slice = (u64)pitch * ((rows + block - 1) / block) * d;
  u32 mip = M32(sub + VKO_VkImageSubresourceLayers_mipLevel), first = M32(sub + VKO_VkImageSubresourceLayers_baseArrayLayer), n = M32(sub + VKO_VkImageSubresourceLayers_layerCount);
  if (n == VK_REMAINING_ARRAY_LAYERS) n = im->layers - first;
  int is3 = im->type == VK_IMAGE_TYPE_3D;
  if (pitch % 256 && rt_trace) rt_log("vulkan: a copy with rows of %u bytes (WebGPU's copies take multiples of 256)", pitch);
  // rows the back end cannot copy on the GPU go through the buffer's guest bytes (web/gpu/backend.js bufferToTexture,
  // textureToBuffer: rows of 256, else an offset, pitch and row of multiples of 4): there they are made the GPU's
  // first (an image's rows into a buffer leave the bytes between them as they were)
  u64 at = M64(r + VKO_VkBufferImageCopy_bufferOffset), row_bytes = (u64)(w + block - 1) / block * bytes;
  if (pitch % 256 && (at | pitch | row_bytes) & 3) home(cm, b, at, slice * n);
  for (u32 l = 0; l < n; l++) {
    u32 *p = emit(cm, GPU_L_COPY_TEXTURE, 30); u64 off = M64(r + VKO_VkBufferImageCopy_bufferOffset) + slice * l;
    u32 *img = to_image ? p : p + 13, *buf = to_image ? p + 13 : p;
    img[0] = im->id; img[1] = 0; img[2] = subresource(im, mip, is3 ? 0 : first + l);
    footprint(buf, b, off, im->dxgi, row, rows, d, pitch);
    if (to_image) { p[10] = x; p[11] = y; p[12] = is3 ? z : 0; p[23] = 1; p[24] = 0; p[25] = 0; p[26] = 0; p[27] = w; p[28] = h; p[29] = d; }
    else { p[23] = 1; p[24] = x; p[25] = y; p[26] = is3 ? z : 0; p[27] = x + w; p[28] = y + h; p[29] = (is3 ? z : 0) + d; }
  }
}
IMP(vulkan_1, vkCmdCopyBufferToImage) { // (cb, buffer, image, layout, count, regions)
  VCmd *cm = CMD(ARG(0)); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(1)); VImage *im = VOBJ(VImage, VO_IMAGE, ARG(2));
  if (!cm || !b || !im || !b->id || !im->id) return;
  for (u32 k = 0; k < (u32)ARG(4); k++) buffer_image(cm, b, im, ARG(5) + (u64)VKS_VkBufferImageCopy * k, 1);
}
IMP(vulkan_1, vkCmdCopyImageToBuffer) { // (cb, image, layout, buffer, count, regions)
  VCmd *cm = CMD(ARG(0)); VImage *im = VOBJ(VImage, VO_IMAGE, ARG(1)); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(3));
  if (!cm || !b || !im || !b->id || !im->id) return;
  for (u32 k = 0; k < (u32)ARG(4); k++) buffer_image(cm, b, im, ARG(5) + (u64)VKS_VkBufferImageCopy * k, 0);
}
IMP(vulkan_1, vkCmdCopyImage) { // (cb, src, layout, dst, layout, count, regions {src sub, src offset, dst sub, dst offset, extent})
  VCmd *cm = CMD(ARG(0)); VImage *s = VOBJ(VImage, VO_IMAGE, ARG(1)), *d = VOBJ(VImage, VO_IMAGE, ARG(3));
  if (!cm || !s || !d || !s->id || !d->id) return;
  for (u32 k = 0; k < (u32)ARG(5); k++) {
    u64 r = ARG(6) + (u64)VKS_VkImageCopy * k, ss = r + VKO_VkImageCopy_srcSubresource, ds = r + VKO_VkImageCopy_dstSubresource;
    u64 so = r + VKO_VkImageCopy_srcOffset, dof = r + VKO_VkImageCopy_dstOffset, e = r + VKO_VkImageCopy_extent;
    int s3 = s->type == VK_IMAGE_TYPE_3D, d3 = d->type == VK_IMAGE_TYPE_3D;
    u32 sl = M32(ss + VKO_VkImageSubresourceLayers_baseArrayLayer), dl = M32(ds + VKO_VkImageSubresourceLayers_baseArrayLayer);
    // (the layers: the 2D side's count. Between a 2D array and a 3D image, VK_KHR_maintenance1's rule (core in 1.1):
    // layer l is depth slice z + l, and the extent's depth is the layer count; 3D to 3D is one box of that depth)
    u32 n = s3 ? (d3 ? 1 : M32(ds + VKO_VkImageSubresourceLayers_layerCount)) : M32(ss + VKO_VkImageSubresourceLayers_layerCount);
    if (n == VK_REMAINING_ARRAY_LAYERS) n = s3 ? d->layers - dl : s->layers - sl;
    u32 sx = M32(so + VKO_VkOffset3D_x), sy = M32(so + VKO_VkOffset3D_y), sz = s3 ? M32(so + VKO_VkOffset3D_z) : 0, dz = d3 ? M32(dof + VKO_VkOffset3D_z) : 0;
    u32 w = M32(e + VKO_VkExtent3D_width), h = M32(e + VKO_VkExtent3D_height), dd = s3 && d3 ? M32(e + VKO_VkExtent3D_depth) : 1;
    for (u32 l = 0; l < n; l++) {
      u32 *p = emit(cm, GPU_L_COPY_TEXTURE, 30);
      p[0] = d->id; p[2] = subresource(d, M32(ds + VKO_VkImageSubresourceLayers_mipLevel), d3 ? 0 : dl + l);
      p[10] = M32(dof + VKO_VkOffset3D_x); p[11] = M32(dof + VKO_VkOffset3D_y); p[12] = d3 ? dz + l : 0;
      p[13] = s->id; p[15] = subresource(s, M32(ss + VKO_VkImageSubresourceLayers_mipLevel), s3 ? 0 : sl + l);
      p[23] = 1; p[24] = sx; p[25] = sy; p[26] = s3 ? sz + l : 0; p[27] = sx + w; p[28] = sy + h; p[29] = (s3 ? sz + l : 0) + dd;
    }
  }
}

// ---- clears: a render target (or depth) view of each level and layer, cleared ----
// the levels and layers of a VkImageSubresourceRange
static void range_of(VImage *im, u64 r, u32 *mip, u32 *mips, u32 *layer, u32 *layers) {
  *mip = M32(r + VKO_VkImageSubresourceRange_baseMipLevel); *mips = M32(r + VKO_VkImageSubresourceRange_levelCount);
  *layer = M32(r + VKO_VkImageSubresourceRange_baseArrayLayer); *layers = M32(r + VKO_VkImageSubresourceRange_layerCount);
  if (*mips == VK_REMAINING_MIP_LEVELS) *mips = im->mips - *mip;
  if (*layers == VK_REMAINING_ARRAY_LAYERS) *layers = im->layers - *layer;
}
// a view's words: kind, resource id, format, dimension, mip, 1, slice (a 3D texture's depth slice), 1
static void view_words(u32 *p, u32 kind, VImage *im, u32 mip, u32 slice) {
  p[0] = kind; p[1] = im->id; p[2] = im->dxgi; p[3] = im->type == VK_IMAGE_TYPE_3D ? 8 : 4; p[4] = mip; p[5] = 1; p[6] = slice; p[7] = 1;
}
IMP(vulkan_1, vkCmdClearColorImage) { // (cb, image, layout, colour, count, ranges)
  VCmd *cm = CMD(ARG(0)); VImage *im = VOBJ(VImage, VO_IMAGE, ARG(1));
  if (!cm || !im || !im->id) return;
  u32 caps = vk_format_caps(im->vk); float rgba[4];
  if (!(caps & F_R)) { static int told; if (!told++) rt_log("vulkan: vkCmdClearColorImage on format %u, which WebGPU does not draw into: not cleared", im->vk); return; }
  for (int i = 0; i < 4; i++) {   // WebGPU's clear value is a number: an integer format's as one
    u32 v = M32(ARG(3) + 4 * i);
    if (!(caps & F_INT)) memcpy(&rgba[i], &v, 4); else rgba[i] = caps & F_SIGNED ? (float)(s32)v : (float)v;
  }
  for (u32 k = 0; k < (u32)ARG(4); k++) {
    u32 mip, mips, layer, layers; range_of(im, ARG(5) + (u64)VKS_VkImageSubresourceRange * k, &mip, &mips, &layer, &layers);
    for (u32 m = mip; m < mip + mips; m++) {
      u32 first = layer, n = layers;
      if (im->type == VK_IMAGE_TYPE_3D) { first = 0; n = im->depth >> m ? im->depth >> m : 1; }
      for (u32 l = first; l < first + n; l++) { u32 *p = emit(cm, GPU_L_CLEAR_RTV, 12); view_words(p, GPU_D_RTV, im, m, l); memcpy(p + 8, rgba, 16); }
    }
  }
}
IMP(vulkan_1, vkCmdClearDepthStencilImage) { // (cb, image, layout, {depth, stencil}, count, ranges)
  VCmd *cm = CMD(ARG(0)); VImage *im = VOBJ(VImage, VO_IMAGE, ARG(1));
  if (!cm || !im || !im->id) return;
  u64 v = ARG(3);
  for (u32 k = 0; k < (u32)ARG(4); k++) {
    u64 r = ARG(5) + (u64)VKS_VkImageSubresourceRange * k; u32 aspect = M32(r + VKO_VkImageSubresourceRange_aspectMask);
    u32 flags = (aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? 1 : 0) | (aspect & VK_IMAGE_ASPECT_STENCIL_BIT ? 2 : 0);   // D3D12_CLEAR_FLAGS
    u32 mip, mips, layer, layers; range_of(im, r, &mip, &mips, &layer, &layers);
    for (u32 m = mip; m < mip + mips; m++) for (u32 l = layer; l < layer + layers; l++) {
      u32 *p = emit(cm, GPU_L_CLEAR_DSV, 11); view_words(p, GPU_D_DSV, im, m, l);
      p[8] = flags; p[9] = M32(v + VKO_VkClearDepthStencilValue_depth); p[10] = M32(v + VKO_VkClearDepthStencilValue_stencil) & 0xFF;
    }
  }
}

// ---- barriers and events ----
IMP(vulkan_1, vkCmdPipelineBarrier) {}
IMP(vulkan_1, vkCmdPipelineBarrier2) {}
static void event_write(VCmd *cm, u64 ev, u32 status) {
  VSync *e = VOBJ(VSync, VO_EVENT, ev); if (!cm || !e) return;
  u64 a = (uptr)&e->status; u32 *p = emit(cm, GPU_L_MEM_WRITE, 6);
  p[0] = (u32)a; p[1] = (u32)(a >> 32); p[2] = status; p[3] = 0; p[4] = 4; p[5] = 0;
}
// later work waits until each event is set (by the host, or by work before)
static void event_waits(VCmd *cm, u32 n, u64 events) {
  for (u32 k = 0; cm && k < n; k++) {
    VSync *e = VOBJ(VSync, VO_EVENT, M64(events + 8ull * k)); if (!e) continue;
    u64 a = (uptr)&e->status; u32 *p = emit(cm, GPU_L_MEM_WAIT, 8);
    p[0] = (u32)a; p[1] = (u32)(a >> 32); p[2] = 3 /* D3D12_COMPARISON_FUNC_EQUAL */; p[3] = VK_EVENT_SET; p[4] = 0; p[5] = ~0u; p[6] = 0; p[7] = 4;
  }
}
IMP(vulkan_1, vkCmdSetEvent) { event_write(CMD(ARG(0)), ARG(1), VK_EVENT_SET); }
IMP(vulkan_1, vkCmdResetEvent) { event_write(CMD(ARG(0)), ARG(1), VK_EVENT_RESET); }
IMP(vulkan_1, vkCmdSetEvent2) { event_write(CMD(ARG(0)), ARG(1), VK_EVENT_SET); }
IMP(vulkan_1, vkCmdResetEvent2) { event_write(CMD(ARG(0)), ARG(1), VK_EVENT_RESET); }
IMP(vulkan_1, vkCmdWaitEvents) { event_waits(CMD(ARG(0)), (u32)ARG(1), ARG(2)); }
IMP(vulkan_1, vkCmdWaitEvents2) { event_waits(CMD(ARG(0)), (u32)ARG(1), ARG(2)); }

// ---- submission ----
static void fix_sizes(u32 *w, const VFix *f);
// a command buffer's words as GPU_R_EXECUTE records of at most 4 MiB each, cut between commands; its indexed draws'
// vertex buffer sizes from the indices as they are now (in the record: the command buffer's words keep the whole
// sizes, for a submit of it again)
static void execute(VQueue *q, VCmd *cm) {
  u32 f = 0;
  for (u32 at = 0; at < cm->n;) {
    u32 end = at;
    while (end < cm->n && (end == at || end - at + 1 + (cm->w[end] >> 16) <= (1u << 20))) end += 1 + (cm->w[end] >> 16);
    u8 *p = rt_gpu_rec_begin(GPU_R_EXECUTE, 4 + 4 * (end - at));
    *(u32 *)p = q->id; memcpy(p + 4, cm->w + at, 4ull * (end - at));
    for (; f < cm->n_fix && cm->fix[f].at < end; f++) fix_sizes((u32 *)(p + 4) + (cm->fix[f].at - at), &cm->fix[f]);
    rt_gpu_rec_end();
    at = end;
  }
}
// a timeline semaphore's wait or signal (a binary one's is nothing: one queue, in order)
static void semaphore(u32 op, u64 handle, u64 value) {
  VSync *s = VOBJ(VSync, VO_SEMAPHORE, handle);
  if (s && s->timeline) vk_signal_rec(op, s, value);
}
static void fence_signal(u64 handle) {
  VSync *f = VOBJ(VSync, VO_FENCE, handle); if (!f) return;
  f->want = f->next++;
  vk_signal_rec(GPU_R_SIGNAL, f, f->want);
}
IMP(vulkan_1, vkQueueSubmit) { // (queue, count, submits, fence)
  VQueue *q = VOBJ(VQueue, VO_QUEUE, ARG(0)); if (!q) { RES(VK_ERROR_DEVICE_LOST); return; }
  rt_gpu_open();
  { u8 *p = rt_gpu_rec_begin(GPU_R_SUBMIT, 4); *(u32 *)p = q->id; rt_gpu_rec_end(); }
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    u64 s = ARG(2) + (u64)VKS_VkSubmitInfo * k, t = 0;
    for (u64 p = M64(s + VKO_VkSubmitInfo_pNext); p; p = M64(p + VKO_VkBaseInStructure_pNext)) if (M32(p) == VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO) t = p;
    u64 waits = t ? M64(t + VKO_VkTimelineSemaphoreSubmitInfo_pWaitSemaphoreValues) : 0, signals = t ? M64(t + VKO_VkTimelineSemaphoreSubmitInfo_pSignalSemaphoreValues) : 0;
    for (u32 i = 0; i < M32(s + VKO_VkSubmitInfo_waitSemaphoreCount); i++) semaphore(GPU_R_WAIT, M64(M64(s + VKO_VkSubmitInfo_pWaitSemaphores) + 8ull * i), waits ? M64(waits + 8ull * i) : 0);
    for (u32 i = 0; i < M32(s + VKO_VkSubmitInfo_commandBufferCount); i++) { VCmd *cm = CMD(M64(M64(s + VKO_VkSubmitInfo_pCommandBuffers) + 8ull * i)); if (cm) execute(q, cm); }
    for (u32 i = 0; i < M32(s + VKO_VkSubmitInfo_signalSemaphoreCount); i++) semaphore(GPU_R_SIGNAL, M64(M64(s + VKO_VkSubmitInfo_pSignalSemaphores) + 8ull * i), signals ? M64(signals + 8ull * i) : 0);
  }
  fence_signal(ARG(3));
  __atomic_fetch_add(&rt_gpu_ring[GPU_H_SUBMITTED], 1, __ATOMIC_RELAXED);
  RES(VK_SUCCESS);
}
// The queue has no sparse binding (VK_QUEUE_SPARSE_BINDING_BIT is not in its flags): a bind's waits and signals only
IMP(vulkan_1, vkQueueBindSparse) { // (queue, count, infos, fence)
  VQueue *q = VOBJ(VQueue, VO_QUEUE, ARG(0)); if (!q) { RES(VK_ERROR_DEVICE_LOST); return; }
  rt_gpu_open();
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    u64 s = ARG(2) + (u64)VKS_VkBindSparseInfo * k, t = 0;
    for (u64 p = M64(s + VKO_VkBindSparseInfo_pNext); p; p = M64(p + VKO_VkBaseInStructure_pNext)) if (M32(p) == VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO) t = p;
    u64 waits = t ? M64(t + VKO_VkTimelineSemaphoreSubmitInfo_pWaitSemaphoreValues) : 0, signals = t ? M64(t + VKO_VkTimelineSemaphoreSubmitInfo_pSignalSemaphoreValues) : 0;
    for (u32 i = 0; i < M32(s + VKO_VkBindSparseInfo_waitSemaphoreCount); i++) semaphore(GPU_R_WAIT, M64(M64(s + VKO_VkBindSparseInfo_pWaitSemaphores) + 8ull * i), waits ? M64(waits + 8ull * i) : 0);
    for (u32 i = 0; i < M32(s + VKO_VkBindSparseInfo_signalSemaphoreCount); i++) semaphore(GPU_R_SIGNAL, M64(M64(s + VKO_VkBindSparseInfo_pSignalSemaphores) + 8ull * i), signals ? M64(signals + 8ull * i) : 0);
  }
  fence_signal(ARG(3));
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkQueueSubmit2) { // (queue, count, submits, fence)
  VQueue *q = VOBJ(VQueue, VO_QUEUE, ARG(0)); if (!q) { RES(VK_ERROR_DEVICE_LOST); return; }
  rt_gpu_open();
  { u8 *p = rt_gpu_rec_begin(GPU_R_SUBMIT, 4); *(u32 *)p = q->id; rt_gpu_rec_end(); }
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    u64 s = ARG(2) + (u64)VKS_VkSubmitInfo2 * k;
    for (u32 i = 0; i < M32(s + VKO_VkSubmitInfo2_waitSemaphoreInfoCount); i++) {
      u64 w = M64(s + VKO_VkSubmitInfo2_pWaitSemaphoreInfos) + (u64)VKS_VkSemaphoreSubmitInfo * i;
      semaphore(GPU_R_WAIT, M64(w + VKO_VkSemaphoreSubmitInfo_semaphore), M64(w + VKO_VkSemaphoreSubmitInfo_value));
    }
    for (u32 i = 0; i < M32(s + VKO_VkSubmitInfo2_commandBufferInfoCount); i++) {
      VCmd *cm = CMD(M64(M64(s + VKO_VkSubmitInfo2_pCommandBufferInfos) + (u64)VKS_VkCommandBufferSubmitInfo * i + VKO_VkCommandBufferSubmitInfo_commandBuffer));
      if (cm) execute(q, cm);
    }
    for (u32 i = 0; i < M32(s + VKO_VkSubmitInfo2_signalSemaphoreInfoCount); i++) {
      u64 w = M64(s + VKO_VkSubmitInfo2_pSignalSemaphoreInfos) + (u64)VKS_VkSemaphoreSubmitInfo * i;
      semaphore(GPU_R_SIGNAL, M64(w + VKO_VkSemaphoreSubmitInfo_semaphore), M64(w + VKO_VkSemaphoreSubmitInfo_value));
    }
  }
  fence_signal(ARG(3));
  __atomic_fetch_add(&rt_gpu_ring[GPU_H_SUBMITTED], 1, __ATOMIC_RELAXED);
  RES(VK_SUCCESS);
}

// ---- what a command buffer has bound ----
// Vulkan's binds are said to the queue when a draw or dispatch needs them (prepare()): the pipeline state, the root
// signature and tables of its bind point, the push constants, the topology and the vertex buffers with the
// pipeline's strides (WebGPU's vertex layout is the pipeline's; GPU_L_VB carries the stride). The words then say
// only what changed since the last draw. A secondary command buffer's words leave all of it unknown.
// The vertex and index buffers are said with the bytes a direct draw reads from the bound offset, not all the rest of
// the buffer: the back end uploads what a draw's buffers cover (vkQuake binds 256 KiB and 1 MiB buffers of which a
// frame's draws read tens of KiB). A draw's index range is its first index and count. Its vertex range is its first
// vertex and count, or for an indexed draw the largest index it reads plus its vertex offset: the indices are read
// when the command buffer is submitted (by then the app has written them), from a buffer in memory the app maps that
// no copy or shader writes. A slot that steps per instance: its first instance and count. Otherwise (an indirect
// draw, indices the GPU may have written, a stride of 0) all of it. The sizes said only grow while a buffer stays
// bound (each range starts at the bound offset, so the larger covers the smaller); vb_said, ib_said: the sizes said
// (0: say it again).
struct VState {
  VPipeline *pipe[2];
  u32 sent_pso, sent_root[2], sent_topo, bound[2], dirty[2], push_dirty;
  u64 res[2][VSETS_MAX], smp[2][VSETS_MAX]; VSetLayout *pushed[2][VSETS_MAX];   // (pushed: the layout of the descriptors pushed there, 0: a set is bound)
  u32 push[64];
  u64 vb[16], vb_size[16]; u32 n_vb, vb_dirty, vb_stride[16], vb_sent, vb_said[16];
  u64 ib, ib_size; u32 ib_format, ib_scan, ib_said, ib_dirty;   // ib_scan: its bytes are the app's to read (above)
  float bias[3], bias_sent[3];
  VRenderPass *rp; VFramebuffer *fb; u32 subpass; u8 clears[16][16];
};
static VState *state(VCmd *cm) { if (!cm->st) cm->st = calloc(1, sizeof *cm->st); return cm->st; }
static void state_reset(VCmd *cm) { if (cm->st) memset(cm->st, 0, sizeof *cm->st); }
static void state_unknown(VState *s) {   // (after words another command buffer recorded)
  s->sent_pso = s->sent_root[0] = s->sent_root[1] = s->sent_topo = 0; s->dirty[0] = s->dirty[1] = ~0u; s->push_dirty = 3; s->vb_dirty = 1; s->ib_dirty = 1;
  s->bias_sent[0] = s->bias_sent[1] = s->bias_sent[2] = -1.0f / 0.0f;
}
static void *keep_bytes(VCmd *cm, size_t n, size_t align) {   // guest memory the command buffer keeps until it resets
  void *p = aligned_alloc(align, (n + align - 1) & ~(align - 1));
  if (cm->n_stash == cm->cap_stash) { cm->cap_stash = cm->cap_stash * 2 + 8; cm->stash = realloc(cm->stash, sizeof(void *) * cm->cap_stash); }
  cm->stash[cm->n_stash++] = p;
  return p;
}
void vk_said_once(const char *what) { static const char *said[32]; static u32 n; for (u32 i = 0; i < n; i++) if (said[i] == what) return; if (n < 32) said[n++] = what; rt_log("vulkan: %s", what); }

IMP(vulkan_1, vkCmdBindPipeline) { // (cb, bind point, pipeline): its static viewport, scissor, blend constants and stencil reference
  VCmd *cm = CMD(ARG(0)); VPipeline *p = VOBJ(VPipeline, VO_PIPELINE, ARG(2)); u32 bp = (u32)ARG(1);
  if (!cm || !p || bp > 1) return;
  VState *s = state(cm); s->pipe[bp] = p;
  if (bp) return;
  if (p->has_vp) { u32 *w = emit(cm, GPU_L_VIEWPORTS, 7); w[0] = 1; memcpy(w + 1, p->vp, 24); }
  if (p->has_sc) { u32 *w = emit(cm, GPU_L_SCISSORS, 5); w[0] = 1; memcpy(w + 1, p->sc, 16); }
  if (!(p->dyn & 1u << VK_DYNAMIC_STATE_BLEND_CONSTANTS)) memcpy(emit(cm, GPU_L_BLEND_FACTOR, 4), p->blend, 16);
  if (!(p->dyn & 1u << VK_DYNAMIC_STATE_STENCIL_REFERENCE)) emit(cm, GPU_L_STENCIL_REF, 1)[0] = p->stencil_ref;
}
IMP(vulkan_1, vkCmdBindDescriptorSets) { // (cb, bind point, layout, first set, count, sets, dynamic offset count, offsets)
  VCmd *cm = CMD(ARG(0)); u32 bp = (u32)ARG(1), first = (u32)ARG(3), n = (u32)ARG(4), di = 0; u64 dyn = ARG(7);
  if (!cm || bp > 1) return;
  VState *s = state(cm);
  for (u32 k = 0; k < n && first + k < VSETS_MAX; k++) {
    VSet *set = VOBJ(VSet, VO_SET, M64(ARG(5) + 8ull * k)); if (!set) continue;
    VSetLayout *l = set->layout; u32 si = first + k;
    u64 res = (uptr)set->words;
    if (l->n_dyn) {
      // a copy of its CBV/SRV/UAV table with the offsets added to the dynamic buffers' views
      u32 *w = keep_bytes(cm, 32ull * (l->n_res ? l->n_res : 1), 32); memcpy(w, set->words, 32ull * l->n_res);
      for (u32 b = 0; b < l->n; b++) {
        if (l->b[b].dyn == ~0u) continue;
        for (u32 e = 0; e < l->b[b].count; e++) {
          u32 *d = w + 8 * (l->b[b].res + e), off = di < (u32)ARG(6) ? M32(dyn + 4ull * di) : 0; di++;
          if (d[0] == GPU_D_CBV) { u64 va = ((u64)d[3] << 32 | d[2]) + off; d[2] = (u32)va; d[3] = (u32)(va >> 32); }
          else if (d[0] == GPU_D_UAV && d[3] == 1) d[4] += off / (d[6] ? d[6] : 4);
        }
      }
      res = (uptr)w;
    }
    s->res[bp][si] = res; s->smp[bp][si] = (uptr)set->words + 32ull * l->n_res; s->pushed[bp][si] = 0;
    s->bound[bp] |= 1u << si; s->dirty[bp] |= 1u << si;
  }
}
IMP(vulkan_1, vkCmdPushDescriptorSetKHR) { // (cb, bind point, layout, set, write count, writes): a set of the command buffer's own
  VCmd *cm = CMD(ARG(0)); VPipeLayout *pl = VOBJ(VPipeLayout, VO_PIPE_LAYOUT, ARG(2)); u32 bp = (u32)ARG(1), si = (u32)ARG(3);
  if (!cm || bp > 1 || !pl || si >= pl->n_sets || !pl->sets[si]) return;
  // (the descriptors pushed before stay: a copy of them, as the draws before read theirs when they run)
  VState *s = state(cm); VSetLayout *l = pl->sets[si]; u64 bytes = 32ull * (l->n_res + l->n_smp); u32 *w = keep_bytes(cm, bytes ? bytes : 32, 32);
  if (s->pushed[bp][si] == l) memcpy(w, (void *)(uptr)s->res[bp][si], bytes);
  else { memset(w, 0, bytes); for (u32 b = 0; b < l->n; b++) if (l->b[b].immutable) memcpy(w + 8 * (l->n_res + l->b[b].smp), l->b[b].immutable, 32ull * l->b[b].count); }
  VSet set = {.layout = l, .words = w}; for (u32 k = 0; k < (u32)ARG(4); k++) vk_write_set(&set, ARG(5) + (u64)VKS_VkWriteDescriptorSet * k);
  s->res[bp][si] = (uptr)w; s->smp[bp][si] = (uptr)w + 32ull * l->n_res; s->pushed[bp][si] = l; s->bound[bp] |= 1u << si; s->dirty[bp] |= 1u << si;
}
IMP(vulkan_1, vkCmdPushConstants) { // (cb, layout, stages, offset, size, values)
  VCmd *cm = CMD(ARG(0)); u32 off = (u32)ARG(3), n = (u32)ARG(4);
  if (!cm || off + n > sizeof cm->st->push) return;
  VState *s = state(cm); memcpy((u8 *)s->push + off, (void *)GP(ARG(5)), n); s->push_dirty = 3;
}
IMP(vulkan_1, vkCmdBindVertexBuffers) { // (cb, first, count, buffers, offsets)
  VCmd *cm = CMD(ARG(0)); if (!cm) return;
  VState *s = state(cm);
  for (u32 k = 0; k < (u32)ARG(2); k++) {
    u32 slot = (u32)ARG(1) + k; if (slot >= 16) break;
    VBuffer *b = VOBJ(VBuffer, VO_BUFFER, M64(ARG(3) + 8ull * k)); u64 off = M64(ARG(4) + 8ull * k);
    s->vb[slot] = b && b->id ? b->addr + off : 0; s->vb_size[slot] = b && b->id && b->size > off ? b->size - off : 0;
    if (slot + 1 > s->n_vb) s->n_vb = slot + 1;
  }
  s->vb_dirty = 1;
}
IMP(vulkan_1, vkCmdBindIndexBuffer) { // (cb, buffer, offset, type): said at the next indexed draw
  VCmd *cm = CMD(ARG(0)); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(1)); u64 off = ARG(2); u32 type = (u32)ARG(3);
  if (!cm) return;
  if (type != VK_INDEX_TYPE_UINT16 && type != VK_INDEX_TYPE_UINT32) { vk_said_once("an index buffer of 8-bit indices, which the device does not have"); return; }
  VState *s = state(cm);
  s->ib = b && b->id ? b->addr + off : 0; s->ib_size = s->ib && b->size > off ? b->size - off : 0;
  s->ib_format = type == VK_INDEX_TYPE_UINT16 ? 57 : 42; s->ib_dirty = 1;
  // (a buffer the queue's work can write, by a copy or a shader, may get its indices after the submit's scan)
  s->ib_scan = b && b->host && !(b->usage & (VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT));
}
IMP(vulkan_1, vkCmdSetViewport) { // (cb, first, count, viewports): the first one (the device has one)
  VCmd *cm = CMD(ARG(0)); if (!cm || ARG(1) || !ARG(2)) return;
  u32 *w = emit(cm, GPU_L_VIEWPORTS, 7); w[0] = 1; memcpy(w + 1, (void *)GP(ARG(3)), 24);
}
IMP(vulkan_1, vkCmdSetScissor) { // (cb, first, count, rectangles {x, y, width, height}) -> left, top, right, bottom
  VCmd *cm = CMD(ARG(0)); if (!cm || ARG(1) || !ARG(2)) return;
  u64 r = ARG(3); s32 x = (s32)M32(r), y = (s32)M32(r + 4);
  u32 *w = emit(cm, GPU_L_SCISSORS, 5); w[0] = 1; w[1] = (u32)x; w[2] = (u32)y; w[3] = (u32)(x + (s32)M32(r + 8)); w[4] = (u32)(y + (s32)M32(r + 12));
}
IMP(vulkan_1, vkCmdSetDepthBias) { VCmd *cm = CMD(ARG(0)); if (!cm) return; VState *s = state(cm); s->bias[0] = FA(1); s->bias[1] = FA(2); s->bias[2] = FA(3); } // (cb, constant, clamp, slope)
IMP(vulkan_1, vkCmdSetBlendConstants) { VCmd *cm = CMD(ARG(0)); if (cm) memcpy(emit(cm, GPU_L_BLEND_FACTOR, 4), (void *)GP(ARG(1)), 16); }
IMP(vulkan_1, vkCmdSetStencilReference) { VCmd *cm = CMD(ARG(0)); if (cm && (ARG(1) & VK_STENCIL_FACE_FRONT_BIT)) emit(cm, GPU_L_STENCIL_REF, 1)[0] = (u32)ARG(2); } // (cb, faces, reference)
IMP(vulkan_1, vkCmdSetLineWidth) {}   // (WebGPU's lines are 1 wide; the device's lineWidthRange is 1 to 1)
IMP(vulkan_1, vkCmdSetDeviceMask) {}   // (one device in the group: the mask is 1)
IMP(vulkan_1, vkCmdSetDepthBounds) { vk_said_once("vkCmdSetDepthBounds: the device has no depth bounds test"); }
IMP(vulkan_1, vkCmdSetStencilCompareMask) { vk_said_once("dynamic stencil masks: the pipeline's are used"); }
IMP(vulkan_1, vkCmdSetStencilWriteMask) { vk_said_once("dynamic stencil masks: the pipeline's are used"); }

// the binds a draw (bind point 0) or a dispatch (1) needs said: 0 when it cannot run
static int prepare(VCmd *cm, u32 bp) {
  VState *s = state(cm); VPipeline *p = s->pipe[bp];
  if (!p) { vk_said_once(bp ? "a dispatch without a compute pipeline: skipped" : "a draw without a graphics pipeline: skipped"); return 0; }
  if (!bp && (p->nodraw || !p->topo)) return 0;
  if (s->sent_pso != p->id) { emit(cm, GPU_L_PSO, 1)[0] = p->id; s->sent_pso = p->id; }
  if (s->sent_root[bp] != p->root) {
    u32 *w = emit(cm, GPU_L_ROOTSIG, 2); w[0] = bp; w[1] = p->root;
    s->sent_root[bp] = p->root; s->dirty[bp] = ~0u; s->push_dirty |= 1u << bp;
  }
  for (u32 si = 0; si < p->n_sets; si++) {
    if (!(s->dirty[bp] & s->bound[bp] & 1u << si)) continue;
    u32 *w = emit(cm, GPU_L_TABLE, 4); w[0] = bp; w[1] = 1 + 2 * si; w[2] = (u32)s->res[bp][si]; w[3] = (u32)(s->res[bp][si] >> 32);
    w = emit(cm, GPU_L_TABLE, 4); w[0] = bp; w[1] = 2 + 2 * si; w[2] = (u32)s->smp[bp][si]; w[3] = (u32)(s->smp[bp][si] >> 32);
    s->dirty[bp] &= ~(1u << si);
  }
  if ((s->push_dirty & 1u << bp) && p->push_words) {
    u32 n = p->push_words > 64 ? 64 : p->push_words, *w = emit(cm, GPU_L_CONSTANTS, 4 + n);
    w[0] = bp; w[1] = 0; w[2] = 0; w[3] = n; memcpy(w + 4, s->push, 4ull * n);
    s->push_dirty &= ~(1u << bp);
  }
  if (bp) return 1;
  if (s->sent_topo != p->topo) { emit(cm, GPU_L_TOPOLOGY, 1)[0] = p->topo; s->sent_topo = p->topo; }
  // a dynamic depth bias (the pipeline's own is in its state; GPU_L_DEPTH_BIAS's zeros give it back)
  float want[3] = {0, 0, 0};
  if (p->bias_on && (p->dyn & 1u << VK_DYNAMIC_STATE_DEPTH_BIAS)) memcpy(want, s->bias, 12);
  if (memcmp(want, s->bias_sent, 12)) { memcpy(emit(cm, GPU_L_DEPTH_BIAS, 3), want, 12); memcpy(s->bias_sent, want, 12); }
  return 1;
}
static void fix_sizes(u32 *w, const VFix *f) {   // w: the GPU_L_VB's words in the record
  u32 top = 0;
  if (f->isz == 2) { const u16a *x = (const u16a *)GM(f->ix); for (u32 i = 0; i < f->count; i++) top = x[i] > top ? x[i] : top; }
  else { const u32a *x = (const u32a *)GM(f->ix); for (u32 i = 0; i < f->count; i++) top = x[i] > top ? x[i] : top; }
  s64 end = (s64)f->base + top + 1;
  if (end <= 0) return;   // (every vertex it reads is out of the buffer: all of it, as said)
  for (u32 k = 0; k < 16; k++) if (f->slots >> k & 1) {
    u32 *v = w + 2 + 4 * k; u64 need = (u64)end * v[3];
    if (need < v[2]) v[2] = (u32)need;
  }
}
// what a draw reads of its vertex and index buffers said (above). indexed: an indexed draw; a: its arguments (count,
// instances, first index or vertex, vertex offset, first instance), 0 for an indirect one
static void draw_buffers(VCmd *cm, int indexed, const u64 *a) {
  VState *s = state(cm); VPipeline *p = s->pipe[0];
  u32 isz = s->ib_format == 57 ? 2 : 4;
  if (indexed) {
    u64 need = a && a[0] && (a[2] + a[0]) * isz <= s->ib_size ? (a[2] + a[0]) * isz : s->ib_size;
    if (s->ib_dirty || need > s->ib_said) {
      u32 *w = emit(cm, GPU_L_IB, 4); w[0] = (u32)s->ib; w[1] = (u32)(s->ib >> 32); w[2] = s->ib ? (u32)need : 0; w[3] = s->ib_format;
      s->ib_said = (u32)need; s->ib_dirty = 0;
    }
  }
  u32 n = s->n_vb > p->n_vb ? s->n_vb : p->n_vb, again = s->vb_dirty || s->vb_sent != n, later = 0; u64 need[16];
  int scan = indexed && a && a[0] && s->ib && s->ib_scan && (a[2] + a[0]) * isz <= s->ib_size;
  for (u32 k = 0; k < n; k++) {
    u64 all = s->vb[k] ? s->vb_size[k] : 0, stride = k < p->n_vb ? p->stride[k] : 0, want = 0;
    if (!all || !a || !stride) want = all;
    else if (p->inst >> k & 1) want = (a[4] + a[1]) * stride;
    else if (!indexed) want = (a[2] + a[0]) * stride;
    else if (scan) { want = all; later |= 1u << k; }
    else want = all;
    need[k] = want && want <= all ? want : all;
    if (s->vb_stride[k] != p->stride[k] || need[k] > s->vb_said[k]) again = 1;
  }
  if (!n || (!again && !later)) return;
  u32 *w = emit(cm, GPU_L_VB, 2 + 4 * n); w[0] = 0; w[1] = n;
  for (u32 k = 0; k < n; k++) {
    u32 *v = w + 2 + 4 * k; v[0] = (u32)s->vb[k]; v[1] = (u32)(s->vb[k] >> 32); v[2] = (u32)need[k]; v[3] = s->vb_stride[k] = p->stride[k];
    s->vb_said[k] = later >> k & 1 ? 0 : (u32)need[k];
  }
  s->vb_sent = n; s->vb_dirty = 0;
  if (later) { VFix *f = new_fix(cm); f->at = (u32)(w - cm->w); f->slots = later; f->count = (u32)a[0]; f->isz = isz; f->base = (s32)a[3]; f->ix = s->ib + a[2] * isz; }
}
IMP(vulkan_1, vkCmdDraw) { // (cb, vertices, instances, first vertex, first instance)
  VCmd *cm = CMD(ARG(0)); if (!cm || !prepare(cm, 0)) return;
  u64 a[5] = {(u32)ARG(1), (u32)ARG(2), (u32)ARG(3), 0, (u32)ARG(4)}; draw_buffers(cm, 0, a);
  u32 *p = emit(cm, GPU_L_DRAW, 4); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); p[3] = (u32)ARG(4);
}
IMP(vulkan_1, vkCmdDrawIndexed) { // (cb, indices, instances, first index, vertex offset, first instance)
  VCmd *cm = CMD(ARG(0)); if (!cm || !prepare(cm, 0)) return;
  u64 a[5] = {(u32)ARG(1), (u32)ARG(2), (u32)ARG(3), (u32)ARG(4), (u32)ARG(5)}; draw_buffers(cm, 1, a);
  u32 *p = emit(cm, GPU_L_DRAW_INDEXED, 5); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3); p[3] = (u32)ARG(4); p[4] = (u32)ARG(5);
}
static void indirect(VCmd *cm, u32 op, u32 bp, u64 buffer, u64 off, u32 n, u32 stride) {
  VBuffer *b = VOBJ(VBuffer, VO_BUFFER, buffer);
  if (!cm || !b || !b->id || !prepare(cm, bp)) return;
  if (!bp) draw_buffers(cm, op == GPU_L_DRAW_INDEXED_INDIRECT, 0);
  for (u32 k = 0; k < n; k++, off += stride) { u32 *p = emit(cm, op, 3); p[0] = b->id; p[1] = (u32)off; p[2] = (u32)(off >> 32); }
}
IMP(vulkan_1, vkCmdDrawIndirect) { indirect(CMD(ARG(0)), GPU_L_DRAW_INDIRECT, 0, ARG(1), ARG(2), (u32)ARG(3), (u32)ARG(4)); } // (cb, buffer, offset, count, stride)
IMP(vulkan_1, vkCmdDrawIndexedIndirect) { indirect(CMD(ARG(0)), GPU_L_DRAW_INDEXED_INDIRECT, 0, ARG(1), ARG(2), (u32)ARG(3), (u32)ARG(4)); }
IMP(vulkan_1, vkCmdDispatch) { // (cb, x, y, z)
  VCmd *cm = CMD(ARG(0)); if (!cm || !prepare(cm, 1)) return;
  u32 *p = emit(cm, GPU_L_DISPATCH, 3); p[0] = (u32)ARG(1); p[1] = (u32)ARG(2); p[2] = (u32)ARG(3);
}
IMP(vulkan_1, vkCmdDispatchBase) { // (cb, base x, y, z, x, y, z): a base other than 0 is not there
  VCmd *cm = CMD(ARG(0)); if (!cm) return;
  if (ARG(1) || ARG(2) || ARG(3)) { vk_said_once("vkCmdDispatchBase with a base group other than 0: skipped"); return; }
  if (!prepare(cm, 1)) return;
  u32 *p = emit(cm, GPU_L_DISPATCH, 3); p[0] = (u32)ARG(4); p[1] = (u32)ARG(5); p[2] = (u32)ARG(6);
}
IMP(vulkan_1, vkCmdDispatchIndirect) { indirect(CMD(ARG(0)), GPU_L_DISPATCH_INDIRECT, 1, ARG(1), ARG(2), 1, 0); } // (cb, buffer, offset)

// ---- render passes: the subpass's targets (GPU_L_SET_RTS), cleared where an attachment is first used with loadOp CLEAR
// (GPU_L_CLEAR_RTV / DSV: the back end begins its pass with them); resolve attachments resolved at the subpass's end ----
static u32 has_depth(u32 vk) { return vk == VK_FORMAT_D16_UNORM || vk == VK_FORMAT_X8_D24_UNORM_PACK32 || vk == VK_FORMAT_D32_SFLOAT || vk == VK_FORMAT_D16_UNORM_S8_UINT || vk == VK_FORMAT_D24_UNORM_S8_UINT || vk == VK_FORMAT_D32_SFLOAT_S8_UINT; }
static u32 has_stencil(u32 vk) { return vk == VK_FORMAT_S8_UINT || vk == VK_FORMAT_D16_UNORM_S8_UINT || vk == VK_FORMAT_D24_UNORM_S8_UINT || vk == VK_FORMAT_D32_SFLOAT_S8_UINT; }
static void target_words(u32 *p, VImageView *v, u32 kind) { memcpy(p, v->w, 32); p[0] = kind; p[5] = 1; p[7] = 1; }
static VImageView *attachment(VState *s, u32 a) { return a < s->rp->n_att && a < s->fb->n ? s->fb->views[a] : 0; }
static void clear_color(VCmd *cm, VImageView *v, u32 vk, const u8 *value) {
  u32 caps = vk_format_caps(vk); float rgba[4];
  for (int i = 0; i < 4; i++) { u32 x; memcpy(&x, value + 4 * i, 4); if (!(caps & F_INT)) memcpy(&rgba[i], &x, 4); else rgba[i] = caps & F_SIGNED ? (float)(s32)x : (float)x; }
  u32 *p = emit(cm, GPU_L_CLEAR_RTV, 12); target_words(p, v, GPU_D_RTV); memcpy(p + 8, rgba, 16);
}
static void clear_depth(VCmd *cm, VImageView *v, u32 flags, const u8 *value) {
  if (!flags) return;
  u32 *p = emit(cm, GPU_L_CLEAR_DSV, 11); target_words(p, v, GPU_D_DSV); p[8] = flags; memcpy(p + 9, value, 4); p[10] = value[4];
}
static void subpass_begin(VCmd *cm) {
  VState *s = cm->st; VRenderPass *rp = s->rp; VSubpass *sp = &rp->sub[s->subpass];
  u32 *p = emit(cm, GPU_L_SET_RTS, 1 + 8 * sp->n_color + 8); p[0] = sp->n_color;
  for (u32 k = 0; k < sp->n_color; k++) { VImageView *v = attachment(s, sp->color[k]); if (v && v->image) target_words(p + 1 + 8 * k, v, GPU_D_RTV); }
  VImageView *dv = attachment(s, sp->depth); if (dv && dv->image) target_words(p + 1 + 8 * sp->n_color, dv, GPU_D_DSV);
  for (u32 a = 0; a < rp->n_att && a < 16; a++) {
    VAttach *t = &rp->att[a]; VImageView *v = attachment(s, a);
    if (t->first != s->subpass || !v || !v->image) continue;
    if (has_depth(t->vk) || has_stencil(t->vk)) clear_depth(cm, v, (has_depth(t->vk) && t->load == VK_ATTACHMENT_LOAD_OP_CLEAR ? 1 : 0) | (has_stencil(t->vk) && t->stencil_load == VK_ATTACHMENT_LOAD_OP_CLEAR ? 2 : 0), s->clears[a]);
    else if (t->load == VK_ATTACHMENT_LOAD_OP_CLEAR) clear_color(cm, v, t->vk, s->clears[a]);
  }
}
static u32 view_sub(VImageView *v) { return v->w[4] + v->w[6] * (v->image->mips ? v->image->mips : 1); }   // D3D12's subresource number
static void subpass_end(VCmd *cm) {
  VState *s = cm->st; if (!s->rp) return;
  VSubpass *sp = &s->rp->sub[s->subpass];
  for (u32 k = 0; k < sp->n_color; k++) {
    VImageView *src = attachment(s, sp->color[k]), *dst = attachment(s, sp->resolve[k]);
    if (!src || !dst || !src->image || !dst->image) continue;
    u32 *p = emit(cm, GPU_L_RESOLVE, 5); p[0] = dst->image->id; p[1] = view_sub(dst); p[2] = src->image->id; p[3] = view_sub(src); p[4] = src->w[2];
  }
}
static void begin_render_pass(VCmd *cm, u64 b) {
  if (!cm) return;
  VState *s = state(cm);
  s->rp = VOBJ(VRenderPass, VO_RENDER_PASS, M64(b + VKO_VkRenderPassBeginInfo_renderPass)); s->fb = VOBJ(VFramebuffer, VO_FRAMEBUFFER, M64(b + VKO_VkRenderPassBeginInfo_framebuffer));
  s->subpass = 0;
  if (!s->rp || !s->fb || !s->rp->n_sub) { s->rp = 0; return; }
  u64 area = b + VKO_VkRenderPassBeginInfo_renderArea;
  if (M32(area) || M32(area + 4) || M32(area + 8) < s->fb->width || M32(area + 12) < s->fb->height) vk_said_once("a render pass on part of its framebuffer: its clears clear all of it");
  memset(s->clears, 0, sizeof s->clears);
  u32 nc = M32(b + VKO_VkRenderPassBeginInfo_clearValueCount); if (nc > 16) nc = 16;
  if (nc) memcpy(s->clears, (void *)GP(M64(b + VKO_VkRenderPassBeginInfo_pClearValues)), 16ull * nc);
  subpass_begin(cm);
}
static void next_subpass(VCmd *cm) {
  if (!cm || !cm->st || !cm->st->rp) return;
  subpass_end(cm);
  if (cm->st->subpass + 1 < cm->st->rp->n_sub) { cm->st->subpass++; subpass_begin(cm); }
}
static void end_render_pass(VCmd *cm) { if (!cm || !cm->st || !cm->st->rp) return; subpass_end(cm); cm->st->rp = 0; cm->st->fb = 0; }
IMP(vulkan_1, vkCmdBeginRenderPass) { begin_render_pass(CMD(ARG(0)), ARG(1)); } // (cb, {pass, framebuffer, area, clear count, clear values}, contents)
IMP(vulkan_1, vkCmdNextSubpass) { next_subpass(CMD(ARG(0))); }                  // (cb, contents)
IMP(vulkan_1, vkCmdEndRenderPass) { end_render_pass(CMD(ARG(0))); }
// Vulkan 1.2's (VK_KHR_create_renderpass2): the contents move into a structure, and the end takes one (nothing in either
// changes what is drawn)
IMP(vulkan_1, vkCmdBeginRenderPass2) { begin_render_pass(CMD(ARG(0)), ARG(1)); } // (cb, begin info, {contents})
IMP(vulkan_1, vkCmdNextSubpass2) { next_subpass(CMD(ARG(0))); }                  // (cb, {contents}, {})
IMP(vulkan_1, vkCmdEndRenderPass2) { end_render_pass(CMD(ARG(0))); }             // (cb, {})
// a clear of attachments of the subpass: the whole of each (the back end clears views); a rectangle that is not all of
// the framebuffer is said once
IMP(vulkan_1, vkCmdClearAttachments) { // (cb, count, attachments {aspect, colour attachment, value}, rectangle count, rectangles)
  VCmd *cm = CMD(ARG(0)); if (!cm || !cm->st || !cm->st->rp) return;
  VState *s = cm->st; VSubpass *sp = &s->rp->sub[s->subpass];
  for (u32 k = 0; k < (u32)ARG(3); k++) {
    u64 r = ARG(4) + (u64)VKS_VkClearRect * k + VKO_VkClearRect_rect;
    if (M32(r) || M32(r + 4) || M32(r + 8) < s->fb->width || M32(r + 12) < s->fb->height) { vk_said_once("vkCmdClearAttachments on part of the framebuffer: all of it is cleared"); break; }
  }
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    u64 a = ARG(2) + (u64)VKS_VkClearAttachment * k; u32 aspect = M32(a + VKO_VkClearAttachment_aspectMask);
    const u8 *value = (const u8 *)GP(a + VKO_VkClearAttachment_clearValue);
    if (aspect & VK_IMAGE_ASPECT_COLOR_BIT) {
      u32 c = M32(a + VKO_VkClearAttachment_colorAttachment); if (c >= sp->n_color) continue;
      VImageView *v = attachment(s, sp->color[c]); if (v && v->image) clear_color(cm, v, s->rp->att[sp->color[c]].vk, value);
    } else {
      VImageView *v = attachment(s, sp->depth); if (!v || !v->image) continue;
      clear_depth(cm, v, (aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? 1 : 0) | (aspect & VK_IMAGE_ASPECT_STENCIL_BIT ? 2 : 0), value);
    }
  }
}

// ---- blits and resolves ----
// vkCmdBlitImage: a region of the same size and format is a copy (GPU_L_COPY_TEXTURE); another is drawn (GPU_L_BLIT)
IMP(vulkan_1, vkCmdBlitImage) { // (cb, src, layout, dst, layout, count, regions {src sub, src offsets[2], dst sub, dst offsets[2]}, filter)
  VCmd *cm = CMD(ARG(0)); VImage *s = VOBJ(VImage, VO_IMAGE, ARG(1)), *d = VOBJ(VImage, VO_IMAGE, ARG(3));
  if (!cm || !s || !d || !s->id || !d->id) return;
  for (u32 k = 0; k < (u32)ARG(5); k++) {
    u64 r = ARG(6) + (u64)VKS_VkImageBlit * k, ss = r + VKO_VkImageBlit_srcSubresource, ds = r + VKO_VkImageBlit_dstSubresource;
    u64 so = r + VKO_VkImageBlit_srcOffsets, dof = r + VKO_VkImageBlit_dstOffsets;
    s32 sx0 = (s32)M32(so), sy0 = (s32)M32(so + 4), sx1 = (s32)M32(so + 12), sy1 = (s32)M32(so + 16);
    s32 dx0 = (s32)M32(dof), dy0 = (s32)M32(dof + 4), dx1 = (s32)M32(dof + 12), dy1 = (s32)M32(dof + 16);
    u32 n = M32(ss + VKO_VkImageSubresourceLayers_layerCount); if (n == VK_REMAINING_ARRAY_LAYERS) n = s->layers - M32(ss + VKO_VkImageSubresourceLayers_baseArrayLayer);
    if (s->type == VK_IMAGE_TYPE_3D || d->type == VK_IMAGE_TYPE_3D) { vk_said_once("vkCmdBlitImage of a 3D image: skipped"); continue; }
    int copy = s->dxgi == d->dxgi && sx1 - sx0 == dx1 - dx0 && sy1 - sy0 == dy1 - dy0 && sx1 > sx0 && sy1 > sy0;
    for (u32 l = 0; l < n; l++) {
      u32 ssub = subresource(s, M32(ss + VKO_VkImageSubresourceLayers_mipLevel), M32(ss + VKO_VkImageSubresourceLayers_baseArrayLayer) + l);
      u32 dsub = subresource(d, M32(ds + VKO_VkImageSubresourceLayers_mipLevel), M32(ds + VKO_VkImageSubresourceLayers_baseArrayLayer) + l);
      if (copy) {
        u32 *p = emit(cm, GPU_L_COPY_TEXTURE, 30);
        p[0] = d->id; p[2] = dsub; p[10] = (u32)dx0; p[11] = (u32)dy0; p[13] = s->id; p[15] = ssub;
        p[23] = 1; p[24] = (u32)sx0; p[25] = (u32)sy0; p[26] = 0; p[27] = (u32)sx1; p[28] = (u32)sy1; p[29] = 1;
      } else {
        u32 *p = emit(cm, GPU_L_BLIT, 13);
        p[0] = d->id; p[1] = dsub; p[2] = (u32)dx0; p[3] = (u32)dy0; p[4] = (u32)dx1; p[5] = (u32)dy1;
        p[6] = s->id; p[7] = ssub; p[8] = (u32)sx0; p[9] = (u32)sy0; p[10] = (u32)sx1; p[11] = (u32)sy1; p[12] = (u32)ARG(7) == VK_FILTER_LINEAR;
      }
    }
  }
}
// vkCmdResolveImage: whole subresources (GPU_L_RESOLVE; a region's offsets are not looked at)
IMP(vulkan_1, vkCmdResolveImage) { // (cb, src, layout, dst, layout, count, regions {src sub, src offset, dst sub, dst offset, extent})
  VCmd *cm = CMD(ARG(0)); VImage *s = VOBJ(VImage, VO_IMAGE, ARG(1)), *d = VOBJ(VImage, VO_IMAGE, ARG(3));
  if (!cm || !s || !d || !s->id || !d->id) return;
  for (u32 k = 0; k < (u32)ARG(5); k++) {
    u64 r = ARG(6) + (u64)VKS_VkImageResolve * k, ss = r + VKO_VkImageResolve_srcSubresource, ds = r + VKO_VkImageResolve_dstSubresource;
    u32 n = M32(ss + VKO_VkImageSubresourceLayers_layerCount); if (n == VK_REMAINING_ARRAY_LAYERS) n = s->layers - M32(ss + VKO_VkImageSubresourceLayers_baseArrayLayer);
    for (u32 l = 0; l < n; l++) {
      u32 *p = emit(cm, GPU_L_RESOLVE, 5);
      p[0] = d->id; p[1] = subresource(d, M32(ds + VKO_VkImageSubresourceLayers_mipLevel), M32(ds + VKO_VkImageSubresourceLayers_baseArrayLayer) + l);
      p[2] = s->id; p[3] = subresource(s, M32(ss + VKO_VkImageSubresourceLayers_mipLevel), M32(ss + VKO_VkImageSubresourceLayers_baseArrayLayer) + l); p[4] = s->dxgi;
    }
  }
}

// ---- queries (vulkan.c: the pool's words) ----
static void mem_write(VCmd *cm, u64 a, u32 bytes, u32 value, u32 timestamp) { // (a query's word)
  u32 *p = emit(cm, GPU_L_MEM_WRITE, 7); p[6] = 1; p[0] = (u32)a; p[1] = (u32)(a >> 32); p[2] = value; p[3] = 0; p[4] = bytes; p[5] = timestamp;
}
IMP(vulkan_1, vkCmdBeginQuery) { // (cb, pool, query, flags): an occlusion count from 0
  VCmd *cm = CMD(ARG(0)); VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(1)); u32 k = (u32)ARG(2);
  if (!cm || !q || q->type != VK_QUERY_TYPE_OCCLUSION || k >= q->count) return;
  u32 *p = emit(cm, GPU_L_QUERY_BEGIN, 3); p[0] = q->id; p[1] = 0; p[2] = k;
}
IMP(vulkan_1, vkCmdEndQuery) { // (cb, pool, query): the count resolved into the pool's buffer, then said to be there
  VCmd *cm = CMD(ARG(0)); VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(1)); u32 k = (u32)ARG(2);
  if (!cm || !q || q->type != VK_QUERY_TYPE_OCCLUSION || k >= q->count) return;
  u32 *p = emit(cm, GPU_L_QUERY_END, 3); p[0] = q->id; p[1] = 0; p[2] = k;
  p = emit(cm, GPU_L_QUERY_RESOLVE, 7); p[0] = q->id; p[1] = 0; p[2] = k; p[3] = 1; p[4] = q->id; p[5] = 8 * k; p[6] = 0;
  mem_write(cm, q->words + 8ull * (q->count + k), 4, 1, 0);
}
IMP(vulkan_1, vkCmdWriteTimestamp) { // (cb, stage, pool, query)
  VCmd *cm = CMD(ARG(0)); VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(2)); u32 k = (u32)ARG(3);
  if (!cm || !q || q->type != VK_QUERY_TYPE_TIMESTAMP || k >= q->count) return;
  mem_write(cm, q->words + 8ull * k, 8, 0, 1);
}
IMP(vulkan_1, vkCmdResetQueryPool) { // (cb, pool, first, count): a timestamp's value is its availability; an occlusion query's is a word of its own
  VCmd *cm = CMD(ARG(0)); VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(1)); u32 first = (u32)ARG(2), n = (u32)ARG(3);
  if (!cm || !q || first >= q->count) return; if (n > q->count - first) n = q->count - first;
  u64 a = q->words + 8ull * (q->type == VK_QUERY_TYPE_TIMESTAMP ? first : q->count + first), bytes = 8ull * n;
  u32 *p = emit(cm, GPU_L_MEM_FILL, 6); p[5] = 1; p[0] = (u32)a; p[1] = (u32)(a >> 32); p[2] = (u32)bytes; p[3] = (u32)(bytes >> 32); p[4] = 0;
}
IMP(vulkan_1, vkCmdCopyQueryPoolResults) { // (cb, pool, first, count, buffer, offset, stride, flags)
  VCmd *cm = CMD(ARG(0)); VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(1)); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(4));
  u32 first = (u32)ARG(2), n = (u32)ARG(3), flags = (u32)ARG(7), size = flags & VK_QUERY_RESULT_64_BIT ? 8 : 4;
  if (!cm || !q || !b || !b->id || first + n > q->count) return;
  for (u32 k = 0; k < n; k++) {
    u64 at = b->addr + ARG(5) + ARG(6) * k;
    mem_copy(cm, at, q->words + 8ull * (first + k), size, 1);
    if (flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) mem_copy(cm, at + size, q->words + 8ull * (q->type == VK_QUERY_TYPE_TIMESTAMP ? first + k : q->count + first + k), size, 1);
  }
}
