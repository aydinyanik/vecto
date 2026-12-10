#pragma once
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include <optional>

class SkCanvas;
namespace vecto::renderer {
struct SceneDrawMetrics;
}
namespace vecto::renderer::detail {
// Dense bidirectional optical flow between two working-space frames of equal size.
// All passes are GPU fragment work on the destination's recording context; no
// result is ever read back to the CPU.
struct FlowSettings final {
  int downscale_shift{1};      // finest flow level = source >> shift
  int max_width{0};            // optional on-screen bound for the finest level (0 = none)
  int coarsest_extent{48};     // smallest level's shorter side (Motion Range)
  int search_iterations{6};    // inverse-search Gauss-Newton steps per level
  int refine_levels{1};        // finest levels receiving variational refinement
  int refine_iterations{3};
  float smoothness{.5F};       // [0, 1]
  friend bool operator==(const FlowSettings&, const FlowSettings&) = default;
};
struct FlowField final {
  // RGBA16F: (forward A->B, backward B->A) in flow-level pixels.
  sk_sp<SkImage> flow;
  // 1x1 RGBA16F: (forward compensated, uncompensated, backward compensated, uncompensated).
  // A consumer-specific evaluated-pair identity may supply its own cut evidence;
  // bytes then includes that residual's actual storage format.
  sk_sp<SkImage> residual;
  float scale{1};              // flow-level pixels per source pixel
  std::size_t bytes{};
  bool reversed{};             // evaluated-input cache can reuse the opposite pair
};
// Interface for interchangeable estimators (a neural estimator can follow).
class FlowEstimator {
 public:
  virtual ~FlowEstimator() = default;
  [[nodiscard]] virtual std::optional<FlowField> estimate(SkCanvas& target, const sk_sp<SkImage>& a,
      const sk_sp<SkImage>& b, const FlowSettings&, SceneDrawMetrics&) const = 0;
};
// Coarse-to-fine Dense Inverse Search: patch inverse search, photometric
// densification and optional Horn-Schunck refinement per pyramid level.
[[nodiscard]] const FlowEstimator& dis_flow_estimator();
} // namespace vecto::renderer::detail
