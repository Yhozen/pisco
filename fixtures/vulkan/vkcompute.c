// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkcompute.c: a compute pipeline from SPIR-V (compute.comp) with a storage buffer (device-local,
// filled from and read back through host-visible buffers), a uniform buffer, push constants and a specialization
// constant (MUL = 3, a plain OpSpecConstant used as a multiplier). Two dispatches of 4 groups of 16 with other push
// constants and a barrier between them; the 64 integers and their sum printed.
#include "common.h"
#include "compute_comp.h"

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
  VkDescriptorBufferInfo bi[2] = {{data.buf, 0, VK_WHOLE_SIZE}, {params.buf, 0, 16}};
  VkWriteDescriptorSet wr[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 0, &bi[0], 0},
                                {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 0, &bi[1], 0}};
  vkUpdateDescriptorSets(vk.dev, 2, wr, 0, 0);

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
  check(vkDeviceWaitIdle(vk.dev), "vkDeviceWaitIdle");
  printf("vkcompute: done\n");
  return 0;
}
