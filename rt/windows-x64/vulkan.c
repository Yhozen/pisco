// SPDX-License-Identifier: GPL-2.0-or-later
// vulkan-1.dll: the Vulkan loader and its one driver, on the GPU ring as Direct3D 12's records (rt/d3d12_cmd.h).
// This file: the instance, the physical device and what it reports, the device and its queue, memory, buffers,
// images and their views, fences, semaphores and events. vulkan_cmd.c: command pools and buffers, the commands they
// record, and submission.
//
// - One physical device with one queue family (graphics, compute, transfer) of one queue; API version 1.1. Its limits
//   are WebGPU's defaults where WebGPU has the limit, Vulkan's least otherwise; a feature is reported only when the
//   back end has it.
// - Memory: two types on one heap: 0 device-local, 1 device-local, host-visible and host-coherent. A VkDeviceMemory's
//   bytes are guest memory, made the first time something needs them (a map, a buffer bound to it): memory only
//   images use has none. vkMapMemory hands out the guest address.
// - A buffer is a GPU_R_RESOURCE buffer whose backing (and GPU address) is its range of its memory; the back end
//   uploads what a submission reads and reads back what it writes. An image is a texture on the GPU only, made when
//   it is bound. A VkFormat becomes a DXGI format by a table; a format without one is reported without features.
// - Layouts and barriers are nothing: the back end runs one queue's work in order.
// - Fences and timeline semaphores are a u64 the back end writes (GPU_R_SIGNAL); a wait waits on the ring's epoch
//   word as Direct3D 12's fences do. Binary semaphores are nothing (one queue, in order).
// - vkGetInstanceProcAddr and vkGetDeviceProcAddr answer with the commands this file and vulkan_cmd.c implement (a
//   KHR or EXT name by its core command when there is one), and NULL for the rest. A command the app imports that is
//   not implemented returns VK_ERROR_INITIALIZATION_FAILED (rt/process.c), never VK_SUCCESS.
// The structures' layouts come from Khronos' vk.xml (vulkan_layout.gen.h, tools/gen-vulkan-layout.py).
#include "vulkan.h"

#define API_VERSION ((1u << 22) | (1u << 12))   // 1.1.0
#define RES(v) RET((u64)(s64)(s32)(v))           // a VkResult, as the app reads it (EAX)

// ---- objects ----
void *vk_obj(u64 a, u32 kind) {
  if (!a) return 0;
  VHdr *h = (VHdr *)GP(a);
  return h->magic == VMAGIC && h->kind == kind ? h : 0;
}
static void *vnew(u32 kind, size_t size) {
  VHdr *h = aligned_alloc(16, (size + 15) & ~(size_t)15); memset(h, 0, size);
  h->magic = VMAGIC; h->kind = kind;
  return h;
}
static void vfree(void *p) { if (p) { ((VHdr *)p)->magic = 0; free(p); } }
static u32 next_id = 0x60000000u;   // apart from Direct3D 12's (from 1) and Direct3D 11's (from 0x40000000)
u32 vk_new_id(void) { return __atomic_fetch_add(&next_id, 1, __ATOMIC_RELAXED); }
static int traced(void) { return rt_trace; }
// the next structure of a pNext chain of this type, or 0
static u64 chain(u64 s, u32 stype) {
  for (u64 p = M64(s + VKO_VkBaseOutStructure_pNext); p; p = M64(p + VKO_VkBaseOutStructure_pNext)) if (M32(p) == stype) return p;
  return 0;
}
static void put_name(u64 at, u32 cap, const char *s) { memset((void *)GP(at), 0, cap); snprintf((char *)GP(at), cap, "%s", s); }
// a list the app asks for in two calls (count, then the items): writes what fits, VK_INCOMPLETE if not all did
static s32 list_out(u64 pcount, u64 items, u32 have, u32 elem, void (*put)(u64 at, u32 i)) {
  if (!items) { M32(pcount) = have; return VK_SUCCESS; }
  u32 n = M32(pcount) < have ? M32(pcount) : have;
  for (u32 i = 0; i < n; i++) put(items + (u64)elem * i, i);
  M32(pcount) = n;
  return n < have ? VK_INCOMPLETE : VK_SUCCESS;
}

