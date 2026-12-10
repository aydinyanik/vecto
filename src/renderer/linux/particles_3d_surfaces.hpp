#pragma once
#include "particles_3d_state.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::renderer::particles3d {
// Avoid distance grids (particles-3d.md 7.4) in one device-local buffer (binding 13): every
// grid a submission's Avoid records read, uploaded once. The simulation table is rebuilt each
// submission; the grids are not, so a fine grid costs its upload only when it is new. A posable
// grid's rig is uploaded once too; the simulation bakes its distances in place every step
// (particles_3d_surface_bake.hpp). Submissions share one queue, and each starts with a barrier
// on earlier work, so a later submission's bake never overlaps an earlier one's reads.
struct SurfacePool final {
  std::unique_ptr<Buffer> buffer;
  std::size_t bytes{};
  // Each grid and its first word in the buffer.
  std::vector<std::pair<std::shared_ptr<const core::Particle3DSurfaceGrid>, std::uint32_t>> blocks;
  [[nodiscard]] std::optional<std::uint32_t> first_word(const core::Particle3DSurfaceGrid*) const;
};
class SurfacePools final {
 public:
  // The pool holding every grid of `needed`: a retained one, or a new one whose upload from
  // `staging` (kept by the caller until the submission completes) is recorded into `command`.
  // nullptr when the budget or device limits refuse it.
  [[nodiscard]] std::shared_ptr<const SurfacePool> acquire(VulkanDevices, const std::shared_ptr<solid::RenderBudget>&,
      const std::vector<std::shared_ptr<const core::Particle3DSurfaceGrid>>& needed, VkCommandBuffer command,
      std::unique_ptr<Buffer>& staging);
  // Drops the retained pools (submissions holding one keep it until they complete).
  void clear() noexcept { pools_.clear(); }

 private:
  // Most recently used first, so systems avoiding different objects do not re-upload each
  // other's grids. Bounded by count and bytes; the newest pool is always kept.
  std::vector<std::shared_ptr<const SurfacePool>> pools_;
};
} // namespace vecto::renderer::particles3d
