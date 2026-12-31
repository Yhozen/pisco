// SPDX-License-Identifier: GPL-2.0-or-later
// vulkan-1.dll's window system integration (vulkan.h): VK_KHR_surface and VK_KHR_win32_surface (a surface is the
// app's window, rt/gdk/window.c), VK_KHR_get_surface_capabilities2, VK_KHR_swapchain, and VK_EXT_debug_utils.
// - The window's surface: its size is the window's client area (the window has no frame); one queue family presents.
//   Formats: B8G8R8A8 and R8G8B8A8, UNORM and SRGB, in sRGB's colour space. Present modes FIFO (shown at the next
//   60 Hz frame), MAILBOX and IMMEDIATE (no wait). 2 or 3 images.
// - A swap chain's images are textures made as vkCreateImage and vkBindImageMemory make them (vulkan.c), so every
//   command takes them as it takes an image of the app's.
// - vkAcquireNextImageKHR hands out the images in turn and never waits (rt_gpu_present keeps at most three frames in
//   flight; the next frame's writes to an image come after the present that reads it, on the one queue). Its semaphore is nothing (one queue, in order); its fence is signalled at once, as
//   the image is free at once: wgpu waits a second for it on Windows and ends the app when a slow pipeline holds the
//   queue longer, which a fence behind the queue's work was.
// - vkQueuePresentKHR is DXGI's Present (rt/windows/dxgi_swapchain.c rt_desktop_present): the image's texture
//   presented, then SW_EXIT_FRAMES, the page's input, the session's steps (SW_SESSION's shots), the frame's time.
//   Its semaphores are nothing: the present comes after the work submitted before it on the one ring.
// - VK_EXT_debug_utils: object names (logged with SW_TRACE), tags and labels are taken and dropped; a messenger is
//   never called (there are no layers to send messages; vkSubmitDebugUtilsMessageEXT's is logged with SW_TRACE).
#include "vulkan.h"

#define RES(v) RET((u64)(s64)(s32)(v))
void rt_window_size(u64 hwnd, u32 *w, u32 *h);   // rt/gdk/window.c: a window's client area (1920x1080 when unknown)

typedef struct { VHdr h; u64 hwnd; } VSurface;
#define MAX_IMAGES 3
typedef struct { VHdr h; VSurface *surface; u32 count, next, vk, width, height, interval, retired; VImage *images[MAX_IMAGES]; VMemory *memory; } VSwapchain;
static u64 frames;   // presented so far, by every swap chain: the frame's number for the ring and the session

// a list the app asks for in two calls (count, then the items): what fits, VK_INCOMPLETE if not all did
static s32 list(u64 pcount, u64 items, u32 have, u32 elem, void (*put)(u64 at, u32 i)) {
  if (!items) { M32(pcount) = have; return VK_SUCCESS; }
  u32 n = M32(pcount) < have ? M32(pcount) : have;
  for (u32 i = 0; i < n; i++) put(items + (u64)elem * i, i);
  M32(pcount) = n;
  return n < have ? VK_INCOMPLETE : VK_SUCCESS;
}

// ---- surfaces (VK_KHR_surface, VK_KHR_win32_surface) ----
IMP(vulkan_1, vkCreateWin32SurfaceKHR) { // (instance, {flags, hinstance, hwnd}, allocator, &surface)
  VSurface *s = vk_new(VO_SURFACE, sizeof *s); s->hwnd = M64(ARG(1) + VKO_VkWin32SurfaceCreateInfoKHR_hwnd);
  if (rt_trace) { u32 w, h; rt_window_size(s->hwnd, &w, &h); rt_log("vulkan: surface of window 0x%llx, %ux%u", (unsigned long long)s->hwnd, w, h); }
  M64(ARG(3)) = (uptr)s; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroySurfaceKHR) { vk_free(VOBJ(VSurface, VO_SURFACE, ARG(1))); } // (instance, surface, allocator)
