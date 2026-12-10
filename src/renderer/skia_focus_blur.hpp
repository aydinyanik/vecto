#pragma once
// Focus Blur renderer stage: the lens blur (Result, DOF-R2) and the debug views of
// the lens-independent layered scene and of the lens.
#include "vecto/core/document_value_types.hpp"

#include "include/core/SkRefCnt.h"

#include <cstdint>

class SkImage;
class SkSurface;
namespace vecto::core {
struct DrawItem;
struct EvaluatedEffect;
enum class EvaluationQuality : std::uint8_t;
}
namespace vecto::renderer { struct SceneDrawMetrics; }

namespace vecto::renderer::detail {

// Pixels per owner unit of the depth Image of the item's active Depth of Field, or
// 0 when it has none. The effect stage renders such an item at this raster over
// its whole bounds, whatever the zoom, quality tier or view window: the layered
// scene is computed from the image, so every frame, view and cache must see the
// same raster or its layering (and with it the blur) changes between them.
[[nodiscard]] double focus_blur_scene_scale(const core::DrawItem& item);

// Draws the selected view into `output` (same size as `input`). `world` maps the
// owner's coordinates to the scene's; `owner` keys the persistent scene store;
// `quality` sets the blur's sampling density.
[[nodiscard]] bool draw_focus_blur(SkSurface& output, const core::EvaluatedEffect&, const core::Uuid& owner,
                                   core::AffineTransform world, core::Rect bounds, core::Rect source_bounds,
                                   double scale,
                                   core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics&,
                                   const sk_sp<SkImage>& wired_aperture = {});

}  // namespace vecto::renderer::detail
