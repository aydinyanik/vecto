#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core {
struct DrawItem; struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// NaN Cleanup: repairs pixels whose channels are NaN or Inf. A frame the decoder found
// clean passes through without GPU work; defects take the push-pull fill of the
// surrounding valid pixels, the same pixel of the previous or next frame, or one color.
[[nodiscard]] sk_sp<SkShader> nan_cleanup_shader(SkSurface&, const core::DrawItem&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&);
}
}
