// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkcopy.c: Vulkan without shaders. The instance (does it have 1.1), a device and its queue,
// host-visible memory; vkCmdCopyBuffer, vkCmdFillBuffer and vkCmdUpdateBuffer in one submit and a copy of their
// result in a second, each with a fence (fence states before and after the wait, and after a reset); an image's two
// levels cleared by vkCmdClearColorImage and read back by vkCmdCopyImageToBuffer; texels taken from a buffer into an
// image and back with rows of 13 and 11 texels (52 and 44 bytes, not multiples of 256); a 2D array image's three
// layers copied into a 3D image's three depth slices by vkCmdCopyImage and those into a second array image's layers
// (VK_KHR_maintenance1, core in 1.1); vkQueueWaitIdle and vkDeviceWaitIdle.
#include "common.h"

static const char *fence_state(VkResult r) { return r == VK_SUCCESS ? "signaled" : r == VK_NOT_READY ? "not signaled" : r == VK_TIMEOUT ? "timeout" : "error"; }
static void print_words(const char *what, const uint32_t *w, int from, int to) {
  printf("%s: %s words %d to %d:", prog, what, from, to - 1);
  for (int i = from; i < to; i++) printf(" %08x", w[i]);
  printf("\n");
}

// an image of R8G8B8A8_UNORM to copy to and from: 2D with layers, or 3D with a depth
static VkImage copy_image(VkImageType type, uint32_t w, uint32_t h, uint32_t depth, uint32_t layers, VkDeviceMemory *mem) {
  VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, type, VK_FORMAT_R8G8B8A8_UNORM, {w, h, depth}, 1, layers,
    VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
    VK_SHARING_MODE_EXCLUSIVE, 0, 0, VK_IMAGE_LAYOUT_UNDEFINED};
  VkImage img; check(vkCreateImage(vk.dev, &ic, 0, &img), "vkCreateImage");
  VkMemoryRequirements mr; vkGetImageMemoryRequirements(vk.dev, img, &mr);
  VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size, memory_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
  check(vkAllocateMemory(vk.dev, &ma, 0, mem), "vkAllocateMemory (image)");
  check(vkBindImageMemory(vk.dev, img, *mem, 0), "vkBindImageMemory");
  return img;
}
// every layer of an image from one layout to another, after transfers and before the next
static void layers_barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to) {
  VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS}};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, 0, 0, 0, 1, &b);
}

