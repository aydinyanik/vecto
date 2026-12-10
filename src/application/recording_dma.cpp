#include "recording_dma.hpp"
#include <spa/buffer/buffer.h>
#include <spa/buffer/meta.h>
#include <spa/param/video/raw.h>
#include <drm/drm.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <string>

namespace vecto::application {
void recording_vk_check(VkResult result, const char* operation) {
  if (result != VK_SUCCESS) {
    throw std::runtime_error(std::string(operation) + ": Vulkan " + std::to_string(result));
  }
}
VkFormat recording_vk_format(std::uint32_t format) {
  switch (format) {
    case SPA_VIDEO_FORMAT_BGRA:
    case SPA_VIDEO_FORMAT_BGRx: return VK_FORMAT_B8G8R8A8_UNORM;
    case SPA_VIDEO_FORMAT_RGBA:
    case SPA_VIDEO_FORMAT_RGBx: return VK_FORMAT_R8G8B8A8_UNORM;
    default: throw std::runtime_error("Unsupported GPU capture pixel format");
  }
}
std::vector<VkDrmFormatModifierPropertiesEXT> recording_modifiers(VkPhysicalDevice device, VkFormat format) {
  VkDrmFormatModifierPropertiesListEXT list{VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
  VkFormatProperties2 properties{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2};
  properties.pNext = &list;
  vkGetPhysicalDeviceFormatProperties2(device, format, &properties);
  std::vector<VkDrmFormatModifierPropertiesEXT> modifiers(list.drmFormatModifierCount);
  list.pDrmFormatModifierProperties = modifiers.data();
  vkGetPhysicalDeviceFormatProperties2(device, format, &properties);
  std::erase_if(modifiers, [device, format](const auto& modifier) {
    if (!(modifier.drmFormatModifierTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ||
        modifier.drmFormatModifierPlaneCount > 4) return true;
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT drm{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT};
    drm.drmFormatModifier = modifier.drmFormatModifier;
    drm.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkPhysicalDeviceExternalImageFormatInfo external{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
    external.pNext = &drm;
    external.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    VkPhysicalDeviceImageFormatInfo2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
    query.pNext = &external;
    query.format = format;
    query.type = VK_IMAGE_TYPE_2D;
    query.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    query.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    VkExternalImageFormatProperties imported{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 result{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
    result.pNext = &imported;
    return vkGetPhysicalDeviceImageFormatProperties2(device, &query, &result) != VK_SUCCESS ||
        !(imported.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT);
  });
  return modifiers;
}
int recording_drm_node(VkPhysicalDevice device) {
  VkPhysicalDeviceDrmPropertiesEXT drm{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT};
  VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
  properties.pNext = &drm;
  vkGetPhysicalDeviceProperties2(device, &properties);
  if (!drm.hasRender) return -1;
  for (unsigned i = 128; i < 192; ++i) {
    const auto path = "/dev/dri/renderD" + std::to_string(i);
    struct stat status{};
    if (stat(path.c_str(), &status) == 0 && S_ISCHR(status.st_mode) &&
        std::int64_t(major(status.st_rdev)) == drm.renderMajor && std::int64_t(minor(status.st_rdev)) == drm.renderMinor) {
      return open(path.c_str(), O_RDWR | O_CLOEXEC);
    }
  }
  return -1;
}
namespace {
void system_check(int result, const char* operation) {
  if (result < 0) throw std::runtime_error(std::string(operation) + ": " + std::strerror(errno));
}
bool same_object(int left, int right) {
  struct stat a{}, b{};
  system_check(fstat(left, &a), "Inspect capture DMA-BUF");
  system_check(fstat(right, &b), "Inspect capture DMA-BUF");
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
} // namespace

RecordingDmaImage::RecordingDmaImage(VkPhysicalDevice physical, VkDevice device, VkFormat format,
    std::uint64_t modifier, unsigned width, unsigned height, unsigned planes,
    const spa_buffer& buffer, int drm_node) : device_(device), drm_node_(drm_node) {
  try {
    if (!planes || planes > memory_.size() || buffer.n_datas < planes) {
      throw std::runtime_error("Invalid DMA-BUF plane count");
    }
    std::array<VkSubresourceLayout, 4> layouts{};
    bool disjoint = false;
    for (unsigned i = 0; i < planes; ++i) {
      const auto& data = buffer.datas[i];
      if (data.type != SPA_DATA_DmaBuf || data.fd < 0 || !data.chunk || data.chunk->stride <= 0) {
        throw std::runtime_error("Invalid DMA-BUF plane description");
      }
      layouts[i].offset = std::uint64_t(data.mapoffset) + data.chunk->offset;
      layouts[i].rowPitch = unsigned(data.chunk->stride);
      disjoint |= !same_object(int(buffer.datas[0].fd), int(data.fd));
    }
    // Waits only for producer fences. Pixels never enter CPU address space.
    const auto* metadata = static_cast<const spa_meta_sync_timeline*>(
        spa_buffer_find_meta_data(&buffer, SPA_META_SyncTimeline, sizeof(spa_meta_sync_timeline)));
    if (metadata) {
      if (drm_node_ < 0 || buffer.n_datas != planes + 2) {
        throw std::runtime_error("Invalid explicit capture synchronization");
      }
      for (unsigned i = 0; i < 2; ++i) {
        const auto& data = buffer.datas[planes + i];
        if (data.type != SPA_DATA_SyncObj || data.fd < 0) {
          throw std::runtime_error("Missing capture timeline FD");
        }
        drm_syncobj_handle imported{};
        imported.fd = int(data.fd);
        system_check(ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_FD_TO_HANDLE, &imported), "Import capture timeline");
        sync_[i] = imported.handle;
      }
      const auto point = metadata->acquire_point;
      drm_syncobj_timeline_wait wait{};
      wait.handles = reinterpret_cast<std::uintptr_t>(&sync_[0]);
      wait.points = reinterpret_cast<std::uintptr_t>(&point);
      wait.count_handles = 1;
      wait.flags = DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT;
      wait.timeout_nsec = std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch() + std::chrono::seconds(1)).count();
      system_check(ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT, &wait), "Wait for capture timeline");
      release_point_ = metadata->release_point;
      release_armed_ = true;
      drm_syncobj_create temporary{};
      system_check(ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_CREATE, &temporary), "Create capture acquire fence");
      try {
        drm_syncobj_transfer transfer{};
        transfer.src_handle = sync_[0];
        transfer.src_point = point;
        transfer.dst_handle = temporary.handle;
        system_check(ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_TRANSFER, &transfer), "Extract capture timeline point");
        drm_syncobj_handle exported{};
        exported.handle = temporary.handle;
        exported.flags = DRM_SYNCOBJ_HANDLE_TO_FD_FLAGS_EXPORT_SYNC_FILE;
        system_check(ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD, &exported), "Export capture acquire fence");
        import_fence(exported.fd);
      } catch (...) {
        drm_syncobj_destroy destroy{temporary.handle, 0};
        ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_DESTROY, &destroy);
        throw;
      }
      drm_syncobj_destroy destroy{temporary.handle, 0};
      ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_DESTROY, &destroy);
    } else {
      for (unsigned i = 0; i < planes; ++i) {
        dma_buf_export_sync_file fence{};
        fence.flags = DMA_BUF_SYNC_READ;
        fence.fd = -1;
        system_check(ioctl(int(buffer.datas[i].fd), DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &fence), "Export DMA-BUF acquire fence");
        import_fence(fence.fd);
      }
    }
    VkImageDrmFormatModifierExplicitCreateInfoEXT drm{VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT};
    drm.drmFormatModifier = modifier;
    drm.drmFormatModifierPlaneCount = planes;
    drm.pPlaneLayouts = layouts.data();
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    external.pNext = &drm;
    external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    VkImageCreateInfo create{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    create.pNext = &external;
    create.flags = disjoint ? VK_IMAGE_CREATE_DISJOINT_BIT : 0;
    create.imageType = VK_IMAGE_TYPE_2D;
    create.format = format;
    create.extent = {width, height, 1};
    create.mipLevels = create.arrayLayers = 1;
    create.samples = VK_SAMPLE_COUNT_1_BIT;
    create.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
    create.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    create.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    recording_vk_check(vkCreateImage(device, &create, nullptr, &image), "Import capture image");
    const auto fd_properties = reinterpret_cast<PFN_vkGetMemoryFdPropertiesKHR>(
        vkGetDeviceProcAddr(device, "vkGetMemoryFdPropertiesKHR"));
    if (!fd_properties) throw std::runtime_error("DMA-BUF import function unavailable");
    for (unsigned i = 0; i < (disjoint ? planes : 1); ++i) {
      VkImagePlaneMemoryRequirementsInfo plane{VK_STRUCTURE_TYPE_IMAGE_PLANE_MEMORY_REQUIREMENTS_INFO};
      plane.planeAspect = VkImageAspectFlagBits(VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT << i);
      VkImageMemoryRequirementsInfo2 requirements{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2};
      requirements.image = image;
      requirements.pNext = disjoint ? &plane : nullptr;
      VkMemoryDedicatedRequirements dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
      VkMemoryRequirements2 size{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};
      size.pNext = &dedicated;
      vkGetImageMemoryRequirements2(device, &requirements, &size);
      VkMemoryFdPropertiesKHR compatible{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
      recording_vk_check(fd_properties(device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
          int(buffer.datas[i].fd), &compatible), "DMA-BUF memory types");
      const auto types = compatible.memoryTypeBits & size.memoryRequirements.memoryTypeBits;
      if (!types) throw std::runtime_error("Incompatible DMA-BUF memory types");
      VkMemoryDedicatedAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
      allocation.image = image;
      VkImportMemoryFdInfoKHR imported{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR};
      // GBM owns the complete image allocation. Preserve that relationship when
      // importing it so the driver can recover its external tiling metadata.
      imported.pNext = disjoint ? nullptr : &allocation;
      imported.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
      imported.fd = fcntl(int(buffer.datas[i].fd), F_DUPFD_CLOEXEC, 0);
      system_check(imported.fd, "Duplicate capture DMA-BUF");
      VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
      memory.pNext = &imported;
      memory.allocationSize = size.memoryRequirements.size;
      memory.memoryTypeIndex = std::countr_zero(types);
      const auto result = vkAllocateMemory(device, &memory, nullptr, &memory_[i]);
      if (result != VK_SUCCESS) close(imported.fd);
      recording_vk_check(result, "Bind capture DMA-BUF memory");
      VkBindImagePlaneMemoryInfo binding_plane{VK_STRUCTURE_TYPE_BIND_IMAGE_PLANE_MEMORY_INFO};
      binding_plane.planeAspect = plane.planeAspect;
      VkBindImageMemoryInfo binding{VK_STRUCTURE_TYPE_BIND_IMAGE_MEMORY_INFO};
      binding.pNext = disjoint ? &binding_plane : nullptr;
      binding.image = image;
      binding.memory = memory_[i];
      recording_vk_check(vkBindImageMemory2(device, 1, &binding), "Bind capture plane");
    }
    VkImageViewCreateInfo view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view_info.image = image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format;
    view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    recording_vk_check(vkCreateImageView(device, &view_info, nullptr, &view), "View capture DMA-BUF");
    (void)physical;
  } catch (...) {
    // No commands can have used this partially constructed import.
    try { release(); } catch (...) { /* Preserve the import failure; no GPU work was submitted. */ }
    cleanup();
    throw;
  }
}
void RecordingDmaImage::import_fence(int fd) {
  const auto import = reinterpret_cast<PFN_vkImportSemaphoreFdKHR>(vkGetDeviceProcAddr(device_, "vkImportSemaphoreFdKHR"));
  VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  const auto created = vkCreateSemaphore(device_, &semaphore, nullptr, &acquire[acquire_count]);
  if (!import || created != VK_SUCCESS) {
    if (fd >= 0) close(fd);
    if (!import) throw std::runtime_error("Capture acquire semaphore import unavailable");
    recording_vk_check(created, "Create capture acquire semaphore");
  }
  VkImportSemaphoreFdInfoKHR info{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
  info.semaphore = acquire[acquire_count++];
  info.flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT;
  info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
  info.fd = fd;
  const auto result = import(device_, &info);
  if (result != VK_SUCCESS && fd >= 0) close(fd);
  recording_vk_check(result, "Import capture acquire semaphore");
}
void RecordingDmaImage::release() {
  if (release_armed_) {
    drm_syncobj_timeline_array signal{};
    signal.handles = reinterpret_cast<std::uintptr_t>(&sync_[1]);
    signal.points = reinterpret_cast<std::uintptr_t>(&release_point_);
    signal.count_handles = 1;
    system_check(ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_TIMELINE_SIGNAL, &signal), "Release capture timeline");
    release_armed_ = false;
  }
}
void RecordingDmaImage::cleanup() noexcept {
  for (auto semaphore : acquire) {
    if (semaphore) vkDestroySemaphore(device_, semaphore, nullptr);
  }
  if (view) vkDestroyImageView(device_, view, nullptr);
  if (image) vkDestroyImage(device_, image, nullptr);
  for (auto memory : memory_) {
    if (memory) vkFreeMemory(device_, memory, nullptr);
  }
  for (auto handle : sync_) {
    if (handle) {
      drm_syncobj_destroy destroy{handle, 0};
      ioctl(drm_node_, DRM_IOCTL_SYNCOBJ_DESTROY, &destroy);
    }
  }
}
RecordingDmaImage::~RecordingDmaImage() {
  // The converter joins submitted work before unwinding. This also releases
  // a producer when surface allocation fails before any GPU submit.
  try { release(); } catch (...) { /* Normal completion reports release errors explicitly. */ }
  cleanup();
}
} // namespace vecto::application
