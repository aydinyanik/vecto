#pragma once
#include "include/core/SkImage.h"
#include "include/core/SkPoint.h"
#include "include/core/SkSize.h"
#include "particle_viewport.hpp"
#include <memory>
#include <span>
#include <cstdint>
class SkCanvas;
class GrRecordingContext;
namespace vecto::core { struct Particle3DFrame; struct EvaluatedScene; }
namespace vecto::renderer {
struct SceneDrawMetrics;
struct PresenterMetrics;
struct Layer3DDrawProvider;
class RenderCaches;
void begin_particle_presentation(std::uint64_t presented,const void* presenter=nullptr, ParticleViewport viewport={});
void forget_particle_presentation(const void* presenter);
// A background draw must not supersede the foreground presenter's replay.
class ParticlePresentationScope final {
 public:
  ParticlePresentationScope(std::uint64_t presented,const void* presenter);
  ~ParticlePresentationScope();
  ParticlePresentationScope(const ParticlePresentationScope&)=delete;
  ParticlePresentationScope& operator=(const ParticlePresentationScope&)=delete;
 private:
  const void* previous_{};
};
// `layers`: the 3D Layer bodies the presenter draws the scene with. A system inside a layer with a
// ready body is drawn by that body's renderer, not by the bound render caches, which then
// keep no simulation memory for it.
void poll_particle_counts(const core::EvaluatedScene&,PresenterMetrics&,const Layer3DDrawProvider* layers=nullptr);
namespace particles3d {
// A particle cache (canvas or playback cache builder) is compiling its GPU pipelines: the
// one-time driver shader compile after installing or updating Vecto (particles_3d_vulkan.hpp).
[[nodiscard]] bool pipelines_preparing() noexcept;
}
struct ParticleSolidCasters;
// The nearest surfaces of a 3D Layer region a system merges with by depth (particles-3d-gltf.md
// 4.1): packed linear camera depth bits (11-bit integer RGB channels, zero where no surface was
// drawn) at `origin` in `image`, one texel per device pixel of the drawing canvas from (0,0).
// The system draws either the slab behind those surfaces or the slab in front of them; drawing
// both with the same surface renders once.
struct ParticleSurfaceDepth final {
  sk_sp<SkImage> image;
  // Content identity of the depth (equal identity, equal depth; 0: unknown, the image itself).
  // It keys the split render and its playback cache, so refinements and revisits reuse them.
  std::uint64_t identity{};
  SkIPoint origin{};
  SkISize size{};
  bool behind{};
  // Instead of `image`, a path-traced region's solids and glTF meshes (P3D-006 C): rasterized
  // from the frame's camera straight into the particle image (`origin` and `size` unused).
  std::shared_ptr<const ParticleSolidCasters> solids{};
};
// A 3D Layer body's particle shadows (particles-3d.md 8.6): the layer's shadow grid, built
// before the body draws from every casting system, and those systems' staged simulations.
class ParticleShadows;
// Simulates every system of `frames` that casts into its 3D Layer's particle shadow grid and
// builds the grid, before the body draws any of them; null when no frame reads or casts
// particle shadows. `surfaces`: the layer has Shadow Catchers or meshes, which one casting
// system then darkens unless a casting Gaussian Splat capture does. `solids`: the layer's solids
// and glTF meshes, which shadow its lit particles (P3D-006 C). Pass the result to each
// draw_particles_3d() of the same body.
[[nodiscard]] std::shared_ptr<ParticleShadows> prepare_particle_shadows(
    std::span<const std::shared_ptr<const core::Particle3DFrame>> frames, SceneDrawMetrics&, bool final_quality,
    bool surfaces, const std::shared_ptr<const ParticleSolidCasters>& solids = nullptr);
// `final_quality` (output) replaces the analytic DoF/motion approximations with the
// frame's Output Samples lens/shutter samples (particles-3d.md 8.4/8.5). `shadows` is the
// enclosing 3D Layer body's particle shadow pass, if any.
[[nodiscard]] bool draw_particles_3d(SkCanvas&, const std::shared_ptr<const core::Particle3DFrame>&, SceneDrawMetrics&,
    bool final_quality = false, const ParticleSurfaceDepth* surface = nullptr, const ParticleShadows* shadows = nullptr);
// Starts the one-time GPU preparation `frames` need in `caches` on workers and returns at
// once: false while it runs, true once draw_particles_3d() will not wait for it (or it cannot
// run, so the draw reports why). The preparation is the particle pipeline compile (many
// seconds after installing or updating Vecto) and each Gaussian Splat capture's upload
// staging. A caller outside a progressive draw (a 3D Layer body) waits with this instead of
// letting the draw block its thread.
[[nodiscard]] bool particles_3d_ready(RenderCaches&, GrRecordingContext*,
    std::span<const std::shared_ptr<const core::Particle3DFrame>> frames);
}
