// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkpush.c: many draws in one command buffer, each with its own push constants (push.vert, push.frag:
// a rectangle and its colour, read by both stages, no vertex buffer). The picture of 320 x 240 is cells of 4 x 4
// pixels, 80 a row and 60 rows: 4800 draws, one a cell, in one render pass. A runtime that keeps a fixed number of
// push constants' values for a submit draws the cells past it wrongly or not at all. Every edge is on a pixel
// boundary and every colour is k/255, so the picture is exact; read back, its checksum and five pixels, and the colour
// of nine cells (the first, the last, and those around 1024 and 2048) printed. Then four quarters of the picture with a
// fragment shader that reads push constants past offset 0 only (fog.frag, as vkQuake's: the block it declares starts at
// 64), its colour and the bytes before it, which are not the colour, new for each.
#include "common.h"
#include "push_vert.h"
#include "push_frag.h"
#include "fog_frag.h"

#define COLS (W / 4)
#define ROWS (H / 4)

// cell i's colour: red from its column, green from its row, blue from its number
static void cell_colour(int i, unsigned char c[3]) { c[0] = (unsigned char)((i % COLS) * 3); c[1] = (unsigned char)((i / COLS) * 4); c[2] = (unsigned char)(i * 7); }

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = flag_arg(argc, argv, "--save");
  if (frames < 1) frames = 1;
  vk_init("vkpush", !flag_arg(argc, argv, "--offscreen"));

  Img pic = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  VkAttachmentDescription at = {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
    VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &ref, 0, 0, 0, 0};
  VkSubpassDependency deps[2] = {
    {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
    {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0}};
  VkRenderPassCreateInfo rc = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &at, 1, &sub, 2, deps};
  VkRenderPass rp; check(vkCreateRenderPass(vk.dev, &rc, 0, &rp), "vkCreateRenderPass");
  VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, rp, 1, &pic.view, W, H, 1};
  VkFramebuffer fb; check(vkCreateFramebuffer(vk.dev, &fc, 0, &fb), "vkCreateFramebuffer");

  VkShaderModule vs = make_shader(push_vert, sizeof push_vert), fs = make_shader(push_frag, sizeof push_frag), fog = make_shader(fog_frag, sizeof fog_frag);
  VkPushConstantRange push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80};
  VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 0, 0, 1, &push};
  VkPipelineLayout layout; check(vkCreatePipelineLayout(vk.dev, &lc, 0, &layout), "vkCreatePipelineLayout");
  VkPipelineShaderStageCreateInfo stages[2] = {
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", 0},
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", 0}};
  VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, 0, 0, 0, 0, 0, 0};
  VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, VK_FALSE};
  VkViewport view = {0, 0, W, H, 0, 1}; VkRect2D sc = {{0, 0}, {W, H}};
  VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, &view, 1, &sc};
  VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL,
    VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
  VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState ba = {VK_FALSE, 0, 0, 0, 0, 0, 0, 0xF};
  VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &ba, {0, 0, 0, 0}};
  VkGraphicsPipelineCreateInfo pc = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, stages, &vi, &ia, 0, &vp, &rs, &ms, 0, &cb, 0,
    layout, rp, 0, VK_NULL_HANDLE, -1};
  VkPipeline pipe; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &pipe), "vkCreateGraphicsPipelines");
  stages[1].module = fog;
  VkPipeline fogpipe; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &fogpipe), "vkCreateGraphicsPipelines (fog)");

  VkCommandBuffer scene = cmd_alloc(); cmd_begin(scene, 0);
  VkClearValue clear = {{{0.0f, 0.0f, 0.0f, 1.0f}}};
  VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp, fb, {{0, 0}, {W, H}}, 1, &clear};
  vkCmdBeginRenderPass(scene, &bi, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(scene, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
  for (int i = 0; i < COLS * ROWS; i++) {
    int x = (i % COLS) * 4, y = (i / COLS) * 4;
    unsigned char c[3]; cell_colour(i, c);
    float v[8] = {x / 160.0f - 1.0f, y / 120.0f - 1.0f, (x + 4) / 160.0f - 1.0f, (y + 4) / 120.0f - 1.0f, c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, 1.0f};
    vkCmdPushConstants(scene, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32, v);
    vkCmdDraw(scene, 4, 1, 0, 0);
  }
  vkCmdEndRenderPass(scene);
  check(vkEndCommandBuffer(scene), "vkEndCommandBuffer");

  run_frames(scene, frames, &pic);
  unsigned char *p = read_image(&pic, 0);
  if (save) write_png("vkpush.png", p, W, H);
  print_picture("", p, W, H);
  // nine cells, what each has at its centre, and how many of all the cells are not wholly the colour they were drawn
  // with (in Node, which keeps no texels, this line is not compared)
  static const int cells[9] = {0, 1, 1023, 1024, 1025, 2047, 2048, 4000, COLS * ROWS - 1};
  printf("%s: %d draws; cells", prog, COLS * ROWS);
  for (int k = 0; k < 9; k++) {
    int i = cells[k];
    const unsigned char *q = p + 4 * (((i / COLS) * 4 + 2) * W + (i % COLS) * 4 + 2);
    printf(" %d:%u,%u,%u", i, q[0], q[1], q[2]);
  }
  int bad = 0;
  for (int i = 0; i < COLS * ROWS; i++) {
    unsigned char c[3]; cell_colour(i, c);
    for (int yy = 0; yy < 4; yy++) for (int xx = 0; xx < 4; xx++) {
      const unsigned char *q = p + 4 * (((i / COLS) * 4 + yy) * W + (i % COLS) * 4 + xx);
      if (q[0] != c[0] || q[1] != c[1] || q[2] != c[2] || q[3] != 255) { bad++; yy = 4; break; }
    }
  }
  printf("; not their colour %d\n", bad);

  // the four quarters: red, green and blue 10, 20 and 30 times the quarter's number and one, alpha 200 and more
  VkCommandBuffer cb4 = cmd_once();
  vkCmdBeginRenderPass(cb4, &bi, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(cb4, VK_PIPELINE_BIND_POINT_GRAPHICS, fogpipe);
  for (int i = 0; i < 4; i++) {
    float x = (float)(i % 2), y = (float)(i / 2), k = (i + 1) / 255.0f, v[20] = {x - 1, y - 1, x, y};
    for (int j = 4; j < 16; j++) v[j] = 1.0f;
    v[16] = 10 * k; v[17] = 20 * k; v[18] = 30 * k; v[19] = (200 + i) / 255.0f;
    vkCmdPushConstants(cb4, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, v);
    vkCmdDraw(cb4, 4, 1, 0, 0);
  }
  vkCmdEndRenderPass(cb4);
  cmd_run(cb4);
  p = read_image(&pic, 0);
  printf("%s: push constants read past offset 0 only:", prog);
  for (int i = 0; i < 4; i++) { const unsigned char *q = p + 4 * ((H / 4 + i / 2 * (H / 2)) * W + W / 4 + i % 2 * (W / 2)); printf(" %d:%u,%u,%u,%u", i, q[0], q[1], q[2], q[3]); }
  printf("\n");
  printf("%s: %d frames\n", prog, frames);
  return 0;
}
