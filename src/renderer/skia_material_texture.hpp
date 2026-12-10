#pragma once
// Material artboards on the canvas (docs/features/procedural-materials.md, MAT-013).
//
// While a board holding a Material draws on the canvas, the Material's graph image (its Main
// output, or the Channel Picker's channel) renders once at the board's preview texture scale
// (Output Size limited by the Material's Preview Size) over its whole frame, and the effect
// cache keeps that image. Zoom and pan draw the
// kept image again without running the graph: nearest sampling past one texture pixel per
// monitor pixel, mipmaps below. An edit or another preview texture size makes a new image, which
// replaces the Material's previous one. The texture renders at Final quality, as an export
// does, so the Preview and Final frames after an edit share one render. Interactive frames
// (edit drags, playback) and the playback cache's range fill draw only as large as the view
// needs, at most the preview texture size.
//
// Output renders, captures and nested scene draws never draw a Material texture: they keep
// their own resolution.

#include "vecto/core/document_value_types.hpp"

#include "include/core/SkRefCnt.h"
#include "include/core/SkSamplingOptions.h"

#include <optional>

class SkCanvas;
class SkImage;

namespace vecto::core {
struct DrawItem;
struct EvaluatedArtboard;
}  // namespace vecto::core

namespace vecto::renderer::detail {

struct MaterialTexture final {
  core::Uuid material;
  double scale{};  // texture pixels per document unit
};

// Makes `board`'s Material the canvas texture of the items drawn while it lives. With `canvas`
// false (output renders, nested scene draws) or no Material on the board, no item is one.
class MaterialTextureScope final {
 public:
  MaterialTextureScope(const core::EvaluatedArtboard& board, bool canvas);
  ~MaterialTextureScope();
  MaterialTextureScope(const MaterialTextureScope&) = delete;
  MaterialTextureScope& operator=(const MaterialTextureScope&) = delete;

 private:
  std::optional<MaterialTexture> previous_;
};

// The texture scale `item` draws its graph image at: the Output Size scale while it is the
// Material of the board drawing on the canvas, else 0.
[[nodiscard]] double material_texture_scale(const core::DrawItem& item) noexcept;

// How a Material texture at `texture_scale` draws at `device_scale`: whole texture pixels as
// squares when each covers at least one device pixel, trilinear mipmaps when reduced.
[[nodiscard]] SkSamplingOptions material_texture_sampling(double texture_scale, double device_scale) noexcept;

// `image` with mipmaps for reduced drawing, made once when the texture is rendered: a GPU copy
// whose levels Ganesh builds on the GPU (no readback), raster mipmaps on a raster canvas.
// `image` itself when no mipmapped copy can be made.
[[nodiscard]] sk_sp<SkImage> material_texture_mipmaps(SkCanvas& target, sk_sp<SkImage> image);

}  // namespace vecto::renderer::detail
