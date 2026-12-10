#pragma once

#include "vecto/geometry/path_gradient.hpp"

namespace vecto::core {
struct EvaluatedAppearanceEntry;
struct StrokeWidthKnot;
}

namespace vecto::geometry {

struct WidthProfilePoint final { double position{}, left{1.0}, right{1.0}; };
// Disposable spatial Field samples, independently parameterized on each contour.
// Kept separate from the authored width-knot profiles.
struct StrokeWidthModulation final {
  std::vector<std::vector<WidthProfilePoint>> contours;
  double maximum{};
};
[[nodiscard]] std::vector<WidthProfilePoint> prepare_width_profile(
    const std::vector<core::StrokeWidthKnot>& authored, const core::Uuid& contour = {});
[[nodiscard]] double sample_width_profile(const std::vector<WidthProfilePoint>& profile,
    double position, bool left) noexcept;
[[nodiscard]] double sample_stroke_width_modulation(
    const core::EvaluatedAppearanceEntry& entry, std::size_t contour, double position) noexcept;
// Owner-local left/right half widths, shared by coverage and spatial sampling.
[[nodiscard]] core::Point sample_stroke_half_widths(
    const core::EvaluatedAppearanceEntry& entry, const std::vector<WidthProfilePoint>& profile,
    std::size_t contour, double position, bool closed, core::Point tangent) noexcept;

// Manual width knots and effective captured pressure share the same expansion.
// Full-pressure mouse profiles retain the ordinary uniform-stroke fast path.
[[nodiscard]] bool uses_variable_width_stroke(
    const core::EvaluatedAppearanceEntry& entry) noexcept;

// Disposable owner-local coverage, shared by rendering and picking. Contours have
// nonnegative winding so folded offsets add coverage rather than cancelling it.
// This is appearance output, never canonical/source curve geometry.
using StrokeCoverageContour = std::vector<core::Point>;
[[nodiscard]] std::vector<StrokeCoverageContour> variable_width_stroke_coverage(
    const core::EvaluatedAppearanceEntry& entry, const ArcLengthTable& table,
    double device_scale = 1.0);

}  // namespace vecto::geometry