int main(int argc, char **argv) {
  (void)argc; (void)argv;
  vk_init("vkcopy", 0);
  printf("vkcopy: instance 1.1: %s\n", vk.v11 ? "yes" : "no");

  // fences: one made signaled, one not; a wait of no time on the one never submitted
  VkFence f0 = make_fence(1), f1 = make_fence(0), f2 = make_fence(0);
  printf("vkcopy: fence made signaled: %s; made unsignaled: %s; waited for 0 ns: %s\n",
         fence_state(vkGetFenceStatus(vk.dev, f0)), fence_state(vkGetFenceStatus(vk.dev, f1)), fence_state(vkWaitForFences(vk.dev, 1, &f1, VK_TRUE, 0)));

  // a: the source, 64 words from the CPU; b: the destination of a copy, a fill and an update, its other words 11111111;
  // c: b copied whole by a second submit
  const VkBufferUsageFlags both = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  Buf a = make_buffer(256, both, 1), b = make_buffer(256, both, 1), c = make_buffer(256, both, 1);
  uint32_t *aw = (uint32_t *)a.map, *bw = (uint32_t *)b.map, *cw = (uint32_t *)c.map;
  for (int i = 0; i < 64; i++) { aw[i] = 0x01000000u * (i + 1) + 3 * i + 1; bw[i] = 0x11111111u; cw[i] = 0; }
  VkCommandBuffer cb1 = cmd_alloc(), cb2 = cmd_alloc();
  cmd_begin(cb1, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
  VkBufferCopy r1[2] = {{0, 16, 64}, {128, 96, 16}};   // a[0..16) -> b[4..20), a[32..36) -> b[24..28)
  vkCmdCopyBuffer(cb1, a.buf, b.buf, 2, r1);
  vkCmdFillBuffer(cb1, b.buf, 128, 32, 0xdeadbeefu);   // b[32..40)
  const uint32_t update[5] = {0xcafe0001u, 0xcafe0002u, 0xcafe0003u, 0xcafe0004u, 0xcafe0005u};
  vkCmdUpdateBuffer(cb1, b.buf, 200, sizeof update, update);   // b[50..55)
  vkCmdFillBuffer(cb1, b.buf, 240, VK_WHOLE_SIZE, 0x0000abcdu);   // b[60..64)
  check(vkEndCommandBuffer(cb1), "vkEndCommandBuffer");
  cmd_begin(cb2, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
  memory_barrier(cb2, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferCopy r2 = {0, 0, 256};
  vkCmdCopyBuffer(cb2, b.buf, c.buf, 1, &r2);
  memory_barrier(cb2, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  check(vkEndCommandBuffer(cb2), "vkEndCommandBuffer");
  VkSubmitInfo s1 = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb1, 0, 0}, s2 = s1; s2.pCommandBuffers = &cb2;
  check(vkQueueSubmit(vk.q, 1, &s1, f1), "vkQueueSubmit (1)");
  check(vkQueueSubmit(vk.q, 1, &s2, f2), "vkQueueSubmit (2)");
  VkFence both_fences[2] = {f1, f2};
  check(vkWaitForFences(vk.dev, 2, both_fences, VK_TRUE, UINT64_MAX), "vkWaitForFences");
  printf("vkcopy: two submits waited for: %s, %s\n", fence_state(vkGetFenceStatus(vk.dev, f1)), fence_state(vkGetFenceStatus(vk.dev, f2)));
  check(vkResetFences(vk.dev, 2, both_fences), "vkResetFences");
  printf("vkcopy: after vkResetFences: %s, %s\n", fence_state(vkGetFenceStatus(vk.dev, f1)), fence_state(vkGetFenceStatus(vk.dev, f2)));
  for (int i = 0; i < 64; i += 16) print_words("copy of b", cw, i, i + 16);
  printf("vkcopy: b as the CPU sees it is the same: %s\n", memcmp(b.map, c.map, 256) ? "no" : "yes");

  // an image of 16 x 16 and 8 x 8 cleared, each level to its own colour, and read back through a buffer
  Img im = make_image(16, 16, 2, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  Buf rb = make_buffer(16 * 16 * 4 + 8 * 8 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  memset(rb.map, 0x55, rb.size);
  VkCommandBuffer cb3 = cmd_alloc(); cmd_begin(cb3, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
  image_barrier(cb3, im.img, 2, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkClearColorValue c0 = {{0.2f, 0.4f, 0.6f, 1.0f}}, c1 = {{1.0f, 0.8f, 0.0f, 0.4f}};
  VkImageSubresourceRange l0 = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, l1 = {VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, 0, 1};
  vkCmdClearColorImage(cb3, im.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c0, 1, &l0);
  vkCmdClearColorImage(cb3, im.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c1, 1, &l1);
  image_barrier(cb3, im.img, 2, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy back[2] = {{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {16, 16, 1}},
                               {16 * 16 * 4, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 1, 0, 1}, {0, 0, 0}, {8, 8, 1}}};
  vkCmdCopyImageToBuffer(cb3, im.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.buf, 2, back);
  memory_barrier(cb3, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  check(vkEndCommandBuffer(cb3), "vkEndCommandBuffer");
  // f1 again, after its reset
  VkSubmitInfo s3 = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb3, 0, 0};
  check(vkQueueSubmit(vk.q, 1, &s3, f1), "vkQueueSubmit (3)");
  check(vkWaitForFences(vk.dev, 1, &f1, VK_TRUE, UINT64_MAX), "vkWaitForFences (3)");
  printf("vkcopy: the fence reset and used again: %s\n", fence_state(vkGetFenceStatus(vk.dev, f1)));
  print_picture("cleared level 0: ", rb.map, 16, 16);
  print_picture("cleared level 1: ", rb.map + 16 * 16 * 4, 8, 8);

  // texels into an image of 16 x 8 at (3,2), 10 x 5 of them, from rows of 13 texels at offset 16; back out from the
  // same place into rows of 11 texels at offset 4. vkQueueWaitIdle instead of a fence.
  Img rt = make_image(16, 8, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  Buf src = make_buffer(16 + 13 * 5 * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1), dst = make_buffer(4 + 11 * 5 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  memset(src.map, 0xee, src.size); memset(dst.map, 0x77, dst.size);
  for (int y = 0; y < 5; y++) for (int x = 0; x < 10; x++) {
    unsigned char *t = src.map + 16 + 4 * (13 * y + x); t[0] = 20 * x + 1; t[1] = 40 * y + 2; t[2] = (x * y) ^ 0x5a; t[3] = 0x80 | (x + y);
  }
  VkCommandBuffer cb4 = cmd_alloc(); cmd_begin(cb4, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
  image_barrier(cb4, rt.img, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy in = {16, 13, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {3, 2, 0}, {10, 5, 1}};
  vkCmdCopyBufferToImage(cb4, src.buf, rt.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &in);
  image_barrier(cb4, rt.img, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy out = {4, 11, 5, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {3, 2, 0}, {10, 5, 1}};
  vkCmdCopyImageToBuffer(cb4, rt.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.buf, 1, &out);
  memory_barrier(cb4, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  check(vkEndCommandBuffer(cb4), "vkEndCommandBuffer");
  VkSubmitInfo s4 = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb4, 0, 0};
  check(vkQueueSubmit(vk.q, 1, &s4, VK_NULL_HANDLE), "vkQueueSubmit (4)");
  check(vkQueueWaitIdle(vk.q), "vkQueueWaitIdle");
  int same = 1, gaps = 1;
  for (int y = 0; y < 5; y++) for (int x = 0; x < 11; x++) {
    const unsigned char *o = dst.map + 4 + 4 * (11 * y + x);
    if (x < 10) same &= !memcmp(o, src.map + 16 + 4 * (13 * y + x), 4);
    else gaps &= o[0] == 0x77 && o[1] == 0x77 && o[2] == 0x77 && o[3] == 0x77;
  }
  gaps &= dst.map[0] == 0x77 && dst.map[3] == 0x77;
  const unsigned char *t41 = dst.map + 4 + 4 * (11 * 1 + 4);
  printf("vkcopy: through an image and back (rows of 13 and 11 texels): checksum %08x, the texels the same: %s, the rest untouched: %s, (4,1)=%u,%u,%u,%u\n",
         fnv1a(dst.map, dst.size, 2166136261u), same ? "yes" : "no", gaps ? "yes" : "no", t41[0], t41[1], t41[2], t41[3]);

  // a 2D array image of three 4 x 4 layers, each from a buffer with texels of its own, copied into a 3D image of 4 x 4 x 3
  // (layer l into depth slice l), and the 3D image's slices copied into a second array image's three layers; both read
  // back through buffers. On one line with its checksums (the null back end keeps no texels: tests/gfx/vulkan.sh's
  // node part leaves it out)
  {
    VkDeviceMemory am, vm, bm;
    VkImage arr = copy_image(VK_IMAGE_TYPE_2D, 4, 4, 1, 3, &am), vol = copy_image(VK_IMAGE_TYPE_3D, 4, 4, 3, 1, &vm), arr2 = copy_image(VK_IMAGE_TYPE_2D, 4, 4, 1, 3, &bm);
    Buf up = make_buffer(3 * 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1), fromvol = make_buffer(3 * 64, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1),
        fromarr = make_buffer(3 * 64, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
    for (int l = 0; l < 3; l++) for (int i = 0; i < 16; i++) {
      unsigned char *t = up.map + 64 * l + 4 * i; t[0] = 0x40 * (l + 1); t[1] = 16 * i + l; t[2] = 0x0f ^ i; t[3] = 0xff;
    }
    memset(fromvol.map, 0x33, fromvol.size); memset(fromarr.map, 0x33, fromarr.size);
    VkCommandBuffer cb5 = cmd_alloc(); cmd_begin(cb5, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
    VkImage all[3] = {arr, vol, arr2};
    for (int k = 0; k < 3; k++) layers_barrier(cb5, all[k], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy layers_in = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 3}, {0, 0, 0}, {4, 4, 1}};
    vkCmdCopyBufferToImage(cb5, up.buf, arr, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &layers_in);
    layers_barrier(cb5, arr, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkImageCopy to3d = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 3}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {4, 4, 3}};
    vkCmdCopyImage(cb5, arr, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vol, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &to3d);
    layers_barrier(cb5, vol, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkImageCopy to2d = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 3}, {0, 0, 0}, {4, 4, 3}};
    vkCmdCopyImage(cb5, vol, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, arr2, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &to2d);
    layers_barrier(cb5, arr2, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy vol_out = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {4, 4, 3}};
    vkCmdCopyImageToBuffer(cb5, vol, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, fromvol.buf, 1, &vol_out);
    vkCmdCopyImageToBuffer(cb5, arr2, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, fromarr.buf, 1, &layers_in);
    memory_barrier(cb5, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
    check(vkEndCommandBuffer(cb5), "vkEndCommandBuffer");
    VkSubmitInfo s5 = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb5, 0, 0};
    check(vkQueueSubmit(vk.q, 1, &s5, VK_NULL_HANDLE), "vkQueueSubmit (5)");
    check(vkQueueWaitIdle(vk.q), "vkQueueWaitIdle (5)");
    const unsigned char *s2 = fromvol.map + 64 * 2 + 4 * 5;
    printf("vkcopy: 2D array layers into a 3D image's slices and back: checksums %08x %08x, the slices the layers: %s, the layers again: %s, slice 2 (1,1)=%u,%u,%u,%u\n",
           fnv1a(fromvol.map, fromvol.size, 2166136261u), fnv1a(fromarr.map, fromarr.size, 2166136261u),
           memcmp(fromvol.map, up.map, up.size) ? "no" : "yes", memcmp(fromarr.map, up.map, up.size) ? "no" : "yes", s2[0], s2[1], s2[2], s2[3]);
    vkFreeCommandBuffers(vk.dev, vk.pool, 1, &cb5);
  }

  check(vkDeviceWaitIdle(vk.dev), "vkDeviceWaitIdle");
  vkDestroyFence(vk.dev, f0, 0); vkDestroyFence(vk.dev, f1, 0); vkDestroyFence(vk.dev, f2, 0);
  VkCommandBuffer cbs[4] = {cb1, cb2, cb3, cb4}; vkFreeCommandBuffers(vk.dev, vk.pool, 4, cbs);
  vkDestroyCommandPool(vk.dev, vk.pool, 0);
  vkDestroyDevice(vk.dev, 0);
  vkDestroyInstance(vk.inst, 0);
  printf("vkcopy: done\n");
  return 0;
}
