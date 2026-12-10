#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
#include <memory>
#include <string_view>
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core {
struct AffineTransform; struct EvaluatedEffect; struct EvaluatedScene; struct Rect; enum class EvaluationQuality : std::uint8_t;
}
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Refine Matte: trimap-based closed-form matting on the GPU. Keep and Remove
// hints (Field maps or world-anchored drawn captures) build a trimap; unknown
// alpha minimizes the matting Laplacian energy, solved coarse to fine with
// guided upsampling and over-relaxed Jacobi sweeps that recompute each 3x3
// color-line window in registers. Decontaminate unmixes a push-pull estimate of
// the background color. No pass reads back to the CPU. Scribbles with a bound
// segmentation map solve the Edge Band around the segmented outline.
[[nodiscard]] sk_sp<SkShader> refine_matte_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds, double scale,
    core::EvaluationQuality, const core::AffineTransform& owner_world, const sk_sp<SkImage>& input, SceneDrawMetrics&);
// A hint's coverage as premultiplied gray: the named Field map when bound, else
// the world-anchored drawn capture.
[[nodiscard]] sk_sp<SkImage> refine_matte_hint_coverage(SkSurface&, const core::EvaluatedEffect&, std::string_view map,
    const std::shared_ptr<const core::EvaluatedScene>& scene, core::Rect bounds, double scale,
    const core::AffineTransform& owner_world, int width, int height, SceneDrawMetrics&);
}
}
