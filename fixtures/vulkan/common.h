// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/vulkan: what the four Vulkan programs share. The same C is built as a Windows exe (to run under PISCO) and
// for this machine against its Vulkan loader (the oracle, build.sh), so everything here is portable C; what only
// Windows has (a window, VK_KHR_win32_surface, a swap chain) is under _WIN32, and what macOS's loader needs for
// MoltenVK (VK_KHR_portability_enumeration, VK_KHR_portability_subset) under __APPLE__.
// Everything compared is drawn offscreen and read back (vkCmdCopyImageToBuffer into host-visible memory); a
// program with a window copies its picture into the swap chain's image as well, for a frame to be seen and shot.
// Every line printed starts with "<prog>: " (the device's name goes to stderr, as "[<prog>] device ..."). What is
// printed is chosen to be the same on every conforming implementation: exact colours (k/255), integers, buffer
// contents, fence states; never a device's name or limits.
// Command line: --frames N (frames drawn, default 10), --save (the picture as <prog>.png beside the program),
// --offscreen (Windows: no window, no swap chain).
#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <vulkan/vulkan.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 320
#define H 240

static const char *prog;   // the program's name, the start of every line
static void check(VkResult r, const char *what) {
  if (r != VK_SUCCESS) { printf("%s: %s failed: %d\n", prog, what, (int)r); fflush(stdout); exit(1); }
}
static void stop(const char *what) { printf("%s: %s\n", prog, what); fflush(stdout); exit(1); }

static int frames_arg(int argc, char **argv, int def) { for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], "--frames")) return atoi(argv[i + 1]); return def; }
static int flag_arg(int argc, char **argv, const char *f) { for (int i = 1; i < argc; i++) if (!strcmp(argv[i], f)) return 1; return 0; }

typedef struct {
  VkInstance inst; VkPhysicalDevice pd; VkDevice dev; VkQueue q; uint32_t family; VkCommandPool pool;
  VkPhysicalDeviceMemoryProperties mem;
  int v11;   // the loader and the device have Vulkan 1.1
  int rp2;   // the device has VK_KHR_create_renderpass2, enabled
  int rays;  // ray queries and what they need, enabled (only a program that defines FIXTURE_RAYS asks)
  int windowed;
#ifdef _WIN32
  HWND hwnd; VkSurfaceKHR surface;
#endif
} Vk;
static Vk vk;

#ifdef _WIN32
static LRESULT CALLBACK window_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcA(w, m, wp, lp);
}
static HWND make_window(const char *title) {
  WNDCLASSA wc = {0}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleA(0); wc.lpszClassName = "vulkanfixture"; wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
  RegisterClassA(&wc);
  RECT r = {0, 0, W, H}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
  HWND h = CreateWindowExA(0, "vulkanfixture", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, r.right - r.left, r.bottom - r.top, 0, 0, wc.hInstance, 0);
  if (!h) stop("CreateWindowExA failed");
  return h;
}
static void pump(void) { MSG m; while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }
#else
static void pump(void) {}
#endif

static int has_extension(const VkExtensionProperties *e, uint32_t n, const char *name) {
  for (uint32_t i = 0; i < n; i++) if (!strcmp(e[i].extensionName, name)) return 1;
  return 0;
}

#ifdef FIXTURE_RAYS
static const char *const ray_extensions[] = {"VK_KHR_ray_query", "VK_KHR_acceleration_structure", "VK_KHR_buffer_device_address", "VK_KHR_deferred_host_operations", "VK_EXT_descriptor_indexing", "VK_KHR_spirv_1_4", "VK_KHR_shader_float_controls", "VK_KHR_push_descriptor"};
#define N_RAY_EXTENSIONS 8
static int has_rays(VkPhysicalDevice pd) {
  uint32_t n = 0, got = 0; vkEnumerateDeviceExtensionProperties(pd, 0, &n, 0); VkExtensionProperties *e = calloc(n + 1, sizeof *e); vkEnumerateDeviceExtensionProperties(pd, 0, &n, e);
  for (int i = 0; i < N_RAY_EXTENSIONS; i++) got += has_extension(e, n, ray_extensions[i]);
  free(e); return got == N_RAY_EXTENSIONS;
}
#endif

