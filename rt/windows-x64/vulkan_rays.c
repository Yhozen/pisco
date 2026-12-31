// SPDX-License-Identifier: GPL-2.0-or-later
// vulkan-1.dll's acceleration structures (VK_KHR_acceleration_structure) and what ray queries need beside them, offered
// where the back end's device has ray queries (GPU_FEATURE_RAYS; docs/native-host.md).
// - A structure is the back end's own, known by its address: the place in the app's buffer it was made at. So the sizes
//   asked for are small and nothing is written there; the scratch memory of a build is not used.
// - A build is GPU_L_RAYS_BUILD. Its counts are read when it is recorded, its triangles and instances when it runs.
// - A copy or a compaction gives the structure a second address (GPU_L_RAYS_COPY), so it saves no memory: the compacted size
//   a query gives is that small one.
// - Not here: builds on the CPU, indirect builds and serialization; the first two are reported as features the device lacks.
#include "vulkan.h"

#define RES(v) RET((u64)(s64)(s32)(v))
#define ROOM 256   // (Vulkan's alignment of a structure's place in its buffer, and of scratch memory here)

IMP(vulkan_1, vkGetAccelerationStructureBuildSizesKHR) { // (device, build type, build info, max primitive counts, &sizes)
  u64 s = ARG(4);
  M64(s + VKO_VkAccelerationStructureBuildSizesInfoKHR_accelerationStructureSize) = ROOM;
  M64(s + VKO_VkAccelerationStructureBuildSizesInfoKHR_updateScratchSize) = ROOM; M64(s + VKO_VkAccelerationStructureBuildSizesInfoKHR_buildScratchSize) = ROOM;
}
IMP(vulkan_1, vkCreateAccelerationStructureKHR) { // (device, info, allocator, &structure)
  u64 i = ARG(1); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, M64(i + VKO_VkAccelerationStructureCreateInfoKHR_buffer));
  if (!b || !b->id) { M64(ARG(3)) = 0; RES(VK_ERROR_OUT_OF_DEVICE_MEMORY); return; }
  VAccel *a = vk_new(VO_ACCEL, sizeof *a); a->type = M32(i + VKO_VkAccelerationStructureCreateInfoKHR_type); a->size = M64(i + VKO_VkAccelerationStructureCreateInfoKHR_size);
  a->addr = b->addr + M64(i + VKO_VkAccelerationStructureCreateInfoKHR_offset);
  M64(ARG(3)) = (uptr)a; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyAccelerationStructureKHR) { // (device, structure, allocator)
  VAccel *a = VOBJ(VAccel, VO_ACCEL, ARG(1)); if (!a) return;
  u32 w[2] = {(u32)a->addr, (u32)(a->addr >> 32)}; rt_gpu_rec_words(GPU_R_RAYS_END, w, 2); vk_free(a);
}
IMP(vulkan_1, vkGetAccelerationStructureDeviceAddressKHR) { // (device, info)
  VAccel *a = VOBJ(VAccel, VO_ACCEL, M64(ARG(1) + VKO_VkAccelerationStructureDeviceAddressInfoKHR_accelerationStructure)); RET(a ? a->addr : 0);
}
IMP(vulkan_1, vkGetDeviceAccelerationStructureCompatibilityKHR) { M32(ARG(2)) = VK_ACCELERATION_STRUCTURE_COMPATIBILITY_INCOMPATIBLE_KHR; } // (device, version, &compatibility): nothing is serialized

