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
// Object-mode Inherit Color textures (4.2) in one device-local buffer (binding 12): every
// full-resolution texture a submission's birth tables sample, uploaded once. Birth tables are
// rebuilt each submission; textures are not.
struct TexelPool final {
  std::unique_ptr<Buffer> buffer;
  std::size_t bytes{};
  std::vector<std::pair<std::shared_ptr<const core::Particle3DTexels>, std::uint32_t>> blocks; // Texture, first word.
  [[nodiscard]] std::optional<std::uint32_t> first_word(const core::Particle3DTexels*) const;
};
class TexelPools final {
 public:
  // The pool holding every texture of `needed`: a retained one, or a new one whose upload from
  // `staging` (kept by the caller until the submission completes) is recorded into `command`.
  // nullptr when the budget or device limits refuse it.
  [[nodiscard]] std::shared_ptr<const TexelPool> acquire(VulkanDevices, const std::shared_ptr<solid::RenderBudget>&,
      const std::vector<std::shared_ptr<const core::Particle3DTexels>>& needed, VkCommandBuffer command,
      std::unique_ptr<Buffer>& staging);
  // Drops the retained pools (submissions holding one keep it until they complete).
  void clear() noexcept { pools_.clear(); }
 private:
  // Most recently used first. Systems sampling different textures each keep their pool, so
  // alternating submissions do not re-upload each other's textures. Bounded by count and
  // bytes; the newest pool is always kept.
  std::vector<std::shared_ptr<const TexelPool>> pools_;
};
} // namespace vecto::renderer::particles3d