// the instance (Vulkan 1.1 when the loader has it), the first physical device, a queue of the first family that
// does graphics and compute, a command pool; with `window` (Windows only) a window and its surface too
static void vk_init(const char *name, int window) {
  prog = name;
  uint32_t version = VK_API_VERSION_1_0;
  PFN_vkEnumerateInstanceVersion enum_version = (PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(0, "vkEnumerateInstanceVersion");
  if (enum_version) check(enum_version(&version), "vkEnumerateInstanceVersion");
  vk.v11 = version >= VK_API_VERSION_1_1;
  const char *iext[4]; uint32_t ni = 0;
  VkInstanceCreateInfo ic = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
#ifdef __APPLE__
  iext[ni++] = "VK_KHR_portability_enumeration"; ic.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif
#ifdef _WIN32
  vk.windowed = window;
  if (window) { iext[ni++] = VK_KHR_SURFACE_EXTENSION_NAME; iext[ni++] = VK_KHR_WIN32_SURFACE_EXTENSION_NAME; vk.hwnd = make_window(name); }
#else
  (void)window;
#endif
  VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, 0, name, 1, "pisco-fixtures", 1, vk.v11 ? VK_API_VERSION_1_1 : VK_API_VERSION_1_0};
  ic.pApplicationInfo = &ai; ic.enabledExtensionCount = ni; ic.ppEnabledExtensionNames = iext;
  check(vkCreateInstance(&ic, 0, &vk.inst), "vkCreateInstance");
  uint32_t n = 0; check(vkEnumeratePhysicalDevices(vk.inst, &n, 0), "vkEnumeratePhysicalDevices");
  if (!n) stop("no physical device");
  VkPhysicalDevice pds[8]; if (n > 8) n = 8;
  VkResult r = vkEnumeratePhysicalDevices(vk.inst, &n, pds); if (r != VK_INCOMPLETE) check(r, "vkEnumeratePhysicalDevices");
  vk.pd = pds[0];
#ifdef FIXTURE_RAYS
  for (uint32_t i = n; i--;) if (has_rays(pds[i])) { vk.pd = pds[i]; vk.rays = vk.v11; }   // (the first that has ray queries)
#endif
  VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(vk.pd, &pp);
  fprintf(stderr, "[%s] device %s, Vulkan %u.%u\n", name, pp.deviceName, VK_API_VERSION_MAJOR(pp.apiVersion), VK_API_VERSION_MINOR(pp.apiVersion));
  if (pp.apiVersion < VK_API_VERSION_1_1) vk.v11 = 0;
  vkGetPhysicalDeviceMemoryProperties(vk.pd, &vk.mem);
#ifdef _WIN32
  if (window) {
    VkWin32SurfaceCreateInfoKHR sc = {VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR, 0, 0, GetModuleHandleA(0), vk.hwnd};
    check(vkCreateWin32SurfaceKHR(vk.inst, &sc, 0, &vk.surface), "vkCreateWin32SurfaceKHR");
  }
#endif
  uint32_t nf = 0; vkGetPhysicalDeviceQueueFamilyProperties(vk.pd, &nf, 0);
  VkQueueFamilyProperties qf[16]; if (nf > 16) nf = 16; vkGetPhysicalDeviceQueueFamilyProperties(vk.pd, &nf, qf);
  for (vk.family = 0; vk.family < nf; vk.family++) {
    if ((qf[vk.family].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) != (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) continue;
#ifdef _WIN32
    if (window) { VkBool32 ok = 0; check(vkGetPhysicalDeviceSurfaceSupportKHR(vk.pd, vk.family, vk.surface, &ok), "vkGetPhysicalDeviceSurfaceSupportKHR"); if (!ok) continue; }
#endif
    break;
  }
  if (vk.family == nf) stop("no queue family with graphics and compute");
  uint32_t ne = 0; check(vkEnumerateDeviceExtensionProperties(vk.pd, 0, &ne, 0), "vkEnumerateDeviceExtensionProperties");
  VkExtensionProperties *de = calloc(ne + 1, sizeof *de);
  r = vkEnumerateDeviceExtensionProperties(vk.pd, 0, &ne, de); if (r != VK_INCOMPLETE) check(r, "vkEnumerateDeviceExtensionProperties");
  const char *dext[12]; uint32_t nd = 0; void *features = 0;
  if (has_extension(de, ne, "VK_KHR_portability_subset")) dext[nd++] = "VK_KHR_portability_subset";
  if (vk.windowed) dext[nd++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
  if ((vk.rp2 = vk.v11 && has_extension(de, ne, VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME))) dext[nd++] = VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME;
  free(de);
#ifdef FIXTURE_RAYS
  VkPhysicalDeviceBufferDeviceAddressFeatures fa = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES}; VkPhysicalDeviceRayQueryFeaturesKHR fq = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, &fa}; VkPhysicalDeviceAccelerationStructureFeaturesKHR fs = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &fq};
  if (vk.rays) {
    VkPhysicalDeviceFeatures2 f2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &fs}; vkGetPhysicalDeviceFeatures2(vk.pd, &f2);
    if (!fs.accelerationStructure || !fq.rayQuery || !fa.bufferDeviceAddress) stop("the device lists the ray query extensions without their features");
    fs.accelerationStructureCaptureReplay = fs.accelerationStructureIndirectBuild = fs.accelerationStructureHostCommands = fs.descriptorBindingAccelerationStructureUpdateAfterBind = 0; fa.bufferDeviceAddressCaptureReplay = fa.bufferDeviceAddressMultiDevice = 0;
    features = &fs; for (int i = 0; i < N_RAY_EXTENSIONS; i++) dext[nd++] = ray_extensions[i];
  }
