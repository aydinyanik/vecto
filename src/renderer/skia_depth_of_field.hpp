#pragma once

#include "skia_scene_draw.hpp"
#include "vecto/core/spatial_scene.hpp"

#include "include/core/SkMatrix.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"

#include <functional>
#include <memory>

class SkCanvas;
class SkShader;

namespace vecto::renderer::detail {

// One camera depth-of-field card, rendered and prefiltered once per frame. The
// shader resolves the card plane's per-pixel blur in destination device space.
struct DepthOfFieldLayer final {
  sk_sp<SkShader> shader;
  SkIRect output{}; // Device pixels; empty when nothing is visible.
  double outset{};  // World-space blur reach used to widen split fragment clips.
  core::BlendMode blend_mode{core::BlendMode::normal};
};
struct DepthOfFieldCard final {
  std::vector<std::shared_ptr<DepthOfFieldLayer>> layers;
  SkMatrix device;  // the card's world -> device matrix it was prepared for
};

// Null when the card is sharp at this device scale: draw it unmodified. `clip`: the device region
// it is drawn into (default: the target's clip), e.g. every lens layer of a card (TRACK-004).
[[nodiscard]] std::shared_ptr<const DepthOfFieldCard> prepare_depth_of_field(
    SkCanvas& target, const core::DrawItem& card, core::EvaluationQuality quality,
    const std::function<void(SkCanvas&, const core::DrawItem&)>& draw_card, SceneDrawMetrics& metrics,
    const SkIRect* clip = nullptr);

// `split`: the card has several depth fragments, so seams keep exact clips. The target may be another
// canvas than the one it was prepared on (a lens layer of the same device region): its matrix relative
// to the prepared one places the prefiltered card.
void draw_depth_of_field(SkCanvas& target, const DepthOfFieldCard& card,
                         const core::SpatialFragment& fragment, bool split,
                         SceneDrawMetrics& metrics);

}  // namespace vecto::renderer::detail
