#include "skia_scene_draw_internal.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRSXform.h"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <cmath>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {
bool eligible(const core::DrawItem& item) {
  return item.halftone_mark && item.generated_instance && item.path && item.paint_visible &&
      !item.stale && !item.appearance_resolved && item.appearance_layers.empty() &&
      item.appearance_program.empty() && item.style_program.empty() && !item.stroke &&
      !item.local_clip && !item.local_clip_path && item.image_key.empty() && !item.filter_input &&
      !item.text_layout && !item.text_paint_plan && !item.continuous_blend_owner &&
      item.role == core::DrawRole::fill && !item.instance_show_index &&
      item.instance_viewport_display == core::ClonerViewportDisplay::full;
}
struct Atlas {
  std::shared_ptr<const core::CanonicalPath> path;
  int tile{};
  double density{};
  core::Point origin;
  sk_sp<SkImage> image;
};
// Same renderer-local atlas technique as point markers. Eight CPU images, at
// most 512 square with mipmaps; immutable uploads, no context ownership/readback.
struct Atlases : std::vector<Atlas> {};
const Atlas* atlas_for(const std::shared_ptr<const core::CanonicalPath>& path,
                      int tile, SceneDrawMetrics& metrics) {
  auto& atlases = render_caches().get<Atlases>();
  for (const auto& atlas : atlases) if (atlas.path == path && atlas.tile == tile) return &atlas;
  const auto bounds = path->bounds;
  const auto extent = std::max(bounds.width, bounds.height);
  if (!(extent > 0)) return nullptr;
  auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(tile, tile));
  if (!surface) return nullptr;
  Atlas atlas{path, tile, (tile-4)/extent, {}, {}};
  atlas.origin = {bounds.x-2/atlas.density, bounds.y-2/atlas.density};
  auto* target = surface->getCanvas();
  target->clear(SK_ColorTRANSPARENT);
  target->scale(atlas.density, atlas.density);
  target->translate(-atlas.origin.x, -atlas.origin.y);
  SkPaint paint; paint.setAntiAlias(artwork_antialias()); paint.setColor(SK_ColorWHITE);
  target->drawPath(cached_sk_path(path, metrics), paint);
  const auto image = surface->makeImageSnapshot();
  if (!image) return nullptr;
  atlas.image = image->withDefaultMipmaps();
  if (!atlas.image) return nullptr;
  if (atlases.size() == 8) atlases.erase(atlases.begin());
  atlases.push_back(std::move(atlas));
  return &atlases.back();
}
}
void clear_halftone_batch_cache() noexcept { render_caches().get<Atlases>().clear(); }

std::size_t draw_halftone_batch(SkCanvas& canvas, std::span<const core::DrawItem> items,
    core::AffineTransform board_inverse, SceneDrawMetrics& metrics) {
  // The caller selects the viewport paint policy independently of geometry
  // quality. Complex appearances/non-similarity transforms stay canonical.
  if (items.size() < 32 || !eligible(items.front())) return 0;
  thread_local std::vector<SkRSXform> transforms;
  thread_local std::vector<SkRect> textures;
  thread_local std::vector<SkColor> colors;
  transforms.clear(); textures.clear(); colors.clear();
  const auto& first = items.front();
  double largest{};
  std::optional<core::Color> previous_color;
  SkColor packed{};
  for (const auto& item : items.first(std::min<std::size_t>(items.size(), 4096))) {
    if (!eligible(item) || item.path != first.path || item.owner != first.owner ||
        item.artboard_owner != first.artboard_owner || item.composite_scopes != first.composite_scopes) break;
    const auto m = core::compose(board_inverse, item.world_matrix);
    const auto scale = std::hypot(m.a, m.b);
    if (!(scale > 0) || std::abs(m.c+m.b) > scale*1e-9 || std::abs(m.d-m.a) > scale*1e-9) break;
    if (!previous_color || *previous_color != item.color) {
      const auto color = core::color_in_space(item.color, core::ColorSpace::srgb);
      if (color.red < 0 || color.red > 1 || color.green < 0 || color.green > 1 ||
          color.blue < 0 || color.blue > 1 || color.alpha < 0 || color.alpha > 1) break;
      packed = SkColor4f{float(color.red), float(color.green), float(color.blue), float(color.alpha)}.toSkColor();
      previous_color = item.color;
    }
    transforms.push_back(SkRSXform::Make(m.a, m.b, m.tx, m.ty));
    colors.push_back(packed);
    largest = std::max(largest, scale);
  }
  if (transforms.size() < 32) return 0;
  const auto extent = std::max(first.path->bounds.width, first.path->bounds.height);
  const auto pixels = largest*extent*canvas.getTotalMatrix().getMaxScale();
  if (!std::isfinite(pixels) || pixels > 128) return 0;
  int tile = 32;
  while (tile < 512 && tile-4 < pixels*2) tile *= 2;
  const auto* atlas = atlas_for(first.path, tile, metrics);
  if (!atlas) return 0;
  for (auto& transform : transforms) {
    transform.fTx += transform.fSCos*atlas->origin.x-transform.fSSin*atlas->origin.y;
    transform.fTy += transform.fSSin*atlas->origin.x+transform.fSCos*atlas->origin.y;
    transform.fSCos /= atlas->density; transform.fSSin /= atlas->density;
  }
  textures.assign(transforms.size(), SkRect::MakeWH(tile, tile));
  SkPaint paint;
  // Atlas vertex colors have display-sRGB precision. Convert back to Vecto's
  // untagged linear working space after modulation, including fractional alpha.
  paint.setColorFilter(SkColorFilters::SRGBToLinearGamma());
  canvas.drawAtlas(atlas->image.get(), SkSpan<const SkRSXform>{transforms.data(), transforms.size()},
      SkSpan<const SkRect>{textures.data(), textures.size()}, SkSpan<const SkColor>{colors.data(), colors.size()},
      SkBlendMode::kModulate, SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear), nullptr, &paint);
  metrics.items_visited += transforms.size();
  ++metrics.draw_calls;
  return transforms.size();
}
}