#endif
  float priority = 1;
  VkDeviceQueueCreateInfo qc = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, vk.family, 1, &priority};
  VkDeviceCreateInfo dc = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, features, 0, 1, &qc, 0, 0, nd, dext, 0};
  check(vkCreateDevice(vk.pd, &dc, 0, &vk.dev), "vkCreateDevice");
  vkGetDeviceQueue(vk.dev, vk.family, 0, &vk.q);
  VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, vk.family};
  check(vkCreateCommandPool(vk.dev, &pc, 0, &vk.pool), "vkCreateCommandPool");
}

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
  for (uint32_t t = 0; t < vk.mem.memoryTypeCount; t++)
    if ((bits >> t & 1) && (vk.mem.memoryTypes[t].propertyFlags & want) == want) return t;
  stop("no memory type"); return 0;
}

typedef struct { VkBuffer buf; VkDeviceMemory mem; unsigned char *map; VkDeviceSize size; } Buf;
// a buffer in memory of its own: with `host`, host-visible and coherent, and mapped
static Buf make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, int host) {
  Buf b = {0}; b.size = size;
  VkBufferCreateInfo bc = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, size, usage, VK_SHARING_MODE_EXCLUSIVE, 0, 0};
  check(vkCreateBuffer(vk.dev, &bc, 0, &b.buf), "vkCreateBuffer");
  VkMemoryRequirements mr; vkGetBufferMemoryRequirements(vk.dev, b.buf, &mr);
  VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size,
    memory_type(mr.memoryTypeBits, host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
  VkMemoryAllocateFlagsInfo mf = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, 0, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0}; if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ma.pNext = &mf;
  check(vkAllocateMemory(vk.dev, &ma, 0, &b.mem), "vkAllocateMemory");
  check(vkBindBufferMemory(vk.dev, b.buf, b.mem, 0), "vkBindBufferMemory");
  if (host) check(vkMapMemory(vk.dev, b.mem, 0, VK_WHOLE_SIZE, 0, (void **)&b.map), "vkMapMemory");
  return b;
}

typedef struct { VkImage img; VkDeviceMemory mem; VkImageView view; uint32_t w, h, levels; } Img;
// a 2D image in device-local memory, with a view of all its levels when it is sampled or drawn to
static Img make_image(uint32_t w, uint32_t h, uint32_t levels, VkFormat format, VkImageUsageFlags usage) {
  Img m = {0}; m.w = w; m.h = h; m.levels = levels;
  VkImageCreateInfo ic = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, VK_IMAGE_TYPE_2D, format, {w, h, 1}, levels, 1, VK_SAMPLE_COUNT_1_BIT,
    VK_IMAGE_TILING_OPTIMAL, usage, VK_SHARING_MODE_EXCLUSIVE, 0, 0, VK_IMAGE_LAYOUT_UNDEFINED};
  check(vkCreateImage(vk.dev, &ic, 0, &m.img), "vkCreateImage");
  VkMemoryRequirements mr; vkGetImageMemoryRequirements(vk.dev, m.img, &mr);
  VkMemoryAllocateInfo ma = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, mr.size, memory_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
  check(vkAllocateMemory(vk.dev, &ma, 0, &m.mem), "vkAllocateMemory (image)");
  check(vkBindImageMemory(vk.dev, m.img, m.mem, 0), "vkBindImageMemory");
  if (usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
    VkImageViewCreateInfo vc = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, m.img, VK_IMAGE_VIEW_TYPE_2D, format, {0, 0, 0, 0},
      {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
    check(vkCreateImageView(vk.dev, &vc, 0, &m.view), "vkCreateImageView");
  }
  return m;
}

