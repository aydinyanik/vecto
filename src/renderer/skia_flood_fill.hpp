#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer { struct SceneDrawMetrics;
namespace detail {
class EffectWrap;
// Flood Fill (texture-maps.md section 6): one value per island of `input`, on the
// GPU with no readback. Exact at the stage raster; inside a wrapping Pattern
// (`wrap` active) the tile is labelled as a torus at about the raster's density and
// resampled to the stage. The result keeps the input's alpha.
[[nodiscard]] sk_sp<SkShader> flood_fill_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds,
    double scale, const EffectWrap* wrap, const sk_sp<SkImage>& input, SceneDrawMetrics&);
}}
