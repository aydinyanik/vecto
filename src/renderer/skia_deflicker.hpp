#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <string>
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core {
struct DrawItem; struct EvaluatedEffect; struct Rect; struct AffineTransform; enum class EvaluationQuality : std::uint8_t;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// GPU-only Deflicker over the captured window of neighbouring frames: a smooth
// lighting gain toward the window's consensus, then a robust motion-matched
// detail consensus. Without neighbours the input passes through unchanged.
[[nodiscard]] sk_sp<SkShader> deflicker_shader(SkSurface&, const core::DrawItem&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&);
// A captured temporal frame of `item` in this stage's raster (the size of `like`), shared
// by the temporal FX that read neighbouring frames.
[[nodiscard]] sk_sp<SkImage> draw_frame(SkSurface& target, const core::DrawItem& item,
    const core::AffineTransform& to_owner, core::Rect bounds, double scale, core::EvaluationQuality,
    const sk_sp<SkImage>& like, SceneDrawMetrics&);
// The raster domain key of a captured frame for the temporal raster cache.
[[nodiscard]] std::string domain_identity(core::Rect bounds, double scale, core::EvaluationQuality,
    const core::AffineTransform& to_owner, bool original);
}
}
