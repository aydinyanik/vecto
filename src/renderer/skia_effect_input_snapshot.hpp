#pragma once
#include "skia_scene_draw.hpp"
#include "include/core/SkRefCnt.h"

class SkImage;
class SkSurface;

namespace vecto::renderer {
// A gesture-owned working-color image. The published scene and visible caches
// remain unchanged. Targets in nested inputs use the same pre-effect boundary;
// other canvases retain their visible image when no target matches.
sk_sp<SkImage> effect_input_snapshot(SkSurface& prototype, const sk_sp<SkImage>& visible,
    const core::EvaluatedScene& scene, const std::vector<core::EffectSelection>& effects,
    core::CanvasCamera camera, double logical_width, double logical_height, double device_scale,
    const CanvasOverlay* overlay, const core::CanvasProjection* projection = nullptr);
namespace detail {
bool effect_input_sampling() noexcept;
bool sampling_effect_input(const core::Uuid& definition, const core::Uuid& effect) noexcept;
}
}
