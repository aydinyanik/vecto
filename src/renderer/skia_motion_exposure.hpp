#pragma once
// Motion Blur exposures. An exposure adds one image under a set of transform taps.
// Object motion replays the stage's own input; Object + deformation replays evaluated
// snapshots of other shutter times (docs/slices/FX-012-deformation-motion-blur.md).
#include "include/core/SkRefCnt.h"
#include "include/core/SkSize.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class SkBlender;
class SkCanvas;
class SkImage;

namespace vecto::core {
struct EvaluatedEffect;
struct EvaluatedEchoSample;
struct Point;
struct Rect;
enum class EvaluationQuality : std::uint8_t;
}

namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {

// One pass draws `image` under every sample's transform. Each sample counts by its
// `opacity` times `weight`. `image_origin` is where the image's first pixel lies in the
// stage's space; the stage itself starts at `bounds` and is `stage` pixels large. A null
// `blender` replaces the target, otherwise it combines with it. At most 128 samples.
void draw_motion_exposure(SkCanvas& target, const core::EvaluatedEchoSample* samples,
                          std::size_t sample_count, const sk_sp<SkImage>& image,
                          core::Point image_origin, SkISize stage, core::Rect bounds,
                          double raster_scale, float weight, sk_sp<SkBlender> blender,
                          SceneDrawMetrics& metrics);

// The exposures of one Object + deformation stage. Borrows its arguments for the stage draw.
class MotionBlurSnapshotStage final {
 public:
  // `shared` says several exposures replay the same snapshots (the copies of Anchored):
  // the snapshots are then drawn once, into one atlas, and every exposure is a single pass.
  MotionBlurSnapshotStage(SkCanvas& stage, const core::EvaluatedEffect& effect,
                          const sk_sp<SkImage>& original, core::Rect bounds, double raster_scale,
                          core::EvaluationQuality quality, bool shared, SceneDrawMetrics& metrics);
  ~MotionBlurSnapshotStage();
  MotionBlurSnapshotStage(const MotionBlurSnapshotStage&) = delete;
  MotionBlurSnapshotStage& operator=(const MotionBlurSnapshotStage&) = delete;

  // Replaces `target` (the stage, or a surface of its size) with one exposure. Each tap's
  // `opacity` is its weight; its `item` names the snapshot it replays, none the stage input.
  void expose(SkCanvas& target, const std::vector<core::EvaluatedEchoSample>& taps);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace detail
}  // namespace vecto::renderer
