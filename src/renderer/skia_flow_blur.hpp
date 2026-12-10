#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <string_view>
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
[[nodiscard]] sk_sp<SkImage> image_flow_guide(SkSurface&, const core::EvaluatedEffect&, core::Rect,
    double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&,
    std::string_view radius_property, double radius);
// The guide is derived once from the original linear input and shared by all color-coordinate passes.
[[nodiscard]] sk_sp<SkImage> flow_blur_guide(SkSurface&, const core::EvaluatedEffect&, core::Rect,
    double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> flow_blur_shader(const core::EvaluatedEffect&, core::Rect, double scale,
    core::EvaluationQuality, const sk_sp<SkImage>& samples, const sk_sp<SkImage>& guide,
    const sk_sp<SkImage>& original);
}
}