// ---- formats ----
typedef struct { u32 vk, dxgi, caps; } Fmt;
#define SFRB (F_S | F_F | F_R | F_B)
static const Fmt formats[] = {
  {VK_FORMAT_R8_UNORM, 61, SFRB}, {VK_FORMAT_R8_SNORM, 63, F_S | F_F}, {VK_FORMAT_R8_UINT, 62, F_S | F_R | F_INT}, {VK_FORMAT_R8_SINT, 64, F_S | F_R | F_INT | F_SIGNED},
  {VK_FORMAT_R8G8_UNORM, 49, SFRB}, {VK_FORMAT_R8G8_SNORM, 51, F_S | F_F}, {VK_FORMAT_R8G8_UINT, 50, F_S | F_R | F_INT}, {VK_FORMAT_R8G8_SINT, 52, F_S | F_R | F_INT | F_SIGNED},
  {VK_FORMAT_R8G8B8A8_UNORM, 28, SFRB | F_U | F_V}, {VK_FORMAT_R8G8B8A8_SNORM, 31, F_S | F_F | F_U | F_V}, {VK_FORMAT_R8G8B8A8_UINT, 30, F_S | F_R | F_U | F_V | F_INT},
  {VK_FORMAT_R8G8B8A8_SINT, 32, F_S | F_R | F_U | F_V | F_INT | F_SIGNED}, {VK_FORMAT_R8G8B8A8_SRGB, 29, SFRB},
  {VK_FORMAT_A8B8G8R8_UNORM_PACK32, 28, SFRB | F_U | F_V}, {VK_FORMAT_A8B8G8R8_SNORM_PACK32, 31, F_S | F_F | F_U | F_V}, {VK_FORMAT_A8B8G8R8_UINT_PACK32, 30, F_S | F_R | F_U | F_V | F_INT},
  {VK_FORMAT_A8B8G8R8_SINT_PACK32, 32, F_S | F_R | F_U | F_V | F_INT | F_SIGNED}, {VK_FORMAT_A8B8G8R8_SRGB_PACK32, 29, SFRB},
  {VK_FORMAT_B8G8R8A8_UNORM, 87, SFRB}, {VK_FORMAT_B8G8R8A8_SRGB, 91, SFRB},
  {VK_FORMAT_A2B10G10R10_UNORM_PACK32, 24, SFRB | F_V}, {VK_FORMAT_A2B10G10R10_UINT_PACK32, 25, F_S | F_R | F_INT},
  {VK_FORMAT_R16_UNORM, 56, F_V}, {VK_FORMAT_R16_SNORM, 58, F_V}, {VK_FORMAT_R16_UINT, 57, F_S | F_R | F_INT}, {VK_FORMAT_R16_SINT, 59, F_S | F_R | F_INT | F_SIGNED},
  {VK_FORMAT_R16_SFLOAT, 54, SFRB},
  {VK_FORMAT_R16G16_UNORM, 35, F_V}, {VK_FORMAT_R16G16_SNORM, 37, F_V}, {VK_FORMAT_R16G16_UINT, 36, F_S | F_R | F_V | F_INT}, {VK_FORMAT_R16G16_SINT, 38, F_S | F_R | F_V | F_INT | F_SIGNED},
  {VK_FORMAT_R16G16_SFLOAT, 34, SFRB | F_V},
  {VK_FORMAT_R16G16B16A16_UNORM, 11, F_V}, {VK_FORMAT_R16G16B16A16_SNORM, 13, F_V}, {VK_FORMAT_R16G16B16A16_UINT, 12, F_S | F_R | F_U | F_V | F_INT},
  {VK_FORMAT_R16G16B16A16_SINT, 14, F_S | F_R | F_U | F_V | F_INT | F_SIGNED}, {VK_FORMAT_R16G16B16A16_SFLOAT, 10, SFRB | F_U | F_V},
  {VK_FORMAT_R32_UINT, 42, F_S | F_R | F_U | F_V | F_INT}, {VK_FORMAT_R32_SINT, 43, F_S | F_R | F_U | F_V | F_INT | F_SIGNED}, {VK_FORMAT_R32_SFLOAT, 41, F_S | F_R | F_U | F_V},
  {VK_FORMAT_R32G32_UINT, 17, F_S | F_R | F_U | F_V | F_INT}, {VK_FORMAT_R32G32_SINT, 18, F_S | F_R | F_U | F_V | F_INT | F_SIGNED}, {VK_FORMAT_R32G32_SFLOAT, 16, F_S | F_R | F_U | F_V},
  {VK_FORMAT_R32G32B32_UINT, 7, F_V}, {VK_FORMAT_R32G32B32_SINT, 8, F_V}, {VK_FORMAT_R32G32B32_SFLOAT, 6, F_V},
  {VK_FORMAT_R32G32B32A32_UINT, 3, F_S | F_R | F_U | F_V | F_INT}, {VK_FORMAT_R32G32B32A32_SINT, 4, F_S | F_R | F_U | F_V | F_INT | F_SIGNED},
  {VK_FORMAT_R32G32B32A32_SFLOAT, 2, F_S | F_R | F_U | F_V},
  {VK_FORMAT_B10G11R11_UFLOAT_PACK32, 26, F_S | F_F},
  {VK_FORMAT_D16_UNORM, 55, F_S | F_D}, {VK_FORMAT_D32_SFLOAT, 40, F_S | F_D}, {VK_FORMAT_D24_UNORM_S8_UINT, 45, F_S | F_D},
  {VK_FORMAT_BC1_RGB_UNORM_BLOCK, 71, F_S | F_F}, {VK_FORMAT_BC1_RGB_SRGB_BLOCK, 72, F_S | F_F}, {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 71, F_S | F_F},
  {VK_FORMAT_BC1_RGBA_SRGB_BLOCK, 72, F_S | F_F}, {VK_FORMAT_BC2_UNORM_BLOCK, 74, F_S | F_F}, {VK_FORMAT_BC2_SRGB_BLOCK, 75, F_S | F_F},
  {VK_FORMAT_BC3_UNORM_BLOCK, 77, F_S | F_F}, {VK_FORMAT_BC3_SRGB_BLOCK, 78, F_S | F_F}, {VK_FORMAT_BC4_UNORM_BLOCK, 80, F_S | F_F},
  {VK_FORMAT_BC4_SNORM_BLOCK, 81, F_S | F_F}, {VK_FORMAT_BC5_UNORM_BLOCK, 83, F_S | F_F}, {VK_FORMAT_BC5_SNORM_BLOCK, 84, F_S | F_F},
  {VK_FORMAT_BC6H_UFLOAT_BLOCK, 95, F_S | F_F}, {VK_FORMAT_BC6H_SFLOAT_BLOCK, 96, F_S | F_F}, {VK_FORMAT_BC7_UNORM_BLOCK, 98, F_S | F_F},
  {VK_FORMAT_BC7_SRGB_BLOCK, 99, F_S | F_F},
};
static const Fmt *fmt_of(u32 vk) { for (unsigned i = 0; i < sizeof formats / sizeof formats[0]; i++) if (formats[i].vk == vk) return &formats[i]; return 0; }
// a DXGI format's texel block: side and bytes
static u32 dxgi_bytes(u32 f, u32 *block) {
  *block = 1;
  if ((f >= 70 && f <= 84) || (f >= 94 && f <= 99)) { *block = 4; return f <= 72 || (f >= 79 && f <= 81) ? 8 : 16; }
  return f >= 1 && f <= 4 ? 16 : f >= 5 && f <= 8 ? 12 : f >= 9 && f <= 22 ? 8 : (f >= 48 && f <= 59) || f == 85 || f == 86 || f == 115 ? 2 : f >= 60 && f <= 65 ? 1 : 4;
}
u32 vk_dxgi(u32 vk, u32 *block, u32 *bytes) {
  const Fmt *f = fmt_of(vk); u32 b, n = f ? dxgi_bytes(f->dxgi, &b) : (b = 1, 4);
  if (block) *block = b; if (bytes) *bytes = n;
  return f ? f->dxgi : 0;
}
u32 vk_format_caps(u32 vk) { const Fmt *f = fmt_of(vk); return f ? f->caps : 0; }
static u32 optimal_features(u32 caps) {
  u32 r = 0;
  if (caps & F_S) r |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
  if (caps & F_F) r |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
  if (caps & F_R) r |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
  if (caps & F_B) r |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
  if (caps & F_D) r |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
  if (caps & F_U) r |= VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
  return r;
}
static void put_format(u64 p, u32 vk) {
  u32 caps = vk_format_caps(vk);
  M32(p + VKO_VkFormatProperties_linearTilingFeatures) = 0;   // no linear images: an app copies through buffers
  M32(p + VKO_VkFormatProperties_optimalTilingFeatures) = optimal_features(caps);
  M32(p + VKO_VkFormatProperties_bufferFeatures) = caps & F_V ? VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT : 0;
}

// ---- the instance ----
static const char *const instance_extensions[][2] = {{"VK_KHR_get_physical_device_properties2", "2"}};
static const char *const device_extensions[][2] = {{"VK_KHR_bind_memory2", "1"}, {"VK_KHR_dedicated_allocation", "3"}, {"VK_KHR_get_memory_requirements2", "1"},
  {"VK_KHR_maintenance1", "2"}, {"VK_KHR_timeline_semaphore", "2"}};
#define N_INSTANCE_EXT (sizeof instance_extensions / sizeof instance_extensions[0])
#define N_DEVICE_EXT (sizeof device_extensions / sizeof device_extensions[0])
static void put_instance_ext(u64 at, u32 i) { put_name(at, VKS_VkExtensionProperties - 4, instance_extensions[i][0]); M32(at + VKO_VkExtensionProperties_specVersion) = (u32)atoi(instance_extensions[i][1]); }
static void put_device_ext(u64 at, u32 i) { put_name(at, VKS_VkExtensionProperties - 4, device_extensions[i][0]); M32(at + VKO_VkExtensionProperties_specVersion) = (u32)atoi(device_extensions[i][1]); }
// every name of the list (count, char **) is one of ours
static int names_known(u32 n, u64 names, const char *const (*ours)[2], u32 n_ours, const char *what) {
  for (u32 i = 0; i < n; i++) {
    const char *s = GSTR(M64(names + 8ull * i)); int ok = 0;
    for (u32 k = 0; k < n_ours; k++) if (!strcmp(s, ours[k][0])) ok = 1;
    if (!ok) { rt_log("vulkan: the app asks for the %s extension %s, which is not implemented", what, s); return 0; }
  }
  return 1;
}
static VHdr *the_physical;
IMP(vulkan_1, vkEnumerateInstanceVersion) { M32(ARG(0)) = API_VERSION; RES(VK_SUCCESS); }
IMP(vulkan_1, vkEnumerateInstanceExtensionProperties) { // (layer name, &count, properties)
  if (ARG(0)) { RES(VK_ERROR_LAYER_NOT_PRESENT); return; }
  RES(list_out(ARG(1), ARG(2), N_INSTANCE_EXT, VKS_VkExtensionProperties, put_instance_ext));
}
IMP(vulkan_1, vkEnumerateInstanceLayerProperties) { M32(ARG(0)) = 0; RES(VK_SUCCESS); }
IMP(vulkan_1, vkCreateInstance) { // (create info, allocator, &instance)
  u64 ci = ARG(0), app = M64(ci + VKO_VkInstanceCreateInfo_pApplicationInfo);
  if (M32(ci + VKO_VkInstanceCreateInfo_enabledLayerCount)) { rt_log("vulkan: the app asks for layers; there are none"); RES(VK_ERROR_LAYER_NOT_PRESENT); return; }
  if (!names_known(M32(ci + VKO_VkInstanceCreateInfo_enabledExtensionCount), M64(ci + VKO_VkInstanceCreateInfo_ppEnabledExtensionNames), instance_extensions, N_INSTANCE_EXT, "instance")) { RES(VK_ERROR_EXTENSION_NOT_PRESENT); return; }
  VInstance *in = vnew(VO_INSTANCE, sizeof *in);
  in->api = app ? M32(app + VKO_VkApplicationInfo_apiVersion) : 0;
  if (!the_physical) the_physical = vnew(VO_PHYSICAL, sizeof(VHdr));
  if (traced()) rt_log("vulkan: instance, the app's API version 0x%x", in->api);
  M64(ARG(2)) = (uptr)in; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyInstance) { vfree(VOBJ(VInstance, VO_INSTANCE, ARG(0))); }
