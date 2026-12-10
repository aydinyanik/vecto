#pragma once

#include "../skia_render_caches.hpp"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <vulkan/vulkan_core.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace vecto::renderer::linux_platform {

struct VulkanAdapterSelection {
  std::uint32_t enumerated{}, software_rejected{};
  std::uint64_t luid{};
};

// The UI-thread Ganesh context shared by every native canvas window (product
// canvas, node-graph viewer, Skottie preview). It lives on the process Vulkan
// device with its own queue; each window owns only its surface and swapchain.
// Output contexts on worker threads use other queues of the same device.
class SharedVulkanContext final {
 public:
  SharedVulkanContext() = default;
  ~SharedVulkanContext();
  SharedVulkanContext(const SharedVulkanContext&) = delete;
  SharedVulkanContext& operator=(const SharedVulkanContext&) = delete;

  // Hands new Vulkan pipeline cache data to the persistent shader cache.
  void store_pipeline_cache();

  VkInstance instance{};
  VkPhysicalDevice physical{};
  VkDevice device{};
  VkQueue queue{};
  std::uint32_t family{};
  bool surface_maintenance{}, swapchain_maintenance{}, memory_budget{}, present_wait{};
  // VK_KHR_external_memory_fd and VK_KHR_external_semaphore_fd are enabled.
  bool external_interop{};
  VulkanAdapterSelection adapter;
  sk_sp<GrDirectContext> context;
  RenderCaches caches;  // Resources of `context`; windows bind them while drawing.
  std::shared_ptr<void> device_owner;  // Keeps the device alive for swapchains.
};

// An exclusive non-canvas queue on the process device. The opaque lease keeps
// its queue and device alive. Caller must complete all GPU work and destroy all
// consumers before releasing the last copy; raw handles are borrowed from it.
struct OffscreenVulkanQueue final {
  VkInstance instance{};
  VkPhysicalDevice physical{};
  VkDevice device{};
  VkQueue queue{};
  std::uint32_t family{}, index{};
  VkPhysicalDeviceFeatures enabled_features{}; // Exact core features enabled at device creation.
  std::shared_ptr<void> lease;
};
// Never lends queue zero or a queue already owned by Ganesh/another lease.
// Exhaustion (including a one-queue device) returns nullopt; no unsafe fallback.
[[nodiscard]] std::optional<OffscreenVulkanQueue> lease_offscreen_queue(std::string& error);

// Returns the live shared context or creates it. Null, with an error, when no
// hardware Vulkan device is available. UI thread only.
[[nodiscard]] std::shared_ptr<SharedVulkanContext> shared_canvas_context(std::string& error);

}  // namespace vecto::renderer::linux_platform
