// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan/vkrays.c: ray queries in a compute shader (VK_KHR_ray_query, VK_KHR_acceleration_structure), the way
// vkQuake's ray-traced shadows use them. Structures of triangles: a square from a buffer of 28-byte vertices with 32-bit
// indices; a strip of eight triangles without indices, moved by a transform of its own and not opaque; and a square
// whose vertices a compute shader writes (skin.comp, with both buffers by their addresses) with 16-bit indices, built
// once and then updated. One structure of instances, built each time from what the app wrote: one of them turned and
// scaled, one that only some rays may hit, one slanted. It is pushed (VK_KHR_push_descriptor), not bound.
// Four pictures of letters come out, a ray a letter (rays.comp): the scene; after the third structure moved behind the
// others, with rays that miss the masked instance, and the instances given by their addresses; and a scene of nothing.
// Then the square and the strip compacted, as wgpu does it: their sizes asked for as they are built, read from the query and from
// a buffer, a copy of that size made, the first ones destroyed, and the third moved back: the first picture again.
// The instances of the first and the last picture are copied into the GPU's memory first, and that buffer is destroyed at the end.
// Then what single rays say. Every edge is far from every ray: the answers are the same on every device.
// A device without ray queries: one line says so, and the program ends with exit 0.
#define FIXTURE_RAYS
#include "common.h"
#include "skin_comp.h"
#include "rays_comp.h"

#define GW 48
#define GH 24
#define PROC(name) PFN_##name name = (PFN_##name)vkGetDeviceProcAddr(vk.dev, #name); if (!name) stop("no " #name)
typedef struct { uint32_t what, triangle, t, place, u, v, origin, any; } Cell;
static PFN_vkGetBufferDeviceAddressKHR address_of_;
static VkDeviceAddress address_of(VkBuffer b) { VkBufferDeviceAddressInfo i = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, 0, b}; return address_of_(vk.dev, &i); }
static VkPipelineLayout make_layout(uint32_t n, const VkDescriptorSetLayout *sets, uint32_t push) {
  VkPushConstantRange r = {VK_SHADER_STAGE_COMPUTE_BIT, 0, push};
  VkPipelineLayoutCreateInfo lc = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, n, sets, 1, &r};
  VkPipelineLayout l; check(vkCreatePipelineLayout(vk.dev, &lc, 0, &l), "vkCreatePipelineLayout"); return l;
}
static VkPipeline make_compute(const uint32_t *code, size_t n, VkPipelineLayout layout) {
  VkComputePipelineCreateInfo pc = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, 0, 0,
    {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, make_shader(code, n), "main", 0}, layout, VK_NULL_HANDLE, -1};
  VkPipeline p; check(vkCreateComputePipelines(vk.dev, VK_NULL_HANDLE, 1, &pc, 0, &p), "vkCreateComputePipelines"); return p;
}

