// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkdraws.c, a benchmark (tests/gfx/vulkan.sh does not run it): what a draw costs the GPU back end when
// each has its own push constants. DRAWS small triangles a frame (triangle.vert, triangle.frag) on a grid of 32 x 32,
// the command buffer recorded again every frame, two in flight; every 16th draw sets the scissor again. Presented
// through the swap chain (a Windows program only).
// To run it (Chrome on this machine's GPU; the page prints the frames a second between the session's two shots):
//   fixtures/vulkan/build.sh out/vulkan
//   node tools/shader-prep.mjs out/vulkan/game/*.exe --out out/vulkan/game/shaders
//   BASE=windows-x64 tools/build-app.sh out/vulkan/game/vkdraws.exe out/vulkan/bench-vkdraws
//   GPU=host SW_CLOCK=16667 SW_SESSION=fixtures/vulkan/sessions/vkdraws.json \
//     node tools/run-chrome.mjs out/vulkan/bench-vkdraws/app.wasm out/vulkan/game/vkdraws.exe
#include "common.h"
#include "triangle_vert.h"
#include "triangle_frag.h"
#ifndef DRAWS
#define DRAWS 4000
#endif
int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 100000);
  vk_init("vkdraws", 1);
  Img pic = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  VkAttachmentDescription at = {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
    VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &ref, 0, 0, 0, 0};
  VkRenderPassCreateInfo rc = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &at, 1, &sub, 0, 0};
  VkRenderPass rp; check(vkCreateRenderPass(vk.dev, &rc, 0, &rp), "vkCreateRenderPass");
  VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, rp, 1, &pic.view, W, H, 1};
  VkFramebuffer fb; check(vkCreateFramebuffer(vk.dev, &fc, 0, &fb), "vkCreateFramebuffer");
  VkShaderModule vs = make_shader(triangle_vert, sizeof triangle_vert), fs = make_shader(triangle_frag, sizeof triangle_frag);
  VkPushConstantRange push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
  VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 0, 0, 1, &push};
  VkPipelineLayout layout; check(vkCreatePipelineLayout(vk.dev, &lc, 0, &layout), "vkCreatePipelineLayout");
  VkPipelineShaderStageCreateInfo stages[2] = {
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", 0},
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", 0}};
  VkVertexInputBindingDescription vb = {0, 24, VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription va[2] = {{0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 8}};
  VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, 0, 0, 1, &vb, 2, va};
  VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
  VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, 0, 1, 0};
  VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL,
    VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
  VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState ba = {VK_FALSE, 0, 0, 0, 0, 0, 0, 0xF};
  VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &ba, {0, 0, 0, 0}};
  VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, 0, 0, 2, dyn};
  VkGraphicsPipelineCreateInfo pc = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, stages, &vi, &ia, 0, &vp, &rs, &ms, 0, &cb, &ds, layout, rp, 0, VK_NULL_HANDLE, -1};
  VkPipeline pipe; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &pipe), "vkCreateGraphicsPipelines");
  // 1024 small triangles on a 32 x 32 grid
  static float verts[1024][3][6];
  for (int k = 0; k < 1024; k++) {
    float x = -1.0f + (k % 32) / 16.0f, y = -1.0f + (k / 32) / 16.0f, s = 1.0f / 20;
    float v[3][2] = {{x, y}, {x + s, y}, {x, y + s}};
    for (int j = 0; j < 3; j++) { verts[k][j][0] = v[j][0]; verts[k][j][1] = v[j][1]; verts[k][j][2] = 0.2f; verts[k][j][3] = 0; verts[k][j][4] = 0.2f; verts[k][j][5] = 1; }
  }
  Buf vbuf = make_buffer(sizeof verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 1); memcpy(vbuf.map, verts, sizeof verts);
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
    VkViewport view = {0, 0, W, H, 0, 1}; vkCmdSetViewport(c, 0, 1, &view);
    VkDeviceSize off = 0; vkCmdBindVertexBuffers(c, 0, 1, &vbuf.buf, &off);
    for (int i = 0; i < DRAWS; i++) {
      if (!(i & 15)) { VkRect2D sc = {{0, 0}, {W, H}}; vkCmdSetScissor(c, 0, 1, &sc); }
      float tint[4] = {(i & 7) / 8.0f, ((i >> 3) & 7) / 8.0f, (f & 7) / 8.0f, 0};
      vkCmdPushConstants(c, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, tint);
      vkCmdDraw(c, 3, 1, 3 * (i & 1023), 0);
    }
    vkCmdEndRenderPass(c);
    check(vkEndCommandBuffer(c), "vkEndCommandBuffer");
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &c, 0, 0};
    check(vkQueueSubmit(vk.q, 1, &si, fe), "vkQueueSubmit");
    present(&pic);
  }
  printf("vkdraws: %d frames\n", frames);
  return 0;
}