static void put_physical(u64 at, u32 i) { (void)i; M64(at) = (uptr)the_physical; }
IMP(vulkan_1, vkEnumeratePhysicalDevices) { RES(list_out(ARG(1), ARG(2), 1, 8, put_physical)); } // (instance, &count, devices)
static void put_group(u64 at, u32 i) {
  (void)i; memset((void *)GP(at + 16), 0, VKS_VkPhysicalDeviceGroupProperties - 16);
  M32(at + VKO_VkPhysicalDeviceGroupProperties_physicalDeviceCount) = 1; M64(at + VKO_VkPhysicalDeviceGroupProperties_physicalDevices) = (uptr)the_physical;
}
IMP(vulkan_1, vkEnumeratePhysicalDeviceGroups) { RES(list_out(ARG(1), ARG(2), 1, VKS_VkPhysicalDeviceGroupProperties, put_group)); }

// ---- the physical device ----
static u32 heap_mib(void) { return sizeof(uptr) == 8 ? 4096 : 1024; }   // wasm64 or wasm32: what guest memory can hold
static void put_properties(u64 p) {
  memset((void *)GP(p), 0, VKS_VkPhysicalDeviceProperties);
  M32(p + VKO_VkPhysicalDeviceProperties_apiVersion) = API_VERSION;
  M32(p + VKO_VkPhysicalDeviceProperties_driverVersion) = 1;
  M32(p + VKO_VkPhysicalDeviceProperties_deviceType) = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;   // memory is the guest's
  put_name(p + VKO_VkPhysicalDeviceProperties_deviceName, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE, "PISCO on WebGPU");
  memcpy((void *)GP(p + VKO_VkPhysicalDeviceProperties_pipelineCacheUUID), "PISCO-vulkan-1.1", VK_UUID_SIZE);
  u64 l = p + VKO_VkPhysicalDeviceProperties_limits;
#define L32(n, v) M32(l + VKO_VkPhysicalDeviceLimits_##n) = (v)
#define L64(n, v) M64(l + VKO_VkPhysicalDeviceLimits_##n) = (v)
#define LF(n, v) MF32(l + VKO_VkPhysicalDeviceLimits_##n) = (v)
#define L3(n, a, b, c) do { M32(l + VKO_VkPhysicalDeviceLimits_##n) = (a); M32(l + VKO_VkPhysicalDeviceLimits_##n + 4) = (b); M32(l + VKO_VkPhysicalDeviceLimits_##n + 8) = (c); } while (0)
  L32(maxImageDimension1D, 8192); L32(maxImageDimension2D, 8192); L32(maxImageDimension3D, 2048); L32(maxImageDimensionCube, 8192);
  L32(maxImageArrayLayers, 256); L32(maxTexelBufferElements, 65536); L32(maxUniformBufferRange, 65536); L32(maxStorageBufferRange, 134217728);
  L32(maxPushConstantsSize, 128); L32(maxMemoryAllocationCount, 4096); L32(maxSamplerAllocationCount, 4000); L64(bufferImageGranularity, 1);
  L32(maxBoundDescriptorSets, 4); L32(maxPerStageDescriptorSamplers, 16); L32(maxPerStageDescriptorUniformBuffers, 12);
  L32(maxPerStageDescriptorStorageBuffers, 8); L32(maxPerStageDescriptorSampledImages, 16); L32(maxPerStageDescriptorStorageImages, 4);
  L32(maxPerStageDescriptorInputAttachments, 4); L32(maxPerStageResources, 128);
  L32(maxDescriptorSetSamplers, 96); L32(maxDescriptorSetUniformBuffers, 72); L32(maxDescriptorSetUniformBuffersDynamic, 8);
  L32(maxDescriptorSetStorageBuffers, 24); L32(maxDescriptorSetStorageBuffersDynamic, 4); L32(maxDescriptorSetSampledImages, 96);
  L32(maxDescriptorSetStorageImages, 24); L32(maxDescriptorSetInputAttachments, 4);
  L32(maxVertexInputAttributes, 16); L32(maxVertexInputBindings, 16); L32(maxVertexInputAttributeOffset, 2047); L32(maxVertexInputBindingStride, 2048);
  L32(maxVertexOutputComponents, 64); L32(maxFragmentInputComponents, 64); L32(maxFragmentOutputAttachments, 8); L32(maxFragmentCombinedOutputResources, 8);
  L32(maxComputeSharedMemorySize, 16384); L3(maxComputeWorkGroupCount, 65535, 65535, 65535); L32(maxComputeWorkGroupInvocations, 256);
  L3(maxComputeWorkGroupSize, 256, 256, 64);
  L32(subPixelPrecisionBits, 4); L32(subTexelPrecisionBits, 4); L32(mipmapPrecisionBits, 4);
  L32(maxDrawIndexedIndexValue, 0xFFFFFFFFu); L32(maxDrawIndirectCount, 1); LF(maxSamplerLodBias, 2.0f); LF(maxSamplerAnisotropy, 16.0f);
  L32(maxViewports, 1); L32(maxViewportDimensions, 8192); M32(l + VKO_VkPhysicalDeviceLimits_maxViewportDimensions + 4) = 8192;
  LF(viewportBoundsRange, -16384.0f); MF32(l + VKO_VkPhysicalDeviceLimits_viewportBoundsRange + 4) = 16383.0f;
  M64(l + VKO_VkPhysicalDeviceLimits_minMemoryMapAlignment) = 64;
  L64(minTexelBufferOffsetAlignment, 256); L64(minUniformBufferOffsetAlignment, 256); L64(minStorageBufferOffsetAlignment, 256);
  L32(minTexelOffset, (u32)-8); L32(maxTexelOffset, 7); L32(minTexelGatherOffset, (u32)-8); L32(maxTexelGatherOffset, 7);
  LF(minInterpolationOffset, -0.5f); LF(maxInterpolationOffset, 0.4375f); L32(subPixelInterpolationOffsetBits, 4);
  L32(maxFramebufferWidth, 8192); L32(maxFramebufferHeight, 8192); L32(maxFramebufferLayers, 256);
  L32(framebufferColorSampleCounts, VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT); L32(framebufferDepthSampleCounts, VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT);
  L32(framebufferStencilSampleCounts, VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT); L32(framebufferNoAttachmentsSampleCounts, VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT);
  L32(maxColorAttachments, 8); L32(sampledImageColorSampleCounts, VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT); L32(sampledImageIntegerSampleCounts, VK_SAMPLE_COUNT_1_BIT);
  L32(sampledImageDepthSampleCounts, VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT); L32(sampledImageStencilSampleCounts, VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT);
  L32(storageImageSampleCounts, VK_SAMPLE_COUNT_1_BIT); L32(maxSampleMaskWords, 1);
  L32(timestampComputeAndGraphics, 0); LF(timestampPeriod, 1.0f); L32(discreteQueuePriorities, 2);
  LF(pointSizeRange, 1.0f); MF32(l + VKO_VkPhysicalDeviceLimits_pointSizeRange + 4) = 1.0f;
  LF(lineWidthRange, 1.0f); MF32(l + VKO_VkPhysicalDeviceLimits_lineWidthRange + 4) = 1.0f;
  L32(standardSampleLocations, 1);
  // what the back end copies without staging: WebGPU's buffer-texture copies take rows of 256 bytes
  L64(optimalBufferCopyOffsetAlignment, 256); L64(optimalBufferCopyRowPitchAlignment, 256); L64(nonCoherentAtomSize, 64);
#undef L32
#undef L64
#undef LF
#undef L3
}
// the features the back end has (VkPhysicalDeviceFeatures, VkBool32s in order)
static void put_features(u64 p) {
  memset((void *)GP(p), 0, VKS_VkPhysicalDeviceFeatures);
#define F(n) M32(p + VKO_VkPhysicalDeviceFeatures_##n) = 1
  F(robustBufferAccess); F(fullDrawIndexUint32); F(imageCubeArray); F(independentBlend); F(depthBiasClamp); F(samplerAnisotropy);
  F(textureCompressionBC); F(fragmentStoresAndAtomics);
#undef F
}
static void put_memory(u64 p) {
  memset((void *)GP(p), 0, VKS_VkPhysicalDeviceMemoryProperties);
  M32(p + VKO_VkPhysicalDeviceMemoryProperties_memoryTypeCount) = 2;
  u64 t = p + VKO_VkPhysicalDeviceMemoryProperties_memoryTypes;
  M32(t + VKO_VkMemoryType_propertyFlags) = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  M32(t + VKS_VkMemoryType + VKO_VkMemoryType_propertyFlags) = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  M32(p + VKO_VkPhysicalDeviceMemoryProperties_memoryHeapCount) = 1;
  u64 h = p + VKO_VkPhysicalDeviceMemoryProperties_memoryHeaps;
  M64(h + VKO_VkMemoryHeap_size) = (u64)heap_mib() << 20; M32(h + VKO_VkMemoryHeap_flags) = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
}
static void put_family(u64 p) {
  M32(p + VKO_VkQueueFamilyProperties_queueFlags) = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
  M32(p + VKO_VkQueueFamilyProperties_queueCount) = 1;
  M32(p + VKO_VkQueueFamilyProperties_timestampValidBits) = 0;
  u64 g = p + VKO_VkQueueFamilyProperties_minImageTransferGranularity;
  M32(g + VKO_VkExtent3D_width) = 1; M32(g + VKO_VkExtent3D_height) = 1; M32(g + VKO_VkExtent3D_depth) = 1;
}
static void put_family_1(u64 at, u32 i) { (void)i; put_family(at); }
static void put_family_2(u64 at, u32 i) { (void)i; put_family(at + VKO_VkQueueFamilyProperties2_queueFamilyProperties); }
IMP(vulkan_1, vkGetPhysicalDeviceProperties) { put_properties(ARG(1)); }
IMP(vulkan_1, vkGetPhysicalDeviceProperties2) { // the structures of the chain this device knows
  u64 p = ARG(1), s;
  put_properties(p + VKO_VkPhysicalDeviceProperties2_properties);
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES))) {
    memcpy((void *)GP(s + VKO_VkPhysicalDeviceIDProperties_deviceUUID), "PISCO-webgpu-dev", VK_UUID_SIZE);
    memcpy((void *)GP(s + VKO_VkPhysicalDeviceIDProperties_driverUUID), "PISCO-vulkan-1.1", VK_UUID_SIZE);
    memset((void *)GP(s + VKO_VkPhysicalDeviceIDProperties_deviceLUID), 0, VK_LUID_SIZE);
    M32(s + VKO_VkPhysicalDeviceIDProperties_deviceNodeMask) = 1; M32(s + VKO_VkPhysicalDeviceIDProperties_deviceLUIDValid) = 0;
  }
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES))) {
    M32(s + VKO_VkPhysicalDeviceMaintenance3Properties_maxPerSetDescriptors) = 1024;
    M64(s + VKO_VkPhysicalDeviceMaintenance3Properties_maxMemoryAllocationSize) = (u64)heap_mib() << 20;
  }
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES))) {   // Vulkan 1.1's least
    M32(s + VKO_VkPhysicalDeviceSubgroupProperties_subgroupSize) = 1;
    M32(s + VKO_VkPhysicalDeviceSubgroupProperties_supportedStages) = VK_SHADER_STAGE_COMPUTE_BIT;
    M32(s + VKO_VkPhysicalDeviceSubgroupProperties_supportedOperations) = VK_SUBGROUP_FEATURE_BASIC_BIT;
    M32(s + VKO_VkPhysicalDeviceSubgroupProperties_quadOperationsInAllStages) = 0;
  }
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_POINT_CLIPPING_PROPERTIES))) M32(s + VKO_VkPhysicalDevicePointClippingProperties_pointClippingBehavior) = VK_POINT_CLIPPING_BEHAVIOR_ALL_CLIP_PLANES;
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES))) { M32(s + VKO_VkPhysicalDeviceMultiviewProperties_maxMultiviewViewCount) = 0; M32(s + VKO_VkPhysicalDeviceMultiviewProperties_maxMultiviewInstanceIndex) = 0; }
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_PROPERTIES))) M32(s + VKO_VkPhysicalDeviceProtectedMemoryProperties_protectedNoFault) = 0;
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_PROPERTIES))) M64(s + VKO_VkPhysicalDeviceTimelineSemaphoreProperties_maxTimelineSemaphoreValueDifference) = 0x7FFFFFFFull;
}
IMP(vulkan_1, vkGetPhysicalDeviceFeatures) { put_features(ARG(1)); }
IMP(vulkan_1, vkGetPhysicalDeviceFeatures2) {
  u64 p = ARG(1), s;
  put_features(p + VKO_VkPhysicalDeviceFeatures2_features);
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES))) M32(s + VKO_VkPhysicalDeviceTimelineSemaphoreFeatures_timelineSemaphore) = 1;
  // Vulkan 1.1's features this device does not have
  static const u32 none[][2] = {{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES, VKS_VkPhysicalDevice16BitStorageFeatures},
    {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, VKS_VkPhysicalDeviceMultiviewFeatures}, {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VARIABLE_POINTERS_FEATURES, VKS_VkPhysicalDeviceVariablePointersFeatures},
    {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES, VKS_VkPhysicalDeviceProtectedMemoryFeatures}, {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES, VKS_VkPhysicalDeviceSamplerYcbcrConversionFeatures},
    {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES, VKS_VkPhysicalDeviceShaderDrawParametersFeatures}};
  for (unsigned i = 0; i < sizeof none / sizeof none[0]; i++) if ((s = chain(p, none[i][0]))) memset((void *)GP(s + 16), 0, none[i][1] - 16);
}
IMP(vulkan_1, vkGetPhysicalDeviceMemoryProperties) { put_memory(ARG(1)); }
IMP(vulkan_1, vkGetPhysicalDeviceMemoryProperties2) { put_memory(ARG(1) + VKO_VkPhysicalDeviceMemoryProperties2_memoryProperties); }
IMP(vulkan_1, vkGetPhysicalDeviceQueueFamilyProperties) { list_out(ARG(1), ARG(2), 1, VKS_VkQueueFamilyProperties, put_family_1); }
IMP(vulkan_1, vkGetPhysicalDeviceQueueFamilyProperties2) { list_out(ARG(1), ARG(2), 1, VKS_VkQueueFamilyProperties2, put_family_2); }
IMP(vulkan_1, vkGetPhysicalDeviceFormatProperties) { put_format(ARG(2), (u32)ARG(1)); }
IMP(vulkan_1, vkGetPhysicalDeviceFormatProperties2) { put_format(ARG(2) + VKO_VkFormatProperties2_formatProperties, (u32)ARG(1)); }
// what an image of these parameters can be: VK_ERROR_FORMAT_NOT_SUPPORTED when the device cannot make it
static s32 image_format(u32 vk, u32 type, u32 tiling, u32 usage, u32 flags, u64 out) {
  memset((void *)GP(out), 0, VKS_VkImageFormatProperties);
  u32 caps = vk_format_caps(vk), need = 0;
  if (!caps || tiling != VK_IMAGE_TILING_OPTIMAL || (flags & VK_IMAGE_CREATE_SPARSE_BINDING_BIT)) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  if (usage & VK_IMAGE_USAGE_SAMPLED_BIT) need |= F_S;
  if (usage & VK_IMAGE_USAGE_STORAGE_BIT) need |= F_U;
  if (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT)) need |= F_R;
  if (usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) need |= F_D;
  if ((usage & (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) && !(caps & (F_S | F_R | F_D))) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  if ((caps & need) != need || (type == VK_IMAGE_TYPE_3D && (caps & F_D))) return VK_ERROR_FORMAT_NOT_SUPPORTED;
  u32 side = type == VK_IMAGE_TYPE_3D ? 2048 : 8192, mips = 0;
  for (u32 s = side; s; s >>= 1) mips++;
  u64 e = out + VKO_VkImageFormatProperties_maxExtent;
  M32(e + VKO_VkExtent3D_width) = side; M32(e + VKO_VkExtent3D_height) = type == VK_IMAGE_TYPE_1D ? 1 : side; M32(e + VKO_VkExtent3D_depth) = type == VK_IMAGE_TYPE_3D ? side : 1;
  M32(out + VKO_VkImageFormatProperties_maxMipLevels) = mips;
  M32(out + VKO_VkImageFormatProperties_maxArrayLayers) = type == VK_IMAGE_TYPE_3D ? 1 : 256;
  M32(out + VKO_VkImageFormatProperties_sampleCounts) = VK_SAMPLE_COUNT_1_BIT | (type == VK_IMAGE_TYPE_2D && (caps & (F_R | F_D)) && !(flags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) && !(usage & VK_IMAGE_USAGE_STORAGE_BIT) ? VK_SAMPLE_COUNT_4_BIT : 0);
  M64(out + VKO_VkImageFormatProperties_maxResourceSize) = 1ull << 31;
  return VK_SUCCESS;
}
IMP(vulkan_1, vkGetPhysicalDeviceImageFormatProperties) { RES(image_format((u32)ARG(1), (u32)ARG(2), (u32)ARG(3), (u32)ARG(4), (u32)ARG(5), ARG(6))); } // (pd, format, type, tiling, usage, flags, &properties)
IMP(vulkan_1, vkGetPhysicalDeviceImageFormatProperties2) { // (pd, info, properties)
  u64 i = ARG(1);
  RES(image_format(M32(i + VKO_VkPhysicalDeviceImageFormatInfo2_format), M32(i + VKO_VkPhysicalDeviceImageFormatInfo2_type), M32(i + VKO_VkPhysicalDeviceImageFormatInfo2_tiling),
                   M32(i + VKO_VkPhysicalDeviceImageFormatInfo2_usage), M32(i + VKO_VkPhysicalDeviceImageFormatInfo2_flags), ARG(2) + VKO_VkImageFormatProperties2_imageFormatProperties));
}
IMP(vulkan_1, vkGetPhysicalDeviceSparseImageFormatProperties) { M32(ARG(6)) = 0; }   // no sparse images
IMP(vulkan_1, vkGetPhysicalDeviceSparseImageFormatProperties2) { M32(ARG(2)) = 0; }
IMP(vulkan_1, vkEnumerateDeviceExtensionProperties) { // (pd, layer name, &count, properties)
  if (ARG(1)) { RES(VK_ERROR_LAYER_NOT_PRESENT); return; }
  RES(list_out(ARG(2), ARG(3), N_DEVICE_EXT, VKS_VkExtensionProperties, put_device_ext));
}
IMP(vulkan_1, vkEnumerateDeviceLayerProperties) { M32(ARG(1)) = 0; RES(VK_SUCCESS); }

