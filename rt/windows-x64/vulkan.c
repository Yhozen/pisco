// SPDX-License-Identifier: GPL-2.0-or-later
// vulkan-1.dll: the Vulkan loader and its one driver, on the GPU ring as Direct3D 12's records (rt/d3d12_cmd.h).
// vulkan_rays.c: acceleration structures. This file: the instance, the physical device and what it reports, the device and its queue, memory, buffers,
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
// - Every command of Vulkan 1.0 and 1.1 is here (for what the device lacks, the answer that says so); of 1.2, the
//   render pass commands of VK_KHR_create_renderpass2.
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
void *vk_new(u32 kind, size_t size) { return vnew(kind, size); }   // (for vulkan_wsi.c)
void vk_free(void *p) { vfree(p); }
static u32 next_id = GPU_ID_VULKAN;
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
  {VK_FORMAT_R8_UNORM, 61, SFRB | F_V}, {VK_FORMAT_R8_SNORM, 63, F_S | F_F | F_V}, {VK_FORMAT_R8_UINT, 62, F_S | F_R | F_INT | F_V}, {VK_FORMAT_R8_SINT, 64, F_S | F_R | F_INT | F_SIGNED | F_V},
  {VK_FORMAT_R8G8_UNORM, 49, SFRB | F_V}, {VK_FORMAT_R8G8_SNORM, 51, F_S | F_F | F_V}, {VK_FORMAT_R8G8_UINT, 50, F_S | F_R | F_INT | F_V}, {VK_FORMAT_R8G8_SINT, 52, F_S | F_R | F_INT | F_SIGNED | F_V},
  {VK_FORMAT_R8G8B8A8_UNORM, 28, SFRB | F_U | F_V}, {VK_FORMAT_R8G8B8A8_SNORM, 31, F_S | F_F | F_U | F_V}, {VK_FORMAT_R8G8B8A8_UINT, 30, F_S | F_R | F_U | F_V | F_INT},
  {VK_FORMAT_R8G8B8A8_SINT, 32, F_S | F_R | F_U | F_V | F_INT | F_SIGNED}, {VK_FORMAT_R8G8B8A8_SRGB, 29, SFRB},
  {VK_FORMAT_A8B8G8R8_UNORM_PACK32, 28, SFRB | F_U | F_V}, {VK_FORMAT_A8B8G8R8_SNORM_PACK32, 31, F_S | F_F | F_U | F_V}, {VK_FORMAT_A8B8G8R8_UINT_PACK32, 30, F_S | F_R | F_U | F_V | F_INT},
  {VK_FORMAT_A8B8G8R8_SINT_PACK32, 32, F_S | F_R | F_U | F_V | F_INT | F_SIGNED}, {VK_FORMAT_A8B8G8R8_SRGB_PACK32, 29, SFRB},
  {VK_FORMAT_B8G8R8A8_UNORM, 87, SFRB}, {VK_FORMAT_B8G8R8A8_SRGB, 91, SFRB},
  {VK_FORMAT_A2B10G10R10_UNORM_PACK32, 24, SFRB | F_V}, {VK_FORMAT_A2B10G10R10_UINT_PACK32, 25, F_S | F_R | F_INT},
  {VK_FORMAT_R16_UNORM, 56, F_V}, {VK_FORMAT_R16_SNORM, 58, F_V}, {VK_FORMAT_R16_UINT, 57, F_S | F_R | F_INT | F_V}, {VK_FORMAT_R16_SINT, 59, F_S | F_R | F_INT | F_SIGNED | F_V},
  {VK_FORMAT_R16_SFLOAT, 54, SFRB | F_V},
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
// the formats of shaderStorageImageExtendedFormats: written by shaders too with a back end that has them (GPU_FEATURE_FORMATS),
// and the 16-bit normalized ones, otherwise of vertices only, are textures then
static int extended(u32 vk) {
  switch (vk) {
  case VK_FORMAT_R16_UNORM: case VK_FORMAT_R16_SNORM: case VK_FORMAT_R16G16_UNORM: case VK_FORMAT_R16G16_SNORM: case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SNORM: return 2;
  case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM: case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT: case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM: case VK_FORMAT_R8G8_UINT:
  case VK_FORMAT_R8G8_SINT: case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT: case VK_FORMAT_R16_SFLOAT: case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16_SFLOAT:
  case VK_FORMAT_A2B10G10R10_UNORM_PACK32: case VK_FORMAT_A2B10G10R10_UINT_PACK32: case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return 1;
  }
  return 0;
}
u32 vk_format_caps(u32 vk) {
  const Fmt *f = fmt_of(vk); if (!f) return 0;
  int e = extended(vk); return f->caps | (e && rt_gpu_can(GPU_FEATURE_FORMATS) ? F_U | (e == 2 ? SFRB : 0) : 0);
}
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
  M32(p + VKO_VkFormatProperties_bufferFeatures) = (caps & F_V ? VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT : 0) | (vk == VK_FORMAT_R32G32B32_SFLOAT && rt_gpu_can(GPU_FEATURE_RAYS) ? VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR : 0);
}

// ---- the instance ----
static const char *const instance_extensions[][2] = {{"VK_KHR_get_physical_device_properties2", "2"}, {"VK_KHR_surface", "25"}, {"VK_KHR_win32_surface", "6"},
  {"VK_KHR_get_surface_capabilities2", "1"}, {"VK_EXT_debug_utils", "2"}};   // (the last four: vulkan_wsi.c)
static const char *const device_extensions[][2] = {{"VK_KHR_bind_memory2", "1"}, {"VK_KHR_dedicated_allocation", "3"}, {"VK_KHR_get_memory_requirements2", "1"},
  {"VK_KHR_maintenance1", "2"}, {"VK_KHR_timeline_semaphore", "2"}, {"VK_KHR_create_renderpass2", "1"}, {"VK_KHR_swapchain", "70"},
  // (from here on only with a back end that has ray queries: vk_rays. Those that ray queries need, and push descriptors, which
  // vkQuake wants with them)
  {"VK_KHR_ray_query", "1"}, {"VK_KHR_acceleration_structure", "13"}, {"VK_KHR_buffer_device_address", "1"}, {"VK_KHR_deferred_host_operations", "4"}, {"VK_EXT_descriptor_indexing", "2"},
  {"VK_KHR_spirv_1_4", "1"}, {"VK_KHR_shader_float_controls", "4"}, {"VK_KHR_push_descriptor", "2"}};
