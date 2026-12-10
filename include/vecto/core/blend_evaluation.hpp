#pragma once
#include "vecto/core/blend_color_interpolation.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
struct EvaluatedAppearanceEntry;
struct BlendContourCorrespondence final {
  std::size_t source_a_start{};
  std::size_t source_b_start{};
  bool source_a_reversed{};
  bool source_b_reversed{};
};
// Shape Spline tangents of one segment: the source-relative transform's linear
// part (a, b, c, d) and the step center, at both of the segment's sources.
struct BlendShapeSplineSegment final {
  std::array<double, 6> start_tangent{};
  std::array<double, 6> end_tangent{};
  Point start_center{};
  Point end_center{};
};
// Per segment of a chain of sources; empty for Linear or fewer than three sources.
// `relative` maps each source into Blend space; `centers` are the sources'
// centers in Blend space.
[[nodiscard]] std::vector<BlendShapeSplineSegment> blend_shape_spline(
    std::span<const AffineTransform> relative, std::span<const Point> centers, BlendSpline mode);
// A step's Blend-space transform on the spline: the linear part follows the
// curve, and the step moves by how far the center curve leaves the straight
// line between the two source centers. Sources in a straight line with even
// spacing therefore keep the linear result.
[[nodiscard]] AffineTransform blend_shape_spline_transform(
    const BlendShapeSplineSegment& spline, AffineTransform start, AffineTransform end,
    double t) noexcept;
// The point on a segment's center curve.
[[nodiscard]] Point blend_shape_spline_center(
    const BlendShapeSplineSegment& spline, double t) noexcept;
// Everything a segment of a three-or-more-source Blend needs beyond its pair.
struct BlendSegmentSpline final {
  std::optional<BlendShapeSplineSegment> shape;
  std::vector<std::optional<BlendColorSplineSegment>> paints;  // Per paint pair.
  std::optional<BlendColorSplineSegment> item_color;
};
[[nodiscard]] AffineTransform interpolate_blend_transform(
    AffineTransform source_a, AffineTransform source_b, double t) noexcept;
// Compile lines/quadratics to cubic controls and subdivide unequal topologies
// onto a shared schedule, without modifying either source.
[[nodiscard]] std::optional<BlendContourCorrespondence> infer_blend_correspondence(
    const CanonicalPath& source_a, const CanonicalPath& source_b,
    std::string* diagnostic = nullptr);
[[nodiscard]] std::shared_ptr<const CanonicalPath> interpolate_blend_paths(
    const CanonicalPath& source_a, const CanonicalPath& source_b, double t,
    std::size_t start_a = 0, std::size_t start_b = 0,
    bool reverse_a = false, bool reverse_b = false,
    std::string* diagnostic = nullptr);
[[nodiscard]] Color interpolate_blend_color(Color source_a, Color source_b,
    double t, BlendColorSpace space = BlendColorSpace::oklch,
    bool longest_hue_route = false) noexcept;
[[nodiscard]] double blend_appearance_difference(
    const std::vector<EvaluatedAppearanceEntry>& source_a,
    const std::vector<EvaluatedAppearanceEntry>& source_b);
[[nodiscard]] std::vector<EvaluatedAppearanceEntry> interpolate_blend_appearance(
    const std::vector<EvaluatedAppearanceEntry>& source_a,
    const std::vector<EvaluatedAppearanceEntry>& source_b, double t,
    std::string* diagnostic = nullptr, BlendColorSpace space = BlendColorSpace::oklch,
    BlendColorInterpolationCache* colors = nullptr,
    std::optional<double> stroke_progress = std::nullopt, bool longest_hue_route = false,
    std::span<const std::optional<BlendColorSplineSegment>> color_splines = {});
// Color Spline tangents for segment `segment` of a Blend chain, one per paint pair
// of interpolate_blend_appearance(keys[segment], keys[segment + 1]) in that order.
// A pair has tangents when both paints are solid and the same entry (the n-th
// fill or stroke) stays solid in a run of at least three consecutive sources.
[[nodiscard]] std::vector<std::optional<BlendColorSplineSegment>> blend_appearance_color_splines(
    std::span<const std::vector<EvaluatedAppearanceEntry>* const> keys, std::size_t segment,
    BlendColorSpace space, bool longest_hue_route, BlendSpline mode);
}  // namespace vecto::core