// ---- the device and its queue ----
// a feature the app turns on that the device does not have: its offset in VkPhysicalDeviceFeatures, or -1
static int feature_missing(u64 asked) {
  u8 have[VKS_VkPhysicalDeviceFeatures]; u64 mine = (uptr)have; put_features(mine);
  for (u32 o = 0; o < VKS_VkPhysicalDeviceFeatures; o += 4) if (M32(asked + o) && !M32(mine + o)) return (int)o;
  return -1;
}
IMP(vulkan_1, vkCreateDevice) { // (pd, create info, allocator, &device)
  u64 ci = ARG(1), f, s;
  u32 nq = M32(ci + VKO_VkDeviceCreateInfo_queueCreateInfoCount); u64 qs = M64(ci + VKO_VkDeviceCreateInfo_pQueueCreateInfos);
  for (u32 i = 0; i < nq; i++) {
    u64 q = qs + (u64)VKS_VkDeviceQueueCreateInfo * i;
    if (M32(q + VKO_VkDeviceQueueCreateInfo_queueFamilyIndex) != 0 || M32(q + VKO_VkDeviceQueueCreateInfo_queueCount) > 1) { rt_log("vulkan: the app asks for queues the device does not have (family %u, %u of them)", M32(q + VKO_VkDeviceQueueCreateInfo_queueFamilyIndex), M32(q + VKO_VkDeviceQueueCreateInfo_queueCount)); RES(VK_ERROR_INITIALIZATION_FAILED); return; }
  }
  if (!names_known(M32(ci + VKO_VkDeviceCreateInfo_enabledExtensionCount), M64(ci + VKO_VkDeviceCreateInfo_ppEnabledExtensionNames), device_extensions, N_DEVICE_EXT, "device")) { RES(VK_ERROR_EXTENSION_NOT_PRESENT); return; }
  int o = -1;
  if ((f = M64(ci + VKO_VkDeviceCreateInfo_pEnabledFeatures))) o = feature_missing(f);
  if (o < 0 && (s = chain(ci, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2))) o = feature_missing(s + VKO_VkPhysicalDeviceFeatures2_features);
  if (o >= 0) { rt_log("vulkan: the app turns on a feature the device does not have (VkPhysicalDeviceFeatures + %d)", o); RES(VK_ERROR_FEATURE_NOT_PRESENT); return; }
  VDevice *d = vnew(VO_DEVICE, sizeof *d);
  VQueue *q = vnew(VO_QUEUE, sizeof *q); q->id = vk_new_id(); q->device = d; q->idle = vnew(VO_FENCE, sizeof(VSync)); q->idle->next = 1;
  d->queue = q;
  if (traced()) rt_log("vulkan: device, %u extensions", M32(ci + VKO_VkDeviceCreateInfo_enabledExtensionCount));
  M64(ARG(3)) = (uptr)d; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyDevice) { VDevice *d = VOBJ(VDevice, VO_DEVICE, ARG(0)); if (!d) return; vfree(d->queue->idle); vfree(d->queue); vfree(d); }
