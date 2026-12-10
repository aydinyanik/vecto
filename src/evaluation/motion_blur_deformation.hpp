#pragma once
// Motion Blur, Object + deformation (docs/slices/FX-012-deformation-motion-blur.md).
// The artboard is evaluated again at times inside the shutter. This component plans those
// snapshot times for each tag and turns the captured pictures into the taps and copies the
// renderer draws. Evaluating the snapshots stays with the evaluator (echo_evaluator.cpp).
#include "vecto/core/evaluator.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {

// Bounds of a captured picture in the space it is drawn in: its geometry, its strokes and
// the FX kept before the capturing stage.
[[nodiscard]] Rect captured_picture_bounds(const DrawItem& copy);

// One tag's exposure. `owner` and `effect` borrow from the scene being bound and stay valid
// until that binding ends.
struct DeformationPlan final {
  DrawItem* owner{};
  EvaluatedEffect* effect{};
  std::optional<std::size_t> filter_scope;
  // An FX layer in Combined mode: the picture is the layer's whole input. It has no single
  // owner to move, so every tap shows a snapshot where it stood at its own time.
  bool whole_input{};
  double frame{};
  // Physical shutter: where the exposure starts, and how long it lasts in frames.
  double begin{};
  double duration{};
  // Anchored with an alignment: progressive copies instead of one exposure.
  bool copies{};
  // Filled by plan_deformation_snapshots. Physical shutter cuts the exposure into `steps`
  // equal parts with one snapshot at the centre of each. Copies lay a grid of `steps` cells
  // over the span all copies cover, one snapshot per grid point; `first_cell` is the grid
  // index of the first one, counted from the current frame, and `cell` its spacing.
  std::int32_t steps{};
  std::int32_t first_cell{};
  double cell{};
  std::vector<double> times;
};

// The steps this plan takes when nothing limits it.
[[nodiscard]] std::int32_t deformation_wanted_steps(const DeformationPlan& plan) noexcept;

// True when every tap sits at a snapshot time, so keyed movement is read from the snapshots
// and the snapshot at the current frame is the current picture.
[[nodiscard]] bool deformation_taps_at_snapshots(const DeformationPlan& plan) noexcept;

// Sets the plan's steps (at most `step_limit`) and its snapshot times, ascending.
void plan_deformation_snapshots(DeformationPlan& plan, std::int32_t step_limit);

struct DeformationBudget final {
  // Distinct times to evaluate, ascending.
  std::vector<double> times;
  // Some tag takes fewer steps than it wants, or some step stays without a snapshot.
  bool reduced{};
};

// Plans every tag within the budget of distinct snapshot times: tags take fewer steps to
// fit it. Times a plan does not need evaluated (the current frame, see
// deformation_taps_at_snapshots) are left out.
[[nodiscard]] DeformationBudget plan_deformation_budget(std::vector<DeformationPlan>& plans,
                                                        bool interactive);

// What one snapshot evaluation showed of a plan's owner.
struct DeformationSnapshot final {
  // Null with `evaluated`: the owner did not exist then. Null without: the current picture.
  std::shared_ptr<const DrawItem> item;
  AffineTransform world{};
  bool evaluated{};
};

// The owner's transform samples that need no scene evaluation, relative to its current
// pose: one per tap of a physical exposure, and one per snapshot where the plan needs it.
// An empty entry has none; its movement is read from the snapshot.
struct DeformationPoses final {
  std::vector<std::optional<AffineTransform>> taps;
  std::vector<std::optional<AffineTransform>> steps;
};

// Physical shutter: fills the effect's taps and snapshot list from the captured pictures.
// `current` is the owner's item at the current frame, `input` this stage's input bounds.
void append_deformation_exposure(const DeformationPlan& plan, const DrawItem& current, Rect input,
                                 const std::vector<DeformationSnapshot>& snapshots,
                                 const DeformationPoses& poses);

// Anchored: fills the farthest copy (echo_samples) and the nearer ones (motion_blur_layers).
// Every copy weights the snapshots by how much of its own window each one covers.
void append_deformation_copies(const DeformationPlan& plan, const DrawItem& current, Rect input,
                               const std::vector<DeformationSnapshot>& snapshots,
                               const DeformationPoses& poses);

}  // namespace vecto::core