#define N_RAYS_EXT 8
#define N_INSTANCE_EXT (sizeof instance_extensions / sizeof instance_extensions[0])
#define N_DEVICE_EXT (sizeof device_extensions / sizeof device_extensions[0] - (rt_gpu_can(GPU_FEATURE_RAYS) ? 0 : N_RAYS_EXT))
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
  L32(maxImageArrayLayers, 2048); L32(maxTexelBufferElements, 65536); L32(maxUniformBufferRange, 65536); L32(maxStorageBufferRange, 134217728);
  L32(maxPushConstantsSize, 128); L32(maxMemoryAllocationCount, 4096); L32(maxSamplerAllocationCount, 4000); L64(bufferImageGranularity, 1);
  L32(maxBoundDescriptorSets, VSETS_MAX); L32(maxPerStageDescriptorSamplers, 16); L32(maxPerStageDescriptorUniformBuffers, 12);
  L32(maxPerStageDescriptorStorageBuffers, 8); L32(maxPerStageDescriptorSampledImages, 16); L32(maxPerStageDescriptorStorageImages, 4);
  L32(maxPerStageDescriptorInputAttachments, 4); L32(maxPerStageResources, 128);
  L32(maxDescriptorSetSamplers, 96); L32(maxDescriptorSetUniformBuffers, 72); L32(maxDescriptorSetUniformBuffersDynamic, 8);
  L32(maxDescriptorSetStorageBuffers, 24); L32(maxDescriptorSetStorageBuffersDynamic, 4); L32(maxDescriptorSetSampledImages, 96);
  L32(maxDescriptorSetStorageImages, 24); L32(maxDescriptorSetInputAttachments, 4);
  L32(maxVertexInputAttributes, 16); L32(maxVertexInputBindings, 16); L32(maxVertexInputAttributeOffset, 2047); L32(maxVertexInputBindingStride, 2048);
  L32(maxVertexOutputComponents, 64); L32(maxFragmentInputComponents, 64); L32(maxFragmentOutputAttachments, 8);
  L32(maxFragmentCombinedOutputResources, 8 + 8 + 4);   // (color targets, storage buffers and storage images, which WebGPU counts apart)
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
  L32(timestampComputeAndGraphics, 1); LF(timestampPeriod, 1000.0f);   // (timestamps: the CPU's time in microseconds, GPU_L_MEM_WRITE's)
  L32(discreteQueuePriorities, 2);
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
  F(textureCompressionBC); F(fragmentStoresAndAtomics); if (rt_gpu_can(GPU_FEATURE_FORMATS)) F(shaderStorageImageExtendedFormats);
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
  M32(p + VKO_VkQueueFamilyProperties_timestampValidBits) = 64;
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
  if (!rt_gpu_can(GPU_FEATURE_RAYS)) return;
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR))) {   // Vulkan's least
#define A(n) (s + VKO_VkPhysicalDeviceAccelerationStructurePropertiesKHR_##n)
    M64(A(maxGeometryCount)) = (1u << 24) - 1; M64(A(maxInstanceCount)) = (1u << 24) - 1; M64(A(maxPrimitiveCount)) = (1u << 29) - 1;
    M32(A(maxPerStageDescriptorAccelerationStructures)) = 16; M32(A(maxPerStageDescriptorUpdateAfterBindAccelerationStructures)) = 0;
    M32(A(maxDescriptorSetAccelerationStructures)) = 16; M32(A(maxDescriptorSetUpdateAfterBindAccelerationStructures)) = 0;
    M32(A(minAccelerationStructureScratchOffsetAlignment)) = 256;
#undef A
  }
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR))) M32(s + VKO_VkPhysicalDevicePushDescriptorPropertiesKHR_maxPushDescriptors) = 32;
}
IMP(vulkan_1, vkGetPhysicalDeviceFeatures) { put_features(ARG(1)); }
IMP(vulkan_1, vkGetPhysicalDeviceFeatures2) {
  u64 p = ARG(1), s;
  put_features(p + VKO_VkPhysicalDeviceFeatures2_features);
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES))) M32(s + VKO_VkPhysicalDeviceTimelineSemaphoreFeatures_timelineSemaphore) = 1;
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR))) {   // (not from the host, not indirect)
    memset((void *)GP(s + 16), 0, VKS_VkPhysicalDeviceAccelerationStructureFeaturesKHR - 16); M32(s + VKO_VkPhysicalDeviceAccelerationStructureFeaturesKHR_accelerationStructure) = (u32)rt_gpu_can(GPU_FEATURE_RAYS);
  }
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR))) M32(s + VKO_VkPhysicalDeviceRayQueryFeaturesKHR_rayQuery) = (u32)rt_gpu_can(GPU_FEATURE_RAYS);
  if ((s = chain(p, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES))) {   // (an address in push constants: web/gpu/spirv-rays.js)
    memset((void *)GP(s + 16), 0, VKS_VkPhysicalDeviceBufferDeviceAddressFeatures - 16); M32(s + VKO_VkPhysicalDeviceBufferDeviceAddressFeatures_bufferDeviceAddress) = (u32)rt_gpu_can(GPU_FEATURE_RAYS);
  }
  // the features of the extensions above, and Vulkan 1.1's, that this device does not have
  static const u32 none[][2] = {{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES, VKS_VkPhysicalDevice16BitStorageFeatures},
    {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, VKS_VkPhysicalDeviceMultiviewFeatures}, {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VARIABLE_POINTERS_FEATURES, VKS_VkPhysicalDeviceVariablePointersFeatures},
    {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES, VKS_VkPhysicalDeviceProtectedMemoryFeatures}, {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES, VKS_VkPhysicalDeviceSamplerYcbcrConversionFeatures},
    {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES, VKS_VkPhysicalDeviceShaderDrawParametersFeatures},
    {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES, VKS_VkPhysicalDeviceDescriptorIndexingFeatures}};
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
  M32(out + VKO_VkImageFormatProperties_maxArrayLayers) = type == VK_IMAGE_TYPE_3D ? 1 : 2048;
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
// a fence signalled at once, by the host: nothing of the queue's is waited for
void vk_signal_now(VSync *f) { f->want = f->next++; __atomic_store_n(&f->completed, f->want, __ATOMIC_RELEASE); epoch_bump(); }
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
IMP(vulkan_1, vkGetBufferDeviceAddress) { VBuffer *b = VOBJ(VBuffer, VO_BUFFER, M64(ARG(1) + VKO_VkBufferDeviceAddressInfo_buffer)); RET(b && b->id ? b->addr : 0); } // (device, info)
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
  b->id = vk_new_id(); b->addr = base + offset; b->host = m->type == TYPE_HOST;
  u64 a = b->addr;
  // (a uniform buffer gets 64 KiB past its end on the GPU: a shader's uniform block may be declared longer than the
  // buffer's rest from the descriptor's offset, and WebGPU checks the bound range against the declaration)
  u32 flags = b->usage & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT ? GPU_RESOURCE_CBV_TAIL : 0;
  // Memory the app cannot map: only the queue's work writes it, so what the GPU writes there is not read back but held
  // on the GPU. A read back waits for the GPU: vkQuake's compute writes its indirect draws' indices every frame, and
  // the frame's draws waited for them to come back (held, twice the frames a second on the Mac's GPU: docs/vkquake.md).
  // The commands that take such a buffer's bytes through guest memory have them read back first (vulkan_cmd.c home()).
  if (!b->host) flags |= GPU_RESOURCE_WRITE_ONLY;
  // Memory the app maps, of a buffer that copies only write: one the app reads, once a fence says so. Its bytes may come
  // after the records that follow the copy were read, but before the fence. (The page waited for the GPU at the end of
  // each frame's last list, which copies 16 bytes of timestamps, and presented the frame after that: docs/horizon.md)
  else if (b->usage == VK_BUFFER_USAGE_TRANSFER_DST_BIT) flags |= GPU_RESOURCE_READ_LATE;
  u32 w[15] = {b->id, 0, 0, (u32)b->size, (u32)(b->size >> 32), 1, 1, 1, 1, flags, 1, (u32)a, (u32)a, (u32)(a >> 32), (u32)(a >> 32)};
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
  // a typed buffer view, as Direct3D 12's: first element and count in texels of the format, structure stride 0
  u32 w[8] = {GPU_D_SRV, b ? b->id : 0, dxgi, 1 /* D3D12_SRV_DIMENSION_BUFFER */, (u32)(off / bytes), (u32)(range / bytes), 0, 0};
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
s32 vk_bind_image(VImage *im, VMemory *m) { return bind_image(im, m); }   // (for vulkan_wsi.c)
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

// ---- shader modules: the SPIR-V bytes, which a pipeline state record carries (its translation is named by them) ----
// With SW_SPIRV_CAPTURE=1 (pisco build's warm-up) each module the app makes is logged once, "vulkan-spirv <key>
// <base64>": tools/hlsl-prep.mjs translates them ahead of time, as it does the HLSL D3DCompile logs. For an app whose
// SPIR-V is not in its exe or files as they are (packed, compressed) but made at run time.
static void capture_spirv(const u8 *p, size_t n) {
  static int on = -1; if (on < 0) { const char *e = getenv("SW_SPIRV_CAPTURE"); on = e && *e == '1'; }
  if (!on || !n) return;
  static u64 *seen; static u32 n_seen, cap;
  u64 h = 0xcbf29ce484222325ull; for (size_t k = 0; k < n; k++) { h ^= p[k]; h *= 0x100000001b3ull; }
  for (u32 k = 0; k < n_seen; k++) if (seen[k] == h) return;
  if (n_seen == cap) { cap = cap ? 2 * cap : 64; seen = realloc(seen, sizeof *seen * cap); }
  seen[n_seen++] = h;
  static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char *out = malloc((n + 2) / 3 * 4 + 1); size_t o = 0;
  for (size_t k = 0; k < n; k += 3) {
    u32 v = (u32)p[k] << 16 | (k + 1 < n ? (u32)p[k + 1] << 8 : 0) | (k + 2 < n ? p[k + 2] : 0);
    out[o++] = t[v >> 18 & 63]; out[o++] = t[v >> 12 & 63]; out[o++] = k + 1 < n ? t[v >> 6 & 63] : '='; out[o++] = k + 2 < n ? t[v & 63] : '=';
  }
  out[o] = 0;
  rt_log("vulkan-spirv %016llx %s", (unsigned long long)h, out);
  free(out);
}
IMP(vulkan_1, vkCreateShaderModule) { // (device, {flags, code size, code}, allocator, &module)
  u64 i = ARG(1); u64 size = M64(i + VKO_VkShaderModuleCreateInfo_codeSize);
  VShader *s = vnew(VO_SHADER, sizeof *s);
  s->size = (u32)size; s->code = malloc(size ? size : 4); memcpy(s->code, (void *)GP(M64(i + VKO_VkShaderModuleCreateInfo_pCode)), size);
  capture_spirv(s->code, size);
  M64(ARG(3)) = (uptr)s; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyShaderModule) { VShader *s = VOBJ(VShader, VO_SHADER, ARG(1)); if (!s) return; free(s->code); vfree(s); }

// ---- samplers: Direct3D 12's sampler descriptor (rt/d3d12_cmd.h) ----
IMP(vulkan_1, vkCreateSampler) { // (device, info, allocator, &sampler)
  u64 i = ARG(1);
  // D3D12_FILTER: minification << 4 | magnification << 2 | mip (1 linear each); 0x55 anisotropic; 0x80 comparison
  u32 filter = (M32(i + VKO_VkSamplerCreateInfo_minFilter) == VK_FILTER_LINEAR) << 4 | (M32(i + VKO_VkSamplerCreateInfo_magFilter) == VK_FILTER_LINEAR) << 2 |
               (M32(i + VKO_VkSamplerCreateInfo_mipmapMode) == VK_SAMPLER_MIPMAP_MODE_LINEAR);
  u32 aniso = M32(i + VKO_VkSamplerCreateInfo_anisotropyEnable) ? (u32)MF32(i + VKO_VkSamplerCreateInfo_maxAnisotropy) : 0;
  if (aniso > 1) filter = 0x55;
  u32 compare = M32(i + VKO_VkSamplerCreateInfo_compareEnable);
  if (compare) filter |= 0x80;
  VSampler *s = vnew(VO_SAMPLER, sizeof *s);
  // address modes and comparisons: Vulkan's numbers and Direct3D 12's are one apart
  u32 w[8] = {GPU_D_SAMPLER, filter, M32(i + VKO_VkSamplerCreateInfo_addressModeU) + 1, M32(i + VKO_VkSamplerCreateInfo_addressModeV) + 1,
              M32(i + VKO_VkSamplerCreateInfo_addressModeW) + 1, aniso ? aniso : 1, compare ? M32(i + VKO_VkSamplerCreateInfo_compareOp) + 1 : 0, M32(i + VKO_VkSamplerCreateInfo_maxLod)};
  memcpy(s->w, w, sizeof w);
  M64(ARG(3)) = (uptr)s; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroySampler) { vfree(VOBJ(VSampler, VO_SAMPLER, ARG(1))); }