IMP(vulkan_1, vkGetDeviceQueue) { VDevice *d = VOBJ(VDevice, VO_DEVICE, ARG(0)); M64(ARG(3)) = d && !ARG(1) && !ARG(2) ? (uptr)d->queue : 0; } // (device, family, index, &queue)
IMP(vulkan_1, vkGetDeviceQueue2) { // (device, info, &queue)
  VDevice *d = VOBJ(VDevice, VO_DEVICE, ARG(0)); u64 i = ARG(1);
  M64(ARG(2)) = d && !M32(i + VKO_VkDeviceQueueInfo2_queueFamilyIndex) && !M32(i + VKO_VkDeviceQueueInfo2_queueIndex) && !M32(i + VKO_VkDeviceQueueInfo2_flags) ? (uptr)d->queue : 0;
}

// ---- synchronization: the back end writes `completed` and bumps the ring's epoch word ----
static u64 done_of(VSync *s) { return __atomic_load_n(&s->completed, __ATOMIC_ACQUIRE); }
static void epoch_bump(void) { rt_gpu_open(); __atomic_fetch_add(&rt_gpu_ring[GPU_H_EPOCH], 1, __ATOMIC_ACQ_REL); __builtin_wasm_memory_atomic_notify((int *)&rt_gpu_ring[GPU_H_EPOCH], 0x7FFFFFFF); }
void vk_signal_rec(u32 op, VSync *s, u64 value) { u64 f = (uptr)s; u32 w[4] = {(u32)f, (u32)value, (u32)(value >> 32), (u32)(f >> 32)}; rt_gpu_rec_words(op, w, 4); }
// waits until ready(arg) holds or `timeout` nanoseconds have passed (~0: none): 1 if it holds
static int wait_for(int (*ready)(void *), void *arg, u64 timeout) {
  rt_gpu_open();
  double end = timeout == ~0ull ? 0 : host_now_us() + (double)timeout / 1000;
  for (;;) {
    u32 e = __atomic_load_n(&rt_gpu_ring[GPU_H_EPOCH], __ATOMIC_ACQUIRE);
    if (ready(arg)) return 1;
    s64 ns = 100000000;
    if (timeout != ~0ull) { double left = end - host_now_us(); if (left <= 0) return 0; if (left * 1000 < ns) ns = (s64)(left * 1000) + 1; }
    __builtin_wasm_memory_atomic_wait32((int *)&rt_gpu_ring[GPU_H_EPOCH], (int)e, ns);
  }
}
// the work submitted to the queue so far has run
static int idle_ready(void *a) { VSync *s = a; return done_of(s) >= s->want; }
void vk_queue_idle(VQueue *q) {
  q->idle->want = q->idle->next++;
  vk_signal_rec(GPU_R_SIGNAL, q->idle, q->idle->want);
  wait_for(idle_ready, q->idle, ~0ull);
}
IMP(vulkan_1, vkQueueWaitIdle) { VQueue *q = VOBJ(VQueue, VO_QUEUE, ARG(0)); if (q) vk_queue_idle(q); RES(VK_SUCCESS); }
IMP(vulkan_1, vkDeviceWaitIdle) { VDevice *d = VOBJ(VDevice, VO_DEVICE, ARG(0)); if (d) vk_queue_idle(d->queue); RES(VK_SUCCESS); }

