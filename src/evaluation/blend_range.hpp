#pragma once

#include "vecto/core/blend_evaluation.hpp"

#include <cstddef>
#include <vector>

namespace vecto::core {

struct BlendIntent;

// The Start, End and Offset window of a Blend. Every progress value here is a
// fraction of the whole source chain, or of the whole spine when there is one.
struct BlendRange final {
  double start{0.0};
  double end{1.0};
  double offset{0.0};
  bool map_full{};
  bool wrap{};  // Offset past an end comes back at the other end; off, it slides out of view.
};

[[nodiscard]] BlendRange blend_range_of(const BlendIntent& blend) noexcept;

// The untouched window leaves the evaluated Blend exactly as it would be without one.
[[nodiscard]] bool blend_range_is_default(const BlendRange& range) noexcept;

// Share of the path a mapped Blend spreads over, which scales distance-based
// step counts; a cut Blend keeps its steps where they were, so it stays 1.
[[nodiscard]] double blend_range_extent_scale(const BlendRange& range) noexcept;

struct BlendRangeSpan final {
  double start{0.0};
  double end{1.0};
};

// One step of the source pair spanning a BlendRangeSpan of the chain.
struct BlendRangeSample final {
  double t{};         // Progress inside the pair: drives shape, paint and spacing.
  double place{};     // Where the step sits, as a fraction of the chain or spine.
  double cell{};      // Whole turns of Offset between the window and `place`.
  bool starts_run{};  // A continuous sweep ends just before this step.
};

// The steps of one pair, whose unranged grid is `intervals` equal parts. A cut
// window keeps the grid steps inside it; a mapped window keeps all of them at
// their new places. `exact_edges` adds steps at the window edges and wrap points,
// so a continuous sweep ends exactly where the window does.
[[nodiscard]] std::vector<BlendRangeSample> blend_range_samples(
    const BlendRange& range, BlendRangeSpan span, std::size_t intervals, bool exact_edges);

// Where a mapped window places chain progress `chain`, within the wrap cell of
// its sample. Shape curves remap `chain`, so it can differ from the sample's own.
[[nodiscard]] double blend_range_mapped_place(
    const BlendRange& range, double chain, double cell) noexcept;

// The curve through the source centers, in Blend space. A mapped Blend without
// a spine moves each step along it.
class BlendRangeCenterPath final {
 public:
  BlendRangeCenterPath(std::vector<Point> centers,
                       std::vector<BlendShapeSplineSegment> spline);
  [[nodiscard]] Point at(double chain) const noexcept;

 private:
  std::vector<Point> centers_;
  std::vector<BlendShapeSplineSegment> spline_;
};

// What the evaluation of one source pair needs from its whole Blend.
struct BlendRangeContext final {
  BlendRangeSpan span{};
  const BlendRangeCenterPath* centers{};
  // Receives the steps the pair produced, so the caller can place them on a spine.
  std::vector<BlendRangeSample>* samples{};
};

}  // namespace vecto::core
