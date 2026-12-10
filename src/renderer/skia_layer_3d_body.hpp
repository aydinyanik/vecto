#pragma once
#include "skia_layer_3d_draw.hpp"
#include "solid/render/primary_composition.hpp"
#include <functional>
#include <memory>
#include <span>

class SkSurface;
namespace vecto::solid {
struct SolidFrameObject;
}
namespace vecto::renderer {
struct Layer3DSourceSet;
class RenderCaches;
struct Layer3DBodyStats final {
  std::size_t surface_bytes{}, peak_surface_bytes{}, readback_bytes{};
  unsigned readbacks{};
  double readback_ms{};
};
// Invoked on the body owner's thread. GPU callers export the snapshot through
// their shared Vulkan artwork memory path; CPU callers use the host default.
using Layer3DPrefixExport=std::function<std::shared_ptr<const solid::CanvasTexture>(
    const sk_sp<SkImage>&,core::RenderingSpace)>;
enum class Layer3DRegionMode { traced_replacement, raster_foreground };
class Layer3DBodyBuilder final {
 public:
  Layer3DBodyBuilder(std::shared_ptr<const Layer3DSourceSet>,core::Layer3DScope,
      std::shared_ptr<const solid::PrimaryCompositionProgram>,sk_sp<SkSurface>,core::Rect world,
      std::uint64_t generation,std::uint64_t retirement,std::uint64_t session,
       Layer3DPrefixExport = {}, std::optional<solid::FilmMapping> mapping = {},
       std::span<const PreparedLayer3DBody> children = {}, std::uint64_t film_epoch = 0,
       std::shared_ptr<solid::RenderBudget> = {},
       Layer3DRegionMode = Layer3DRegionMode::traced_replacement,
        std::optional<core::CameraView> particle_camera = {}, bool raster_receivers = false,
        // Caches the body draws with. A caller rebuilding bodies (every camera change and
        // refinement) passes its own so 3D Particle Systems keep their simulation and images.
        std::shared_ptr<RenderCaches> caches = {});
  ~Layer3DBodyBuilder();
  // The layer's gathered solids and glTF primitives (solid::SolidFrameInput::objects): they
  // shadow its lit 3D Particle Systems (particles-3d.md 8.6, P3D-006 C). Before advance().
  void particle_solids(std::span<const solid::SolidFrameObject>);
  [[nodiscard]] std::optional<solid::PrimaryRegionInput> advance();
  void accept_region(solid::PrimaryRegionResult,sk_sp<SkImage> device_image = {});
  // Raster foreground and the accumulator are premultiplied linear Rec.709. Each catcher
  // of `shadows` that belongs to this region first darkens the accumulated artwork behind
  // it; the finished body lists them so its draw also darkens the canvas beneath.
  void accept_raster_region(const solid::PrimaryRegionInput&,const sk_sp<SkImage>&,bool signed_delta=false,
      std::span<const Layer3DCatcherShadow> shadows={});
  // The pending raster region has 3D Particle Systems merging with it by depth: request the
  // region with its nearest surface depth (solid::SolidFrameInput::region_depth).
  [[nodiscard]] bool pending_particle_depth() const;
  [[nodiscard]] sk_sp<SkImage> raster_prefix_image() const;
  // A 3D Particle System of this body drew its previous image because its simulation
  // (a replay after an edit or a seek), its image or its environment light was still in
  // work. The finished body is provisional: build it again to show the current particles.
  [[nodiscard]] bool refine_pending() const noexcept;
   [[nodiscard]] PreparedLayer3DBody finish(bool host_pixels = false);
  [[nodiscard]] Layer3DBodyStats stats() const noexcept;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
// `source` as a body seeing it through `camera` draws it: the same copy while `source` lives
// and the camera and `traced` stay, kept in `caches` (the particle draw recognises a repeated
// request by its frame object). With `traced` the path tracer renders the frame's Object
// particles (particles-3d.md 8.7), so the copy leaves them out of the particle image.
[[nodiscard]] std::shared_ptr<const core::Particle3DFrame> body_particle_frame(RenderCaches& caches,
    const std::shared_ptr<const core::Particle3DFrame>& source,const core::CameraView& camera,bool traced);
// Complete result replaces this accumulator, including its alpha. The source is
// sampled raw so signed RGB at alpha zero is not discarded by unpremultiplication.
void replace_region_prefix(SkSurface&,const sk_sp<SkImage>&);
}