int main(int argc, char **argv) {
  (void)argc; (void)argv;
  vk_init("vkrays", 0);
  if (!vk.rays) { printf("vkrays: the device has no ray queries\n"); return 0; }
  address_of_ = (PFN_vkGetBufferDeviceAddressKHR)vkGetDeviceProcAddr(vk.dev, "vkGetBufferDeviceAddressKHR"); if (!address_of_) stop("no vkGetBufferDeviceAddressKHR");
  PROC(vkGetAccelerationStructureBuildSizesKHR); PROC(vkCreateAccelerationStructureKHR); PROC(vkDestroyAccelerationStructureKHR);
  PROC(vkGetAccelerationStructureDeviceAddressKHR); PROC(vkCmdBuildAccelerationStructuresKHR); PROC(vkCmdCopyAccelerationStructureKHR); PROC(vkCmdWriteAccelerationStructuresPropertiesKHR); PROC(vkCmdPushDescriptorSetKHR);

  // the pipelines
  VkDescriptorSetLayoutBinding b0 = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0}, b1 = {0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0};
  VkDescriptorSetLayoutCreateInfo l0 = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 1, &b0}, l1 = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, 1, &b1};
  VkDescriptorSetLayout sets[2]; check(vkCreateDescriptorSetLayout(vk.dev, &l0, 0, &sets[0]), "vkCreateDescriptorSetLayout"); check(vkCreateDescriptorSetLayout(vk.dev, &l1, 0, &sets[1]), "vkCreateDescriptorSetLayout");
  VkPipelineLayout skin_layout = make_layout(0, 0, 24), rays_layout = make_layout(2, sets, 12);
  VkPipeline skin = make_compute(skin_comp, sizeof skin_comp, skin_layout), rays = make_compute(rays_comp, sizeof rays_comp, rays_layout);

  // the geometry: the square's four vertices (0 to 8 each way) after one that is not used (firstVertex 1, and an address 28
  // bytes into the buffer for the shader); its indices from byte 8
  const VkBufferUsageFlags in = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  Buf square = make_buffer(28 * 5, in, 1), index = make_buffer(64, in, 1), strip = make_buffer(12 * 24, in, 1), turn = make_buffer(96, in, 1);
  Buf moved = make_buffer(256 + 48, in, 0), instances = make_buffer(1024, in | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1), far_ = make_buffer(1024, in | VK_BUFFER_USAGE_TRANSFER_DST_BIT, 0);   // (far_: the same in the GPU's memory, copied there as wgpu does)
  float *f = (float *)square.map; for (int i = 0; i < 35; i++) f[i] = 1000;
  const float corner[4][3] = {{0, 0, 0}, {8, 0, 0}, {8, 8, 0}, {0, 8, 0}}; for (int i = 0; i < 4; i++) memcpy(f + 7 * (i + 1), corner[i], 12);
  const uint32_t two[6] = {0, 1, 2, 0, 2, 3}; memcpy(index.map + 8, two, 24);
  const uint16_t half[6] = {0, 1, 2, 0, 2, 3}; memcpy(index.map + 38, half, 12);   // (from byte 38: no whole word)
  f = (float *)strip.map; for (int i = 0; i < 8; i++) { const float t[9] = {4.f * i, 0, 0, 4.f * i + 3, 0, 0, 4.f * i, 6, 0}; memcpy(f + 9 * i, t, 36); }
  const float move[12] = {1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 2}; memcpy(turn.map + 48, move, 48);   // (the strip's own transform: 1 down, 2 away)

  enum { SQUARE, STRIP, MOVED, SCENE, N };
  VkAccelerationStructureGeometryKHR g[N] = {{0}}; VkAccelerationStructureBuildGeometryInfoKHR bi[N] = {{0}}; VkAccelerationStructureKHR as[N]; Buf store[N], scratch[N];
  const uint32_t most[N] = {2, 8, 2, 5};
  for (int k = 0; k < N; k++) { g[k].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR; g[k].geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR; g[k].flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    VkAccelerationStructureGeometryTrianglesDataKHR *t = &g[k].geometry.triangles; t->sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR; t->vertexFormat = VK_FORMAT_R32G32B32_SFLOAT; t->vertexStride = 12; t->maxVertex = 3; t->indexType = VK_INDEX_TYPE_NONE_KHR; }
  g[SQUARE].geometry.triangles.vertexData.deviceAddress = address_of(square.buf); g[SQUARE].geometry.triangles.vertexStride = 28; g[SQUARE].geometry.triangles.indexType = VK_INDEX_TYPE_UINT32; g[SQUARE].geometry.triangles.indexData.deviceAddress = address_of(index.buf);
  g[STRIP].flags = 0; g[STRIP].geometry.triangles.vertexData.deviceAddress = address_of(strip.buf); g[STRIP].geometry.triangles.maxVertex = 23; g[STRIP].geometry.triangles.transformData.deviceAddress = address_of(turn.buf);
  g[MOVED].geometry.triangles.vertexData.deviceAddress = address_of(moved.buf) + 256; g[MOVED].geometry.triangles.indexType = VK_INDEX_TYPE_UINT16; g[MOVED].geometry.triangles.indexData.deviceAddress = address_of(index.buf);
  g[SCENE].geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR; memset(&g[SCENE].geometry, 0, sizeof g[SCENE].geometry); g[SCENE].geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR; g[SCENE].geometry.instances.data.deviceAddress = address_of(instances.buf);
  for (int k = 0; k < N; k++) {
    bi[k].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR; bi[k].type = k == SCENE ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    bi[k].flags = k == MOVED ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | (k == SCENE ? 0 : VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR);
    bi[k].geometryCount = 1; bi[k].pGeometries = &g[k];
    VkAccelerationStructureBuildSizesInfoKHR sz = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR}; vkGetAccelerationStructureBuildSizesKHR(vk.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi[k], &most[k], &sz);
    store[k] = make_buffer(sz.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 0);
    VkDeviceSize need = sz.buildScratchSize > sz.updateScratchSize ? sz.buildScratchSize : sz.updateScratchSize;
    scratch[k] = make_buffer(need + 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 0);
    VkAccelerationStructureCreateInfoKHR ac = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR, 0, 0, store[k].buf, 0, sz.accelerationStructureSize, bi[k].type, 0};
    check(vkCreateAccelerationStructureKHR(vk.dev, &ac, 0, &as[k]), "vkCreateAccelerationStructureKHR"); bi[k].dstAccelerationStructure = as[k]; bi[k].scratchData.deviceAddress = (address_of(scratch[k].buf) + 255) & ~255ull;
  }

  // the scene: from the left the square 5 away; it again, a quarter turned and 1.5 times as large; the moved one before both;
  // the strip across, below; the square slanted (farther to the right)
  VkAccelerationStructureInstanceKHR *in5 = (VkAccelerationStructureInstanceKHR *)(instances.map + 128);
  const float place[5][12] = {{1, 0, 0, 2, 0, 1, 0, 2, 0, 0, 1, 5}, {0, -1.5f, 0, 26, 1.5f, 0, 0, 1, 0, 0, 1, 6}, {1, 0, 0, 7, 0, 1, 0, 5, 0, 0, 1, 1}, {1, 0, 0, 1, 0, 1, 0, 14, 0, 0, 1, 0}, {1.5f, 0, 0, 33, 0, 1.25f, 0, 2, .5f, 0, 1, 3}};
  const int which[5] = {SQUARE, SQUARE, MOVED, STRIP, SQUARE}; const uint32_t mask[5] = {1, 2, 0xFF, 1, 1};
  for (int k = 0; k < 5; k++) {
    memcpy(&in5[k].transform, place[k], 48); in5[k].instanceCustomIndex = (uint32_t)(k + 1); in5[k].mask = mask[k]; in5[k].instanceShaderBindingTableRecordOffset = 0; in5[k].flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    VkAccelerationStructureDeviceAddressInfoKHR ai = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, 0, as[which[k]]}; in5[k].accelerationStructureReference = vkGetAccelerationStructureDeviceAddressKHR(vk.dev, &ai);
  }
  VkDeviceAddress *by = (VkDeviceAddress *)instances.map; for (int k = 0; k < 5; k++) by[k] = address_of(instances.buf) + 128 + sizeof *in5 * (4 - k);   // (backwards: the last is the first)

  Buf out = make_buffer(sizeof(Cell) * GW * GH, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 0), back = make_buffer(out.size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}; VkDescriptorPoolCreateInfo dpc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, 0, 1, 1, &ps};
  VkDescriptorPool pool; check(vkCreateDescriptorPool(vk.dev, &dpc, 0, &pool), "vkCreateDescriptorPool");
  VkDescriptorSetAllocateInfo dsa = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, pool, 1, &sets[0]}; VkDescriptorSet set; check(vkAllocateDescriptorSets(vk.dev, &dsa, &set), "vkAllocateDescriptorSets");
  VkDescriptorBufferInfo di = {out.buf, 0, VK_WHOLE_SIZE}; VkWriteDescriptorSet wd = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 0, &di, 0}; vkUpdateDescriptorSets(vk.dev, 1, &wd, 0, 0);

  const VkPipelineStageFlags build = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
  const VkAccessFlags made = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR, read = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
  static const char *const title[4] = {"the scene", "the third moved, rays with mask 1, instances by address", "a scene of nothing", "the scene again, of compacted structures"};
  static Cell seen[4][GW * GH];
  VkQueryPoolCreateInfo qc = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, 0, 0, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, 3, 0};   // (the first of the pool is not asked for)
  VkQueryPool sizes; check(vkCreateQueryPool(vk.dev, &qc, 0, &sizes), "vkCreateQueryPool"); Buf told = make_buffer(32, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  for (int round = 0; round < 4; round++) {
    if (round == 3) {
      uint64_t small[2] = {0}; const uint64_t *also = (const uint64_t *)told.map + 1; VkResult there = vkGetQueryPoolResults(vk.dev, sizes, 1, 2, sizeof small, small, 8, VK_QUERY_RESULT_64_BIT), first = vkGetQueryPoolResults(vk.dev, sizes, 0, 1, 8, &(uint64_t){0}, 8, VK_QUERY_RESULT_64_BIT);
      printf("vkrays: gpu compacted sizes: %s, %s, %s, one not asked for: %s\n", there == VK_SUCCESS ? "there" : "not there", small[0] && small[1] && small[0] <= store[SQUARE].size && small[1] <= store[STRIP].size ? "no larger" : "not right", small[0] == also[0] && small[1] == also[1] ? "the same in a buffer" : "others in a buffer", first == VK_NOT_READY ? "not ready" : "there");
      VkAccelerationStructureKHR now[2]; Buf in_[2]; VkCommandBuffer cb = cmd_once();
      for (int k = 0; k < 2; k++) {
        in_[k] = make_buffer(small[k], VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, 0);
        VkAccelerationStructureCreateInfoKHR ac = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR, 0, 0, in_[k].buf, 0, small[k], bi[k].type, 0}; check(vkCreateAccelerationStructureKHR(vk.dev, &ac, 0, &now[k]), "vkCreateAccelerationStructureKHR");
        VkCopyAccelerationStructureInfoKHR ci = {VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR, 0, as[k], now[k], VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR}; vkCmdCopyAccelerationStructureKHR(cb, &ci);
      }
      memory_barrier(cb, made, read, build, build); cmd_run(cb);
      for (int k = 0; k < 2; k++) { vkDestroyAccelerationStructureKHR(vk.dev, as[k], 0); vkDestroyBuffer(vk.dev, store[k].buf, 0); vkFreeMemory(vk.dev, store[k].mem, 0); as[k] = now[k]; store[k] = in_[k]; }
      for (int k = 0; k < 5; k++) { VkAccelerationStructureDeviceAddressInfoKHR ai = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, 0, as[which[k]]}; in5[k].accelerationStructureReference = vkGetAccelerationStructureDeviceAddressKHR(vk.dev, &ai); }
    }
    VkCommandBuffer cb = cmd_once();
    if (round != 2) {
      struct { float raise; uint32_t count; VkDeviceAddress from, to; } push = {round == 1 ? 7.0f : 0.0f, 4, address_of(square.buf) + 28, address_of(moved.buf) + 256};
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, skin);
      vkCmdPushConstants(cb, skin_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push); vkCmdDispatch(cb, 1, 1, 1);
      memory_barrier(cb, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, compute, build);
      VkAccelerationStructureBuildRangeInfoKHR square_at = {2, 8, 1, 0}, strip_at = {8, 0, 0, 48}, moved_at = {2, 38, 0, 0};
      const VkAccelerationStructureBuildRangeInfoKHR *at[3] = {&square_at, &strip_at, &moved_at};
      if (round) { bi[MOVED].mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR; bi[MOVED].srcAccelerationStructure = as[MOVED]; vkCmdBuildAccelerationStructuresKHR(cb, 1, &bi[MOVED], &at[MOVED]); }
      else vkCmdBuildAccelerationStructuresKHR(cb, 3, bi, at);
      memory_barrier(cb, made, read, build, build);
      if (!round) {
        vkCmdResetQueryPool(cb, sizes, 0, 3); vkCmdWriteAccelerationStructuresPropertiesKHR(cb, 2, as, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, sizes, 1);
        vkCmdCopyQueryPoolResults(cb, sizes, 1, 2, told.buf, 8, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
      }
    }
    const int copied = round == 0 || round == 3; g[SCENE].geometry.instances.data.deviceAddress = address_of(copied ? far_.buf : instances.buf);
    if (copied) { VkBufferCopy c = {128, 128, sizeof *in5 * 5}; vkCmdCopyBuffer(cb, instances.buf, far_.buf, 1, &c); memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, build); }
    VkAccelerationStructureBuildRangeInfoKHR scene_at = {round != 2 ? 5 : 0, round == 1 ? 0 : 128, 0, 0}; const VkAccelerationStructureBuildRangeInfoKHR *at = &scene_at; g[SCENE].geometry.instances.arrayOfPointers = round == 1;
    vkCmdBuildAccelerationStructuresKHR(cb, 1, &bi[SCENE], &at);
    memory_barrier(cb, made, read, build, compute);
    vkCmdFillBuffer(cb, out.buf, 0, VK_WHOLE_SIZE, 0xFFFFFFFFu); memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, compute);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, rays); vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, rays_layout, 0, 1, &set, 0, 0);
    VkWriteDescriptorSetAccelerationStructureKHR wa = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR, 0, 1, &as[SCENE]}; VkWriteDescriptorSet ws = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, &wa, 0, 0, 0, 1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 0, 0, 0};
    vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, rays_layout, 1, 1, &ws);
    const uint32_t grid[3] = {GW, GH, round == 1 ? 1 : 0xFF}; vkCmdPushConstants(cb, rays_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 12, grid);
    vkCmdDispatch(cb, GW / 8, GH / 8, 1);
    memory_barrier(cb, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, compute, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferCopy all = {0, 0, out.size}; vkCmdCopyBuffer(cb, out.buf, back.buf, 1, &all);
    memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
    cmd_run(cb);
    memcpy(seen[round], back.map, sizeof seen[round]);
    // a letter a ray: the instance's (of the strip, by its triangle), small where the ray that takes any triangle within 12.5 met none
    printf("vkrays: gpu rays: %s\n", title[round]);
    for (int y = 0; y < GH; y++) {
      char row[GW + 1]; for (int x = 0; x < GW; x++) { const Cell *c = &seen[round][y * GW + x]; uint32_t k = c->what & 0xFFFF; row[x] = !k ? (c->any & 1 ? '+' : '.') : k > 5 ? '?' : k == 4 ? (char)((c->any & 1 ? 'P' : 'p') + (c->triangle & 7)) : (char)((c->any & 1 ? 'A' : 'a') + k - 1); }
      row[GW] = 0; printf("vkrays: gpu %s\n", row);
    }
    uint32_t met[4] = {0}; for (int k = 0; k < 4 * GW * GH; k++) met[k & 3] += seen[round][k >> 2].any >> (k & 3) & 1;
    printf("vkrays: gpu rays started one after another in one query: %u, %u, %u and %u met a triangle\n", met[0], met[1], met[2], met[3]);
  }
  const int at[7][3] = {{0, 4, 4}, {0, 16, 6}, {0, 10, 9}, {0, 2, 16}, {0, 40, 8}, {1, 10, 9}, {1, 14, 12}};
  for (int k = 0; k < 7; k++) {
    const Cell *c = &seen[at[k][0]][at[k][2] * GW + at[k][1]];
    printf("vkrays: gpu ray %d (%d,%d): custom %u instance %u %s triangle %u of geometry %u, t %.2f, at x %.2f, barycentrics %.2f %.2f, one step from its origin %.0f\n", at[k][0], at[k][1], at[k][2], c->what & 0xFFFF, c->what >> 16 & 0xFF,
           c->what >> 24 & 1 ? "front" : "back", c->triangle & 0xFFFF, c->triangle >> 16, (int32_t)c->t / 256.0, (int32_t)c->place / 256.0, (int32_t)c->u / 256.0, (int32_t)c->v / 256.0, (int32_t)c->origin / 256.0);
  }
  check(vkDeviceWaitIdle(vk.dev), "vkDeviceWaitIdle"); vkDestroyQueryPool(vk.dev, sizes, 0);
  // (what the instances were copied to goes, and work is sent after it)
  vkDestroyBuffer(vk.dev, far_.buf, 0); vkFreeMemory(vk.dev, far_.mem, 0); for (int k = 0; k < 2; k++) { VkCommandBuffer cb = cmd_once(); vkCmdFillBuffer(cb, out.buf, 0, VK_WHOLE_SIZE, 0); cmd_run(cb); }
  for (int k = 0; k < N; k++) { vkDestroyAccelerationStructureKHR(vk.dev, as[k], 0); vkDestroyBuffer(vk.dev, store[k].buf, 0); vkFreeMemory(vk.dev, store[k].mem, 0); }
  printf("vkrays: done\n");
  return 0;
}
