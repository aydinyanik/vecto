#pragma once
#include <vulkan/vulkan.h>
#include <mutex>

struct AVBufferRef;
struct AVHWDeviceContext;

namespace vecto::application {
// Borrowed from AVHWDeviceContext; the caller must retain its AVBufferRef.
// This queue is deliberately outside FFmpeg's qf[].num range.
struct VideoVulkanQueue final {
  VkQueue queue{};
  unsigned family{};
  unsigned index{};
  std::mutex mutex;
};
// Returns a caller-owned reference, or null when Vulkan video is unavailable.
AVBufferRef* video_vulkan_device();
VideoVulkanQueue& video_vulkan_transfer_queue(AVHWDeviceContext& context);
VideoVulkanQueue& video_vulkan_compute_queue(AVHWDeviceContext& context);
} // namespace vecto::application