IMP(vulkan_1, vkCreateFence) { // (device, info, allocator, &fence)
  VSync *f = vnew(VO_FENCE, sizeof *f);
  f->next = 1; f->want = M32(ARG(1) + VKO_VkFenceCreateInfo_flags) & VK_FENCE_CREATE_SIGNALED_BIT ? 0 : 1;
  M64(ARG(3)) = (uptr)f; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyFence) { vfree(VOBJ(VSync, VO_FENCE, ARG(1))); }
IMP(vulkan_1, vkResetFences) { // (device, count, fences): the value no submission has signalled yet
  for (u32 i = 0; i < (u32)ARG(1); i++) { VSync *f = VOBJ(VSync, VO_FENCE, M64(ARG(2) + 8ull * i)); if (f) f->want = f->next; }
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkGetFenceStatus) { VSync *f = VOBJ(VSync, VO_FENCE, ARG(1)); RES(!f || done_of(f) >= f->want ? VK_SUCCESS : VK_NOT_READY); }
typedef struct { u32 n, all; u64 list, values; u32 kind; } Waits;   // fences (values 0: each its own `want`) or semaphores
static int waits_ready(void *a) {
  Waits *w = a; u32 got = 0;
  for (u32 i = 0; i < w->n; i++) {
    VSync *s = vk_obj(M64(w->list + 8ull * i), w->kind);
    if (!s || done_of(s) >= (w->values ? M64(w->values + 8ull * i) : s->want)) got++;
  }
  return w->all ? got == w->n : got > 0;
}
IMP(vulkan_1, vkWaitForFences) { // (device, count, fences, wait all, timeout)
  Waits w = {(u32)ARG(1), (u32)ARG(3) != 0, ARG(2), 0, VO_FENCE};
  RES(wait_for(waits_ready, &w, ARG(4)) ? VK_SUCCESS : VK_TIMEOUT);
}
IMP(vulkan_1, vkCreateSemaphore) { // (device, info, allocator, &semaphore)
  VSync *s = vnew(VO_SEMAPHORE, sizeof *s); u64 t = chain(ARG(1), VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO);
  if (t && M32(t + VKO_VkSemaphoreTypeCreateInfo_semaphoreType) == VK_SEMAPHORE_TYPE_TIMELINE) { s->timeline = 1; s->completed = M64(t + VKO_VkSemaphoreTypeCreateInfo_initialValue); }
  M64(ARG(3)) = (uptr)s; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroySemaphore) { vfree(VOBJ(VSync, VO_SEMAPHORE, ARG(1))); }
IMP(vulkan_1, vkGetSemaphoreCounterValue) { VSync *s = VOBJ(VSync, VO_SEMAPHORE, ARG(1)); M64(ARG(2)) = s ? done_of(s) : 0; RES(VK_SUCCESS); }
IMP(vulkan_1, vkSignalSemaphore) { // (device, {semaphore, value})
  VSync *s = VOBJ(VSync, VO_SEMAPHORE, M64(ARG(1) + VKO_VkSemaphoreSignalInfo_semaphore));
  if (s) { __atomic_store_n(&s->completed, M64(ARG(1) + VKO_VkSemaphoreSignalInfo_value), __ATOMIC_RELEASE); epoch_bump(); }
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkWaitSemaphores) { // (device, {flags, count, semaphores, values}, timeout)
  u64 i = ARG(1);
  Waits w = {M32(i + VKO_VkSemaphoreWaitInfo_semaphoreCount), !(M32(i + VKO_VkSemaphoreWaitInfo_flags) & VK_SEMAPHORE_WAIT_ANY_BIT), M64(i + VKO_VkSemaphoreWaitInfo_pSemaphores), M64(i + VKO_VkSemaphoreWaitInfo_pValues), VO_SEMAPHORE};
  RES(wait_for(waits_ready, &w, ARG(2)) ? VK_SUCCESS : VK_TIMEOUT);
}
IMP(vulkan_1, vkCreateEvent) { VSync *e = vnew(VO_EVENT, sizeof *e); e->status = VK_EVENT_RESET; M64(ARG(3)) = (uptr)e; RES(VK_SUCCESS); }
IMP(vulkan_1, vkDestroyEvent) { vfree(VOBJ(VSync, VO_EVENT, ARG(1))); }
IMP(vulkan_1, vkGetEventStatus) { VSync *e = VOBJ(VSync, VO_EVENT, ARG(1)); RES(e ? (s32)__atomic_load_n(&e->status, __ATOMIC_ACQUIRE) : VK_ERROR_DEVICE_LOST); }
IMP(vulkan_1, vkSetEvent) { VSync *e = VOBJ(VSync, VO_EVENT, ARG(1)); if (e) __atomic_store_n(&e->status, VK_EVENT_SET, __ATOMIC_RELEASE); RES(VK_SUCCESS); }
IMP(vulkan_1, vkResetEvent) { VSync *e = VOBJ(VSync, VO_EVENT, ARG(1)); if (e) __atomic_store_n(&e->status, VK_EVENT_RESET, __ATOMIC_RELEASE); RES(VK_SUCCESS); }

// ---- memory ----
#define TYPE_HOST 1
static u64 memory_bytes(VMemory *m) {   // its guest memory, made now if it has none
  if (!m->addr) {
    void *p = aligned_alloc(256, (m->size + 255) & ~255ull);
    if (!p) { rt_log("vulkan: no guest memory for an allocation of %llu bytes", (unsigned long long)m->size); return 0; }
    memset(p, 0, m->size); m->addr = (uptr)p;
  }
  return m->addr;
}
IMP(vulkan_1, vkAllocateMemory) { // (device, {size, type}, allocator, &memory)
  u64 i = ARG(1); u32 type = M32(i + VKO_VkMemoryAllocateInfo_memoryTypeIndex);
  if (type > TYPE_HOST) { RES(VK_ERROR_OUT_OF_DEVICE_MEMORY); return; }
  VMemory *m = vnew(VO_MEMORY, sizeof *m); m->type = type; m->size = M64(i + VKO_VkMemoryAllocateInfo_allocationSize);
  if (traced()) rt_log("vulkan: memory of type %u, %llu bytes", type, (unsigned long long)m->size);
  M64(ARG(3)) = (uptr)m; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkFreeMemory) { VMemory *m = VOBJ(VMemory, VO_MEMORY, ARG(1)); if (!m) return; free((void *)(uptr)m->addr); vfree(m); }
IMP(vulkan_1, vkMapMemory) { // (device, memory, offset, size, flags, &data)
  VMemory *m = VOBJ(VMemory, VO_MEMORY, ARG(1)); u64 a;
  if (!m || m->type != TYPE_HOST || !(a = memory_bytes(m))) { M64(ARG(5)) = 0; RES(VK_ERROR_MEMORY_MAP_FAILED); return; }
  M64(ARG(5)) = a + ARG(2); RES(VK_SUCCESS);
}
IMP(vulkan_1, vkUnmapMemory) {}
IMP(vulkan_1, vkFlushMappedMemoryRanges) { RES(VK_SUCCESS); }        // coherent: the back end reads guest memory when work uses it
IMP(vulkan_1, vkInvalidateMappedMemoryRanges) { RES(VK_SUCCESS); }
IMP(vulkan_1, vkGetDeviceMemoryCommitment) { VMemory *m = VOBJ(VMemory, VO_MEMORY, ARG(1)); M64(ARG(2)) = m && m->addr ? m->size : 0; }

