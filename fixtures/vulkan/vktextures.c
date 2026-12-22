// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vktextures.c: two images of 4 x 4 with 3 levels each, every texel its own colour, uploaded from one
// staging buffer by vkCmdCopyBufferToImage (three regions each); one bound as a COMBINED_IMAGE_SAMPLER, the other as a
// SAMPLED_IMAGE with a separate SAMPLER (nearest filtering, nearest mip). Six quads of 80 x 80 pixels (textures.vert,
// textures.frag), each one level of one image (textureLod), drawn into a 320 x 240 image and read back: every
// texel's colour at the centre of its square, and the picture's checksum and five pixels. Then once more, with level 1
// of the first image cleared (vkCmdClearColorImage) in the same command buffer before the draws, and no draw into it:
// that quad has the clear's colour, the others their texels.
#include "common.h"
#include "textures_vert.h"
#include "textures_frag.h"

#define LEVELS 3
// the texel (x,y) of `level` of image `img`: red and green from where it is, blue from the image and the level
static void texel(int img, int level, int x, int y, unsigned char *t) {
  t[0] = 16 + 64 * x; t[1] = 16 + 64 * y; t[2] = img == 0 ? 50 + 40 * level : 200 - 40 * level; t[3] = 255 - 10 * (x + y);
}
// the quad of image `img` at `level`: its top left pixel
static int quad_x(int level) { return 20 + 100 * level; }
static int quad_y(int img) { return 20 + 120 * img; }