// ---- descriptor set layouts, pools and sets ----
// where a descriptor type's descriptors go: the CBV/SRV/UAV table's range type (0 SRV, 1 UAV, 2 CBV; -1 none) and
// whether it has one in the sampler table
static int range_type(u32 t) {
  switch (t) {
  case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC: return 2;
  case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER: case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER: return 1;
  case VK_DESCRIPTOR_TYPE_SAMPLER: return -1;
  default: return 0;   // sampled and combined images, uniform texel buffers, input attachments, acceleration structures
  }
}
static int has_sampler(u32 t) { return t == VK_DESCRIPTOR_TYPE_SAMPLER || t == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; }
static int is_dynamic(u32 t) { return t == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || t == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC; }
static int by_binding(const void *a, const void *b) { u32 x = ((const VBinding *)a)->binding, y = ((const VBinding *)b)->binding; return x < y ? -1 : x > y; }
u32 vk_binding_at(VSetLayout *l, u32 binding) { u32 k = 0; while (k < l->n && l->b[k].binding != binding) k++; return k; }
IMP(vulkan_1, vkCreateDescriptorSetLayout) { // (device, {flags, count, bindings}, allocator, &layout)
  u64 i = ARG(1); u32 n = M32(i + VKO_VkDescriptorSetLayoutCreateInfo_bindingCount); u64 bs = M64(i + VKO_VkDescriptorSetLayoutCreateInfo_pBindings);
  VSetLayout *l = vnew(VO_SET_LAYOUT, sizeof *l); l->refs = 1; l->b = calloc(n ? n : 1, sizeof *l->b);
  for (u32 k = 0; k < n; k++) {
    u64 b = bs + (u64)VKS_VkDescriptorSetLayoutBinding * k;
    if (!M32(b + VKO_VkDescriptorSetLayoutBinding_descriptorCount)) continue;
    VBinding *v = &l->b[l->n++];
    v->binding = M32(b + VKO_VkDescriptorSetLayoutBinding_binding); v->type = M32(b + VKO_VkDescriptorSetLayoutBinding_descriptorType);
    v->count = M32(b + VKO_VkDescriptorSetLayoutBinding_descriptorCount);
    u64 im = M64(b + VKO_VkDescriptorSetLayoutBinding_pImmutableSamplers);
    if (im && has_sampler(v->type)) {
      v->immutable = calloc(v->count, sizeof *v->immutable);
      for (u32 e = 0; e < v->count; e++) { VSampler *s = VOBJ(VSampler, VO_SAMPLER, M64(im + 8ull * e)); if (s) memcpy(v->immutable[e], s->w, 32); }
    }
    if (v->type > VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT && v->type != VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) rt_log("vulkan: a descriptor set layout with descriptors of type %u, which the device does not have", v->type);
  }
  qsort(l->b, l->n, sizeof *l->b, by_binding);   // (dynamic offsets and writes past a binding's end go by binding number)
  for (u32 k = 0; k < l->n; k++) {
    VBinding *v = &l->b[k];
    v->res = range_type(v->type) >= 0 ? (l->n_res += v->count) - v->count : ~0u;
    v->smp = has_sampler(v->type) ? (l->n_smp += v->count) - v->count : ~0u;
    v->dyn = is_dynamic(v->type) ? (l->n_dyn += v->count) - v->count : ~0u;
  }
  M64(ARG(3)) = (uptr)l; RES(VK_SUCCESS);
}
static void layout_unref(VSetLayout *l) {
  if (!l || --l->refs) return;
  for (u32 k = 0; k < l->n; k++) free(l->b[k].immutable);
  free(l->b); vfree(l);
}
IMP(vulkan_1, vkDestroyDescriptorSetLayout) { layout_unref(VOBJ(VSetLayout, VO_SET_LAYOUT, ARG(1))); }
IMP(vulkan_1, vkGetDescriptorSetLayoutSupport) { M32(ARG(2) + VKO_VkDescriptorSetLayoutSupport_supported) = 1; } // (device, info, &support)
IMP(vulkan_1, vkCreateDescriptorPool) { VDescPool *p = vnew(VO_DESC_POOL, sizeof *p); M64(ARG(3)) = (uptr)p; RES(VK_SUCCESS); }
static void set_free(VSet *s) { free(s->words); layout_unref(s->layout); vfree(s); }
static void pool_reset(VDescPool *p) { for (VSet *s = p->first, *n; s; s = n) { n = s->next; set_free(s); } p->first = 0; }
IMP(vulkan_1, vkDestroyDescriptorPool) { VDescPool *p = VOBJ(VDescPool, VO_DESC_POOL, ARG(1)); if (!p) return; pool_reset(p); vfree(p); }
IMP(vulkan_1, vkResetDescriptorPool) { VDescPool *p = VOBJ(VDescPool, VO_DESC_POOL, ARG(1)); if (p) pool_reset(p); RES(VK_SUCCESS); }
IMP(vulkan_1, vkAllocateDescriptorSets) { // (device, {pool, count, layouts}, &sets)
  u64 i = ARG(1); VDescPool *p = VOBJ(VDescPool, VO_DESC_POOL, M64(i + VKO_VkDescriptorSetAllocateInfo_descriptorPool));
  u32 n = M32(i + VKO_VkDescriptorSetAllocateInfo_descriptorSetCount); u64 ls = M64(i + VKO_VkDescriptorSetAllocateInfo_pSetLayouts);
  for (u32 k = 0; k < n; k++) {
    VSetLayout *l = VOBJ(VSetLayout, VO_SET_LAYOUT, M64(ls + 8ull * k));
    if (!p || !l) { for (u32 j = 0; j < n; j++) M64(ARG(2) + 8ull * j) = 0; RES(VK_ERROR_OUT_OF_POOL_MEMORY); return; }
    VSet *s = vnew(VO_SET, sizeof *s); s->layout = l; l->refs++; s->pool = p; s->next = p->first; p->first = s;
    size_t bytes = 32ull * (l->n_res + l->n_smp); if (!bytes) bytes = 32;
    s->words = aligned_alloc(32, bytes); memset(s->words, 0, bytes);   // (GPU_D_NONE: what a shader reads there is zeros)
    for (u32 b = 0; b < l->n; b++) if (l->b[b].immutable) memcpy(s->words + 8 * (l->n_res + l->b[b].smp), l->b[b].immutable, 32ull * l->b[b].count);
    M64(ARG(2) + 8ull * k) = (uptr)s;
  }
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkFreeDescriptorSets) { // (device, pool, count, sets)
  VDescPool *p = VOBJ(VDescPool, VO_DESC_POOL, ARG(1));
  for (u32 k = 0; p && k < (u32)ARG(2); k++) {
    VSet *s = VOBJ(VSet, VO_SET, M64(ARG(3) + 8ull * k)); if (!s || s->pool != p) continue;
    for (VSet **ps = &p->first; *ps; ps = &(*ps)->next) if (*ps == s) { *ps = s->next; break; }
    set_free(s);
  }
  RES(VK_SUCCESS);
}
// the descriptor `elem` of a set's binding (its index k in the layout) written from the app's info for it
static void write_one(VSet *set, u32 k, u32 elem, u32 type, u64 info) {
  VSetLayout *l = set->layout; VBinding *b = &l->b[k];
  u32 *r = b->res != ~0u ? set->words + 8 * (b->res + elem) : 0, *sm = b->smp != ~0u ? set->words + 8 * (l->n_res + b->smp + elem) : 0;
  switch (type) {
  case VK_DESCRIPTOR_TYPE_SAMPLER: case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER: case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
  case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT: {
    if (sm && !b->immutable) { VSampler *s = VOBJ(VSampler, VO_SAMPLER, M64(info + VKO_VkDescriptorImageInfo_sampler)); if (s) memcpy(sm, s->w, 32); else memset(sm, 0, 32); }
    if (!r) break;
    VImageView *v = VOBJ(VImageView, VO_IMAGE_VIEW, M64(info + VKO_VkDescriptorImageInfo_imageView));
    if (!v) { memset(r, 0, 32); break; }
    memcpy(r, v->w, 32);
    if (type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) { r[0] = GPU_D_UAV; r[5] = 1; }   // (an unordered access view: one level)
    break;
  }
  case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER: case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER: {
    VBufferView *v = VOBJ(VBufferView, VO_BUFFER_VIEW, info);   // (info: the VkBufferView itself)
    if (!r) break;
    if (!v) { memset(r, 0, 32); break; }
    memcpy(r, v->w, 32); if (type == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER) r[0] = GPU_D_UAV;
    break;
  }
  case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: {
    VAccel *a = VOBJ(VAccel, VO_ACCEL, info);   // (info: the VkAccelerationStructureKHR itself)
    if (!r) break;
    memset(r, 0, 32); if (a) { r[0] = GPU_D_RAYS; r[2] = (u32)a->addr; r[3] = (u32)(a->addr >> 32); }
    break;
  }
  default: {   // buffers: a constant buffer view (its guest address and size), or a raw buffer view of 4-byte elements
    VBuffer *buf = VOBJ(VBuffer, VO_BUFFER, M64(info + VKO_VkDescriptorBufferInfo_buffer));
    if (!r) break;
    memset(r, 0, 32);
    if (!buf || !buf->id) break;
    u64 off = M64(info + VKO_VkDescriptorBufferInfo_offset), range = M64(info + VKO_VkDescriptorBufferInfo_range);
    if (range == VK_WHOLE_SIZE) range = buf->size > off ? buf->size - off : 0;
    if (range_type(type) == 2) { u64 va = buf->addr + off; r[0] = GPU_D_CBV; r[2] = (u32)va; r[3] = (u32)(va >> 32); r[4] = (u32)range; }
    else { r[0] = GPU_D_UAV; r[1] = buf->id; r[3] = 1; r[4] = (u32)(off / 4); r[5] = (u32)((range + 3) / 4); r[6] = 4; }
    break;
  }
  }
}
// the descriptor after (k, elem): the next element, or the first of the next binding (writes and copies go on there)
static int next_slot(VSetLayout *l, u32 *k, u32 *elem) {
  while (*k < l->n && *elem >= l->b[*k].count) { *elem -= l->b[*k].count; ++*k; }
  return *k < l->n;
}
// A descriptor update template (Vulkan 1.1): writes whose infos are in a structure of the app's, each entry at an offset
// of it with a stride. Only the kind that updates a set (VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET), not the one that
// pushes descriptors.
typedef struct { u32 binding, elem, count, type; u64 offset, stride; } VTemplateEntry;
typedef struct { VHdr h; u32 n; VTemplateEntry e[]; } VTemplate;
IMP(vulkan_1, vkCreateDescriptorUpdateTemplate) { // (device, info, allocator, &template)
  u64 i = ARG(1), es = M64(i + VKO_VkDescriptorUpdateTemplateCreateInfo_pDescriptorUpdateEntries);
  u32 n = M32(i + VKO_VkDescriptorUpdateTemplateCreateInfo_descriptorUpdateEntryCount);
  VTemplate *t = vnew(VO_UPDATE_TEMPLATE, sizeof *t + sizeof(VTemplateEntry) * n); t->n = n;
  for (u32 k = 0; k < n; k++) {
    u64 e = es + (u64)VKS_VkDescriptorUpdateTemplateEntry * k;
    t->e[k] = (VTemplateEntry){M32(e + VKO_VkDescriptorUpdateTemplateEntry_dstBinding), M32(e + VKO_VkDescriptorUpdateTemplateEntry_dstArrayElement),
      M32(e + VKO_VkDescriptorUpdateTemplateEntry_descriptorCount), M32(e + VKO_VkDescriptorUpdateTemplateEntry_descriptorType),
      M64(e + VKO_VkDescriptorUpdateTemplateEntry_offset), M64(e + VKO_VkDescriptorUpdateTemplateEntry_stride)};
  }
  M64(ARG(3)) = (uptr)t; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyDescriptorUpdateTemplate) { vfree(VOBJ(VTemplate, VO_UPDATE_TEMPLATE, ARG(1))); }