// ---- buffers ----
IMP(vulkan_1, vkCreateBuffer) { // (device, info, allocator, &buffer)
  u64 i = ARG(1);
  VBuffer *b = vnew(VO_BUFFER, sizeof *b); b->size = M64(i + VKO_VkBufferCreateInfo_size); b->usage = M32(i + VKO_VkBufferCreateInfo_usage);
  M64(ARG(3)) = (uptr)b; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyBuffer) {
  VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(1)); if (!b) return;
  if (b->id) { u32 w = b->id; rt_gpu_rec_words(GPU_R_DESTROY, &w, 1); }
  vfree(b);
}
static void buffer_requirements(VBuffer *b, u64 r) {
  M64(r + VKO_VkMemoryRequirements_size) = (b->size + 3) & ~3ull; M64(r + VKO_VkMemoryRequirements_alignment) = 256;
  M32(r + VKO_VkMemoryRequirements_memoryTypeBits) = 3;
}
static void dedicated(u64 r2) { u64 s = chain(r2, VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS); if (s) { M32(s + VKO_VkMemoryDedicatedRequirements_prefersDedicatedAllocation) = 0; M32(s + VKO_VkMemoryDedicatedRequirements_requiresDedicatedAllocation) = 0; } }
IMP(vulkan_1, vkGetBufferMemoryRequirements) { VBuffer *b = VOBJ(VBuffer, VO_BUFFER, ARG(1)); if (b) buffer_requirements(b, ARG(2)); }
IMP(vulkan_1, vkGetBufferMemoryRequirements2) {
  VBuffer *b = VOBJ(VBuffer, VO_BUFFER, M64(ARG(1) + VKO_VkBufferMemoryRequirementsInfo2_buffer));
  if (b) buffer_requirements(b, ARG(2) + VKO_VkMemoryRequirements2_memoryRequirements);
  dedicated(ARG(2));
}
static s32 bind_buffer(VBuffer *b, VMemory *m, u64 offset) {
  u64 base;
  if (!b || !m || !(base = memory_bytes(m))) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  if (b->id) { u32 w = b->id; rt_gpu_rec_words(GPU_R_DESTROY, &w, 1); }
  b->id = vk_new_id(); b->addr = base + offset;
  u64 a = b->addr;
  u32 w[15] = {b->id, 0, 0, (u32)b->size, (u32)(b->size >> 32), 1, 1, 1, 1, 0, 1, (u32)a, (u32)a, (u32)(a >> 32), (u32)(a >> 32)};
  rt_gpu_rec_words(GPU_R_RESOURCE, w, 15);
  if (traced()) rt_log("vulkan: buffer %u, %llu bytes at 0x%llx", b->id, (unsigned long long)b->size, (unsigned long long)a);
  return VK_SUCCESS;
}
IMP(vulkan_1, vkBindBufferMemory) { RES(bind_buffer(VOBJ(VBuffer, VO_BUFFER, ARG(1)), VOBJ(VMemory, VO_MEMORY, ARG(2)), ARG(3))); } // (device, buffer, memory, offset)
IMP(vulkan_1, vkBindBufferMemory2) { // (device, count, infos)
  s32 r = VK_SUCCESS;
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    u64 i = ARG(2) + (u64)VKS_VkBindBufferMemoryInfo * k;
    s32 e = bind_buffer(VOBJ(VBuffer, VO_BUFFER, M64(i + VKO_VkBindBufferMemoryInfo_buffer)), VOBJ(VMemory, VO_MEMORY, M64(i + VKO_VkBindBufferMemoryInfo_memory)), M64(i + VKO_VkBindBufferMemoryInfo_memoryOffset));
    if (e) r = e;
  }
  RES(r);
}
IMP(vulkan_1, vkCreateBufferView) { // (device, {buffer, format, offset, range}, allocator, &view)
  u64 i = ARG(1); VBuffer *b = VOBJ(VBuffer, VO_BUFFER, M64(i + VKO_VkBufferViewCreateInfo_buffer));
  u32 bytes, vk = M32(i + VKO_VkBufferViewCreateInfo_format), dxgi = vk_dxgi(vk, 0, &bytes);
  u64 off = M64(i + VKO_VkBufferViewCreateInfo_offset), range = M64(i + VKO_VkBufferViewCreateInfo_range);
  if (b && range == VK_WHOLE_SIZE) range = b->size - off;
  VBufferView *v = vnew(VO_BUFFER_VIEW, sizeof *v); v->buffer = b;
  u32 w[8] = {GPU_D_SRV, b ? b->id : 0, dxgi, 1 /* D3D12_SRV_DIMENSION_BUFFER */, (u32)(off / bytes), (u32)(range / bytes), bytes, 0};
  memcpy(v->w, w, sizeof w);
  M64(ARG(3)) = (uptr)v; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyBufferView) { vfree(VOBJ(VBufferView, VO_BUFFER_VIEW, ARG(1))); }