static void image_barrier(VkCommandBuffer cb, VkImage img, uint32_t levels, VkImageLayout from, VkImageLayout to,
                          VkAccessFlags src_access, VkAccessFlags dst_access, VkPipelineStageFlags src, VkPipelineStageFlags dst) {
  VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, src_access, dst_access, from, to, VK_QUEUE_FAMILY_IGNORED,
    VK_QUEUE_FAMILY_IGNORED, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
  vkCmdPipelineBarrier(cb, src, dst, 0, 0, 0, 0, 0, 1, &b);
}
static void memory_barrier(VkCommandBuffer cb, VkAccessFlags src_access, VkAccessFlags dst_access, VkPipelineStageFlags src, VkPipelineStageFlags dst) {
  VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, src_access, dst_access};
  vkCmdPipelineBarrier(cb, src, dst, 0, 1, &b, 0, 0, 0, 0);
}

static VkCommandBuffer cmd_alloc(void) {
  VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, vk.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
  VkCommandBuffer cb; check(vkAllocateCommandBuffers(vk.dev, &ca, &cb), "vkAllocateCommandBuffers");
  return cb;
}
static void cmd_begin(VkCommandBuffer cb, VkCommandBufferUsageFlags flags) {
  VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, 0, flags, 0};
  check(vkBeginCommandBuffer(cb, &bi), "vkBeginCommandBuffer");
}
static VkCommandBuffer cmd_once(void) { VkCommandBuffer cb = cmd_alloc(); cmd_begin(cb, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT); return cb; }
static VkFence make_fence(int signaled) {
  VkFenceCreateInfo fc = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, 0, signaled ? VK_FENCE_CREATE_SIGNALED_BIT : 0};
  VkFence f; check(vkCreateFence(vk.dev, &fc, 0, &f), "vkCreateFence");
  return f;
}
// ends the command buffer, submits it alone with a fence, waits for the fence, frees both
static void cmd_run(VkCommandBuffer cb) {
  check(vkEndCommandBuffer(cb), "vkEndCommandBuffer");
  VkFence f = make_fence(0);
  VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb, 0, 0};
  check(vkQueueSubmit(vk.q, 1, &si, f), "vkQueueSubmit");
  check(vkWaitForFences(vk.dev, 1, &f, VK_TRUE, UINT64_MAX), "vkWaitForFences");
  vkDestroyFence(vk.dev, f, 0);
  vkFreeCommandBuffers(vk.dev, vk.pool, 1, &cb);
}

static VkShaderModule make_shader(const uint32_t *code, size_t bytes) {
  VkShaderModuleCreateInfo sc = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, bytes, code};
  VkShaderModule m; check(vkCreateShaderModule(vk.dev, &sc, 0, &m), "vkCreateShaderModule");
  return m;
}

static unsigned fnv1a(const unsigned char *p, size_t n, unsigned h) { for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u; return h; }

static void png_chunk(FILE *f, const char *type, const unsigned char *data, unsigned n) {
  unsigned char be[4] = {n >> 24, n >> 16, n >> 8, n}; fwrite(be, 1, 4, f); fwrite(type, 1, 4, f); if (n) fwrite(data, 1, n, f);
  unsigned crc = 0xFFFFFFFFu;
  for (unsigned i = 0; i < 4 + n; i++) { crc ^= i < 4 ? (unsigned char)type[i] : data[i - 4]; for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1)); }
  crc = ~crc; unsigned char c[4] = {crc >> 24, crc >> 16, crc >> 8, crc}; fwrite(c, 1, 4, f);
}
// tightly packed RGBA8 rows as an 8-bit RGB PNG, its rows in stored (uncompressed) deflate blocks
static void write_png(const char *path, const unsigned char *p, unsigned w, unsigned h) {
  unsigned row = 1 + 3 * w, raw = row * h;
  unsigned char *z = malloc(raw), *zl = malloc(raw + raw / 65535 * 5 + 16), *at = zl;
  for (unsigned y = 0; y < h; y++) { z[y * row] = 0; for (unsigned x = 0; x < w; x++) memcpy(z + y * row + 1 + 3 * x, p + 4 * (y * w + x), 3); }
  *at++ = 0x78; *at++ = 1;
  for (unsigned off = 0; off < raw;) {
    unsigned n = raw - off > 65535 ? 65535 : raw - off;
    *at++ = off + n == raw; *at++ = n & 255; *at++ = n >> 8; *at++ = ~n & 255; *at++ = (~n >> 8) & 255;
    memcpy(at, z + off, n); at += n; off += n;
  }
  unsigned a = 1, b = 0; for (unsigned i = 0; i < raw; i++) { a = (a + z[i]) % 65521; b = (b + a) % 65521; }
  unsigned adler = b << 16 | a; *at++ = adler >> 24; *at++ = adler >> 16; *at++ = adler >> 8; *at++ = adler;
  FILE *f = fopen(path, "wb");
  if (f) {
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    unsigned char ihdr[13] = {w >> 24, w >> 16, w >> 8, w, h >> 24, h >> 16, h >> 8, h, 8, 2, 0, 0, 0};
    png_chunk(f, "IHDR", ihdr, 13); png_chunk(f, "IDAT", zl, (unsigned)(at - zl)); png_chunk(f, "IEND", 0, 0);
    fclose(f);
  }
  free(z); free(zl);
}

