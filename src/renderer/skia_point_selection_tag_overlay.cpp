#include "skia_scene_draw_internal.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRSXform.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include <cmath>

namespace vecto::renderer::detail {

bool draw_point_selection_tag_nodes(SkCanvas& canvas,
    std::span<const PathNodeOverlay> nodes, const core::CanvasProjection& projection,
    double device_scale) {
  // One bounded, renderer-local CPU atlas per drawing thread/DPI. No GPU readback;
  // Ganesh uploads the immutable image and batches thousands of marker quads.
  struct Atlas {
    double scale{};
    int tile{};
    sk_sp<SkImage> image;
  };
  auto& atlas = render_caches().get<Atlas>();
  if (!atlas.image || atlas.scale != device_scale) {
    const int tile = static_cast<int>(std::ceil(22.0 * device_scale));
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(tile * 8, tile));
    if (!surface) return false;
    auto* target = surface->getCanvas();
    target->clear(SK_ColorTRANSPARENT);
    SkPaint marker;
    marker.setAntiAlias(true);
    constexpr auto accent = SkColorSetARGB(255, 212, 134, 67);
    for (int variant = 0; variant < 8; ++variant) {
      const float x = static_cast<float>(tile * variant + tile * 0.5);
      const float y = static_cast<float>(tile * 0.5);
      const float half = static_cast<float>(4.5 * device_scale);
      const auto shape = [&] {
        if (variant & 2) target->drawCircle(x, y, half, marker);
        else target->drawRect(SkRect::MakeLTRB(x - half, y - half, x + half, y + half), marker);
      };
      marker.setStyle(SkPaint::kFill_Style);
      constexpr auto member = SkColorSetARGB(255, 93, 219, 236);
      const auto color = (variant & 1) ? accent : (variant & 4) ? member : SK_ColorWHITE;
      marker.setColor(color); shape();
      marker.setStyle(SkPaint::kStroke_Style);
      marker.setStrokeWidth(static_cast<float>(1.5 * device_scale));
      marker.setColor((variant & 4) && !(variant & 1) ? member : accent); shape();
    }
    atlas = {device_scale, tile, surface->makeImageSnapshot()};
    if (!atlas.image) return false;
  }
  std::vector<SkRSXform> transforms;
  std::vector<SkRect> textures;
  transforms.reserve(nodes.size()); textures.reserve(nodes.size());
  // Overlay space, which a rotated view turns before it reaches the device.
  const SkIRect clip = canvas.getLocalClipBounds().roundOut();
  const float half = static_cast<float>(atlas.tile) * 0.5F;
  for (const auto& node : nodes) {
    const auto point = projection.world_to_physical(node.anchor);
    const float x = static_cast<float>(point.x), y = static_cast<float>(point.y);
    if (x + half < clip.left() || y + half < clip.top() ||
        x - half > clip.right() || y - half > clip.bottom()) continue;
    const int variant = (node.selected ? 1 : 0) | (node.live_corner ? 2 : 0) |
                        (node.tag_member ? 4 : 0);
    transforms.push_back(SkRSXform::Make(1, 0, x - half, y - half));
    textures.push_back(SkRect::MakeXYWH(static_cast<float>(variant * atlas.tile), 0,
        static_cast<float>(atlas.tile), static_cast<float>(atlas.tile)));
  }
  canvas.drawAtlas(atlas.image.get(), SkSpan<const SkRSXform>{transforms.data(), transforms.size()},
      SkSpan<const SkRect>{textures.data(), textures.size()}, {}, SkBlendMode::kSrcOver,
      SkSamplingOptions(SkFilterMode::kLinear), nullptr, nullptr);
  return true;
}

} // namespace vecto::renderer::detail
