#pragma once
#include "product_canvas_path_tracer.hpp"
#ifdef VECTO_HAS_SOLID_RENDER
#include "../../renderer/particles_3d_objects.hpp"
#include "../../renderer/skia_layer_3d_body.hpp"
#include "../../renderer/skia_layer_3d_sources.hpp"
#include "../../renderer/skia_render_caches.hpp"
#include "solid/render/solid_frame_input.hpp"
#include <unordered_map>
namespace vecto::ui::windows {
struct PathTracerRegionState final {
  solid::PrimaryRegionInput request;
  sk_sp<SkImage> image;
  std::shared_ptr<void> allocation;
  std::uint64_t presentation{};
  unsigned samples{}, divisor{};
  bool requested{};
};
struct PathTracerLayerState final {
  core::Layer3DScope scope;
  std::optional<PathTracerController::View> view;
  std::shared_ptr<const renderer::Layer3DSourceSet> sources;
  solid::SolidFrameInput input;
  core::Rect world;
  std::uint64_t generation{}, retirement{}, film_epoch{}, prefix_chain{};
  bool submitted{}, suspended{true}, dirty{true};
  // The submitted pose has no image yet; `deferred`: a newer edit waits for it.
  bool awaiting_first_image{}, deferred{};
  double submitted_seconds{};
  std::unique_ptr<renderer::Layer3DBodyBuilder> builder;
  // Render caches every rebuilt body of this layer draws with, as the raster preview keeps them:
  // its 3D Particle Systems keep their GPU pipelines and simulation. A fresh cache per body
  // prepared the particle pipelines again on every rebuild ("Preparing 3D particles").
  std::shared_ptr<renderer::RenderCaches> caches = std::make_shared<renderer::RenderCaches>();
  // The Object particles of the layer's 3D Particle Systems as path-tracer instances
  // (particles-3d.md 8.7), exported from the simulations `caches` holds. Declared after
  // `caches`: its GPU records are released first. `object_note` says why instances are missing.
  std::shared_ptr<renderer::ParticleObjectExports> object_exports = std::make_shared<renderer::ParticleObjectExports>();
  std::string object_note;
  std::optional<renderer::PreparedLayer3DBody> ready;
  std::unordered_map<core::Layer3DRegionKey, PathTracerRegionState, core::Layer3DRegionKeyHash> regions;
  std::size_t body_reservation_bytes{};
  std::size_t preview_pixels{};
  bool memory_stopped{}; // An allocation exceeded the budget; retried on the next view/transport change.
  std::string error;
};
[[nodiscard]] std::size_t layer_body_reservation(const core::Layer3DScope&, unsigned width, unsigned height);
[[nodiscard]] bool same_view(const PathTracerController::View&, const PathTracerController::View&) noexcept;
[[nodiscard]] bool same_layer_transport(const core::Layer3DRevisions&, const core::Layer3DRevisions&) noexcept;
[[nodiscard]] bool same_region_request(const solid::PrimaryRegionInput&, const solid::PrimaryRegionInput&) noexcept;
[[nodiscard]] bool matches_region_completion(const PathTracerLayerState&, const solid::SolidFrameCompletion&) noexcept;
} // namespace vecto::ui::windows
#endif
