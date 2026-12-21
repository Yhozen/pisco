// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vktriangle.c: a render pass that clears (loadOp CLEAR) a 320 x 240 image, a framebuffer, a graphics
// pipeline from SPIR-V (triangle.vert, triangle.frag: a vertex buffer with two attributes, a colour tint in push
// constants, viewport and scissor dynamic) and one triangle with a right angle at the top left, so that a picture
// upside down shows. Then the same pipeline into a second image with a viewport of negative height (Vulkan 1.1,
// VK_KHR_maintenance1): the triangle at the bottom left, in a render pass made, begun and ended with the commands of
// VK_KHR_create_renderpass2 (found by vkGetDeviceProcAddr). Both pictures read back, their checksums and five pixels
// printed. Last, a vertex buffer drawn with, written in the same command buffer (vkCmdUpdateBuffer) and bound the same
// way again: the second draw has the corners written (a back end that keeps what a slot had must still send what was
// written). Every colour is k/255 and every edge misses every pixel's centre, so the pictures are exact.
#include "common.h"
#include "triangle_vert.h"
#include "triangle_frag.h"

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = flag_arg(argc, argv, "--save");
  if (frames < 1) frames = 1;
  vk_init("vktriangle", !flag_arg(argc, argv, "--offscreen"));
  if (!vk.v11) stop("Vulkan 1.1 is needed (a viewport of negative height)");
  if (!vk.rp2) stop("VK_KHR_create_renderpass2 is needed");
  PFN_vkCreateRenderPass2KHR create2 = (PFN_vkCreateRenderPass2KHR)vkGetDeviceProcAddr(vk.dev, "vkCreateRenderPass2KHR");
  PFN_vkCmdBeginRenderPass2KHR begin2 = (PFN_vkCmdBeginRenderPass2KHR)vkGetDeviceProcAddr(vk.dev, "vkCmdBeginRenderPass2KHR");
  PFN_vkCmdEndRenderPass2KHR end2 = (PFN_vkCmdEndRenderPass2KHR)vkGetDeviceProcAddr(vk.dev, "vkCmdEndRenderPass2KHR");
  if (!create2 || !begin2 || !end2) stop("vkGetDeviceProcAddr has no command of VK_KHR_create_renderpass2");

  const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  Img pic = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, usage), flipped = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, usage);

  VkAttachmentDescription at = {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
    VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &ref, 0, 0, 0, 0};
  VkSubpassDependency deps[2] = {
    {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
    {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0}};
  VkRenderPassCreateInfo rc = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &at, 1, &sub, 2, deps};
  VkRenderPass rp; check(vkCreateRenderPass(vk.dev, &rc, 0, &rp), "vkCreateRenderPass");
  // (the same pass in version 2's structures: compatible with the first, which the pipeline is made with)
  VkAttachmentDescription2 at2 = {VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2, 0, 0, at.format, at.samples, at.loadOp, at.storeOp, at.stencilLoadOp, at.stencilStoreOp, at.initialLayout, at.finalLayout};
  VkAttachmentReference2 ref2 = {VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2, 0, 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT};
  VkSubpassDescription2 sub2 = {VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2, 0, 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 0, 1, &ref2, 0, 0, 0, 0};
  VkSubpassDependency2 deps2[2];
  for (int k = 0; k < 2; k++) deps2[k] = (VkSubpassDependency2){VK_STRUCTURE_TYPE_SUBPASS_DEPENDENCY_2, 0, deps[k].srcSubpass, deps[k].dstSubpass, deps[k].srcStageMask, deps[k].dstStageMask, deps[k].srcAccessMask, deps[k].dstAccessMask, 0, 0};
  VkRenderPassCreateInfo2 rc2 = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2, 0, 0, 1, &at2, 1, &sub2, 2, deps2, 0, 0};
  VkRenderPass rp2; check(create2(vk.dev, &rc2, 0, &rp2), "vkCreateRenderPass2KHR");
  VkFramebuffer fb[2];
  VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, rp, 1, &pic.view, W, H, 1};
  check(vkCreateFramebuffer(vk.dev, &fc, 0, &fb[0]), "vkCreateFramebuffer");
  fc.renderPass = rp2; fc.pAttachments = &flipped.view; check(vkCreateFramebuffer(vk.dev, &fc, 0, &fb[1]), "vkCreateFramebuffer");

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
  VkGraphicsPipelineCreateInfo pc = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, stages, &vi, &ia, 0, &vp, &rs, &ms, 0, &cb, &ds,
    layout, rp, 0, VK_NULL_HANDLE, -1};
  VkPipeline pipe; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &pipe), "vkCreateGraphicsPipelines");

  // the triangle's corners at pixels (0,0), (240,0), (0,180) of the picture (y down, as Vulkan's clip space): its
  // long edge is 3x + 4y = 720, which no pixel's centre is on. Its colour 51,0,51 at every vertex.
  const float verts[3][6] = {{-1.0f, -1.0f, 0.2f, 0.0f, 0.2f, 1.0f}, {0.5f, -1.0f, 0.2f, 0.0f, 0.2f, 1.0f}, {-1.0f, 0.5f, 0.2f, 0.0f, 0.2f, 1.0f}};
  Buf vbuf = make_buffer(sizeof verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 1);
  memcpy(vbuf.map, verts, sizeof verts);

  VkCommandBuffer scene = cmd_alloc(); cmd_begin(scene, 0);
  const float tint[2][4] = {{0.6f, 0.4f, 0.0f, 0.0f}, {0.0f, 0.6f, 0.6f, 0.0f}};   // 204,102,51 and 51,153,204
  VkClearValue clear = {{{0.0f, 0.2f, 0.4f, 1.0f}}};   // 0,51,102
  for (int i = 0; i < 2; i++) {
    VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, i ? rp2 : rp, fb[i], {{0, 0}, {W, H}}, 1, &clear};
    VkSubpassBeginInfo sb = {VK_STRUCTURE_TYPE_SUBPASS_BEGIN_INFO, 0, VK_SUBPASS_CONTENTS_INLINE};
    if (i) begin2(scene, &bi, &sb); else vkCmdBeginRenderPass(scene, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(scene, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VkViewport view = i == 0 ? (VkViewport){0, 0, W, H, 0, 1} : (VkViewport){0, H, W, -(float)H, 0, 1};
    vkCmdSetViewport(scene, 0, 1, &view);
    VkRect2D sc = {{0, 0}, {W, H}}; vkCmdSetScissor(scene, 0, 1, &sc);
    VkDeviceSize off = 0; vkCmdBindVertexBuffers(scene, 0, 1, &vbuf.buf, &off);
    vkCmdPushConstants(scene, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, tint[i]);
    vkCmdDraw(scene, 3, 1, 0, 0);
    VkSubpassEndInfo se = {VK_STRUCTURE_TYPE_SUBPASS_END_INFO, 0};
    if (i) end2(scene, &se); else vkCmdEndRenderPass(scene);
  }
  check(vkEndCommandBuffer(scene), "vkEndCommandBuffer");

  run_frames(scene, frames, &pic);
  unsigned char *p = read_image(&pic, 0), *q = read_image(&flipped, 0);
  print_picture("", p, W, H);
  print_picture("negative viewport height: ", q, W, H);
  if (save) write_png("vktriangle.png", p, W, H);
  // the same triangle, then turned by half a turn: its corners at (320,240), (80,240), (320,60), its long edge 3x + 4y =
  // 1200. The buffer is the GPU's own: what is in it changes by the command buffer's work only
  const float turned[3][6] = {{1.0f, 1.0f, 0.2f, 0.0f, 0.2f, 1.0f}, {-0.5f, 1.0f, 0.2f, 0.0f, 0.2f, 1.0f}, {1.0f, -0.5f, 0.2f, 0.0f, 0.2f, 1.0f}};
  Buf own = make_buffer(sizeof verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, 0);
  VkCommandBuffer twice = cmd_alloc(); cmd_begin(twice, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
  for (int i = 0; i < 2; i++) {
    memory_barrier(twice, VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdUpdateBuffer(twice, own.buf, 0, sizeof verts, i ? turned : verts);
    memory_barrier(twice, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT);
    VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp, fb[0], {{0, 0}, {W, H}}, 1, &clear};
    vkCmdBeginRenderPass(twice, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(twice, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    VkViewport view = {0, 0, W, H, 0, 1}; vkCmdSetViewport(twice, 0, 1, &view);
    VkRect2D sc = {{0, 0}, {W, H}}; vkCmdSetScissor(twice, 0, 1, &sc);
    VkDeviceSize off = 0; vkCmdBindVertexBuffers(twice, 0, 1, &own.buf, &off);
    vkCmdPushConstants(twice, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, tint[0]);
    vkCmdDraw(twice, 3, 1, 0, 0);
    vkCmdEndRenderPass(twice);
  }
  cmd_run(twice);
  unsigned char *t = read_image(&pic, 0);
  print_picture("the vertices written between two draws: ", t, W, H);
  printf("vktriangle: %d frames\n", frames);
  free(p); free(q); free(t);
  return 0;
}