IMP(vulkan_1, vkUpdateDescriptorSetWithTemplate) { // (device, set, template, data)
  VSet *s = VOBJ(VSet, VO_SET, ARG(1)); VTemplate *t = VOBJ(VTemplate, VO_UPDATE_TEMPLATE, ARG(2));
  if (!s || !t) return;
  for (u32 x = 0; x < t->n; x++) {
    VTemplateEntry *e = &t->e[x]; u32 k = vk_binding_at(s->layout, e->binding), elem = e->elem;
    for (u32 j = 0; j < e->count; j++, elem++) {
      if (!next_slot(s->layout, &k, &elem)) break;
      u64 info = ARG(3) + e->offset + e->stride * j;   // (a texel buffer's: the VkBufferView itself)
      write_one(s, k, elem, e->type, e->type == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER || e->type == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER || e->type == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR ? M64(info) : info);
    }
  }
}
void vk_write_set(VSet *s, u64 x) {
  u32 type = M32(x + VKO_VkWriteDescriptorSet_descriptorType), k = vk_binding_at(s->layout, M32(x + VKO_VkWriteDescriptorSet_dstBinding)), elem = M32(x + VKO_VkWriteDescriptorSet_dstArrayElement);
  u64 images = M64(x + VKO_VkWriteDescriptorSet_pImageInfo), buffers = M64(x + VKO_VkWriteDescriptorSet_pBufferInfo), texels = M64(x + VKO_VkWriteDescriptorSet_pTexelBufferView), handles = 0;
  if (type == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) {
    u64 a = chain(x, VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR); if (!a) return;
    handles = M64(a + VKO_VkWriteDescriptorSetAccelerationStructureKHR_pAccelerationStructures);
  } else if (type == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER || type == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER) handles = texels;
  for (u32 j = 0; j < M32(x + VKO_VkWriteDescriptorSet_descriptorCount); j++, elem++) {
    if (!next_slot(s->layout, &k, &elem)) break;
    u64 info = handles ? M64(handles + 8ull * j)
             : range_type(type) == 2 || type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC ? buffers + (u64)VKS_VkDescriptorBufferInfo * j
             : images + (u64)VKS_VkDescriptorImageInfo * j;
    write_one(s, k, elem, type, info);
  }
}
IMP(vulkan_1, vkUpdateDescriptorSets) { // (device, write count, writes, copy count, copies)
  for (u32 w = 0; w < (u32)ARG(1); w++) {
    u64 x = ARG(2) + (u64)VKS_VkWriteDescriptorSet * w;
    VSet *s = VOBJ(VSet, VO_SET, M64(x + VKO_VkWriteDescriptorSet_dstSet)); if (s) vk_write_set(s, x);
  }
  for (u32 k = 0; k < (u32)ARG(3); k++) {
    u64 x = ARG(4) + (u64)VKS_VkCopyDescriptorSet * k;
    VSet *s = VOBJ(VSet, VO_SET, M64(x + VKO_VkCopyDescriptorSet_srcSet)), *d = VOBJ(VSet, VO_SET, M64(x + VKO_VkCopyDescriptorSet_dstSet));
    if (!s || !d) continue;
    u32 sk = vk_binding_at(s->layout, M32(x + VKO_VkCopyDescriptorSet_srcBinding)), se = M32(x + VKO_VkCopyDescriptorSet_srcArrayElement);
    u32 dk = vk_binding_at(d->layout, M32(x + VKO_VkCopyDescriptorSet_dstBinding)), de = M32(x + VKO_VkCopyDescriptorSet_dstArrayElement);
    for (u32 j = 0; j < M32(x + VKO_VkCopyDescriptorSet_descriptorCount); j++, se++, de++) {
      if (!next_slot(s->layout, &sk, &se) || !next_slot(d->layout, &dk, &de)) break;
      VBinding *sb = &s->layout->b[sk], *db = &d->layout->b[dk];
      if (sb->res != ~0u && db->res != ~0u) memcpy(d->words + 8 * (db->res + de), s->words + 8 * (sb->res + se), 32);
      if (sb->smp != ~0u && db->smp != ~0u && !db->immutable) memcpy(d->words + 8 * (d->layout->n_res + db->smp + de), s->words + 8 * (s->layout->n_res + sb->smp + se), 32);
    }
  }
}

// ---- pipeline layouts: root signatures (RTS0 version 1.0, as rt/windows/d3d11.c writes them) ----
// parameter 0: the push constants, 32-bit root constants at (space GPU_PUSH_SPACE, register 0); then for each set s its
// CBV/SRV/UAV table and its sampler table, a range for each binding at (space s, register = binding), its offset the
// binding's slot. Every parameter is visible to every stage.
static u32 root_signature(VSetLayout **sets, u32 n_sets, u32 push_words) {
  u32 ranges = 0;
  for (u32 s = 0; s < n_sets; s++) if (sets[s]) for (u32 k = 0; k < sets[s]->n; k++) ranges += (sets[s]->b[k].res != ~0u) + (sets[s]->b[k].smp != ~0u);
  u32 np = 1 + 2 * n_sets, total = 6 + 3 * np + 3 + 4 * n_sets + 5 * ranges, n = 0;
  u32 *b = calloc(total, 4);
  b[n++] = 1; b[n++] = np; b[n++] = 24; b[n++] = 0; b[n++] = 0; b[n++] = 0;   // version, parameters, their offset, static samplers, offset, flags
  u32 params = n; n += 3 * np;
  b[params] = 1; b[params + 1] = 0; b[params + 2] = 4 * n;   // D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS
  b[n++] = 0; b[n++] = GPU_PUSH_SPACE; b[n++] = push_words;
  for (u32 s = 0; s < n_sets; s++) for (u32 t = 0; t < 2; t++) {
    u32 p = params + 3 * (1 + 2 * s + t), *table = b + n;
    b[p] = 0; b[p + 1] = 0; b[p + 2] = 4 * n;   // a descriptor table
    n += 2; table[1] = 4 * n;
    VSetLayout *l = sets[s];
    for (u32 k = 0; l && k < l->n; k++) {
      VBinding *v = &l->b[k]; u32 slot = t ? v->smp : v->res;
      if (slot == ~0u) continue;
      u32 r[5] = {t ? 3 : (u32)range_type(v->type), v->count, v->binding, s, slot}; memcpy(b + n, r, 20); n += 5; table[0]++;
    }
  }
  u32 id = vk_new_id(); u8 *p = rt_gpu_rec_begin(GPU_R_ROOTSIG, 8 + 4 * n);
  ((u32 *)p)[0] = id; ((u32 *)p)[1] = 4 * n; memcpy(p + 8, b, 4 * n); rt_gpu_rec_end();
  free(b);
  return id;
}
IMP(vulkan_1, vkCreatePipelineLayout) { // (device, {flags, set count, sets, push range count, ranges}, allocator, &layout)
  u64 i = ARG(1); u32 n = M32(i + VKO_VkPipelineLayoutCreateInfo_setLayoutCount), push = 0;
  if (n > VSETS_MAX) { rt_log("vulkan: a pipeline layout of %u sets (the device has %u)", n, VSETS_MAX); RES(VK_ERROR_INITIALIZATION_FAILED); return; }
  VSetLayout *sets[VSETS_MAX] = {0};
  for (u32 s = 0; s < n; s++) sets[s] = VOBJ(VSetLayout, VO_SET_LAYOUT, M64(M64(i + VKO_VkPipelineLayoutCreateInfo_pSetLayouts) + 8ull * s));
  for (u32 k = 0; k < M32(i + VKO_VkPipelineLayoutCreateInfo_pushConstantRangeCount); k++) {
    u64 r = M64(i + VKO_VkPipelineLayoutCreateInfo_pPushConstantRanges) + (u64)VKS_VkPushConstantRange * k;
    u32 end = M32(r + VKO_VkPushConstantRange_offset) + M32(r + VKO_VkPushConstantRange_size); if (end > push) push = end;
  }
  VPipeLayout *l = vnew(VO_PIPE_LAYOUT, sizeof *l);
  for (u32 s = 0; s < n; s++) if ((l->sets[s] = sets[s])) sets[s]->refs++;   // (vkCmdPushDescriptorSetKHR's)
  l->n_sets = n; l->push_words = (push + 3) / 4; l->root = root_signature(sets, n, l->push_words);
  M64(ARG(3)) = (uptr)l; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyPipelineLayout) { VPipeLayout *l = VOBJ(VPipeLayout, VO_PIPE_LAYOUT, ARG(1)); if (!l) return; for (u32 s = 0; s < l->n_sets; s++) layout_unref(l->sets[s]); vfree(l); }

