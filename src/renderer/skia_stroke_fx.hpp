#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Stroke FX: the band around the input's alpha silhouette, filled with the
// effect's color, gradient or pattern. Returns only the stroke layer; the shared
// Light & Shadow stage composites it with Blend Mode (behind the input for an
// Outside stroke). `source` is the owner-local artwork frame that anchors
// gradients and patterns. GPU only, no readbacks.
[[nodiscard]] sk_sp<SkShader> stroke_fx_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds,
    core::Rect source, double scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics&);
// Whether the stroke layer draws behind the input instead of over it.
[[nodiscard]] bool stroke_fx_behind(const core::EvaluatedEffect&) noexcept;
}
}
