#pragma once
// Vulkan compute backend of the Thickness Fill on the shared canvas device
// (docs/features/thickness.md): the medial sweep, piece sort, winding and tile
// gather kernels of src/renderer/linux/thickness_kernels.
#include "linux_vulkan_context.hpp"
#include "../skia_thickness_gpu.hpp"

#include <memory>

namespace vecto::renderer::linux_platform {

// Null when the device lacks the required compute features (subgroups of at least
// 32 lanes with arithmetic and shuffle operations); draws then use the CPU engine.
// Borrows the context's device and queue: owned by its RenderCaches, it is
// destroyed before them.
[[nodiscard]] std::shared_ptr<detail::ThicknessCompute> make_vulkan_thickness_compute(const SharedVulkanContext& context);

}  // namespace vecto::renderer::linux_platform