// ---- images ----
// the bytes an image takes laid out as the back end's app layout (rt/gdk/d3d12.c d3d12_footprints(): subresources one
// after another at 512 bytes, rows of 256): the subresource's offset, row pitch and slice bytes; the whole size
static u64 image_layout(VImage *im, u32 mip, u32 layer, u64 *row, u64 *slice) {
  u32 block, bytes; vk_dxgi(im->vk, &block, &bytes);
  u64 off = 0;
  u32 layers = im->type == VK_IMAGE_TYPE_3D ? 1 : im->layers;
  for (u32 l = 0; l < layers; l++) for (u32 m = 0; m < im->mips; m++) {
    u32 w = im->width >> m ? im->width >> m : 1, h = im->height >> m ? im->height >> m : 1, d = im->type == VK_IMAGE_TYPE_3D && im->depth >> m ? im->depth >> m : 1;
    u64 pitch = ((u64)(w + block - 1) / block * bytes + 255) & ~255ull, rows = (h + block - 1) / block;
    off = (off + 511) & ~511ull;
    if (l == layer && m == mip) { if (row) *row = pitch; if (slice) *slice = pitch * rows; return off; }
    off += pitch * rows * d * (im->samples ? im->samples : 1);
  }
  if (row) *row = 0; if (slice) *slice = 0;
  return off;
}
IMP(vulkan_1, vkCreateImage) { // (device, info, allocator, &image)
  u64 i = ARG(1), e = i + VKO_VkImageCreateInfo_extent;
  VImage *im = vnew(VO_IMAGE, sizeof *im);
  im->type = M32(i + VKO_VkImageCreateInfo_imageType); im->vk = M32(i + VKO_VkImageCreateInfo_format); im->dxgi = vk_dxgi(im->vk, 0, 0);
  im->width = M32(e + VKO_VkExtent3D_width); im->height = M32(e + VKO_VkExtent3D_height); im->depth = M32(e + VKO_VkExtent3D_depth);
  im->mips = M32(i + VKO_VkImageCreateInfo_mipLevels); im->layers = M32(i + VKO_VkImageCreateInfo_arrayLayers); im->samples = M32(i + VKO_VkImageCreateInfo_samples);
  im->usage = M32(i + VKO_VkImageCreateInfo_usage); im->flags = M32(i + VKO_VkImageCreateInfo_flags); im->tiling = M32(i + VKO_VkImageCreateInfo_tiling);
  if (!im->dxgi) rt_log("vulkan: an image of format %u, which the device does not have: nothing is made of it", im->vk);
  M64(ARG(3)) = (uptr)im; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyImage) {
  VImage *im = VOBJ(VImage, VO_IMAGE, ARG(1)); if (!im) return;
  if (im->id) { u32 w = im->id; rt_gpu_rec_words(GPU_R_DESTROY, &w, 1); }
  vfree(im);
}
static void image_requirements(VImage *im, u64 r) {
  M64(r + VKO_VkMemoryRequirements_size) = (image_layout(im, ~0u, ~0u, 0, 0) + 255) & ~255ull; M64(r + VKO_VkMemoryRequirements_alignment) = 256;
  M32(r + VKO_VkMemoryRequirements_memoryTypeBits) = 1;   // the device's own: its texels are on the GPU only
}
IMP(vulkan_1, vkGetImageMemoryRequirements) { VImage *im = VOBJ(VImage, VO_IMAGE, ARG(1)); if (im) image_requirements(im, ARG(2)); }
IMP(vulkan_1, vkGetImageMemoryRequirements2) {
  VImage *im = VOBJ(VImage, VO_IMAGE, M64(ARG(1) + VKO_VkImageMemoryRequirementsInfo2_image));
  if (im) image_requirements(im, ARG(2) + VKO_VkMemoryRequirements2_memoryRequirements);
  dedicated(ARG(2));
}
IMP(vulkan_1, vkGetImageSparseMemoryRequirements) { M32(ARG(2)) = 0; }
IMP(vulkan_1, vkGetImageSparseMemoryRequirements2) { M32(ARG(2)) = 0; }
static s32 bind_image(VImage *im, VMemory *m) {
  if (!im || !m) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  if (im->id || !im->dxgi) return VK_SUCCESS;
  u32 caps = vk_format_caps(im->vk), flags = 0;
  // what the texture is made for: drawn into or cleared (a render target; WebGPU clears in a render pass), depth,
  // written by shaders
  if (caps & F_D) flags |= 2;
  else if ((caps & F_R) && (im->usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))) flags |= 1;
  if (im->usage & VK_IMAGE_USAGE_STORAGE_BIT) flags |= 4;
  u32 dim = im->type == VK_IMAGE_TYPE_1D ? 1 : im->type == VK_IMAGE_TYPE_3D ? 3 : 2;
  im->id = vk_new_id();
  u32 w[15] = {im->id, dim, im->dxgi, im->width, 0, im->height, dim == 3 ? im->depth : im->layers, im->mips, im->samples, flags, 1, 0, 0, 0, 0};
  rt_gpu_rec_words(GPU_R_RESOURCE, w, 15);
  if (traced()) rt_log("vulkan: image %u %ux%ux%u, %u layers, %u levels, format %u (DXGI %u), flags %u", im->id, im->width, im->height, im->depth, im->layers, im->mips, im->vk, im->dxgi, flags);
  return VK_SUCCESS;
}
IMP(vulkan_1, vkBindImageMemory) { RES(bind_image(VOBJ(VImage, VO_IMAGE, ARG(1)), VOBJ(VMemory, VO_MEMORY, ARG(2)))); } // (device, image, memory, offset)
IMP(vulkan_1, vkBindImageMemory2) {
  s32 r = VK_SUCCESS;
  for (u32 k = 0; k < (u32)ARG(1); k++) {
    u64 i = ARG(2) + (u64)VKS_VkBindImageMemoryInfo * k;
    s32 e = bind_image(VOBJ(VImage, VO_IMAGE, M64(i + VKO_VkBindImageMemoryInfo_image)), VOBJ(VMemory, VO_MEMORY, M64(i + VKO_VkBindImageMemoryInfo_memory)));
    if (e) r = e;
  }
  RES(r);
}
IMP(vulkan_1, vkGetImageSubresourceLayout) { // (device, image, {aspect, mip, layer}, &layout)
  VImage *im = VOBJ(VImage, VO_IMAGE, ARG(1)); u64 s = ARG(2), l = ARG(3), row = 0, slice = 0;
  memset((void *)GP(l), 0, VKS_VkSubresourceLayout);
  if (!im) return;
  M64(l + VKO_VkSubresourceLayout_offset) = image_layout(im, M32(s + VKO_VkImageSubresource_mipLevel), M32(s + VKO_VkImageSubresource_arrayLayer), &row, &slice);
  M64(l + VKO_VkSubresourceLayout_rowPitch) = row; M64(l + VKO_VkSubresourceLayout_depthPitch) = slice; M64(l + VKO_VkSubresourceLayout_size) = slice;
  M64(l + VKO_VkSubresourceLayout_arrayPitch) = im->layers > 1 ? image_layout(im, M32(s + VKO_VkImageSubresource_mipLevel), 1, 0, 0) - image_layout(im, M32(s + VKO_VkImageSubresource_mipLevel), 0, 0, 0) : slice;
}
IMP(vulkan_1, vkCreateImageView) { // (device, info, allocator, &view): a shader resource view's descriptor words
  u64 i = ARG(1), r = i + VKO_VkImageViewCreateInfo_subresourceRange;
  VImage *im = VOBJ(VImage, VO_IMAGE, M64(i + VKO_VkImageViewCreateInfo_image));
  VImageView *v = vnew(VO_IMAGE_VIEW, sizeof *v); v->image = im;
  v->type = M32(i + VKO_VkImageViewCreateInfo_viewType); v->aspect = M32(r + VKO_VkImageSubresourceRange_aspectMask);
  u32 mip = M32(r + VKO_VkImageSubresourceRange_baseMipLevel), mips = M32(r + VKO_VkImageSubresourceRange_levelCount);
  u32 layer = M32(r + VKO_VkImageSubresourceRange_baseArrayLayer), layers = M32(r + VKO_VkImageSubresourceRange_layerCount);
  if (im && mips == VK_REMAINING_MIP_LEVELS) mips = im->mips - mip;
  if (im && layers == VK_REMAINING_ARRAY_LAYERS) layers = im->layers - layer;
  int ms = im && im->samples > 1;
  // D3D12_SRV_DIMENSION: 2 1D, 3 1D array, 4 2D, 5 2D array, 6 2D MS, 7 2D MS array, 8 3D, 9 cube, 10 cube array
  static const u32 dims[] = {2, 4, 8, 9, 3, 5, 10};
  u32 dim = v->type < 7 ? dims[v->type] : 4;
  if (ms && dim == 4) dim = 6; else if (ms && dim == 5) dim = 7;
  u32 w[8] = {GPU_D_SRV, im ? im->id : 0, vk_dxgi(M32(i + VKO_VkImageViewCreateInfo_format), 0, 0), dim, mip, mips, layer, layers};
  memcpy(v->w, w, sizeof w);
  M64(ARG(3)) = (uptr)v; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyImageView) { vfree(VOBJ(VImageView, VO_IMAGE_VIEW, ARG(1))); }

// ---- commands by name ----
// A promoted command's KHR or EXT name is its core command (vkGetPhysicalDeviceFeatures2KHR is
// vkGetPhysicalDeviceFeatures2): the suffix comes off when the core name is implemented.
// Vulkan 1.3's synchronization2 commands are implemented (an app built against 1.3's loader imports them), but
// neither 1.3 nor VK_KHR_synchronization2 is offered: asked for by name, they are NULL, as the specification has it.
static const char *not_offered[] = {"vkQueueSubmit2", "vkCmdPipelineBarrier2", "vkCmdSetEvent2", "vkCmdResetEvent2", "vkCmdWaitEvents2"};
static u64 proc(const char *name) {
  size_t n = strlen(name);
  for (unsigned i = 0; i < sizeof not_offered / sizeof not_offered[0]; i++) {
    size_t k = strlen(not_offered[i]);
    if (!strncmp(name, not_offered[i], k) && (!name[k] || !strcmp(name + k, "KHR"))) return 0;
  }
  u64 a = rt_dynamic_import("vulkan-1", name);
  if (!a && n > 3 && n < 120 && (!strcmp(name + n - 3, "KHR") || !strcmp(name + n - 3, "EXT"))) {
    char core[128]; memcpy(core, name, n - 3); core[n - 3] = 0;
    a = rt_dynamic_import("vulkan-1", core);
  }
  if (!a && traced()) rt_log("vulkan: the app asks for %s, which is not implemented", name);
  return a;
}
IMP(vulkan_1, vkGetInstanceProcAddr) { RET(ARG(1) ? proc(GSTR(ARG(1))) : 0); } // (instance, name)
IMP(vulkan_1, vkGetDeviceProcAddr) { RET(ARG(1) ? proc(GSTR(ARG(1))) : 0); }   // (device, name)
