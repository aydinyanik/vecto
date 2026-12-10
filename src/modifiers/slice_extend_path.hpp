#pragma once
#include "slice_extend_geometry.hpp"

namespace vecto::core {
struct SliceExtendCutter final {
  CanonicalPath path;
  std::vector<slice_detail::Curve> spans;
  std::vector<std::vector<Point>> chords;
  bool closed{};
  double orientation{1};
};
struct SliceExtendCutters final {
  std::vector<SliceExtendCutter> curves;
  std::shared_ptr<const CanonicalPath> fingerprint_path;
  std::optional<std::string> warning;
};
struct SliceExtendPlan final {
  std::shared_ptr<const CanonicalPath> input;
  std::shared_ptr<const CanonicalPath> rest, target;
  std::vector<std::size_t> active_cutters;
  Point push_direction{};
  std::optional<std::string> warning;
  bool closed{}, retracting{};
};
[[nodiscard]] std::shared_ptr<const SliceExtendCutters> prepare_slice_extend_cutters(
    const BendIntent&, std::span<const DrawItem>, AffineTransform document_to_modifier, Rect input_bounds);
[[nodiscard]] std::shared_ptr<const SliceExtendPlan> prepare_slice_extend_path(
    const std::shared_ptr<const CanonicalPath>&, const BendIntent&, const BendEvaluationContext&);
[[nodiscard]] BendEvaluationResult evaluate_slice_extend_path(
    const std::shared_ptr<const CanonicalPath>&, const BendIntent&, const BendEvaluationContext&);
[[nodiscard]] std::shared_ptr<const CanonicalPath> slice_extend_at(const SliceExtendPlan&, double amount);
} // namespace vecto::core
