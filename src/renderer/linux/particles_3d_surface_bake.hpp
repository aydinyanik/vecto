#pragma once
#include "particles_3d_state.hpp"
#include "vecto/core/particles_3d_frame.hpp"

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace vecto::renderer::particles3d {

// One posable distance grid (particles-3d.md 7.4) a tick bakes before it integrates
// (surfacebake.comp): its table entry (the grid's first word, patched once the grid pool is
// acquired, then the step's pose words), the grid and the step.
struct SurfaceBake final {
  std::uint32_t entry{};
  const core::Particle3DSurfaceGrid* grid{};
  const core::Particle3DSurfacePose* pose{};
};

// Appends to `table` an entry for each distinct posable grid the tick's Avoid and Follow Surface
// records read, adds its grid word to `references` and its bake to `bakes`. False when the table
// would pass `limit_words`.
[[nodiscard]] bool append_surface_bakes(std::vector<std::uint32_t>& table, const core::Particle3DCoordinateFrame& step,
    std::vector<std::pair<std::size_t, std::shared_ptr<const core::Particle3DSurfaceGrid>>>& references,
    std::vector<SurfaceBake>& bakes, std::size_t limit_words);

// Records the tick's bakes: every stage of each grid whose step differs from the one `baked`
// last holds (a model holding still is not baked again), with `push` binding the pipeline and
// constants and `barrier` between stages. False when a stage exceeds the dispatch limit.
[[nodiscard]] bool record_surface_bakes(VkCommandBuffer command, VkPipeline pipeline, SimulationPush push_constants,
    std::span<const SurfaceBake> bakes,
    std::vector<std::pair<const core::Particle3DSurfaceGrid*, const core::Particle3DSurfacePose*>>& baked,
    const std::function<void(VkPipeline, const SimulationPush&)>& push, const std::function<void()>& barrier);

} // namespace vecto::renderer::particles3d
