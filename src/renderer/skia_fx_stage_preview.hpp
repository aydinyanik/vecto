#pragma once
#include "skia_scene_draw.hpp"
namespace vecto::renderer {
// The wipe line through two handles, normalized to the canvas extent (0..1).
// With start above end, A fills the screen-left side and B the right; rotating
// either handle turns that half-plane with the line.
struct FxStageWipe {
  core::Point start{.5, .15};
  core::Point end{.5, .85};
  friend bool operator==(const FxStageWipe&, const FxStageWipe&) = default;
};
// Canvas-only GPU replay; uses the normal working-color and display pipeline.
// mode: 0 A, 1 wipe, 2 B, 3 auto-gained difference |A - B|, 4 auto-gained signed A - B.
std::shared_ptr<const CanvasPreview> make_fx_stage_preview(
    std::shared_ptr<const core::EvaluatedScene> a, std::shared_ptr<const core::EvaluatedScene> b,
    core::Rect frame, core::CanvasCamera camera, const CanvasOverlay& appearance, int mode, FxStageWipe wipe);
}
