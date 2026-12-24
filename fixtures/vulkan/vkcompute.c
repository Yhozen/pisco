// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkcompute.c: a compute pipeline from SPIR-V (compute.comp) with a storage buffer (device-local,
// filled from and read back through host-visible buffers), a uniform buffer, push constants and a specialization
// constant (MUL = 3, a plain OpSpecConstant used as a multiplier). Two dispatches of 4 groups of 16 with other push
// constants and a barrier between them; the 64 integers and their sum printed.
// Last, a second shader (tables.comp) reads tables of constants: 64 integers. Item 62 is not printed, as the program
// for Windows has it read rows past the tables' ends. Vulkan says that an application must not, so the oracle does not.
// What is asked of PISCO is that the other items are right all the same.
// The set is written through a descriptor update template (Vulkan 1.1): the two buffers' infos in a structure.
// Then, in another submit, the storage buffer is read and written by the copies that may go through its bytes in
// memory rather than on the GPU (PISCO keeps what the GPU wrote to memory the app cannot map on the GPU): bytes
// copied out of it and into it at offsets that are not multiples of 4, a fill, an image filled from rows of 7 bytes
// of it, and an image's rows of 5 bytes copied into it 6 bytes apart. Each result is read back through host-visible
// memory and printed as bytes.
#include <stddef.h>
#include "common.h"
#include "compute_comp.h"
#include "tables_comp.h"

