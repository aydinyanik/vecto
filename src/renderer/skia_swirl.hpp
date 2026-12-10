#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkShader;
class SkImage;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> swirl_shader(const core::EvaluatedEffect&, core::Rect bounds,
    core::Rect source, double scale, core::EvaluationQuality, const sk_sp<SkImage>& input);
}