IMP(vulkan_1, vkGetPhysicalDeviceWin32PresentationSupportKHR) { RET(ARG(1) == 0); } // (pd, family): a VkBool32
IMP(vulkan_1, vkGetPhysicalDeviceSurfaceSupportKHR) { // (pd, family, surface, &supported)
  M32(ARG(3)) = (u32)ARG(1) == 0; RES(VOBJ(VSurface, VO_SURFACE, ARG(2)) ? VK_SUCCESS : VK_ERROR_SURFACE_LOST_KHR);
}
static const u32 formats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB};
#define N_FORMATS (sizeof formats / sizeof formats[0])
static const u32 modes[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};
#define USAGE (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)
static void put_extent(u64 e, u32 w, u32 h) { M32(e + VKO_VkExtent2D_width) = w; M32(e + VKO_VkExtent2D_height) = h; }
static void put_capabilities(VSurface *s, u64 p) {
  u32 w, h; rt_window_size(s->hwnd, &w, &h);
  memset((void *)GP(p), 0, VKS_VkSurfaceCapabilitiesKHR);
  M32(p + VKO_VkSurfaceCapabilitiesKHR_minImageCount) = 2; M32(p + VKO_VkSurfaceCapabilitiesKHR_maxImageCount) = MAX_IMAGES;
  // the window's size; a swap chain of another size is shown as well (the canvas takes the frame's size)
  put_extent(p + VKO_VkSurfaceCapabilitiesKHR_currentExtent, w, h);
  put_extent(p + VKO_VkSurfaceCapabilitiesKHR_minImageExtent, 1, 1);
  put_extent(p + VKO_VkSurfaceCapabilitiesKHR_maxImageExtent, 8192, 8192);
  M32(p + VKO_VkSurfaceCapabilitiesKHR_maxImageArrayLayers) = 1;
  M32(p + VKO_VkSurfaceCapabilitiesKHR_supportedTransforms) = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  M32(p + VKO_VkSurfaceCapabilitiesKHR_currentTransform) = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  M32(p + VKO_VkSurfaceCapabilitiesKHR_supportedCompositeAlpha) = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  M32(p + VKO_VkSurfaceCapabilitiesKHR_supportedUsageFlags) = USAGE;
}
IMP(vulkan_1, vkGetPhysicalDeviceSurfaceCapabilitiesKHR) { // (pd, surface, &capabilities)
  VSurface *s = VOBJ(VSurface, VO_SURFACE, ARG(1)); if (!s) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  put_capabilities(s, ARG(2)); RES(VK_SUCCESS);
}
static void put_format(u64 at, u32 i) { M32(at + VKO_VkSurfaceFormatKHR_format) = formats[i]; M32(at + VKO_VkSurfaceFormatKHR_colorSpace) = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; }
static void put_format2(u64 at, u32 i) { put_format(at + VKO_VkSurfaceFormat2KHR_surfaceFormat, i); }
static void put_mode(u64 at, u32 i) { M32(at) = modes[i]; }
IMP(vulkan_1, vkGetPhysicalDeviceSurfaceFormatsKHR) { // (pd, surface, &count, formats)
  if (!VOBJ(VSurface, VO_SURFACE, ARG(1))) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  RES(list(ARG(2), ARG(3), N_FORMATS, VKS_VkSurfaceFormatKHR, put_format));
}
IMP(vulkan_1, vkGetPhysicalDeviceSurfacePresentModesKHR) { // (pd, surface, &count, modes)
  if (!VOBJ(VSurface, VO_SURFACE, ARG(1))) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  RES(list(ARG(2), ARG(3), sizeof modes / sizeof modes[0], 4, put_mode));
}
// VK_KHR_get_surface_capabilities2: the same, in structures with a chain (none of whose members this surface has)
IMP(vulkan_1, vkGetPhysicalDeviceSurfaceCapabilities2KHR) { // (pd, {surface}, &capabilities2)
  VSurface *s = VOBJ(VSurface, VO_SURFACE, M64(ARG(1) + VKO_VkPhysicalDeviceSurfaceInfo2KHR_surface)); if (!s) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  put_capabilities(s, ARG(2) + VKO_VkSurfaceCapabilities2KHR_surfaceCapabilities); RES(VK_SUCCESS);
}
IMP(vulkan_1, vkGetPhysicalDeviceSurfaceFormats2KHR) { // (pd, {surface}, &count, formats2)
  if (!VOBJ(VSurface, VO_SURFACE, M64(ARG(1) + VKO_VkPhysicalDeviceSurfaceInfo2KHR_surface))) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  RES(list(ARG(2), ARG(3), N_FORMATS, VKS_VkSurfaceFormat2KHR, put_format2));
}
// Vulkan 1.1's commands of VK_KHR_swapchain (device groups): one device, which presents what it draws itself
IMP(vulkan_1, vkGetPhysicalDevicePresentRectanglesKHR) { // (pd, surface, &count, rects): the whole window
  VSurface *s = VOBJ(VSurface, VO_SURFACE, ARG(1)); if (!s) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  if (!ARG(3)) { M32(ARG(2)) = 1; RES(VK_SUCCESS); return; }
  if (!M32(ARG(2))) { RES(VK_INCOMPLETE); return; }
  u32 w, h; rt_window_size(s->hwnd, &w, &h);
  memset((void *)GP(ARG(3)), 0, VKS_VkRect2D); put_extent(ARG(3) + VKO_VkRect2D_extent, w, h);
  M32(ARG(2)) = 1; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkGetDeviceGroupPresentCapabilitiesKHR) { // (device, &capabilities)
  u64 p = ARG(1);
  memset((void *)GP(p + VKO_VkDeviceGroupPresentCapabilitiesKHR_presentMask), 0, 4 * VK_MAX_DEVICE_GROUP_SIZE);
  M32(p + VKO_VkDeviceGroupPresentCapabilitiesKHR_presentMask) = 1;
  M32(p + VKO_VkDeviceGroupPresentCapabilitiesKHR_modes) = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR;
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkGetDeviceGroupSurfacePresentModesKHR) { M32(ARG(2)) = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR; RES(VK_SUCCESS); } // (device, surface, &modes)

