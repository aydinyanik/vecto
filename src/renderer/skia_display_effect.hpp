#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> display_shader(const core::EvaluatedEffect&, core::Rect, double,
    const sk_sp<SkImage>&);
}
