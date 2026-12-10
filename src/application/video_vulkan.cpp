#include "video_vulkan.hpp"
#include "video_vulkan_device.hpp"
#include "video_codec.hpp"
extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
}
#include <algorithm>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#else
#include <unistd.h>
#endif

namespace vecto::application {
namespace {
void check(VkResult result, const char* operation) {
  if (result != VK_SUCCESS) throw std::runtime_error(std::string(operation) + ": " + std::to_string(result));
}
#ifdef _WIN32
// NT handles stay owned by the exporter; importing does not consume them.
constexpr auto kExportHandleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#else
constexpr auto kExportHandleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
#endif
struct Storage final {
  AVBufferRef* reference{};
  VkDevice device{};
  std::array<VkImage, 3> images{};
  std::array<VkDeviceMemory, 3> memory{};
#ifdef _WIN32
  std::array<HANDLE, 3> handles{};
#else
  std::array<int, 3> fds{-1, -1, -1};
#endif
  ~Storage() {
    for (unsigned i = 0; i < images.size(); ++i) {
      if (images[i]) vkDestroyImage(device, images[i], nullptr);
      if (memory[i]) vkFreeMemory(device, memory[i], nullptr);
#ifdef _WIN32
      if (handles[i]) CloseHandle(handles[i]);
#else
      if (fds[i] >= 0) close(fds[i]);
#endif
    }
    av_buffer_unref(&reference);
  }
};
// Exports one plane's dedicated allocation for the renderer device to import.
void export_plane(Storage& storage, VideoVulkanPlane& plane, unsigned index) {
#ifdef _WIN32
  const auto get_handle = reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(
      vkGetDeviceProcAddr(storage.device, "vkGetMemoryWin32HandleKHR"));
  if (!get_handle) throw std::runtime_error("Vulkan video memory export unavailable");
  VkMemoryGetWin32HandleInfoKHR info{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR};
  info.memory = storage.memory[index];
  info.handleType = kExportHandleType;
  check(get_handle(storage.device, &info, &storage.handles[index]), "Export video plane");
  plane.handle = storage.handles[index];
#else
  const auto get_fd = reinterpret_cast<PFN_vkGetMemoryFdKHR>(vkGetDeviceProcAddr(storage.device, "vkGetMemoryFdKHR"));
  if (!get_fd) throw std::runtime_error("Vulkan video memory export unavailable");
  VkMemoryGetFdInfoKHR info{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR};
  info.memory = storage.memory[index];
  info.handleType = kExportHandleType;
  check(get_fd(storage.device, &info, &storage.fds[index]), "Export video plane");
  plane.fd = storage.fds[index];
#endif
}
struct Commands final {
  VkDevice device{};
  VkCommandPool pool{};
  VkFence fence{};
  bool submitted{};
  ~Commands() {
    // A failed host wait must not free resources still referenced by the queue.
    if (submitted) vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
    if (fence) vkDestroyFence(device, fence, nullptr);
    if (pool) vkDestroyCommandPool(device, pool, nullptr);
  }
};
VkImageMemoryBarrier2 barrier(VkImage image, VkImageLayout from, VkImageLayout to,
    VkAccessFlags2 source, VkAccessFlags2 destination) {
  VkImageMemoryBarrier2 result{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  result.srcStageMask = result.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  result.srcAccessMask = source; result.dstAccessMask = destination;
  result.oldLayout = from; result.newLayout = to;
  result.srcQueueFamilyIndex = result.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  result.image = image; result.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  return result;
}
void transition(VkCommandBuffer command, const VkImageMemoryBarrier2& image) {
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.imageMemoryBarrierCount = 1; dependency.pImageMemoryBarriers = &image;
  vkCmdPipelineBarrier2(command, &dependency);
}
void allocate_plane(Storage& storage, VideoVulkanPlane& plane, unsigned index, VkPhysicalDevice physical) {
  VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
  external.handleTypes = kExportHandleType;
  VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  image.pNext = &external; image.imageType = VK_IMAGE_TYPE_2D; image.format = plane.format;
  image.extent = {plane.width, plane.height, 1}; image.mipLevels = image.arrayLayers = 1;
  image.samples = VK_SAMPLE_COUNT_1_BIT; image.tiling = VK_IMAGE_TILING_OPTIMAL;
  image.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  check(vkCreateImage(storage.device, &image, nullptr, &storage.images[index]), "Create video plane");
  VkMemoryRequirements requirements{};
  vkGetImageMemoryRequirements(storage.device, storage.images[index], &requirements);
  VkPhysicalDeviceMemoryProperties properties{}; vkGetPhysicalDeviceMemoryProperties(physical, &properties);
  unsigned type{};
  for (; type < properties.memoryTypeCount; ++type)
    if ((requirements.memoryTypeBits & (1U << type)) &&
        (properties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) break;
  if (type == properties.memoryTypeCount) throw std::runtime_error("No device-local video memory");
  VkExportMemoryAllocateInfo export_info{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
  export_info.handleTypes = external.handleTypes;
  VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
  dedicated.image = storage.images[index]; dedicated.pNext = &export_info;
  VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocation.pNext = &dedicated; allocation.allocationSize = requirements.size; allocation.memoryTypeIndex = type;
  check(vkAllocateMemory(storage.device, &allocation, nullptr, &storage.memory[index]), "Allocate video plane");
  check(vkBindImageMemory(storage.device, storage.images[index], storage.memory[index], 0), "Bind video plane");
  export_plane(storage, plane, index);
  plane.allocation_size = requirements.size; plane.memory_type = type;
}
} // namespace
std::shared_ptr<const VideoVulkanFrame> copy_video_vulkan_frame(const AVFrame& frame,
    std::function<std::shared_ptr<const core::ImagePixels>()> software_decode) {
  if (frame.format != AV_PIX_FMT_VULKAN || !frame.hw_frames_ctx) throw std::runtime_error("Not a Vulkan video frame");
  auto* frames = reinterpret_cast<AVHWFramesContext*>(frame.hw_frames_ctx->data);
  auto* formats = static_cast<AVVulkanFramesContext*>(frames->hwctx);
  auto* device = static_cast<AVVulkanDeviceContext*>(frames->device_ctx->hwctx);
  auto* source = reinterpret_cast<AVVkFrame*>(frame.data[0]);
  // 4:2:0 layouts only. Deep formats store MSB-aligned samples in 16-bit
  // texels, so their planes copy into R16/RG16 images of the same texel size.
  struct Layout final { VkFormat format; bool two_planes; unsigned depth; };
  constexpr Layout layouts[]{
      {VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, true, 8}, {VK_FORMAT_G8_B8_R8_3PLANE_420_UNORM, false, 8},
      {VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16, true, 10},
      {VK_FORMAT_G10X6_B10X6_R10X6_3PLANE_420_UNORM_3PACK16, false, 10},
      {VK_FORMAT_G12X4_B12X4R12X4_2PLANE_420_UNORM_3PACK16, true, 12},
      {VK_FORMAT_G12X4_B12X4_R12X4_3PLANE_420_UNORM_3PACK16, false, 12},
      {VK_FORMAT_G16_B16R16_2PLANE_420_UNORM, true, 16}, {VK_FORMAT_G16_B16_R16_3PLANE_420_UNORM, false, 16}};
  const auto* layout = std::ranges::find(layouts, formats->format[0], &Layout::format);
  if (layout == std::end(layouts) || formats->nb_layers != 1 || !(formats->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
    throw std::runtime_error("Unsupported Vulkan video plane layout");
  const bool two_planes = layout->two_planes, deep = layout->depth > 8;
  // The renderer converts the BT.709, BT.601 and BT.2020 (non-constant
  // luminance) matrices; other encodings use the software interpretation.
  if (frame.colorspace != AVCOL_SPC_UNSPECIFIED && frame.colorspace != AVCOL_SPC_BT709 &&
      frame.colorspace != AVCOL_SPC_BT2020_NCL && frame.colorspace != AVCOL_SPC_BT470BG &&
      frame.colorspace != AVCOL_SPC_SMPTE170M)
    throw std::runtime_error("Unsupported Vulkan video color matrix");
  auto result = std::make_shared<VideoVulkanFrame>();
  auto storage = std::make_shared<Storage>();
  storage->reference = av_buffer_ref(frames->device_ref); storage->device = device->act_dev;
  if (!storage->reference) throw std::bad_alloc();
  result->owner = storage; result->software_decode = std::move(software_decode);
  result->color = video_color(frame, layout->depth); result->plane_count = two_planes ? 2 : 3;
  VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
  VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
  properties.pNext = &id; vkGetPhysicalDeviceProperties2(device->phys_dev, &properties);
  std::copy_n(id.deviceUUID, VK_UUID_SIZE, result->device_uuid.begin());
  for (unsigned i = 0; i < result->plane_count; ++i) {
    auto& plane = result->planes[i];
    plane.width = i ? (frame.width + 1) / 2 : frame.width;
    plane.height = i ? (frame.height + 1) / 2 : frame.height;
    plane.format = i && two_planes ? (deep ? VK_FORMAT_R16G16_UNORM : VK_FORMAT_R8G8_UNORM)
                                   : (deep ? VK_FORMAT_R16_UNORM : VK_FORMAT_R8_UNORM);
    allocate_plane(*storage, plane, i, device->phys_dev);
  }
  auto& transfer = video_vulkan_transfer_queue(*frames->device_ctx);
  const auto family = transfer.family;
  // Concurrent decoder images may only be accessed by the families in qf[].
  // If a one-queue device forced a separate family, keep the software fallback
  // instead of submitting an invalid ownership transfer on an FFmpeg queue.
  bool listed{};
  for (int i = 0; i < device->nb_qf; ++i) {
    listed |= unsigned(device->qf[i].idx) == family;
  }
  if (!listed) {
    throw std::runtime_error("Private transfer family cannot access FFmpeg decoder images");
  }
  Commands commands; commands.device = storage->device;
  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT; pool.queueFamilyIndex = family;
  check(vkCreateCommandPool(commands.device, &pool, nullptr, &commands.pool), "Create video transfer pool");
  VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocation.commandPool = commands.pool; allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocation.commandBufferCount = 1;
  VkCommandBuffer command{};
  check(vkAllocateCommandBuffers(commands.device, &allocation, &command), "Allocate video transfer commands");
  VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  check(vkCreateFence(commands.device, &fence, nullptr, &commands.fence), "Create video transfer fence");
  formats->lock_frame(frames, source);
  try {
    if (source->queue_family[0] != VK_QUEUE_FAMILY_IGNORED && source->queue_family[0] != family)
      throw std::runtime_error("Video transfer queue ownership changed");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(command, &begin), "Begin video transfer");
    transition(command, barrier(source->img[0], source->layout[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT, VK_ACCESS_2_TRANSFER_READ_BIT));
    for (unsigned i = 0; i < result->plane_count; ++i) {
      transition(command, barrier(storage->images[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
          0, VK_ACCESS_2_TRANSFER_WRITE_BIT));
      VkImageCopy copy{};
      copy.srcSubresource = {VkImageAspectFlags(VK_IMAGE_ASPECT_PLANE_0_BIT << i), 0, 0, 1};
      copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      copy.extent = {result->planes[i].width, result->planes[i].height, 1};
      vkCmdCopyImage(command, source->img[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
          storage->images[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
      auto release = barrier(storage->images[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
          VK_ACCESS_2_TRANSFER_WRITE_BIT, 0);
      release.srcQueueFamilyIndex = family; release.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
      transition(command, release);
    }
    transition(command, barrier(source->img[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, source->layout[0],
        VK_ACCESS_2_TRANSFER_READ_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT));
    check(vkEndCommandBuffer(command), "End video transfer");
    const auto next_value = source->sem_value[0] + 1;
    VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    timeline.waitSemaphoreValueCount = timeline.signalSemaphoreValueCount = 1;
    timeline.pWaitSemaphoreValues = &source->sem_value[0]; timeline.pSignalSemaphoreValues = &next_value;
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO}; submit.pNext = &timeline;
    submit.waitSemaphoreCount = submit.signalSemaphoreCount = 1;
    submit.pWaitSemaphores = submit.pSignalSemaphores = &source->sem[0]; submit.pWaitDstStageMask = &stage;
    submit.commandBufferCount = 1; submit.pCommandBuffers = &command;
    VkResult submitted;
    {
      std::lock_guard lock(transfer.mutex);
      submitted = vkQueueSubmit(transfer.queue, 1, &submit, commands.fence);
    }
    check(submitted, "Submit video transfer"); commands.submitted = true;
    source->sem_value[0] = next_value;
    source->access[0] = VkAccessFlagBits(VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    formats->unlock_frame(frames, source);
  } catch (...) { formats->unlock_frame(frames, source); throw; }
  // Only the decode worker waits. No pixel readback or UI-thread fence wait;
  // published external memory is complete before another device imports it.
  check(vkWaitForFences(commands.device, 1, &commands.fence, VK_TRUE, UINT64_MAX), "Complete video transfer");
  commands.submitted = false;
  return result;
}
} // namespace vecto::application
