// SPDX-License-Identifier: GPL-2.0-or-later
// vulkan-1.dll's command pools and buffers (vulkan.h): a command buffer records GPU_L_ words (rt/d3d12_cmd.h), and
// vkQueueSubmit sends them as GPU_R_EXECUTE records between the waits and signals of its semaphores and fence.
// - Copies between buffers are GPU_L_COPY_BUFFER (GPU_L_MEM_COPY on the guest bytes when an offset or the size is not
//   a multiple of 4, which WebGPU's copies need); between buffers and images GPU_L_COPY_TEXTURE with a placed
//   footprint, one array layer each; between images GPU_L_COPY_TEXTURE of subresources.
// - vkCmdFillBuffer is GPU_L_MEM_FILL and vkCmdUpdateBuffer GPU_L_MEM_COPY from a copy of its bytes the command
//   buffer keeps: buffers' bytes are guest memory, which the back end uploads for the work after.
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
static void cmd_reset(VCmd *cm) {
  cm->n = 0;
  for (u32 i = 0; i < cm->n_stash; i++) free(cm->stash[i]);
  cm->n_stash = 0;
}
static void cmd_free(VCmd *cm) { cmd_reset(cm); free(cm->w); free(cm->stash); cm->h.magic = 0; free(cm); }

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
    memcpy(cm->w + cm->n, s->w, 4ull * s->n); cm->n += s->n;
  }
}

// ---- copies ----
static u64 buf_addr(VBuffer *b, u64 off) { return b->addr + off; }
static void mem_copy(VCmd *cm, u64 dst, u64 src, u64 n) {
  u32 *p = emit(cm, GPU_L_MEM_COPY, 6);
  p[0] = (u32)dst; p[1] = (u32)(dst >> 32); p[2] = (u32)src; p[3] = (u32)(src >> 32); p[4] = (u32)n; p[5] = (u32)(n >> 32);
}
IMP(vulkan_1, vkCmdCopyBuffer) { // (cb, src, dst, count, regions {src offset, dst offset, size})
  VCmd *cm = CMD(ARG(0)); VBuffer *s = VOBJ(VBuffer, VO_BUFFER, ARG(1)), *d = VOBJ(VBuffer, VO_BUFFER, ARG(2));
  if (!cm || !s || !d || !s->id || !d->id) return;
  for (u32 k = 0; k < (u32)ARG(3); k++) {
    u64 r = ARG(4) + (u64)VKS_VkBufferCopy * k;
    u64 so = M64(r + VKO_VkBufferCopy_srcOffset), dof = M64(r + VKO_VkBufferCopy_dstOffset), n = M64(r + VKO_VkBufferCopy_size);
    if ((so | dof | n) & 3) { mem_copy(cm, buf_addr(d, dof), buf_addr(s, so), n); continue; }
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
  mem_copy(cm, buf_addr(b, ARG(2)), (uptr)keep, n);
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
    u32 n = M32(ss + VKO_VkImageSubresourceLayers_layerCount);
    if (n == VK_REMAINING_ARRAY_LAYERS) n = s->layers - M32(ss + VKO_VkImageSubresourceLayers_baseArrayLayer);
    int s3 = s->type == VK_IMAGE_TYPE_3D, d3 = d->type == VK_IMAGE_TYPE_3D;
    u32 sx = M32(so + VKO_VkOffset3D_x), sy = M32(so + VKO_VkOffset3D_y), sz = s3 ? M32(so + VKO_VkOffset3D_z) : 0;
    u32 w = M32(e + VKO_VkExtent3D_width), h = M32(e + VKO_VkExtent3D_height), dd = s3 ? M32(e + VKO_VkExtent3D_depth) : 1;
    for (u32 l = 0; l < n; l++) {
      u32 *p = emit(cm, GPU_L_COPY_TEXTURE, 30);
      p[0] = d->id; p[2] = subresource(d, M32(ds + VKO_VkImageSubresourceLayers_mipLevel), d3 ? 0 : M32(ds + VKO_VkImageSubresourceLayers_baseArrayLayer) + l);
      p[10] = M32(dof + VKO_VkOffset3D_x); p[11] = M32(dof + VKO_VkOffset3D_y); p[12] = d3 ? M32(dof + VKO_VkOffset3D_z) : 0;
      p[13] = s->id; p[15] = subresource(s, M32(ss + VKO_VkImageSubresourceLayers_mipLevel), s3 ? 0 : M32(ss + VKO_VkImageSubresourceLayers_baseArrayLayer) + l);
      p[23] = 1; p[24] = sx; p[25] = sy; p[26] = sz; p[27] = sx + w; p[28] = sy + h; p[29] = sz + dd;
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
// a command buffer's words as GPU_R_EXECUTE records of at most 4 MiB each, cut between commands
static void execute(VQueue *q, VCmd *cm) {
  for (u32 at = 0; at < cm->n;) {
    u32 end = at;
    while (end < cm->n && (end == at || end - at + 1 + (cm->w[end] >> 16) <= (1u << 20))) end += 1 + (cm->w[end] >> 16);
    u8 *p = rt_gpu_rec_begin(GPU_R_EXECUTE, 4 + 4 * (end - at));
    *(u32 *)p = q->id; memcpy(p + 4, cm->w + at, 4ull * (end - at));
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
IMP(vulkan_1, vkQueueSubmit2) { // (queue, count, submits, fence)
  VQueue *q = VOBJ(VQueue, VO_QUEUE, ARG(0)); if (!q) { RES(VK_ERROR_DEVICE_LOST); return; }
  rt_gpu_open();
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