// ---- pipeline caches: nothing is kept (the back end's pipelines are made from the records); the data is a header ----
// Vulkan 1.1's commands for what this device does not have: one device in its group, no external handles, no Y'CbCr
// conversion (samplerYcbcrConversion is 0; a conversion made anyway is nothing)
IMP(vulkan_1, vkGetDeviceGroupPeerMemoryFeatures) { M32(ARG(4)) = VK_PEER_MEMORY_FEATURE_COPY_SRC_BIT | VK_PEER_MEMORY_FEATURE_COPY_DST_BIT | VK_PEER_MEMORY_FEATURE_GENERIC_SRC_BIT | VK_PEER_MEMORY_FEATURE_GENERIC_DST_BIT; }
IMP(vulkan_1, vkGetPhysicalDeviceExternalBufferProperties) { // (physical, info, &properties)
  u64 p = ARG(2) + VKO_VkExternalBufferProperties_externalMemoryProperties;
  M32(p + VKO_VkExternalMemoryProperties_externalMemoryFeatures) = 0; M32(p + VKO_VkExternalMemoryProperties_exportFromImportedHandleTypes) = 0; M32(p + VKO_VkExternalMemoryProperties_compatibleHandleTypes) = 0;
}
IMP(vulkan_1, vkGetPhysicalDeviceExternalFenceProperties) {
  u64 p = ARG(2); M32(p + VKO_VkExternalFenceProperties_exportFromImportedHandleTypes) = 0; M32(p + VKO_VkExternalFenceProperties_compatibleHandleTypes) = 0; M32(p + VKO_VkExternalFenceProperties_externalFenceFeatures) = 0;
}
IMP(vulkan_1, vkGetPhysicalDeviceExternalSemaphoreProperties) {
  u64 p = ARG(2); M32(p + VKO_VkExternalSemaphoreProperties_exportFromImportedHandleTypes) = 0; M32(p + VKO_VkExternalSemaphoreProperties_compatibleHandleTypes) = 0; M32(p + VKO_VkExternalSemaphoreProperties_externalSemaphoreFeatures) = 0;
}
IMP(vulkan_1, vkCreateSamplerYcbcrConversion) { M64(ARG(3)) = (uptr)vnew(VO_YCBCR, sizeof(VHdr)); RES(VK_SUCCESS); }
IMP(vulkan_1, vkDestroySamplerYcbcrConversion) { vfree(VOBJ(VHdr, VO_YCBCR, ARG(1))); }
IMP(vulkan_1, vkCreatePipelineCache) { M64(ARG(3)) = (uptr)vnew(VO_PIPE_CACHE, sizeof(VHdr)); RES(VK_SUCCESS); }
IMP(vulkan_1, vkDestroyPipelineCache) { vfree(VOBJ(VHdr, VO_PIPE_CACHE, ARG(1))); }
IMP(vulkan_1, vkMergePipelineCaches) { RES(VK_SUCCESS); }
IMP(vulkan_1, vkGetPipelineCacheData) { // (device, cache, &size, data): VkPipelineCacheHeaderVersionOne alone
  if (!ARG(3)) { M64(ARG(2)) = 32; RES(VK_SUCCESS); return; }
  if (M64(ARG(2)) < 32) { M64(ARG(2)) = 0; RES(VK_INCOMPLETE); return; }
  u64 p = ARG(3); M32(p) = 32; M32(p + 4) = 1 /* VK_PIPELINE_CACHE_HEADER_VERSION_ONE */; M32(p + 8) = 0; M32(p + 12) = 0;
  memcpy((void *)GP(p + 16), "PISCO-vulkan-1.1", 16);
  M64(ARG(2)) = 32; RES(VK_SUCCESS);
}

