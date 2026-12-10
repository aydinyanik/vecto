#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct DrawItem; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer { struct SceneDrawMetrics;
namespace detail {
[[nodiscard]] sk_sp<SkShader> color_simplify_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, SceneDrawMetrics&);
}}