static void put_address(u32 *w, u64 a) { w[0] = (u32)a; w[1] = (u32)(a >> 32); }
#define G(n) VKO_VkAccelerationStructureBuildGeometryInfoKHR_##n
#define TRI(n) (d + VKO_VkAccelerationStructureGeometryTrianglesDataKHR_##n)
#define RANGE(n) M32(range + VKO_VkAccelerationStructureBuildRangeInfoKHR_##n)
IMP(vulkan_1, vkCmdBuildAccelerationStructuresKHR) { // (cb, count, infos, range infos: a pointer to each one's array)
  VCmd *cm = VOBJ(VCmd, VO_CMD, ARG(0)); if (!cm) return;
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    u64 i = ARG(2) + (u64)VKS_VkAccelerationStructureBuildGeometryInfoKHR * k, ranges = M64(ARG(3) + 8ull * k), list = M64(i + G(pGeometries)), each = M64(i + G(ppGeometries));
    VAccel *to = VOBJ(VAccel, VO_ACCEL, M64(i + G(dstAccelerationStructure))), *from = M32(i + G(mode)) == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR ? VOBJ(VAccel, VO_ACCEL, M64(i + G(srcAccelerationStructure))) : 0;
    u32 n = M32(i + G(geometryCount)), top = M32(i + G(type)) == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    if (!to) { vk_said_once("vkCmdBuildAccelerationStructuresKHR without a destination: skipped"); continue; }
    if (8 + (u64)GPU_RAYS_WORDS * n > 65535) { vk_said_once("an acceleration structure of more than 5000 geometries: the rest is left out"); n = (65535 - 8) / GPU_RAYS_WORDS; }
    if (top) n = n ? 1 : 0;   // (Vulkan: one geometry, the instances)
    u32 *w = vk_emit(cm, GPU_L_RAYS_BUILD, top ? 11 : 8 + GPU_RAYS_WORDS * n);
    put_address(w, to->addr); put_address(w + 2, from ? from->addr : 0); w[4] = !top; w[5] = M32(i + G(flags)) & 31;
    for (u32 j = 0; j < n; j++) {
      u64 g = each ? M64(each + 8ull * j) : list + (u64)VKS_VkAccelerationStructureGeometryKHR * j, d = g + VKO_VkAccelerationStructureGeometryKHR_geometry, range = ranges + (u64)VKS_VkAccelerationStructureBuildRangeInfoKHR * j;
      u32 type = M32(g + VKO_VkAccelerationStructureGeometryKHR_geometryType), count = RANGE(primitiveCount), off = RANGE(primitiveOffset);
      if (top) {
        if (type != VK_GEOMETRY_TYPE_INSTANCES_KHR) break;
        w[6] = count; put_address(w + 8, M64(d + VKO_VkAccelerationStructureGeometryInstancesDataKHR_data) + off); w[10] = M32(d + VKO_VkAccelerationStructureGeometryInstancesDataKHR_arrayOfPointers) != 0;
        break;
      }
      u32 *q = w + 8 + GPU_RAYS_WORDS * w[6]++;
      q[0] = type == VK_GEOMETRY_TYPE_AABBS_KHR; q[1] = M32(g + VKO_VkAccelerationStructureGeometryKHR_flags) & 3;
      if (type != VK_GEOMETRY_TYPE_TRIANGLES_KHR) continue;
      u32 index = M32(TRI(indexType)), first = RANGE(firstVertex), stride = (u32)M64(TRI(vertexStride)); u64 transform = M64(TRI(transformData)), vertices = M64(TRI(vertexData)) + (u64)stride * first;
      put_address(q + 2, transform ? transform + RANGE(transformOffset) : 0);
      q[4] = index == VK_INDEX_TYPE_UINT16 ? 57 : index == VK_INDEX_TYPE_UINT32 ? 42 : 0; q[5] = vk_dxgi(M32(TRI(vertexFormat)), 0, 0); q[12] = stride;
      // (maxVertex: the highest an index says, before firstVertex is added)
      if (q[4]) { q[6] = 3 * count; q[7] = M32(TRI(maxVertex)) + 1; put_address(q + 8, M64(TRI(indexData)) + off); } else { q[7] = 3 * count; vertices += off; }
      put_address(q + 10, vertices);
    }
  }
}
IMP(vulkan_1, vkCmdCopyAccelerationStructureKHR) { // (cb, info)
  VCmd *cm = VOBJ(VCmd, VO_CMD, ARG(0)); u64 i = ARG(1);
  VAccel *from = VOBJ(VAccel, VO_ACCEL, M64(i + VKO_VkCopyAccelerationStructureInfoKHR_src)), *to = VOBJ(VAccel, VO_ACCEL, M64(i + VKO_VkCopyAccelerationStructureInfoKHR_dst));
  if (!cm || !from || !to || from == to) return;
  if (M32(i + VKO_VkCopyAccelerationStructureInfoKHR_mode) > VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR) { vk_said_once("vkCmdCopyAccelerationStructureKHR to serialize a structure: left out"); return; }
  u32 *w = vk_emit(cm, GPU_L_RAYS_COPY, 4); put_address(w, to->addr); put_address(w + 2, from->addr);
}
IMP(vulkan_1, vkCmdWriteAccelerationStructuresPropertiesKHR) { // (cb, count, structures, query type, pool, first query)
  VCmd *cm = VOBJ(VCmd, VO_CMD, ARG(0)); VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(4)); u32 first = (u32)ARG(5);
  if (!cm || !q || q->type != (u32)ARG(3) || q->type != VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR) { vk_said_once("vkCmdWriteAccelerationStructuresPropertiesKHR of something else than the compacted size: left out"); return; }
  for (u32 k = first; k < q->count && k - first < (u32)ARG(1); k++) { // (the size, then that it is there: vkCreateQueryPool's words)
    u32 *w = vk_emit(cm, GPU_L_MEM_WRITE, 7); w[6] = 1; put_address(w, q->words + 8ull * k); w[2] = ROOM; w[3] = 0; w[4] = 8; w[5] = 0;
    w = vk_emit(cm, GPU_L_MEM_WRITE, 7); w[6] = 1; put_address(w, q->words + 8ull * (q->count + k)); w[2] = 1; w[3] = 0; w[4] = 4; w[5] = 0;
  }
}