// ---- swap chains (VK_KHR_swapchain) ----
static int known_format(u32 vk) { for (unsigned i = 0; i < N_FORMATS; i++) if (formats[i] == vk) return 1; return 0; }
static void images_free(VSwapchain *s) {
  for (u32 i = 0; i < s->count; i++) {
    VImage *im = s->images[i]; if (!im) continue;
    if (im->id) { u32 w = im->id; rt_gpu_rec_words(GPU_R_DESTROY, &w, 1); }
    vk_free(im); s->images[i] = 0;
  }
  vk_free(s->memory); s->memory = 0;
}
IMP(vulkan_1, vkCreateSwapchainKHR) { // (device, info, allocator, &swap chain)
  u64 i = ARG(1), e = i + VKO_VkSwapchainCreateInfoKHR_imageExtent;
  VSurface *surface = VOBJ(VSurface, VO_SURFACE, M64(i + VKO_VkSwapchainCreateInfoKHR_surface));
  u32 vk = M32(i + VKO_VkSwapchainCreateInfoKHR_imageFormat), w = M32(e + VKO_VkExtent2D_width), h = M32(e + VKO_VkExtent2D_height);
  u32 n = M32(i + VKO_VkSwapchainCreateInfoKHR_minImageCount), mode = M32(i + VKO_VkSwapchainCreateInfoKHR_presentMode);
  M64(ARG(3)) = 0;
  if (!surface) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  if (!known_format(vk) || !w || !h || w > 8192 || h > 8192) { rt_log("vulkan: a swap chain of format %u, %ux%u, which the surface does not have", vk, w, h); RES(VK_ERROR_INITIALIZATION_FAILED); return; }
  VSwapchain *old = VOBJ(VSwapchain, VO_SWAPCHAIN, M64(i + VKO_VkSwapchainCreateInfoKHR_oldSwapchain));
  if (old) old->retired = 1;   // its images stay until it is destroyed; acquiring from it is out of date
  VSwapchain *s = vk_new(VO_SWAPCHAIN, sizeof *s);
  s->surface = surface; s->vk = vk; s->width = w; s->height = h;
  s->count = n < 2 ? 2 : n > MAX_IMAGES ? MAX_IMAGES : n;
  s->interval = mode == VK_PRESENT_MODE_FIFO_KHR || mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR ? 1 : 0;
  s->memory = vk_new(VO_MEMORY, sizeof(VMemory));   // the images' (their texels are the GPU's: it has no bytes)
  for (u32 k = 0; k < s->count; k++) {
    VImage *im = vk_new(VO_IMAGE, sizeof *im);
    im->type = VK_IMAGE_TYPE_2D; im->vk = vk; im->dxgi = vk_dxgi(vk, 0, 0); im->width = w; im->height = h; im->depth = 1;
    im->layers = 1; im->mips = 1; im->samples = 1; im->tiling = VK_IMAGE_TILING_OPTIMAL;
    im->usage = M32(i + VKO_VkSwapchainCreateInfoKHR_imageUsage) | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;   // (a render target: presented and shot as one)
    vk_bind_image(im, s->memory);
    s->images[k] = im;
  }
  rt_log("vulkan: swap chain %ux%u format %u, %u images, present mode %u", w, h, vk, s->count, mode);
  M64(ARG(3)) = (uptr)s; RES(VK_SUCCESS);
}
IMP(vulkan_1, vkDestroySwapchainKHR) { // (device, swap chain, allocator)
  VSwapchain *s = VOBJ(VSwapchain, VO_SWAPCHAIN, ARG(1)); if (!s) return;
  images_free(s); vk_free(s);
}
IMP(vulkan_1, vkGetSwapchainImagesKHR) { // (device, swap chain, &count, images)
  VSwapchain *s = VOBJ(VSwapchain, VO_SWAPCHAIN, ARG(1)); if (!s) { RES(VK_ERROR_SURFACE_LOST_KHR); return; }
  u64 pcount = ARG(2), out = ARG(3);
  if (!out) { M32(pcount) = s->count; RES(VK_SUCCESS); return; }
  u32 n = M32(pcount) < s->count ? M32(pcount) : s->count;
  for (u32 k = 0; k < n; k++) M64(out + 8ull * k) = (uptr)s->images[k];
  M32(pcount) = n; RES(n < s->count ? VK_INCOMPLETE : VK_SUCCESS);
}
// the next image, in turn: it is free at once (the back end has shown or will show the ones presented before it, in
// order), so the fence is signalled at once.
static s32 acquire(u64 swapchain, u64 semaphore, u64 fence, u64 index) {
  VSwapchain *s = VOBJ(VSwapchain, VO_SWAPCHAIN, swapchain); (void)semaphore;
  if (!s) return VK_ERROR_SURFACE_LOST_KHR;
  if (s->retired) return VK_ERROR_OUT_OF_DATE_KHR;
  M32(index) = s->next; s->next = (s->next + 1) % s->count;
  VSync *f = VOBJ(VSync, VO_FENCE, fence);
  if (f) vk_signal_now(f);
  return VK_SUCCESS;
}
IMP(vulkan_1, vkAcquireNextImageKHR) { RES(acquire(ARG(1), ARG(3), ARG(4), ARG(5))); } // (device, swap chain, timeout, semaphore, fence, &index)
IMP(vulkan_1, vkAcquireNextImage2KHR) { // (device, {swap chain, timeout, semaphore, fence, device mask}, &index)
  u64 i = ARG(1);
  RES(acquire(M64(i + VKO_VkAcquireNextImageInfoKHR_swapchain), M64(i + VKO_VkAcquireNextImageInfoKHR_semaphore), M64(i + VKO_VkAcquireNextImageInfoKHR_fence), ARG(2)));
}
IMP(vulkan_1, vkQueuePresentKHR) { // (queue, {wait semaphores, swap chains, image indices, results})
  VQueue *q = VOBJ(VQueue, VO_QUEUE, ARG(0)); u64 i = ARG(1);
  if (!q) { RES(VK_ERROR_DEVICE_LOST); return; }
  u32 n = M32(i + VKO_VkPresentInfoKHR_swapchainCount);
  u64 chains = M64(i + VKO_VkPresentInfoKHR_pSwapchains), indices = M64(i + VKO_VkPresentInfoKHR_pImageIndices), results = M64(i + VKO_VkPresentInfoKHR_pResults);
  s32 r = VK_SUCCESS;
  for (u32 k = 0; k < n; k++) {
    VSwapchain *s = VOBJ(VSwapchain, VO_SWAPCHAIN, M64(chains + 8ull * k)); u32 at = M32(indices + 4ull * k); s32 e = VK_SUCCESS;
    if (!s || at >= s->count) e = VK_ERROR_SURFACE_LOST_KHR;
    else rt_desktop_present(s->images[at]->id, ++frames, s->interval);   // (two swap chains at once: two frames)
    if (results) M32(results + 4ull * k) = (u32)e;
    if (e && r == VK_SUCCESS) r = e;
  }
  RES(r);
}

