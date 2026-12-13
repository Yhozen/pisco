// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vksets.c, a benchmark (tests/gfx/vulkan.sh does not run it): what a draw costs the GPU back end when
// each binds another descriptor set. DRAWS quads a frame (sets.vert, sets.frag), recorded again every frame; each
// binds one of 16 sets (a dynamic uniform buffer: the quad's rectangle and tint, at its own dynamic offset; a combined
// image sampler: one of 16 textures of 4 x 4). Presented through the swap chain (a Windows program only).
// To run it (Chrome on this machine's GPU; the page prints the frames a second between the session's two shots):
//   fixtures/vulkan/build.sh out/vulkan
//   node tools/shader-prep.mjs out/vulkan/game/*.exe --out out/vulkan/game/shaders
//   BASE=windows-x64 tools/build-app.sh out/vulkan/game/vksets.exe out/vulkan/bench-vksets
//   GPU=host SW_CLOCK=16667 SW_SESSION=fixtures/vulkan/sessions/vksets.json \
//     node tools/run-chrome.mjs out/vulkan/bench-vksets/app.wasm out/vulkan/game/vksets.exe
#include "common.h"
#include "sets_vert.h"
#include "sets_frag.h"
#ifndef DRAWS
#define DRAWS 4000
#endif
#define SETS 16
int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 100000);
  vk_init("vksets", 1);
  Img pic = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  VkAttachmentDescription at = {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
    VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &ref, 0, 0, 0, 0};
  VkRenderPassCreateInfo rc = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &at, 1, &sub, 0, 0};
  VkRenderPass rp; check(vkCreateRenderPass(vk.dev, &rc, 0, &rp), "vkCreateRenderPass");
  VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, rp, 1, &pic.view, W, H, 1};
  VkFramebuffer fb; check(vkCreateFramebuffer(vk.dev, &fc, 0, &fb), "vkCreateFramebuffer");

  // 16 textures of 4 x 4, each one colour, uploaded through one buffer
  Img tex[SETS]; Buf up = make_buffer(SETS * 64, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1);
  for (int t = 0; t < SETS; t++) for (int p = 0; p < 16; p++) { unsigned char *q = up.map + t * 64 + p * 4; q[0] = (unsigned char)(t * 16); q[1] = (unsigned char)(255 - t * 16); q[2] = (unsigned char)(p * 16); q[3] = 255; }
  VkCommandBuffer cu = cmd_once();
  for (int t = 0; t < SETS; t++) {
    tex[t] = make_image(4, 4, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    image_barrier(cu, tex[t].img, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy r = {t * 64, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {4, 4, 1}};
    vkCmdCopyBufferToImage(cu, up.buf, tex[t].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    image_barrier(cu, tex[t].img, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
  }
  cmd_run(cu);
  VkSamplerCreateInfo sci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sci.magFilter = sci.minFilter = VK_FILTER_NEAREST; sci.maxLod = 0;
  sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  VkSampler smp; check(vkCreateSampler(vk.dev, &sci, 0, &smp), "vkCreateSampler");

  // the objects' uniforms: DRAWS of 256 bytes (rect, tint)
  Buf ubo = make_buffer((VkDeviceSize)DRAWS * 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, 1);
  for (int i = 0; i < DRAWS; i++) {
    float *u = (float *)(ubo.map + (size_t)i * 256); int k = i % 1024; float x = -1.0f + (k % 32) / 16.0f, y = -1.0f + (k / 32) / 16.0f;
    u[0] = x; u[1] = y; u[2] = x + 1.0f / 20; u[3] = y + 1.0f / 20; u[4] = 1; u[5] = (i & 7) / 8.0f + 0.125f; u[6] = 1; u[7] = 1;
  }
  VkDescriptorSetLayoutBinding lb[2] = {{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, 0},
                                        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0}};
  VkDescriptorSetLayoutCreateInfo lci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 2, lb};
  VkDescriptorSetLayout dsl; check(vkCreateDescriptorSetLayout(vk.dev, &lci, 0, &dsl), "vkCreateDescriptorSetLayout");
  VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, SETS}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SETS}};
  VkDescriptorPoolCreateInfo pci = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, 0, SETS, 2, ps};
  VkDescriptorPool pool; check(vkCreateDescriptorPool(vk.dev, &pci, 0, &pool), "vkCreateDescriptorPool");
  VkDescriptorSet sets[SETS]; VkDescriptorSetLayout dsls[SETS]; for (int t = 0; t < SETS; t++) dsls[t] = dsl;
  VkDescriptorSetAllocateInfo dai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, pool, SETS, dsls};
  check(vkAllocateDescriptorSets(vk.dev, &dai, sets), "vkAllocateDescriptorSets");
  for (int t = 0; t < SETS; t++) {
    VkDescriptorBufferInfo bi = {ubo.buf, 0, 32}; VkDescriptorImageInfo ii = {smp, tex[t].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wr[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, sets[t], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 0, &bi, 0},
                                  {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, sets[t], 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, 0, 0}};
    vkUpdateDescriptorSets(vk.dev, 2, wr, 0, 0);
  }

  VkShaderModule vs = make_shader(sets_vert, sizeof sets_vert), fs = make_shader(sets_frag, sizeof sets_frag);
  VkPipelineLayoutCreateInfo plc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 1, &dsl, 0, 0};
  VkPipelineLayout layout; check(vkCreatePipelineLayout(vk.dev, &plc, 0, &layout), "vkCreatePipelineLayout");
  VkPipelineShaderStageCreateInfo stages[2] = {
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", 0},
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", 0}};
  VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, VK_FALSE};
  VkViewport view = {0, 0, W, H, 0, 1}; VkRect2D sc = {{0, 0}, {W, H}};
  VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, &view, 1, &sc};
  VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL,
    VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
  VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState ba = {VK_FALSE, 0, 0, 0, 0, 0, 0, 0xF};
  VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &ba, {0, 0, 0, 0}};
  VkGraphicsPipelineCreateInfo gpc = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, stages, &vi, &ia, 0, &vp, &rs, &ms, 0, &cb, 0, layout, rp, 0, VK_NULL_HANDLE, -1};
  VkPipeline pipe; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &gpc, 0, &pipe), "vkCreateGraphicsPipelines");

  VkCommandBuffer cbs[2] = {cmd_alloc(), cmd_alloc()}; VkFence fences[2] = {make_fence(1), make_fence(1)};
  present_init();
  for (int f = 0; f < frames; f++) {
    VkCommandBuffer c = cbs[f & 1]; VkFence fe = fences[f & 1];
    check(vkWaitForFences(vk.dev, 1, &fe, VK_TRUE, UINT64_MAX), "wait"); check(vkResetFences(vk.dev, 1, &fe), "reset");
    check(vkResetCommandBuffer(c, 0), "vkResetCommandBuffer"); cmd_begin(c, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
    VkClearValue clear = {{{0.0f, 0.2f, 0.4f, 1.0f}}};
    VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp, fb, {{0, 0}, {W, H}}, 1, &clear};
    vkCmdBeginRenderPass(c, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    for (int i = 0; i < DRAWS; i++) {
      uint32_t off = (uint32_t)i * 256;
      vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sets[(i + f) % SETS], 1, &off);
      vkCmdDraw(c, 4, 1, 0, 0);
    }
    vkCmdEndRenderPass(c);
    check(vkEndCommandBuffer(c), "vkEndCommandBuffer");
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &c, 0, 0};
    check(vkQueueSubmit(vk.q, 1, &si, fe), "vkQueueSubmit");
    present(&pic);
  }
  printf("vksets: %d frames\n", frames);
  return 0;
}
