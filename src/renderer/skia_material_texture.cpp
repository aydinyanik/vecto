#include "skia_material_texture.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/material_object.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"

#include <utility>

namespace vecto::renderer::detail {
namespace {

thread_local std::optional<MaterialTexture> current_texture;

}  // namespace

MaterialTextureScope::MaterialTextureScope(const core::EvaluatedArtboard& board, bool canvas)
    : previous_(current_texture) {
  // Every board replaces the outer one, so a scene drawn inside a Material's graph (Rasterize,
  // Object Image) never draws its items as the outer canvas's texture.
  current_texture.reset();
  if (!canvas || board.material.empty() || board.material_preview_size == 0) return;
  // The canvas draws the preview texture: Output Size limited by the Material's Preview Size.
  const auto extent = core::material_texture_extent(board.width, board.height, board.material_preview_size);
  if (extent.scale > 0.0) current_texture = MaterialTexture{board.material, extent.scale};
}

MaterialTextureScope::~MaterialTextureScope() { current_texture = previous_; }

double material_texture_scale(const core::DrawItem& item) noexcept {
  if (!current_texture || item.owner != current_texture->material) return 0.0;
  return current_texture->scale;
}

SkSamplingOptions material_texture_sampling(double texture_scale, double device_scale) noexcept {
  // At one monitor pixel per texture pixel or more, nearest keeps each texture pixel whole.
  // The small tolerance keeps 100 % (equal scales up to rounding) on the exact path.
  if (device_scale >= texture_scale * (1.0 - 1.0e-9)) return SkSamplingOptions(SkFilterMode::kNearest);
  return SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear);
}

sk_sp<SkImage> material_texture_mipmaps(SkCanvas& target, sk_sp<SkImage> image) {
  if (!image || image->hasMipmaps()) return image;
  if (auto* direct = GrAsDirectContext(target.recordingContext())) {
    if (auto mipmapped = SkImages::TextureFromImage(direct, image, skgpu::Mipmapped::kYes, skgpu::Budgeted::kNo))
      return mipmapped;
    return image;
  }
  if (auto mipmapped = image->withDefaultMipmaps()) return mipmapped;
  return image;
}

}  // namespace vecto::renderer::detail
