#pragma once
// Thickness Fill values (docs/features/thickness.md): the exact local thickness at
// every device pixel centre of the visible fill, in the world metric of the fill's
// Self silhouette or Source. Computed by GPU compute where the canvas context
// offers it (Linux Vulkan) and by the CPU engine otherwise.
#include "vecto/core/evaluator.hpp"

#include "include/core/SkRefCnt.h"
#include "include/core/SkShader.h"

#include <memory>
#include <vector>

class SkCanvas;

namespace vecto::renderer::detail {

// Local-space shader whose r + g / 2048 is thickness / scale (a hi/lo half pair).
struct ThicknessValues final {
  sk_sp<SkShader> shader;
  float scale{};
  bool failed{};  // A resource failure, distinct from an empty region with nothing to measure.
};

[[nodiscard]] ThicknessValues thickness_values_shader(
    const core::FillMaterialIntent& material, const core::DrawItem& item,
    const std::shared_ptr<const core::CanonicalPath>& self,
    const std::vector<core::EvaluatedSdfSource>& sources, SkCanvas& canvas);

}  // namespace vecto::renderer::detail
