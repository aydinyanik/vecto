#pragma once
// The state of a Particle3DBaker (particles_3d_bake.hpp): its own GPU context and particle
// programs, and each System's simulation history, so one baker continues several Systems.
#include "../particles_3d_bake.hpp"
#include "../skia_render_caches.hpp"
#include "particles_3d_vulkan.hpp"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>

namespace vecto::renderer {
struct Particle3DBaker::Impl final {
  sk_sp<GrDirectContext> context;
  RenderCaches caches;
  std::optional<RenderCacheScope> scope;
  std::optional<VulkanDevices> gpu;
  std::shared_ptr<solid::RenderBudget> budget;
  particles3d::Cache* cache{};
  // The last simulated state of each System (by owner handle), which its next frame continues.
  std::unordered_map<std::uint32_t, std::shared_ptr<particles3d::State>> histories;
};
}  // namespace vecto::renderer
