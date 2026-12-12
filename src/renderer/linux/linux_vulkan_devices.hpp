#pragma once

#include "include/gpu/ganesh/GrDirectContext.h"
// Core types only: platform surface defines belong to the including file.
#include <vulkan/vulkan_core.h>
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::solid { class RenderBudget; }

namespace vecto::renderer {

// Vulkan handles behind a Ganesh context that Vecto created. Skia does not
// expose them publicly, so each context creator records its own.
struct VulkanDevices {
  VkPhysicalDevice physical{};
  VkDevice device{};
  VkQueue queue{};
  std::uint32_t family{};
  std::shared_ptr<solid::RenderBudget> render_budget{};
};

namespace detail {
struct VulkanDeviceRegistry {
  std::mutex mutex;
  std::vector<std::pair<GrDirectContext::DirectContextID, VulkanDevices>> entries;
};
// Never destroyed: shared contexts are released during static destruction at
// exit and still unregister here, after a function-local static would be gone.
inline VulkanDeviceRegistry& vulkan_device_registry() {
  static auto* registry = new VulkanDeviceRegistry;
  return *registry;
}
}  // namespace detail

// Context IDs are never reused, so a lookup can never match a destroyed context.
inline void register_vulkan_devices(const GrDirectContext& context, VulkanDevices devices) {
  auto& registry = detail::vulkan_device_registry();
  const std::scoped_lock lock(registry.mutex);
  registry.entries.emplace_back(context.directContextID(), devices);
}

inline void unregister_vulkan_devices(GrDirectContext::DirectContextID id) {
  auto& registry = detail::vulkan_device_registry();
  const std::scoped_lock lock(registry.mutex);
  std::erase_if(registry.entries, [&](const auto& entry) { return entry.first == id; });
}

inline std::optional<VulkanDevices> find_vulkan_devices(const GrDirectContext& context) {
  auto& registry = detail::vulkan_device_registry();
  const std::scoped_lock lock(registry.mutex);
  const auto found = std::ranges::find_if(registry.entries,
      [id = context.directContextID()](const auto& entry) { return entry.first == id; });
  if (found == registry.entries.end()) return std::nullopt;
  return found->second;
}

}  // namespace vecto::renderer