// ---- pipelines: GPU_R_PSO records ----
// A record (rt/d3d12_cmd.h): id, root signature, kind, input element count, then the desc
// (D3D12_GRAPHICS_PIPELINE_STATE_DESC, 656 bytes; D3D12_COMPUTE_PIPELINE_STATE_DESC, 56) with offsets into the record
// for pointers, the input elements, and after them the names, the SPIR-V modules, the entry names, the specialization
// constants and the trailer that tells them (GPU_PSO_SPIRV_MAGIC).
typedef struct { u8 *p; u32 n, cap; } Bytes;
static u32 put_bytes(Bytes *b, const void *src, u32 size) {   // appended 8-byte aligned: its offset
  u32 at = (b->n + 7) & ~7u;
  if (at + size > b->cap) { b->cap = (at + size) * 2 + 256; b->p = realloc(b->p, b->cap); }
  memset(b->p + b->n, 0, at - b->n); if (src) memcpy(b->p + at, src, size); else memset(b->p + at, 0, size);
  b->n = at + size; return at;
}
#define AT(b, o, T) (*(T *)((b)->p + (o)))
static const u8 blend_factor[] = {1, 2, 3, 4, 9, 10, 5, 6, 7, 8, 14, 15, 14, 15, 11, 16, 17, 18, 19};   // VkBlendFactor -> D3D12_BLEND
static u32 blend_of(u32 f) { return f < sizeof blend_factor ? blend_factor[f] : 2; }
// a shader stage (VkPipelineShaderStageCreateInfo) into the record: its module at the desc's field, its trailer words
static int put_stage(Bytes *r, u32 desc, u64 st, u32 *trailer, u32 *n_stages) {
  u32 stage = M32(st + VKO_VkPipelineShaderStageCreateInfo_stage), slot, field;
  switch (stage) {
  case VK_SHADER_STAGE_VERTEX_BIT: case VK_SHADER_STAGE_COMPUTE_BIT: slot = 0; break;
  case VK_SHADER_STAGE_FRAGMENT_BIT: slot = 1; break;
  case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT: slot = 2; break;
  case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT: slot = 3; break;
  case VK_SHADER_STAGE_GEOMETRY_BIT: slot = 4; break;
  default: rt_log("vulkan: a pipeline with a shader stage 0x%x, which the device does not have", stage); return 0;
  }
  field = desc + 8 + 16 * slot;
  VShader *m = VOBJ(VShader, VO_SHADER, M64(st + VKO_VkPipelineShaderStageCreateInfo_module));
  if (!m) { rt_log("vulkan: a pipeline stage without a shader module"); return 0; }
  u32 code = put_bytes(r, m->code, m->size);
  AT(r, field, u64) = code; AT(r, field + 8, u64) = m->size;
  const char *name = GSTR(M64(st + VKO_VkPipelineShaderStageCreateInfo_pName));
  u32 name_at = put_bytes(r, name, (u32)strlen(name) + 1);
  u64 sp = M64(st + VKO_VkPipelineShaderStageCreateInfo_pSpecializationInfo); u32 n_spec = 0, spec_at = 0;
  if (sp && M32(sp + VKO_VkSpecializationInfo_mapEntryCount)) {
    n_spec = M32(sp + VKO_VkSpecializationInfo_mapEntryCount);
    u32 *pairs = calloc(2 * n_spec, 4); u64 entries = M64(sp + VKO_VkSpecializationInfo_pMapEntries), data = M64(sp + VKO_VkSpecializationInfo_pData);
    for (u32 k = 0; k < n_spec; k++) {
      u64 e = entries + (u64)VKS_VkSpecializationMapEntry * k; u64 at = data + M32(e + VKO_VkSpecializationMapEntry_offset); u64 size = M64(e + VKO_VkSpecializationMapEntry_size);
      pairs[2 * k] = M32(e + VKO_VkSpecializationMapEntry_constantID);
      pairs[2 * k + 1] = size >= 4 ? M32(at) : size == 2 ? *(u16 *)GP(at) : size == 1 ? *(u8 *)GP(at) : 0;
      if (size == 8) rt_log("vulkan: a 64-bit specialization constant (%u): its low 32 bits are given", pairs[2 * k]);
    }
    spec_at = put_bytes(r, pairs, 8 * n_spec); free(pairs);
  }
  u32 *t = trailer + 4 * (*n_stages)++; t[0] = slot; t[1] = name_at; t[2] = n_spec; t[3] = spec_at;
  return 1;
}
// the trailer, at the desc's CachedPSO field
static void put_trailer(Bytes *r, u32 field, const u32 *stages, u32 n) {
  u32 *w = calloc(2 + 4 * n, 4); w[0] = GPU_PSO_SPIRV_MAGIC; w[1] = n; memcpy(w + 2, stages, 16ull * n);
  u32 at = put_bytes(r, w, 8 + 16 * n); free(w);
  AT(r, field, u64) = at; AT(r, field + 8, u64) = 8 + 16 * n;
}
static void send_pso(Bytes *r) { u8 *p = rt_gpu_rec_begin(GPU_R_PSO, (r->n + 3) & ~3u); memcpy(p, r->p, r->n); rt_gpu_rec_end(); free(r->p); }
static VPipeline *pipeline_of(VPipeLayout *l, u32 bind) {
  VPipeline *p = vnew(VO_PIPELINE, sizeof *p); p->id = vk_new_id(); p->bind = bind;
  if (l) { p->root = l->root; p->n_sets = l->n_sets; p->push_words = l->push_words; }
  return p;
}
static void stencil_face(u8 *f, u64 s) {   // D3D12_DEPTH_STENCILOP_DESC from a VkStencilOpState: fail, depth fail, pass, comparison
  ((u32 *)f)[0] = M32(s + VKO_VkStencilOpState_failOp) + 1; ((u32 *)f)[1] = M32(s + VKO_VkStencilOpState_depthFailOp) + 1;
  ((u32 *)f)[2] = M32(s + VKO_VkStencilOpState_passOp) + 1; ((u32 *)f)[3] = M32(s + VKO_VkStencilOpState_compareOp) + 1;
}
static VPipeline *graphics_pipeline(u64 ci) {
  VPipeLayout *lay = VOBJ(VPipeLayout, VO_PIPE_LAYOUT, M64(ci + VKO_VkGraphicsPipelineCreateInfo_layout));
  VRenderPass *rp = VOBJ(VRenderPass, VO_RENDER_PASS, M64(ci + VKO_VkGraphicsPipelineCreateInfo_renderPass));
  u32 subpass = M32(ci + VKO_VkGraphicsPipelineCreateInfo_subpass);
  VPipeline *p = pipeline_of(lay, 0);
  u64 vi = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pVertexInputState), ia = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pInputAssemblyState);
  u64 vs = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pViewportState), rs = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pRasterizationState);
  u64 ms = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pMultisampleState), ds = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pDepthStencilState);
  u64 cb = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pColorBlendState), dy = M64(ci + VKO_VkGraphicsPipelineCreateInfo_pDynamicState);
  for (u32 k = 0; dy && k < M32(dy + VKO_VkPipelineDynamicStateCreateInfo_dynamicStateCount); k++) {
    u32 s = M32(M64(dy + VKO_VkPipelineDynamicStateCreateInfo_pDynamicStates) + 4ull * k);
    if (s < 32) p->dyn |= 1u << s; else rt_log("vulkan: dynamic state %u, which the device does not have: the pipeline's is used", s);
  }
  u32 ne = vi ? M32(vi + VKO_VkPipelineVertexInputStateCreateInfo_vertexAttributeDescriptionCount) : 0;
  Bytes r = {0};
  put_bytes(&r, 0, 16 + 656 + 32 * ne);
  AT(&r, 0, u32) = p->id; AT(&r, 4, u32) = p->root; AT(&r, 8, u32) = 0; AT(&r, 12, u32) = ne;
  const u32 d = 16;
  // shaders
  u32 stages[4 * 5], n_stages = 0;
  for (u32 k = 0; k < M32(ci + VKO_VkGraphicsPipelineCreateInfo_stageCount) && n_stages < 5; k++)
    put_stage(&r, d, M64(ci + VKO_VkGraphicsPipelineCreateInfo_pStages) + (u64)VKS_VkPipelineShaderStageCreateInfo * k, stages, &n_stages);
  // vertex input: elements "LOC" with the location as the semantic index; the buffers' strides go with the bound buffers
  u32 loc = put_bytes(&r, "LOC", 4);
  for (u32 k = 0; vi && k < M32(vi + VKO_VkPipelineVertexInputStateCreateInfo_vertexBindingDescriptionCount); k++) {
    u64 b = M64(vi + VKO_VkPipelineVertexInputStateCreateInfo_pVertexBindingDescriptions) + (u64)VKS_VkVertexInputBindingDescription * k;
    u32 slot = M32(b + VKO_VkVertexInputBindingDescription_binding); if (slot >= 16) continue;
    p->stride[slot] = M32(b + VKO_VkVertexInputBindingDescription_stride); if (slot + 1 > p->n_vb) p->n_vb = slot + 1;
    if (M32(b + VKO_VkVertexInputBindingDescription_inputRate) == VK_VERTEX_INPUT_RATE_INSTANCE) p->inst |= 1u << slot;
  }
  for (u32 k = 0; k < ne; k++) {
    u64 a = M64(vi + VKO_VkPipelineVertexInputStateCreateInfo_pVertexAttributeDescriptions) + (u64)VKS_VkVertexInputAttributeDescription * k;
    u32 slot = M32(a + VKO_VkVertexInputAttributeDescription_binding), rate = 0;
    for (u32 j = 0; j < M32(vi + VKO_VkPipelineVertexInputStateCreateInfo_vertexBindingDescriptionCount); j++) {
      u64 b = M64(vi + VKO_VkPipelineVertexInputStateCreateInfo_pVertexBindingDescriptions) + (u64)VKS_VkVertexInputBindingDescription * j;
      if (M32(b + VKO_VkVertexInputBindingDescription_binding) == slot) rate = M32(b + VKO_VkVertexInputBindingDescription_inputRate);
    }
    u8 *e = r.p + 16 + 656 + 32 * k;
    *(u64 *)e = loc; ((u32 *)e)[2] = M32(a + VKO_VkVertexInputAttributeDescription_location);
    ((u32 *)e)[3] = vk_dxgi(M32(a + VKO_VkVertexInputAttributeDescription_format), 0, 0); ((u32 *)e)[4] = slot;
    ((u32 *)e)[5] = M32(a + VKO_VkVertexInputAttributeDescription_offset); ((u32 *)e)[6] = rate == VK_VERTEX_INPUT_RATE_INSTANCE; ((u32 *)e)[7] = rate == VK_VERTEX_INPUT_RATE_INSTANCE;
    if (!((u32 *)e)[3]) rt_log("vulkan: a vertex attribute of format %u, which the device does not have", M32(a + VKO_VkVertexInputAttributeDescription_format));
  }
  if (ne) { AT(&r, d + 552, u64) = 16 + 656; AT(&r, d + 560, u32) = ne; }
  // topology: GPU_L_TOPOLOGY's numbers (D3D_PRIMITIVE_TOPOLOGY) and the desc's type
  static const u8 topo[] = {1, 2, 3, 4, 5, 0, 10, 11, 12, 13, 33}, type[] = {1, 2, 2, 3, 3, 3, 2, 2, 3, 3, 4};
  u32 t = ia ? M32(ia + VKO_VkPipelineInputAssemblyStateCreateInfo_topology) : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; if (t > 10) t = 3;
  p->topo = topo[t]; AT(&r, d + 572, u32) = type[t];
  if (!p->topo) rt_log("vulkan: a pipeline of triangle fans, which WebGPU does not draw: its draws are skipped");
  // rasterizer
  u32 cull = 1, discard = 0;
  if (rs) {
    discard = M32(rs + VKO_VkPipelineRasterizationStateCreateInfo_rasterizerDiscardEnable);
    u32 c = M32(rs + VKO_VkPipelineRasterizationStateCreateInfo_cullMode);
    if (c == VK_CULL_MODE_FRONT_AND_BACK) discard = 1; else cull = c + 1;   // D3D12_CULL_MODE: none 1, front 2, back 3
    AT(&r, d + 452, u32) = M32(rs + VKO_VkPipelineRasterizationStateCreateInfo_polygonMode) == VK_POLYGON_MODE_FILL ? 3 : 2;
    AT(&r, d + 460, u32) = M32(rs + VKO_VkPipelineRasterizationStateCreateInfo_frontFace) == VK_FRONT_FACE_COUNTER_CLOCKWISE;
    p->bias_on = M32(rs + VKO_VkPipelineRasterizationStateCreateInfo_depthBiasEnable);
    if (p->bias_on && !(p->dyn & 1u << VK_DYNAMIC_STATE_DEPTH_BIAS)) {
      AT(&r, d + 464, s32) = (s32)MF32(rs + VKO_VkPipelineRasterizationStateCreateInfo_depthBiasConstantFactor);
      AT(&r, d + 468, float) = MF32(rs + VKO_VkPipelineRasterizationStateCreateInfo_depthBiasClamp);
      AT(&r, d + 472, float) = MF32(rs + VKO_VkPipelineRasterizationStateCreateInfo_depthBiasSlopeFactor);
    }
    AT(&r, d + 476, u32) = !M32(rs + VKO_VkPipelineRasterizationStateCreateInfo_depthClampEnable);
  } else AT(&r, d + 452, u32) = 3;
  AT(&r, d + 456, u32) = cull; p->nodraw = discard;
  // multisampling
  u32 samples = ms ? M32(ms + VKO_VkPipelineMultisampleStateCreateInfo_rasterizationSamples) : 1;
  u64 mask = ms ? M64(ms + VKO_VkPipelineMultisampleStateCreateInfo_pSampleMask) : 0;
  AT(&r, d + 448, u32) = mask ? M32(mask) : ~0u; AT(&r, d + 616, u32) = samples ? samples : 1;
  AT(&r, d + 120, u32) = ms ? M32(ms + VKO_VkPipelineMultisampleStateCreateInfo_alphaToCoverageEnable) : 0;
  // blending: each target its own (IndependentBlendEnable), write masks as they are (the same bits)
  AT(&r, d + 124, u32) = 1;
  for (u32 k = 0; k < 8; k++) { AT(&r, d + 128 + 40 * k + 8, u32) = 2; AT(&r, d + 128 + 40 * k + 12, u32) = 1; AT(&r, d + 128 + 40 * k + 16, u32) = 1;
    AT(&r, d + 128 + 40 * k + 20, u32) = 2; AT(&r, d + 128 + 40 * k + 24, u32) = 1; AT(&r, d + 128 + 40 * k + 28, u32) = 1; AT(&r, d + 128 + 40 * k + 36, u8) = 0xF; }
  for (u32 k = 0; cb && k < M32(cb + VKO_VkPipelineColorBlendStateCreateInfo_attachmentCount) && k < 8; k++) {
    u64 a = M64(cb + VKO_VkPipelineColorBlendStateCreateInfo_pAttachments) + (u64)VKS_VkPipelineColorBlendAttachmentState * k; u32 o = d + 128 + 40 * k;
    AT(&r, o, u32) = M32(a + VKO_VkPipelineColorBlendAttachmentState_blendEnable);
    AT(&r, o + 8, u32) = blend_of(M32(a + VKO_VkPipelineColorBlendAttachmentState_srcColorBlendFactor)); AT(&r, o + 12, u32) = blend_of(M32(a + VKO_VkPipelineColorBlendAttachmentState_dstColorBlendFactor));
    AT(&r, o + 16, u32) = M32(a + VKO_VkPipelineColorBlendAttachmentState_colorBlendOp) + 1;
    AT(&r, o + 20, u32) = blend_of(M32(a + VKO_VkPipelineColorBlendAttachmentState_srcAlphaBlendFactor)); AT(&r, o + 24, u32) = blend_of(M32(a + VKO_VkPipelineColorBlendAttachmentState_dstAlphaBlendFactor));
    AT(&r, o + 28, u32) = M32(a + VKO_VkPipelineColorBlendAttachmentState_alphaBlendOp) + 1;
    AT(&r, o + 36, u8) = (u8)M32(a + VKO_VkPipelineColorBlendAttachmentState_colorWriteMask);
  }
  if (cb) for (u32 k = 0; k < 4; k++) p->blend[k] = MF32(cb + VKO_VkPipelineColorBlendStateCreateInfo_blendConstants + 4 * k);
  // depth and stencil
  if (ds) {
    AT(&r, d + 496, u32) = M32(ds + VKO_VkPipelineDepthStencilStateCreateInfo_depthTestEnable);
    AT(&r, d + 500, u32) = M32(ds + VKO_VkPipelineDepthStencilStateCreateInfo_depthWriteEnable);
    AT(&r, d + 504, u32) = M32(ds + VKO_VkPipelineDepthStencilStateCreateInfo_depthCompareOp) + 1;
    AT(&r, d + 508, u32) = M32(ds + VKO_VkPipelineDepthStencilStateCreateInfo_stencilTestEnable);
    u64 f = ds + VKO_VkPipelineDepthStencilStateCreateInfo_front;
    AT(&r, d + 512, u8) = (u8)M32(f + VKO_VkStencilOpState_compareMask); AT(&r, d + 513, u8) = (u8)M32(f + VKO_VkStencilOpState_writeMask);
    stencil_face(r.p + d + 516, f); stencil_face(r.p + d + 532, ds + VKO_VkPipelineDepthStencilStateCreateInfo_back);
    p->stencil_ref = M32(f + VKO_VkStencilOpState_reference);
  } else { AT(&r, d + 504, u32) = 2; AT(&r, d + 500, u32) = 0; }
  // targets: the subpass's formats
  if (rp && subpass < rp->n_sub) {
    VSubpass *s = &rp->sub[subpass]; u32 nrt = 0;
    for (u32 k = 0; k < s->n_color; k++) { u32 a = s->color[k]; AT(&r, d + 580 + 4 * k, u32) = a < rp->n_att ? rp->att[a].dxgi : 0; if (a < rp->n_att) nrt = k + 1; }
    AT(&r, d + 576, u32) = nrt; AT(&r, d + 612, u32) = s->depth < rp->n_att ? rp->att[s->depth].dxgi : 0;
  }
  // the static viewport and scissor rectangle (a command buffer says them when it binds the pipeline)
  if (vs && !(p->dyn & 1u << VK_DYNAMIC_STATE_VIEWPORT) && M64(vs + VKO_VkPipelineViewportStateCreateInfo_pViewports)) {
    p->has_vp = 1; memcpy(p->vp, (void *)GP(M64(vs + VKO_VkPipelineViewportStateCreateInfo_pViewports)), 24);
  }
  if (vs && !(p->dyn & 1u << VK_DYNAMIC_STATE_SCISSOR) && M64(vs + VKO_VkPipelineViewportStateCreateInfo_pScissors)) {
    u64 s = M64(vs + VKO_VkPipelineViewportStateCreateInfo_pScissors); s32 x = (s32)M32(s), y = (s32)M32(s + 4);
    p->has_sc = 1; p->sc[0] = x; p->sc[1] = y; p->sc[2] = x + (s32)M32(s + 8); p->sc[3] = y + (s32)M32(s + 12);
  }
  put_trailer(&r, d + GPU_PSO_TRAILER_GRAPHICS, stages, n_stages);
  send_pso(&r);
  if (traced()) rt_log("vulkan: graphics pipeline %u, root signature %u, %u stages, %u attributes, topology %u", p->id, p->root, n_stages, ne, p->topo);
  return p;
}
static VPipeline *compute_pipeline(u64 ci) {
  VPipeline *p = pipeline_of(VOBJ(VPipeLayout, VO_PIPE_LAYOUT, M64(ci + VKO_VkComputePipelineCreateInfo_layout)), 1);
  Bytes r = {0};
  put_bytes(&r, 0, 16 + 56);
  AT(&r, 0, u32) = p->id; AT(&r, 4, u32) = p->root; AT(&r, 8, u32) = 1; AT(&r, 12, u32) = 0;
  u32 stages[4], n_stages = 0;
  put_stage(&r, 16, ci + VKO_VkComputePipelineCreateInfo_stage, stages, &n_stages);
  put_trailer(&r, 16 + GPU_PSO_TRAILER_COMPUTE, stages, n_stages);
  send_pso(&r);
  if (traced()) rt_log("vulkan: compute pipeline %u, root signature %u", p->id, p->root);
  return p;
}
IMP(vulkan_1, vkCreateGraphicsPipelines) { // (device, cache, count, infos, allocator, pipelines)
  for (u32 k = 0; k < (u32)ARG(2); k++) M64(ARG(5) + 8ull * k) = (uptr)graphics_pipeline(ARG(3) + (u64)VKS_VkGraphicsPipelineCreateInfo * k);
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkCreateComputePipelines) {
  for (u32 k = 0; k < (u32)ARG(2); k++) M64(ARG(5) + 8ull * k) = (uptr)compute_pipeline(ARG(3) + (u64)VKS_VkComputePipelineCreateInfo * k);
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyPipeline) { vfree(VOBJ(VPipeline, VO_PIPELINE, ARG(1))); }   // (its record stays: the back end keeps pipeline states)

