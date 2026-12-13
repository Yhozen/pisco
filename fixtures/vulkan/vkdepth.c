// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkdepth.c: a render pass with a colour attachment and a depth attachment (D32_SFLOAT), both cleared
// (colour 0,52,102; depth 1), and quads drawn with an index buffer (16-bit) and depth test LESS (depth.vert,
// depth.frag: a position with its depth and a colour, and an offset from a second vertex buffer read once an
// instance): one quad twice by vkCmdDrawIndexed with two instances, a nearer one by vkCmdDrawIndexed with a vertex
// offset, a farther one by vkCmdDrawIndexedIndirect (its arguments in a buffer), each partly behind or in front of the
// others; then a nearer half-transparent grey quad with a second pipeline: blending (source alpha, one minus source
// alpha; the alpha kept), depth test LESS and no depth write. The picture and the depth attachment read back: the
// picture's checksum and five pixels, the colour of a pixel in each region and the depth there.
// Every edge is on a pixel boundary (no pixel's centre on one), and every blended colour is the mean of two even
// levels, so the pictures are exact.
#include "common.h"
#include "depth_vert.h"
#include "depth_frag.h"

// a quad over pixels [x0, x1) x [y0, y1) of the picture at depth z: its corners in clip space (y down)
static void quad(float *v, int x0, int y0, int x1, int y1, float z, const unsigned char rgb[3], float a) {
  const int xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1};
  for (int k = 0; k < 4; k++, v += 7) {
    v[0] = xs[k] / 160.0f - 1.0f; v[1] = ys[k] / 120.0f - 1.0f; v[2] = z;
    v[3] = rgb[0] / 255.0f; v[4] = rgb[1] / 255.0f; v[5] = rgb[2] / 255.0f; v[6] = a;
  }
}

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = flag_arg(argc, argv, "--save");
  if (frames < 1) frames = 1;
  vk_init("vkdepth", !flag_arg(argc, argv, "--offscreen"));

  Img pic = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  Img depth = make_image(W, H, 1, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  VkImageViewCreateInfo dvc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, depth.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_D32_SFLOAT, {0, 0, 0, 0},
    {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
  check(vkCreateImageView(vk.dev, &dvc, 0, &depth.view), "vkCreateImageView (depth)");

  VkAttachmentDescription at[2] = {
    {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
      VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
    {0, VK_FORMAT_D32_SFLOAT, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
      VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL}};
  VkAttachmentReference cref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, dref = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &cref, 0, &dref, 0, 0};
  const VkPipelineStageFlags draw_stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  const VkAccessFlags draw_writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  VkSubpassDependency deps[2] = {
    {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, draw_stages, VK_ACCESS_TRANSFER_READ_BIT, draw_writes | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0},
    {0, VK_SUBPASS_EXTERNAL, draw_stages, VK_PIPELINE_STAGE_TRANSFER_BIT, draw_writes, VK_ACCESS_TRANSFER_READ_BIT, 0}};
  VkRenderPassCreateInfo rc = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 2, at, 1, &sub, 2, deps};
  VkRenderPass rp; check(vkCreateRenderPass(vk.dev, &rc, 0, &rp), "vkCreateRenderPass");
  VkImageView views[2] = {pic.view, depth.view};
  VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, rp, 2, views, W, H, 1};
  VkFramebuffer fb; check(vkCreateFramebuffer(vk.dev, &fc, 0, &fb), "vkCreateFramebuffer");

  VkShaderModule vs = make_shader(depth_vert, sizeof depth_vert), fs = make_shader(depth_frag, sizeof depth_frag);
  VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 0, 0, 0, 0};
  VkPipelineLayout layout; check(vkCreatePipelineLayout(vk.dev, &lc, 0, &layout), "vkCreatePipelineLayout");
  VkPipelineShaderStageCreateInfo stages[2] = {
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", 0},
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", 0}};
  VkVertexInputBindingDescription vb[2] = {{0, 28, VK_VERTEX_INPUT_RATE_VERTEX}, {1, 8, VK_VERTEX_INPUT_RATE_INSTANCE}};
  VkVertexInputAttributeDescription va[3] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 12}, {2, 1, VK_FORMAT_R32G32_SFLOAT, 0}};
  VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, 0, 0, 2, vb, 3, va};
  VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
  VkViewport view = {0, 0, W, H, 0, 1}; VkRect2D sc = {{0, 0}, {W, H}};
  VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, &view, 1, &sc};
  VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL,
    VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
  VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT};
  VkPipelineDepthStencilStateCreateInfo dss = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, 0, 0, VK_TRUE, VK_TRUE, VK_COMPARE_OP_LESS};
  VkPipelineColorBlendAttachmentState ba = {VK_FALSE, 0, 0, 0, 0, 0, 0, 0xF};
  VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &ba, {0, 0, 0, 0}};
  VkGraphicsPipelineCreateInfo pc = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, stages, &vi, &ia, 0, &vp, &rs, &ms, &dss, &cb, 0,
    layout, rp, 0, VK_NULL_HANDLE, -1};
  VkPipeline solid; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &solid), "vkCreateGraphicsPipelines (solid)");
  // the second: blended, tested against the depth but not writing it
  VkPipelineDepthStencilStateCreateInfo dss2 = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, 0, 0, VK_TRUE, VK_FALSE, VK_COMPARE_OP_LESS};
  VkPipelineColorBlendAttachmentState ba2 = {VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD,
    VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0xF};
  VkPipelineColorBlendStateCreateInfo cb2 = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &ba2, {0, 0, 0, 0}};
  pc.pDepthStencilState = &dss2; pc.pColorBlendState = &cb2;
  VkPipeline blended; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &blended), "vkCreateGraphicsPipelines (blended)");

  // four quads of four vertices: A red at depth 0.5 (drawn twice, the second instance 80 pixels to the right), B green
  // at 0.25, C blue at 0.75, D grey at 0.1 with alpha 0.5
  static const unsigned char red[3] = {204, 0, 0}, green[3] = {0, 204, 0}, blue[3] = {0, 0, 204}, grey[3] = {154, 154, 154};
  float verts[16 * 7];
  quad(verts, 40, 40, 120, 120, 0.5f, red, 1.0f);
  quad(verts + 28, 80, 80, 160, 160, 0.25f, green, 1.0f);
  quad(verts + 56, 60, 100, 140, 180, 0.75f, blue, 1.0f);
  quad(verts + 84, 100, 60, 220, 140, 0.1f, grey, 0.5f);
  const float offsets[2][2] = {{0.0f, 0.0f}, {0.5f, 0.0f}};
  const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
  const uint32_t args[5] = {6, 1, 0, 8, 0};   // C: index count, instances, first index, vertex offset, first instance
  Buf vbuf = make_buffer(sizeof verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 1), obuf = make_buffer(sizeof offsets, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 1);
  Buf ibuf = make_buffer(sizeof indices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, 1), abuf = make_buffer(sizeof args, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, 1);
  memcpy(vbuf.map, verts, sizeof verts); memcpy(obuf.map, offsets, sizeof offsets); memcpy(ibuf.map, indices, sizeof indices); memcpy(abuf.map, args, sizeof args);

  VkCommandBuffer scene = cmd_alloc(); cmd_begin(scene, 0);
  VkClearValue clears[2] = {{{{0.0f, 52 / 255.0f, 102 / 255.0f, 1.0f}}}, {.depthStencil = {1.0f, 0}}};
  VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp, fb, {{0, 0}, {W, H}}, 2, clears};
  vkCmdBeginRenderPass(scene, &bi, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(scene, VK_PIPELINE_BIND_POINT_GRAPHICS, solid);
  VkBuffer bufs[2] = {vbuf.buf, obuf.buf}; VkDeviceSize offs[2] = {0, 0};
  vkCmdBindVertexBuffers(scene, 0, 2, bufs, offs);
  vkCmdBindIndexBuffer(scene, ibuf.buf, 0, VK_INDEX_TYPE_UINT16);
  vkCmdDrawIndexed(scene, 6, 2, 0, 0, 0);          // A, two instances
  vkCmdDrawIndexed(scene, 6, 1, 0, 4, 0);          // B, its vertices 4 on
  vkCmdDrawIndexedIndirect(scene, abuf.buf, 0, 1, sizeof args);   // C
  vkCmdBindPipeline(scene, VK_PIPELINE_BIND_POINT_GRAPHICS, blended);
  vkCmdDrawIndexed(scene, 6, 1, 0, 12, 0);         // D
  vkCmdEndRenderPass(scene);
  check(vkEndCommandBuffer(scene), "vkEndCommandBuffer");

  run_frames(scene, frames, &pic);
  unsigned char *p = read_image(&pic, 0);
  if (save) write_png("vkdepth.png", p, W, H);
  print_picture("", p, W, H);
  // a pixel in each region: what it is, and its colour (in Node, which keeps no texels, these lines are not compared)
  static const struct { unsigned x, y; const char *what; } at_[] = {
    {50, 50, "A"}, {90, 90, "B over A"}, {70, 170, "C"}, {70, 110, "A over C"}, {130, 150, "B over C"}, {190, 50, "A's second instance"},
    {150, 100, "D on B"}, {190, 90, "D on A's second instance"}, {210, 70, "D on the clear"}, {300, 200, "the clear"}};
  const unsigned n_at = sizeof at_ / sizeof at_[0];
  printf("%s: colours", prog);
  for (unsigned i = 0; i < n_at; i++) { const unsigned char *q = p + 4 * (at_[i].y * W + at_[i].x); printf(" %u:%u,%u,%u,%u", i, q[0], q[1], q[2], q[3]); }
  printf("\n");
  // the depth attachment's values there
  Buf db = make_buffer((VkDeviceSize)W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  VkCommandBuffer rb = cmd_once();
  VkBufferImageCopy r = {0, 0, 0, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, {0, 0, 0}, {W, H, 1}};
  vkCmdCopyImageToBuffer(rb, depth.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, db.buf, 1, &r);
  memory_barrier(rb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  cmd_run(rb);
  const float *dv = (const float *)db.map;
  printf("%s: depths", prog);
  for (unsigned i = 0; i < n_at; i++) printf(" %u:%.4f", i, dv[at_[i].y * W + at_[i].x]);
  printf("\n");
  printf("%s: %d frames\n", prog, frames);
  return 0;
}