// one level of an RGBA8 image, in TRANSFER_SRC_OPTIMAL layout, copied into host memory: w*h*4 bytes, tightly
// packed (the caller frees them)
static unsigned char *read_image(const Img *m, uint32_t level) {
  uint32_t w = m->w >> level, h = m->h >> level;
  Buf b = make_buffer((VkDeviceSize)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 1);
  VkCommandBuffer cb = cmd_once();
  VkBufferImageCopy r = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1}, {0, 0, 0}, {w, h, 1}};
  vkCmdCopyImageToBuffer(cb, m->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b.buf, 1, &r);
  memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT);
  cmd_run(cb);
  unsigned char *p = malloc((size_t)w * h * 4); memcpy(p, b.map, (size_t)w * h * 4);
  vkDestroyBuffer(vk.dev, b.buf, 0); vkFreeMemory(vk.dev, b.mem, 0);
  return p;
}
static void print_pixel(const unsigned char *p, unsigned w, unsigned x, unsigned y) {
  const unsigned char *q = p + 4 * (y * w + x); printf(" (%u,%u)=%u,%u,%u,%u", x, y, q[0], q[1], q[2], q[3]);
}
// "<prog>: <what>WxH checksum X" (FNV-1a over the RGBA rows) and five pixels, as fixtures/d3d11 prints its frames
static void print_picture(const char *what, const unsigned char *p, unsigned w, unsigned h) {
  printf("%s: %s%ux%u checksum %08x", prog, what, w, h, fnv1a(p, (size_t)w * h * 4, 2166136261u));
  const unsigned at[5][2] = {{w / 2, h / 2}, {2, 2}, {w - 3, 2}, {2, h - 3}, {w / 4, h / 3}};
  for (int i = 0; i < 5; i++) print_pixel(p, w, at[i][0], at[i][1]);
  printf("\n"); fflush(stdout);
}

#ifdef _WIN32
// the swap chain: each frame, the picture (an RGBA8 image of W x H in TRANSFER_SRC_OPTIMAL) copied into the image
// acquired (blitted when the swap chain's format or size is another), then presented
static struct { VkSwapchainKHR sc; VkImage img[8]; VkSemaphore done[8]; uint32_t n; VkFormat format; VkExtent2D extent;
                VkSemaphore acquired; VkFence fence; VkCommandBuffer cb; } swap;
