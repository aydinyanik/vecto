#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::core {

// How Blend steps travel through three or more sources. Linear joins each
// adjacent source pair with a straight line; the curves pass through every
// source with a continuous tangent. Two-source Blends are identical in all modes.
enum class BlendSpline : std::uint8_t { linear, cubic, akima, monotone };
inline constexpr std::array<std::string_view, 4> kBlendSplineNames{
    "linear", "cubic", "akima", "monotone"};
inline constexpr std::array<std::string_view, 4> kBlendSplineLabels{
    "Linear", "Cubic", "Akima", "Monotone"};

[[nodiscard]] constexpr std::string_view blend_spline_name(BlendSpline mode) noexcept {
  const auto index = static_cast<std::size_t>(mode);
  return index < kBlendSplineNames.size() ? kBlendSplineNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<BlendSpline> parse_blend_spline(std::string_view name) noexcept {
  for (std::size_t index = 0; index < kBlendSplineNames.size(); ++index)
    if (name == kBlendSplineNames[index]) return static_cast<BlendSpline>(index);
  return std::nullopt;
}

// Tangents at each source (one more than `slopes`) for unit source spacing,
// where slopes[i] is the change from source i to source i + 1.
// Cubic is the natural cubic spline, Akima the modified Akima method and
// Monotone the Fritsch-Carlson/PCHIP method, which never overshoots a source.
// A single segment gets its own slope at both ends (a straight line). Linear
// has no tangents: callers interpolate it directly and this returns empty.
[[nodiscard]] std::vector<double> blend_spline_tangents(
    std::span<const double> slopes, BlendSpline mode);

// Tangents for a closed loop of sources with unit spacing: `slopes` holds one
// change per source, slopes[i] running from source i to source i + 1 and the last
// one back to the first source. Returns one tangent per source. Cubic is the
// periodic cubic spline, Akima and Monotone wrap their neighbor slopes, so the
// loop has no ends. Fewer than three slopes, or Linear, return empty.
[[nodiscard]] std::vector<double> blend_spline_closed_tangents(
    std::span<const double> slopes, BlendSpline mode);

// Tangents for sources at uneven spacing. spacing[i] > 0 is the parameter gap
// from source i to source i + 1 and slopes[i] the change across it divided by
// that gap; tangents are change per unit parameter. Cubic is the natural cubic
// spline, Monotone the Fritsch-Carlson/PCHIP method with Moler's weights, and
// Akima the modified Akima method, whose weights read the slopes alone. Unit
// spacing gives the same curves as blend_spline_tangents. Linear returns empty.
[[nodiscard]] std::vector<double> blend_spline_spaced_tangents(
    std::span<const double> slopes, std::span<const double> spacing, BlendSpline mode);

// The closed-loop form of blend_spline_spaced_tangents: one slope and one gap
// per source, the last running back to the first source. Returns one tangent
// per source. Fewer than three sources, or Linear, return empty.
[[nodiscard]] std::vector<double> blend_spline_spaced_closed_tangents(
    std::span<const double> slopes, std::span<const double> spacing, BlendSpline mode);

// Cubic Hermite value on one segment: `start`/`end` values with tangents in
// units of change per segment, at t in [0, 1].
[[nodiscard]] constexpr double blend_hermite(double start, double end, double start_tangent,
                                             double end_tangent, double t) noexcept {
  const double t2 = t * t;
  const double t3 = t2 * t;
  return (2.0 * t3 - 3.0 * t2 + 1.0) * start + (t3 - 2.0 * t2 + t) * start_tangent +
      (-2.0 * t3 + 3.0 * t2) * end + (t3 - t2) * end_tangent;
}

// Color tangents of one Blend segment, in the spline variables of
// BlendColorInterpolator::spline_variables (alpha-weighted coordinates, hue, alpha).
struct BlendColorSplineSegment final {
  std::array<double, 4> start{};
  std::array<double, 4> end{};
  friend bool operator==(const BlendColorSplineSegment&, const BlendColorSplineSegment&) = default;
};

}  // namespace vecto::core
