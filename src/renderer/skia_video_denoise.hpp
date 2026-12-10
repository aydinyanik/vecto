#pragma once
#include "skia_keying.hpp"
namespace vecto::core { struct DrawItem; }
namespace vecto::renderer::detail {
sk_sp<SkShader> video_denoise_shader(SkSurface&, const core::DrawItem&, const core::EvaluatedEffect&,
    core::Rect, double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&, std::uint64_t pass = 0);
}
