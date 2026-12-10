#pragma once
// Redistortion of 3-D artwork drawn through a camera with lens distortion (TRACK-004; motion-tracking.md
// 12.2; core camera_lens.hpp). The artwork is rendered in the camera's ideal (pinhole) domain into
// device-space layers bounded by the visible distorted region, then composited through the Lens
// Distortion effect's shader (Distort direction, the exact camera adapter): distortion applied once,
// the optical reference = the camera's focal length and principal point, never artwork bounds. Both
// qualities use the same mapping; Final adds the effect's footprint integration. No readback.
//
// Layer bounds (review M2): the ideal region a visible output samples is the preimage of the output's
// boundary inside the lens's domain plus the preimage of the domain's edge inside the output (both
// bounded: the domain disc and the clip's preimage), never the whole ideal content. Memory is bounded
// per draw: one layer of at most B = `camera_lens_layer_budget(clip)` pixels (twice the clip's area,
// at least 1 Mpx, sides <= 16384). A preimage larger than that (zoomed views of content near a fold
// or a fisheye's image circle, where the lens compresses the ideal image) is split into at most four
// nested levels around the principal point: the inner one at full resolution (B), each outer one (B/4)
// at the resolution the lens needs at the inner one's edge (the largest singular value of its
// Jacobian), halving at least per level; the last level always covers the rest (at the budget's
// resolution if it must). At most 1.75 B pixels (F16; plus each level's rounding to whole pixels) per draw. Every output pixel is filled by exactly
// one level (non-antialiased clip partition).
#include "skia_scene_draw.hpp"
#include "vecto/core/camera_lens.hpp"

#include "include/core/SkRect.h"

#include <functional>
#include <vector>

class SkCanvas;
class SkPaint;

namespace vecto::renderer::detail {
// `lens`: in the canvas's current (pre-matrix) coordinates; `ideal_bounds`: the artwork's bounds there
// (the ideal image). `composite`: the paint that composites the redistorted layer (null: source-over).
// False when the canvas matrix cannot carry the lens (perspective or anisotropic) or a layer could not
// be allocated: nothing is drawn, and the caller draws that piece without the lens (and counts it in
// SceneDrawMetrics::camera_lens_fallbacks).
[[nodiscard]] bool draw_through_camera_lens(SkCanvas& target, const core::SpatialLens& lens, core::Rect ideal_bounds,
    core::EvaluationQuality quality, const SkPaint* composite, const std::function<void(SkCanvas&)>& draw_ideal,
    SceneDrawMetrics& metrics);

// The device region (the canvas's device pixels) the lens layer of `ideal_bounds` samples, when it is
// one full-resolution layer (none otherwise, or when nothing is visible or the canvas cannot carry the
// lens): a card's depth of field prepared once for this region serves every lens layer of that card.
[[nodiscard]] std::optional<SkIRect> camera_lens_source(const SkCanvas& target, const core::SpatialLens& lens, core::Rect ideal_bounds);

// One redistortion plan in device pixels (tests and diagnostics): the distorted output region (clipped)
// and the ideal source levels that feed it, innermost first. A level fills the output pixels inside its
// `region` polygon not filled by an inner level; the last level's region is empty (everything left).
struct CameraLensLevel final {
  core::Rect source;                // ideal device rectangle
  double scale{1};                  // layer pixels per device pixel
  std::vector<core::Point> region;  // output polygon (device pixels)
};
struct CameraLensPlan final {
  core::Rect output;
  std::vector<CameraLensLevel> levels;
  std::size_t layer_pixels{};       // all levels together
  bool reduced{};                   // the last level holds less resolution than the lens needs there
};
[[nodiscard]] double camera_lens_layer_budget(core::Rect clip) noexcept;
// `lens`: in device pixels. None when nothing of the content is visible.
[[nodiscard]] std::optional<CameraLensPlan> camera_lens_plan(const core::SpatialLens& lens, core::Rect ideal_device, core::Rect clip,
                                                             double budget);
// A near-plane crossing can have no finite projected content bounds. Compute the
// visible preimage directly, retaining the same domain and allocation limits.
[[nodiscard]] std::optional<CameraLensPlan> camera_lens_plan(const core::SpatialLens&, std::nullopt_t, core::Rect clip, double budget);
} // namespace vecto::renderer::detail
