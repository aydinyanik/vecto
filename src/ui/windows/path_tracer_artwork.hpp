#pragma once
// The path tracer's artwork planes for one canvas: the traced artboard's non-3D
// artwork (physical z=0 plus a camera-only proxy) and each other spatial card. Unique
// source textures share solid::kCanvasTexelBudget (solid::fit_artwork_rasters lowers each source's
// resolution alike when exceeded); a Material channel capture is drawn at its Material's
// Output Size instead, outside that budget (MAT-013). For the NVIDIA renderer the presenter's Ganesh
// context rasterizes them into exportable images CUDA imports (no readback). The CPU
// renderer (or a CUDA device that is not the presenter's) needs host copies: a
// dedicated thread renders those with its own non-interactive Ganesh output context
// and reads them back there, never on the UI thread; clear() cancels its work without
// waiting, only destruction joins it. Textures are cached per source and re-rendered
// only when the source's evaluated paint changes (core::same_draw_item and its paint
// scopes).
#include "solid/render/solid_frame_gather.hpp"
#include "renderer/skia_material_field.hpp"
#include "vecto/core/evaluator.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::renderer { struct Layer3DSourceIndex; }
namespace vecto::ui::windows {
class PathTracerArtwork final {
 public:
  // `host_ready` runs on the host-copy thread when a copy arrived; it must only
  // schedule work (a new submission on the UI thread).
  explicit PathTracerArtwork(std::function<void()> host_ready);
  ~PathTracerArtwork();
  PathTracerArtwork(const PathTracerArtwork&) = delete;
  PathTracerArtwork& operator=(const PathTracerArtwork&) = delete;
  // `material_scene`: a Material channel capture (EvaluatedScene::material_channels) whose
  // items `gather` indexes, drawn in place of `scene`'s for `material_source`.
  // Representations of `gather`: physical artwork, its optional camera-only proxy,
  // then spatial cards in draw order. Both ordinary planes share the source texture.
  // `device`: the Vulkan device whose exported images the NVIDIA renderer imports
  // (none without interop). `host`: the renderer also needs host copies; a plane
  // without any texture yet is left out until its copy arrives. UI thread; never waits.
  [[nodiscard]] std::vector<solid::SolidArtworkPlane> planes(const core::EvaluatedScene& scene,
      const solid::SolidGather& gather, const core::CameraView& camera,
      const std::optional<std::array<unsigned char,16>>& device, bool host,
      std::shared_ptr<const renderer::Layer3DSourceIndex> = {}, const core::GltfTextureBinding* material_source = nullptr,
      const core::EvaluatedScene* material_scene = nullptr);
  [[nodiscard]] std::vector<solid::SolidMaterialArtwork> material_textures(const core::EvaluatedScene&,
      const solid::SolidGather&,const core::CameraView&,const std::optional<std::array<unsigned char,16>>&,
      bool host,std::shared_ptr<const renderer::Layer3DSourceIndex> = {},
      std::shared_ptr<solid::RenderBudget> = {},const char* renderer="path-tracer");
  // The last rendering error, empty when every plane rendered.
  [[nodiscard]] const std::string& error() const noexcept { return error_; }
  [[nodiscard]] bool ready() const noexcept { return ready_; }
  void clear() noexcept;

 private:
  bool ready_{};
  renderer::MaterialFieldBakeCache field_maps_;
  // A plane's evaluated paint. Retaining the scene's items keeps their shared paint
  // storage alive, so pointer comparisons inside same_draw_item stay meaningful.
  struct Key final {
    core::EvaluatedSharedVector<core::DrawItem> retained;
    std::vector<std::size_t> items;
    std::vector<core::EvaluatedPaintScope> scopes;
    std::vector<double> values;
    unsigned width{}, height{};
    double scale{}; // Texels per workspace unit (solid::ArtworkRaster).
    core::EvaluationQuality quality{};
    core::RenderingSpace space{core::RenderingSpace::acescg}; // Textures carry the rendering space.
  };
  struct Entry final {
    Key key;
    std::shared_ptr<const solid::CanvasTexture> texture;
    std::uint64_t host_job{}; // Pending host copy (0: none requested).
    bool host_failed{};       // Not retried until the plane changes.
    bool material{};          // A Material channel capture: outside kCanvasTexelBudget (MAT-013).
  };
  struct Host;
  [[nodiscard]] static bool same(const Key& cached, const Key& next);
  std::unordered_map<std::string, Entry> cache_;
  std::unique_ptr<Host> host_;
  std::function<void()> host_ready_;
  std::string error_;
  std::shared_ptr<const std::uint8_t> scene_identity_;
};
}