// ---- VK_EXT_debug_utils ----
// A messenger is a handle and nothing more: there are no layers, so nothing sends messages
IMP(vulkan_1, vkCreateDebugUtilsMessengerEXT) { M64(ARG(3)) = (uptr)vk_new(VO_MESSENGER, sizeof(VHdr)); RES(VK_SUCCESS); } // (instance, info, allocator, &messenger)
IMP(vulkan_1, vkDestroyDebugUtilsMessengerEXT) { vk_free(VOBJ(VHdr, VO_MESSENGER, ARG(1))); }                           // (instance, messenger, allocator)
IMP(vulkan_1, vkSubmitDebugUtilsMessageEXT) { // (instance, severity, types, callback data): logged when tracing
  u64 text = M64(ARG(3) + VKO_VkDebugUtilsMessengerCallbackDataEXT_pMessage);
  if (rt_trace) rt_log("vulkan: the app's debug message (severity 0x%x): %s", (u32)ARG(1), text ? GSTR(text) : "");
}
IMP(vulkan_1, vkSetDebugUtilsObjectNameEXT) { // (device, {object type, handle, name})
  u64 i = ARG(1), name = M64(i + VKO_VkDebugUtilsObjectNameInfoEXT_pObjectName);
  if (rt_trace) rt_log("vulkan: object 0x%llx (type %u) is %s", (unsigned long long)M64(i + VKO_VkDebugUtilsObjectNameInfoEXT_objectHandle), M32(i + VKO_VkDebugUtilsObjectNameInfoEXT_objectType), name ? GSTR(name) : "(no name)");
  RES(VK_SUCCESS);
}
IMP(vulkan_1, vkSetDebugUtilsObjectTagEXT) { RES(VK_SUCCESS); }
IMP(vulkan_1, vkQueueBeginDebugUtilsLabelEXT) {}
IMP(vulkan_1, vkQueueEndDebugUtilsLabelEXT) {}
IMP(vulkan_1, vkQueueInsertDebugUtilsLabelEXT) {}
IMP(vulkan_1, vkCmdBeginDebugUtilsLabelEXT) {}
IMP(vulkan_1, vkCmdEndDebugUtilsLabelEXT) {}
IMP(vulkan_1, vkCmdInsertDebugUtilsLabelEXT) {}
