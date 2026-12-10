#pragma once
#include "video_color.hpp"
#include "vecto/core/image_intent.hpp"
#include <vulkan/vulkan.h>
#include <functional>
#include <mutex>

namespace vecto::application {
// Linux and Windows adapter contract, never serialized. Planes are immutable,
// GPU-copied R8/RG8 (8-bit) or R16/RG16 (MSB-aligned 10/12/16-bit) images in
// shader-read layout, released to VK_QUEUE_FAMILY_EXTERNAL.
// The owner keeps exported allocations and their opaque handles (file
// descriptors on Linux, NT handles on Windows) alive until both decoded-scene
// references and renderer texture release callbacks are finished.
struct VideoVulkanPlane final {
#ifdef _WIN32
  void* handle{};  // HANDLE of VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT
#else
  int fd{-1};
#endif
  VkFormat format{};
  unsigned width{}, height{}, memory_type{};
  VkDeviceSize allocation_size{};
};
class VideoVulkanFrame final : public core::ExternalImage {
 public:
  std::array<VideoVulkanPlane, 3> planes;
  unsigned plane_count{};
  std::array<std::uint8_t, VK_UUID_SIZE> device_uuid{};
  VideoColor color;
  std::shared_ptr<void> owner;
  std::function<std::shared_ptr<const core::ImagePixels>()> software_decode;
  std::size_t byte_size() const noexcept override {
    std::size_t bytes{};
    for (unsigned i = 0; i < plane_count; ++i) bytes += planes[i].allocation_size;
    return bytes;
  }
  std::shared_ptr<const core::ImagePixels> cpu_pixels() const override {
    std::lock_guard lock(mutex_);
    if (auto pixels = cpu_.lock()) return pixels;
    auto pixels = software_decode(); cpu_ = pixels; return pixels;
  }
 private:
  mutable std::mutex mutex_;
  mutable std::weak_ptr<const core::ImagePixels> cpu_;
};
} // namespace vecto::application
