#pragma once
#include "skia_graph_side_image.hpp"

#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer { struct SceneDrawMetrics; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> st_map_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, core::Rect source_bounds, double scale, core::EvaluationQuality,
    const sk_sp<SkImage>& input, SceneDrawMetrics&, const GraphSideImage& wired_source = {});
}
