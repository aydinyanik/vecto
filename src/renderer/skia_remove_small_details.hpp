#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer { struct SceneDrawMetrics;
namespace detail {
// Exact at the incoming FX raster: neither resamples it nor changes upstream FX
// resolution. `scale` converts Maximum Area from local square units to pixels.
[[nodiscard]] sk_sp<SkShader> remove_small_details_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input, SceneDrawMetrics&);
}}
