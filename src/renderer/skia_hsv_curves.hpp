#pragma once
#include "include/core/SkRefCnt.h"
#include <array>
class SkImage;
class SkShader;
namespace vecto::core { struct EvaluatedEffect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> hsv_curves_shader(const core::EvaluatedEffect&,
    const sk_sp<SkImage>& input, const std::array<sk_sp<SkShader>, 7>& parameters);
}