int main(int argc, char **argv) {
  int frames = frames_arg(argc, argv, 10), save = flag_arg(argc, argv, "--save");
  if (frames < 1) frames = 1;
  vk_init("vktextures", !flag_arg(argc, argv, "--offscreen"));

  // the two images and their texels, all six levels in one staging buffer
  Img tex[2]; VkDeviceSize offset[2][LEVELS], at = 0;
  for (int i = 0; i < 2; i++) {
    tex[i] = make_image(4, 4, LEVELS, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    for (int l = 0; l < LEVELS; l++) { offset[i][l] = at; at += (VkDeviceSize)(4 >> l) * (4 >> l) * 4; }
  }
  Buf staging = make_buffer(at, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1);
  for (int i = 0; i < 2; i++) for (int l = 0; l < LEVELS; l++) {
    int n = 4 >> l;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) texel(i, l, x, y, staging.map + offset[i][l] + 4 * (y * n + x));
  }
  VkCommandBuffer cb = cmd_once();
  for (int i = 0; i < 2; i++) {
    image_barrier(cb, tex[i].img, LEVELS, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy r[LEVELS];
    for (int l = 0; l < LEVELS; l++)
      r[l] = (VkBufferImageCopy){offset[i][l], 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)l, 0, 1}, {0, 0, 0}, {4u >> l, 4u >> l, 1}};
    vkCmdCopyBufferToImage(cb, staging.buf, tex[i].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, LEVELS, r);
    image_barrier(cb, tex[i].img, LEVELS, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
  }
  cmd_run(cb);

  VkSamplerCreateInfo sc = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, 0, 0, VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_MIPMAP_MODE_NEAREST,
    VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, 0, VK_FALSE, 1, VK_FALSE,
    VK_COMPARE_OP_ALWAYS, 0, LEVELS - 1, VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, VK_FALSE};
  VkSampler sampler; check(vkCreateSampler(vk.dev, &sc, 0, &sampler), "vkCreateSampler");

  VkDescriptorSetLayoutBinding bind[3] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0},
                                          {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0},
                                          {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0}};
  VkDescriptorSetLayoutCreateInfo dlc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 3, bind};
  VkDescriptorSetLayout dsl; check(vkCreateDescriptorSetLayout(vk.dev, &dlc, 0, &dsl), "vkCreateDescriptorSetLayout");
  VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1}, {VK_DESCRIPTOR_TYPE_SAMPLER, 1}};
  VkDescriptorPoolCreateInfo dpc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, 0, 1, 3, sizes};
  VkDescriptorPool pool; check(vkCreateDescriptorPool(vk.dev, &dpc, 0, &pool), "vkCreateDescriptorPool");
  VkDescriptorSetAllocateInfo dsa = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, pool, 1, &dsl};
  VkDescriptorSet set; check(vkAllocateDescriptorSets(vk.dev, &dsa, &set), "vkAllocateDescriptorSets");
  VkDescriptorImageInfo ii[3] = {{sampler, tex[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                 {VK_NULL_HANDLE, tex[1].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                 {sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}};
  VkWriteDescriptorSet wr[3];
  for (int i = 0; i < 3; i++) wr[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, (uint32_t)i, 0, 1, bind[i].descriptorType, &ii[i], 0, 0};
  vkUpdateDescriptorSets(vk.dev, 3, wr, 0, 0);

  Img pic = make_image(W, H, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  VkAttachmentDescription ad = {0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
    VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &ref, 0, 0, 0, 0};
  VkSubpassDependency deps[2] = {
    {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0},
    {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0}};
  VkRenderPassCreateInfo rc = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &ad, 1, &sub, 2, deps};
  VkRenderPass rp; check(vkCreateRenderPass(vk.dev, &rc, 0, &rp), "vkCreateRenderPass");
  VkFramebufferCreateInfo fc = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, rp, 1, &pic.view, W, H, 1};
  VkFramebuffer fb; check(vkCreateFramebuffer(vk.dev, &fc, 0, &fb), "vkCreateFramebuffer");

  VkShaderModule vs = make_shader(textures_vert, sizeof textures_vert), fs = make_shader(textures_frag, sizeof textures_frag);
  VkPushConstantRange push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 24};
  VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 1, &dsl, 1, &push};
  VkPipelineLayout layout; check(vkCreatePipelineLayout(vk.dev, &lc, 0, &layout), "vkCreatePipelineLayout");
  VkPipelineShaderStageCreateInfo stages[2] = {
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", 0},
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", 0}};
  VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, VK_FALSE};
  VkViewport view = {0, 0, W, H, 0, 1}; VkRect2D scissor = {{0, 0}, {W, H}};
  VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, &view, 1, &scissor};
  VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL,
    VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
  VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState ba = {VK_FALSE, 0, 0, 0, 0, 0, 0, 0xF};
  VkPipelineColorBlendStateCreateInfo cbs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &ba, {0, 0, 0, 0}};
  VkGraphicsPipelineCreateInfo pc = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, stages, &vi, &ia, 0, &vp, &rs, &ms, 0, &cbs, 0,
    layout, rp, 0, VK_NULL_HANDLE, -1};
  VkPipeline pipe; check(vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &pipe), "vkCreateGraphicsPipelines");

  VkCommandBuffer scenes[2];
  for (int c = 0; c < 2; c++) {
  VkCommandBuffer scene = scenes[c] = cmd_alloc(); cmd_begin(scene, 0);
  if (c) {
    VkClearColorValue red = {{1, 0, 0, 1}}; VkImageSubresourceRange level1 = {VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, 0, 1};
    image_barrier(scene, tex[0].img, LEVELS, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdClearColorImage(scene, tex[0].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &red, 1, &level1);
    image_barrier(scene, tex[0].img, LEVELS, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
  }
  VkClearValue clear = {{{0.4f, 0.4f, 0.4f, 1.0f}}};   // 102,102,102
  VkRenderPassBeginInfo rb = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp, fb, {{0, 0}, {W, H}}, 1, &clear};
  vkCmdBeginRenderPass(scene, &rb, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(scene, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
  vkCmdBindDescriptorSets(scene, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, 0);
  for (int i = 0; i < 2; i++) for (int l = 0; l < LEVELS; l++) {
    struct { float rect[4]; float lod; int32_t which; } pk = {
      {quad_x(l) / (W / 2.0f) - 1, quad_y(i) / (H / 2.0f) - 1, (quad_x(l) + 80) / (W / 2.0f) - 1, (quad_y(i) + 80) / (H / 2.0f) - 1}, (float)l, i};
    vkCmdPushConstants(scene, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pk, &pk);
    vkCmdDraw(scene, 4, 1, 0, 0);
  }
  vkCmdEndRenderPass(scene);
  if (!c) check(vkEndCommandBuffer(scene), "vkEndCommandBuffer");
  }

  run_frames(scenes[0], frames, &pic);
  unsigned char *p = read_image(&pic, 0);
  for (int i = 0; i < 2; i++) for (int l = 0; l < LEVELS; l++) {
    int n = 4 >> l, step = 80 / n, right = 1;
    printf("vktextures: %s level %d:", i == 0 ? "combined" : "separate", l);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
      const unsigned char *q = p + 4 * ((quad_y(i) + step * y + step / 2) * W + quad_x(l) + step * x + step / 2);
      unsigned char t[4]; texel(i, l, x, y, t); right &= !memcmp(q, t, 4);
      printf(" %d:%u,%u,%u,%u", y * n + x, q[0], q[1], q[2], q[3]);
    }
    printf(" (%s)\n", right ? "its texels" : "not its texels");
  }
  print_picture("", p, W, H);
  if (save) write_png("vktextures.png", p, W, H);
  free(p); cmd_run(scenes[1]); p = read_image(&pic, 0);
  printf("vktextures: gpu level 1 cleared, then read: levels 0 to 2");
  for (int l = 0; l < LEVELS; l++) { const unsigned char *q = p + 4 * ((quad_y(0) + 10) * W + quad_x(l) + 10); printf(" %u,%u,%u,%u", q[0], q[1], q[2], q[3]); }
  printf("\nvktextures: %d frames\n", frames);
  free(p);
  return 0;
}
