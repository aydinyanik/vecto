#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct DrawItem; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer { struct SceneDrawMetrics;
namespace detail {
// The working pixel grid: owner units for vector artwork, or a linked image's own
// pixels (density in pixels per owner unit, anchored at its origin) so its stair
// steps reach the filter without resampling.
struct EdgeSmoothingGrid final { double density{1}, origin_x{}, origin_y{}; };
[[nodiscard]] bool has_edge_smoothing(const core::DrawItem&);
[[nodiscard]] EdgeSmoothingGrid edge_smoothing_grid(const core::DrawItem&);
// Snaps object-anchored effect raster bounds outward to whole texels of `scale`,
// on the owner grid or, for Edge Smoothing of a linked image, the image's pixels.
[[nodiscard]] core::Rect anchored_raster_bounds(const core::DrawItem&, core::Rect bounds, double scale);
[[nodiscard]] double edge_smoothing_raster_scale(const core::DrawItem&, core::Rect,
    core::EvaluationQuality, double fallback);
[[nodiscard]] sk_sp<SkShader> edge_smoothing_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, SceneDrawMetrics&, EdgeSmoothingGrid grid = {});
}}