int main(int argc, char **argv) {
  (void)argc; (void)argv;
  vk_init("vkcompute", 0);

  VkDescriptorSetLayoutBinding bind[2] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0},
                                          {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0}};
  VkDescriptorSetLayoutCreateInfo dlc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 2, bind};
  VkDescriptorSetLayout dsl; check(vkCreateDescriptorSetLayout(vk.dev, &dlc, 0, &dsl), "vkCreateDescriptorSetLayout");
  VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 8};
  VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 1, &dsl, 1, &push};
  VkPipelineLayout layout; check(vkCreatePipelineLayout(vk.dev, &lc, 0, &layout), "vkCreatePipelineLayout");
  VkShaderModule cs = make_shader(compute_comp, sizeof compute_comp);
  const int32_t mul = 3;
  VkSpecializationMapEntry entry = {0, 0, sizeof mul};
  VkSpecializationInfo spec = {1, &entry, sizeof mul, &mul};
  VkComputePipelineCreateInfo pc = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, 0, 0,
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, cs, "main", &spec}, layout, VK_NULL_HANDLE, -1};
  VkPipeline pipe; check(vkCreateComputePipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &pipe), "vkCreateComputePipelines");

  Buf data = make_buffer(256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, 0);
  Buf up = make_buffer(256, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1), down = make_buffer(256, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  Buf params = make_buffer(16, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, 1);
  for (int i = 0; i < 64; i++) ((int32_t *)up.map)[i] = i - 20;
  const int32_t add[4] = {100, 200, 300, 400}; memcpy(params.map, add, sizeof add);
  memset(down.map, 0, 256);

  VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}};
  VkDescriptorPoolCreateInfo dpc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, 0, 1, 2, sizes};
  VkDescriptorPool pool; check(vkCreateDescriptorPool(vk.dev, &dpc, 0, &pool), "vkCreateDescriptorPool");
  VkDescriptorSetAllocateInfo dsa = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, pool, 1, &dsl};
  VkDescriptorSet set; check(vkAllocateDescriptorSets(vk.dev, &dsa, &set), "vkAllocateDescriptorSets");
  struct { uint32_t tag; VkDescriptorBufferInfo uniform, storage; } infos = {7, {params.buf, 0, 16}, {data.buf, 0, VK_WHOLE_SIZE}};
  VkDescriptorUpdateTemplateEntry te[2] = {{0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, offsetof(__typeof__(infos), storage), sizeof(VkDescriptorBufferInfo)},
                                           {1, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, offsetof(__typeof__(infos), uniform), 0}};
  VkDescriptorUpdateTemplateCreateInfo tc = {VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO, 0, 0, 2, te,
    VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET, dsl, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0};
  VkDescriptorUpdateTemplate tmpl; check(vkCreateDescriptorUpdateTemplate(vk.dev, &tc, 0, &tmpl), "vkCreateDescriptorUpdateTemplate");
  vkUpdateDescriptorSetWithTemplate(vk.dev, set, tmpl, &infos);
  vkDestroyDescriptorUpdateTemplate(vk.dev, tmpl, 0);

  VkCommandBuffer cb = cmd_once();
  VkBufferCopy whole = {0, 0, 256};
  vkCmdCopyBuffer(cb, up.buf, data.buf, 1, &whole);
  memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, 0);
  // first every item: v*3 + add[i%4] - 7; then the first 60 again: v*3 + add[i%4] + 1
  const int32_t first[2] = {-7, 64}, second[2] = {1, 60};
  vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, first);
  vkCmdDispatch(cb, 4, 1, 1);
  memory_barrier(cb, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, second);
  vkCmdDispatch(cb, 4, 1, 1);
  memory_barrier(cb, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  vkCmdCopyBuffer(cb, data.buf, down.buf, 1, &whole);
  memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  cmd_run(cb);

  const int32_t *v = (const int32_t *)down.map; long sum = 0;
  for (int i = 0; i < 64; i++) {
    if (i % 8 == 0) printf("vkcompute:");
    printf(" %d:%d", i, v[i]); sum += v[i];
    if (i % 8 == 7) printf("\n");
  }
  printf("vkcompute: sum %ld\n", sum);

  Buf out = make_buffer(16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1), in = make_buffer(16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1);
  Buf rows = make_buffer(16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1), all = make_buffer(256, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  memset(out.map, 0x11, 16); memset(rows.map, 0x11, 16); memset(all.map, 0, 256);
  for (int i = 0; i < 16; i++) in.map[i] = (unsigned char)(0xa0 + i);
  Img im = make_image(5, 3, 1, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  cb = cmd_once();
  VkBufferCopy from = {5, 1, 13}, into = {0, 103, 6};
  vkCmdCopyBuffer(cb, data.buf, out.buf, 1, &from);
  vkCmdCopyBuffer(cb, in.buf, data.buf, 1, &into);
  vkCmdFillBuffer(cb, data.buf, 192, 16, 0x5a5a5a5au);
  image_barrier(cb, im.img, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy to_image = {128, 7, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {5, 3, 1}};
  vkCmdCopyBufferToImage(cb, data.buf, im.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &to_image);
  image_barrier(cb, im.img, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy packed = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {5, 3, 1}};
  vkCmdCopyImageToBuffer(cb, im.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rows.buf, 1, &packed);
  VkBufferImageCopy apart = {220, 6, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {5, 3, 1}};
  vkCmdCopyImageToBuffer(cb, im.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, data.buf, 1, &apart);
  memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  vkCmdCopyBuffer(cb, data.buf, all.buf, 1, &whole);
  memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  cmd_run(cb);
  // "<what>: <offset>:<byte>..." (a byte is decimal)
  #define BYTES(what, b, first, n) do { printf("vkcompute: %s:", what); for (int i = first; i < (first) + (n); i++) printf(" %d:%u", i, (b)[i]); printf("\n"); } while (0)
  BYTES("bytes 5 to 17 copied out to 1", out.map, 0, 16);
  BYTES("6 bytes copied in at 103", all.map, 100, 12);
  BYTES("filled at 192", all.map, 188, 24);
  BYTES("rows of 7 bytes at 128 into an image, its rows", rows.map, 0, 16);
  BYTES("the image's rows into it 6 bytes apart at 220", all.map, 216, 24);
  int rest = 1;   // the words none of these wrote: as the dispatches left them
  for (int i = 0; i < 64; i++) if (!(i >= 25 && i <= 27) && !(i >= 48 && i <= 51) && !(i >= 55 && i <= 59) && ((const int32_t *)all.map)[i] != v[i]) rest = 0;
  printf("vkcompute: the rest as the dispatches left it: %s\n", rest ? "yes" : "no");

  const int32_t row = 2; spec.pData = &row;
  pc.stage.module = make_shader(tables_comp, sizeof tables_comp);
  VkPipeline tables; check(vkCreateComputePipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &tables), "vkCreateComputePipelines");
#ifdef _WIN32
  const int32_t from_row[2] = {3, 5000};
#else
  const int32_t from_row[2] = {3, 0};
#endif
  cb = cmd_once();
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, tables);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, 0);
  vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 8, from_row);
  vkCmdDispatch(cb, 4, 1, 1);
  memory_barrier(cb, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  vkCmdCopyBuffer(cb, data.buf, all.buf, 1, &whole);
  memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  cmd_run(cb);
  for (int i = 0; i < 64; i++) {
    if (i % 16 == 0) printf("vkcompute: tables");
    if (i != 62) printf(" %d:%d", i, ((const int32_t *)all.map)[i]);
    if (i % 16 == 15) printf("\n");
  }
  check(vkDeviceWaitIdle(vk.dev), "vkDeviceWaitIdle");
  printf("vkcompute: done\n");
  return 0;
}
