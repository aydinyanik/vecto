#pragma once

#include "vecto/core/evaluator.hpp"

namespace vecto::geometry {

// Disposable pieces retain the source's local coordinate system. Curve intervals
// are normalized source-contour arc coordinates, for paint/profile transport.
// An interval with end <= start runs through a closed contour's start point.
struct KnifeCurveFragment final {
  core::CanonicalPath path;
  std::size_t contour{};
  double start{}, end{1.0};
  // Source contour arc length in local units, for transporting dash phase.
  double source_length{};
};
struct KnifeCurveResult final {
  std::vector<KnifeCurveFragment> fragments;
  std::optional<std::string> warning;
};
struct KnifeFillResult final {
  std::vector<std::shared_ptr<const core::CanonicalPath>> pieces;
  std::optional<std::string> warning;
};

// join_closed_seams keeps a closed contour's surviving span through its start
// point as one fragment; otherwise every closed contour also splits there.
[[nodiscard]] KnifeCurveResult cut_curve(
    const core::CanonicalPath& source,
    const std::vector<core::CanonicalPath>& gaps,
    const std::vector<core::CanonicalPath>& seams,
    core::EvaluationQuality quality, bool join_closed_seams = false);
[[nodiscard]] KnifeFillResult cut_fill(
    const core::CanonicalPath& source,
    const std::vector<core::CanonicalPath>& gaps,
    const std::vector<core::CanonicalPath>& seams,
    core::EvaluationQuality quality);

}  // namespace vecto::geometry