static void present_init(void) {
  VkSurfaceCapabilitiesKHR caps; check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.pd, vk.surface, &caps), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
  uint32_t nf = 0; check(vkGetPhysicalDeviceSurfaceFormatsKHR(vk.pd, vk.surface, &nf, 0), "vkGetPhysicalDeviceSurfaceFormatsKHR");
  VkSurfaceFormatKHR fs[32]; if (nf > 32) nf = 32;
  VkResult r = vkGetPhysicalDeviceSurfaceFormatsKHR(vk.pd, vk.surface, &nf, fs); if (r != VK_INCOMPLETE) check(r, "vkGetPhysicalDeviceSurfaceFormatsKHR");
  if (!nf) stop("the surface has no format");
  VkSurfaceFormatKHR f = fs[0];
  for (uint32_t i = 0; i < nf; i++) if (fs[i].format == VK_FORMAT_R8G8B8A8_UNORM || fs[i].format == VK_FORMAT_B8G8R8A8_UNORM) { f = fs[i]; if (f.format == VK_FORMAT_R8G8B8A8_UNORM) break; }
  swap.format = f.format;
  swap.extent = caps.currentExtent.width == 0xFFFFFFFFu ? (VkExtent2D){W, H} : caps.currentExtent;
  uint32_t count = caps.minImageCount < 2 ? 2 : caps.minImageCount; if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;
  if (count > 8) stop("the surface wants more than 8 images");
  if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) stop("the surface's images cannot be copied to");
  VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  for (uint32_t b = 1; !(caps.supportedCompositeAlpha & alpha) && b; b <<= 1) if (caps.supportedCompositeAlpha & b) alpha = (VkCompositeAlphaFlagBitsKHR)b;
  VkSwapchainCreateInfoKHR sc = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, 0, 0, vk.surface, count, f.format, f.colorSpace, swap.extent, 1,
    VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, 0, caps.currentTransform, alpha,
    VK_PRESENT_MODE_FIFO_KHR, VK_TRUE, VK_NULL_HANDLE};
  check(vkCreateSwapchainKHR(vk.dev, &sc, 0, &swap.sc), "vkCreateSwapchainKHR");
  swap.n = 8; check(vkGetSwapchainImagesKHR(vk.dev, swap.sc, &swap.n, swap.img), "vkGetSwapchainImagesKHR");   /* VK_INCOMPLETE: more than 8 */
  VkSemaphoreCreateInfo si = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  check(vkCreateSemaphore(vk.dev, &si, 0, &swap.acquired), "vkCreateSemaphore");
  for (uint32_t i = 0; i < swap.n; i++) check(vkCreateSemaphore(vk.dev, &si, 0, &swap.done[i]), "vkCreateSemaphore");
  swap.fence = make_fence(1); swap.cb = cmd_alloc();
}
static void present(const Img *pic) {
  check(vkWaitForFences(vk.dev, 1, &swap.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences (present)");
  check(vkResetFences(vk.dev, 1, &swap.fence), "vkResetFences (present)");
  uint32_t i; VkResult r = vkAcquireNextImageKHR(vk.dev, swap.sc, UINT64_MAX, swap.acquired, VK_NULL_HANDLE, &i);
  if (r != VK_SUBOPTIMAL_KHR) check(r, "vkAcquireNextImageKHR");
  check(vkResetCommandBuffer(swap.cb, 0), "vkResetCommandBuffer");
  cmd_begin(swap.cb, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
  image_barrier(swap.cb, swap.img[i], 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  if (swap.format == VK_FORMAT_R8G8B8A8_UNORM && swap.extent.width == W && swap.extent.height == H) {
    VkImageCopy c = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {W, H, 1}};
    vkCmdCopyImage(swap.cb, pic->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, swap.img[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
  } else {
    VkImageBlit b = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {W, H, 1}}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      {{0, 0, 0}, {(int32_t)swap.extent.width, (int32_t)swap.extent.height, 1}}};
    vkCmdBlitImage(swap.cb, pic->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, swap.img[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_NEAREST);
  }
  image_barrier(swap.cb, swap.img[i], 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
  check(vkEndCommandBuffer(swap.cb), "vkEndCommandBuffer (present)");
  VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 1, &swap.acquired, &stage, 1, &swap.cb, 1, &swap.done[i]};
  check(vkQueueSubmit(vk.q, 1, &si, swap.fence), "vkQueueSubmit (present)");
  VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, 0, 1, &swap.done[i], 1, &swap.sc, &i, 0};
  r = vkQueuePresentKHR(vk.q, &pi);
  if (r != VK_SUBOPTIMAL_KHR) check(r, "vkQueuePresentKHR");
  pump();
}
#endif

// the end of a program that draws: every frame its command buffer submitted again (and on Windows presented), then
// the picture read back. Returns after the frames.
static void run_frames(VkCommandBuffer scene, int frames, const Img *pic) {
#ifdef _WIN32
  if (vk.windowed) present_init();
#else
  (void)pic;
#endif
  VkFence f = make_fence(0);
  for (int i = 0; i < frames; i++) {
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &scene, 0, 0};
    check(vkQueueSubmit(vk.q, 1, &si, f), "vkQueueSubmit (frame)");
    check(vkWaitForFences(vk.dev, 1, &f, VK_TRUE, UINT64_MAX), "vkWaitForFences (frame)");
    check(vkResetFences(vk.dev, 1, &f), "vkResetFences (frame)");
#ifdef _WIN32
    if (vk.windowed) present(pic);
#endif
  }
  check(vkDeviceWaitIdle(vk.dev), "vkDeviceWaitIdle");
  vkDestroyFence(vk.dev, f, 0);
}