// ---- render passes and framebuffers ----
// vkCreateRenderPass and vkCreateRenderPass2 (Vulkan 1.2, VK_KHR_create_renderpass2) read the same members from
// structures laid out differently: the offsets of each, as a row of this table
typedef struct {
  u32 n_att, att, n_sub, sub;                                     // the create info's
  u32 ad, ad_format, ad_samples, ad_load, ad_stencil_load;        // an attachment description's size and members
  u32 sd, sd_n_input, sd_inputs, sd_n_color, sd_colors, sd_resolves, sd_depth;  // a subpass description's
  u32 ar, ar_attachment;                                          // an attachment reference's
} RPLayout;
static const RPLayout rp_v1 = {
  VKO_VkRenderPassCreateInfo_attachmentCount, VKO_VkRenderPassCreateInfo_pAttachments, VKO_VkRenderPassCreateInfo_subpassCount, VKO_VkRenderPassCreateInfo_pSubpasses,
  VKS_VkAttachmentDescription, VKO_VkAttachmentDescription_format, VKO_VkAttachmentDescription_samples, VKO_VkAttachmentDescription_loadOp, VKO_VkAttachmentDescription_stencilLoadOp,
  VKS_VkSubpassDescription, VKO_VkSubpassDescription_inputAttachmentCount, VKO_VkSubpassDescription_pInputAttachments, VKO_VkSubpassDescription_colorAttachmentCount,
  VKO_VkSubpassDescription_pColorAttachments, VKO_VkSubpassDescription_pResolveAttachments, VKO_VkSubpassDescription_pDepthStencilAttachment,
  VKS_VkAttachmentReference, VKO_VkAttachmentReference_attachment};
static const RPLayout rp_v2 = {
  VKO_VkRenderPassCreateInfo2_attachmentCount, VKO_VkRenderPassCreateInfo2_pAttachments, VKO_VkRenderPassCreateInfo2_subpassCount, VKO_VkRenderPassCreateInfo2_pSubpasses,
  VKS_VkAttachmentDescription2, VKO_VkAttachmentDescription2_format, VKO_VkAttachmentDescription2_samples, VKO_VkAttachmentDescription2_loadOp, VKO_VkAttachmentDescription2_stencilLoadOp,
  VKS_VkSubpassDescription2, VKO_VkSubpassDescription2_inputAttachmentCount, VKO_VkSubpassDescription2_pInputAttachments, VKO_VkSubpassDescription2_colorAttachmentCount,
  VKO_VkSubpassDescription2_pColorAttachments, VKO_VkSubpassDescription2_pResolveAttachments, VKO_VkSubpassDescription2_pDepthStencilAttachment,
  VKS_VkAttachmentReference2, VKO_VkAttachmentReference2_attachment};
