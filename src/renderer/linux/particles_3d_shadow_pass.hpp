#pragma once
// A 3D Layer body's particle shadow pass (particles-3d.md 8.6, P3D-006 B). Before the body draws,
// every casting system is simulated to the frame in a staged slot and deposited into the layer's
// grid, so each participant reads every caster whatever the paint order; each system's draw
// then renders its staged slot instead of simulating again.
#include "../particles_3d_draw.hpp"
#include "particles_3d_vulkan.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::renderer {

class ParticleShadows final {
 public:
  ParticleShadows() = default;
  ParticleShadows(const ParticleShadows&) = delete;
  ParticleShadows& operator=(const ParticleShadows&) = delete;
  // Submits a signal for every staged slot no draw took, so the slots recycle, and keeps their
  // simulated state as a history checkpoint.
  ~ParticleShadows();
  // The staged slot of system `owner` simulated from `input` at preview `threshold`, now owned
  // by the caller's draw; null when none was staged for exactly that request.
  particles3d::Slot* take(std::uint64_t owner, const core::Particle3DFrame* input, std::uint32_t threshold) const;

  struct Staged final {
    std::uint64_t owner{};
    const core::Particle3DFrame* input{};
    std::uint32_t threshold{};
    particles3d::Slot* slot{};
    std::uint64_t token{};  // The slot's `staged` token while it is this pass's.
    bool taken{};
    bool cached{};  // A disk cache replay: never a history checkpoint.
  };
  // The layer's grid (null when nothing casts), and the identity of its casters' inputs.
  std::shared_ptr<particles3d::Buffer> grid;
  std::uint64_t key{};
  // The owner handle of the one casting system that darkens the layer's Shadow Catchers and
  // meshes (0: none, or a casting Gaussian Splat capture of the layer does).
  std::uint64_t surfaces{};
  mutable std::vector<Staged> staged;  // Draws take their slot from a const pass.
  particles3d::Cache* cache{};
  VkQueue queue{};
};

namespace detail {
// One casting system's simulation submitted ahead of its draw (draw_particles_3d's stage mode).
struct ParticleStaging final {
  particles3d::Slot* slot{};
  std::uint64_t token{};
  std::shared_ptr<const core::Particle3DFrame> source;
  double state_seconds{};
  std::uint32_t threshold{};
  bool empty{};  // No particle at this time: nothing to stage, nothing missing.
};
// Simulates `input` to its frame exactly as its draw would (catch-up budget, readiness waits)
// and submits that without rendering. False, with `staging.slot` null, when nothing was staged:
// not ready yet, still catching up (a provisional frame), or no particle born (`empty`).
bool stage_particles_3d(const std::shared_ptr<const core::Particle3DFrame>& input, SceneDrawMetrics& metrics,
                        bool final_quality, ParticleStaging& staging);
// The preview threshold (ParticleViewport::threshold) a system staged or drawn now simulates
// with: the share of its particles the current presentation shows.
[[nodiscard]] std::uint32_t particle_preview_threshold();
// A new slot staging token (never 0).
[[nodiscard]] std::uint64_t next_shadow_token() noexcept;
// `frame`, or a copy carrying the identity of the particle shadows it reads (one copy per frame
// and key while both live), so a cached image drawn under other shadows is not reused.
[[nodiscard]] std::shared_ptr<const core::Particle3DFrame> with_shadow_key(
    const std::shared_ptr<const core::Particle3DFrame>& frame, std::uint64_t key);
// `frame`, or a copy marked to darken its 3D Layer's surfaces (`shadow_surfaces`; one copy per
// frame while both live, so the staged simulation and the draw use the same one).
[[nodiscard]] std::shared_ptr<const core::Particle3DFrame> with_shadow_surfaces(
    const std::shared_ptr<const core::Particle3DFrame>& frame);
}  // namespace detail

}  // namespace vecto::renderer