static VRenderPass *render_pass(u64 i, const RPLayout *L) {
  VRenderPass *rp = vnew(VO_RENDER_PASS, sizeof *rp);
  rp->n_att = M32(i + L->n_att); rp->n_sub = M32(i + L->n_sub);
  rp->att = calloc(rp->n_att + 1, sizeof *rp->att); rp->sub = calloc(rp->n_sub + 1, sizeof *rp->sub);
  for (u32 k = 0; k < rp->n_att; k++) {
    u64 a = M64(i + L->att) + (u64)L->ad * k; VAttach *t = &rp->att[k];
    t->vk = M32(a + L->ad_format); t->dxgi = vk_dxgi(t->vk, 0, 0); t->samples = M32(a + L->ad_samples);
    t->load = M32(a + L->ad_load); t->stencil_load = M32(a + L->ad_stencil_load); t->first = ~0u;
  }
  for (u32 s = 0; s < rp->n_sub; s++) {
    u64 d = M64(i + L->sub) + (u64)L->sd * s; VSubpass *v = &rp->sub[s];
    u64 colors = M64(d + L->sd_colors), resolves = M64(d + L->sd_resolves), depth = M64(d + L->sd_depth);
    v->n_color = M32(d + L->sd_n_color); if (v->n_color > 8) v->n_color = 8;
    for (u32 k = 0; k < v->n_color; k++) {
      v->color[k] = M32(colors + (u64)L->ar * k + L->ar_attachment);
      v->resolve[k] = resolves ? M32(resolves + (u64)L->ar * k + L->ar_attachment) : VK_ATTACHMENT_UNUSED;
    }
    v->depth = depth ? M32(depth + L->ar_attachment) : VK_ATTACHMENT_UNUSED;
    // (an attachment is cleared at the first subpass that uses it: as a target, a resolve target or an input)
    u64 inputs = M64(d + L->sd_inputs);
    u32 used[8 + 8 + 1 + 16], n = 0;
    for (u32 k = 0; k < v->n_color; k++) { used[n++] = v->color[k]; used[n++] = v->resolve[k]; }
    used[n++] = v->depth;
    for (u32 k = 0; k < M32(d + L->sd_n_input) && k < 16; k++) used[n++] = M32(inputs + (u64)L->ar * k + L->ar_attachment);
    for (u32 k = 0; k < n; k++) if (used[k] < rp->n_att && rp->att[used[k]].first == ~0u) rp->att[used[k]].first = s;
  }
  return rp;
}
IMP(vulkan_1, vkCreateRenderPass) { M64(ARG(3)) = (uptr)render_pass(ARG(1), &rp_v1); RES(VK_SUCCESS); } // (device, {flags, attachments, subpasses, dependencies}, allocator, &pass)
// Vulkan 1.2's: the same, with what its structures add not there: a subpass's view mask (multiview), a depth and
// stencil resolve (VkSubpassDescriptionDepthStencilResolve), each said once; an attachment reference's aspect mask
// (the aspects an input attachment reads: the runtime reads an input attachment's view whole)
IMP(vulkan_1, vkCreateRenderPass2) { // (device, {flags, attachments, subpasses, dependencies, correlated view masks}, allocator, &pass)
  u64 i = ARG(1);
  for (u32 s = 0; s < M32(i + VKO_VkRenderPassCreateInfo2_subpassCount); s++) {
    u64 d = M64(i + VKO_VkRenderPassCreateInfo2_pSubpasses) + (u64)VKS_VkSubpassDescription2 * s;
    if (M32(d + VKO_VkSubpassDescription2_viewMask)) vk_said_once("vkCreateRenderPass2: a subpass with a view mask (multiview): drawn once, to the first view");
    u64 r = chain(d, VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE);
    if (r && M64(r + VKO_VkSubpassDescriptionDepthStencilResolve_pDepthStencilResolveAttachment)) vk_said_once("vkCreateRenderPass2: a depth and stencil resolve: not done");
  }
  M64(ARG(3)) = (uptr)render_pass(i, &rp_v2); RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyRenderPass) { VRenderPass *rp = VOBJ(VRenderPass, VO_RENDER_PASS, ARG(1)); if (!rp) return; free(rp->att); free(rp->sub); vfree(rp); }
IMP(vulkan_1, vkGetRenderAreaGranularity) { M32(ARG(2)) = 1; M32(ARG(2) + 4) = 1; } // (device, pass, &extent)
IMP(vulkan_1, vkCreateFramebuffer) { // (device, {flags, pass, count, views, width, height, layers}, allocator, &framebuffer)
  u64 i = ARG(1);
  VFramebuffer *f = vnew(VO_FRAMEBUFFER, sizeof *f);
  f->n = M32(i + VKO_VkFramebufferCreateInfo_attachmentCount); f->width = M32(i + VKO_VkFramebufferCreateInfo_width);
  f->height = M32(i + VKO_VkFramebufferCreateInfo_height); f->layers = M32(i + VKO_VkFramebufferCreateInfo_layers);
  f->views = calloc(f->n + 1, sizeof *f->views);
  if (M32(i + VKO_VkFramebufferCreateInfo_flags) & VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT) rt_log("vulkan: an imageless framebuffer, which the device does not have");
  else for (u32 k = 0; k < f->n; k++) f->views[k] = VOBJ(VImageView, VO_IMAGE_VIEW, M64(M64(i + VKO_VkFramebufferCreateInfo_pAttachments) + 8ull * k));
  M64(ARG(3)) = (uptr)f; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyFramebuffer) { VFramebuffer *f = VOBJ(VFramebuffer, VO_FRAMEBUFFER, ARG(1)); if (!f) return; free(f->views); vfree(f); }

// ---- query pools: occlusion counts the queue resolves into the pool's buffer; timestamps the queue writes (the CPU's
// time in microseconds when the work before is done: GPU_L_MEM_WRITE's, as Direct3D 11's timestamps are the CPU's) ----
IMP(vulkan_1, vkCreateQueryPool) { // (device, {flags, type, count, statistics}, allocator, &pool)
  u64 i = ARG(1);
  VQueryPool *q = vnew(VO_QUERY_POOL, sizeof *q);
  q->type = M32(i + VKO_VkQueryPoolCreateInfo_queryType); q->count = M32(i + VKO_VkQueryPoolCreateInfo_queryCount);
  if (q->type != VK_QUERY_TYPE_OCCLUSION && q->type != VK_QUERY_TYPE_TIMESTAMP && q->type != VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR) rt_log("vulkan: queries of type %u, which the device does not have: never available", q->type);
  u64 bytes = 16ull * (q->count ? q->count : 1);
  void *w = aligned_alloc(256, (bytes + 255) & ~255ull); memset(w, 0, bytes); q->words = (uptr)w;
  if (q->type == VK_QUERY_TYPE_OCCLUSION) {
    q->id = vk_new_id(); u64 a = q->words, n = 8ull * q->count;
    u32 r[15] = {q->id, 0, 0, (u32)n, 0, 1, 1, 1, 1, 0, 1, (u32)a, (u32)a, (u32)(a >> 32), (u32)(a >> 32)};
    rt_gpu_rec_words(GPU_R_RESOURCE, r, 15);
  }
  M64(ARG(3)) = (uptr)q; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroyQueryPool) {
  VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(1)); if (!q) return;
  if (q->id) { u32 w = q->id; rt_gpu_rec_words(GPU_R_DESTROY, &w, 1); }
  free((void *)(uptr)q->words); vfree(q);
}
IMP(vulkan_1, vkResetQueryPool) { // (device, pool, first, count): from the host (Vulkan 1.2, VK_EXT_host_query_reset)
  VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(1)); u32 first = (u32)ARG(2), n = (u32)ARG(3);
  if (!q || first >= q->count) return; if (n > q->count - first) n = q->count - first;
  memset((void *)GP(q->words + 8ull * first), 0, 8ull * n); memset((void *)GP(q->words + 8ull * (q->count + first)), 0, 8ull * n);
}
typedef struct { VQueryPool *q; u32 first, n; } QueryWait;
static int query_there(VQueryPool *q, u32 k) { return q->type == VK_QUERY_TYPE_TIMESTAMP ? M64(q->words + 8ull * k) != 0 : M64(q->words + 8ull * (q->count + k)) != 0; }
static int queries_ready(void *a) { QueryWait *w = a; for (u32 k = w->first; k < w->first + w->n; k++) if (!query_there(w->q, k)) return 0; return 1; }
IMP(vulkan_1, vkGetQueryPoolResults) { // (device, pool, first, count, data size, data, stride, flags)
  VQueryPool *q = VOBJ(VQueryPool, VO_QUERY_POOL, ARG(1)); u32 first = (u32)ARG(2), n = (u32)ARG(3), flags = (u32)ARG(7); u64 data = ARG(5), stride = ARG(6);
  if (!q || first + n > q->count) { RES(VK_ERROR_DEVICE_LOST); return; }
  QueryWait w = {q, first, n};
  if (flags & VK_QUERY_RESULT_WAIT_BIT) wait_for(queries_ready, &w, 2000000000ull);   // (2 s: the work it waits for was submitted)
  s32 res = VK_SUCCESS;
  for (u32 k = 0; k < n; k++) {
    int there = query_there(q, first + k); u64 v = M64(q->words + 8ull * (first + k)), at = data + stride * k;
    if (!there) res = VK_NOT_READY;
    if (flags & VK_QUERY_RESULT_64_BIT) {
      if (there || (flags & VK_QUERY_RESULT_PARTIAL_BIT)) M64(at) = v;
      if (flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) M64(at + 8) = there;
    } else {
      if (there || (flags & VK_QUERY_RESULT_PARTIAL_BIT)) M32(at) = (u32)v;
      if (flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) M32(at + 4) = there;
    }
  }
  RES(res);
}
