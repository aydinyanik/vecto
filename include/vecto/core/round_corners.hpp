#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// Round Corners rounds the sharp corners of the alpha silhouette that reaches it,
// like the Rounding modifier does for vector corners. Convex Radius rounds tips
// (a morphological opening); Concave Radius rounds valleys (a closing). Keep
// Thin Parts limits each radius to the local thickness so strokes, serifs and
// narrow gaps survive instead of vanishing or filling.
struct RoundCornersSettings final {
  double convex_radius{10.0};   // Owner-local units; zero leaves tips sharp.
  double concave_radius{10.0};  // Owner-local units; zero leaves valleys sharp.
  bool keep_thin_parts{true};
  friend bool operator==(const RoundCornersSettings&, const RoundCornersSettings&) = default;
};
struct RoundCornersPatch final {
  std::optional<double> convex_radius, concave_radius;
  std::optional<bool> keep_thin_parts{};
  friend bool operator==(const RoundCornersPatch&, const RoundCornersPatch&) = default;
};
struct RoundCornersParameter final {
  std::string_view property, label;
  double RoundCornersSettings::* member;
  std::optional<double> RoundCornersPatch::* patch;
  double minimum, maximum, neutral;
};
// Both radii are per-pixel Field targets; Mask neutral 0 leaves corners sharp.
inline constexpr std::array<RoundCornersParameter, 2> kRoundCornersParameters{{
    {"round_corners.convex_radius", "Convex Radius", &RoundCornersSettings::convex_radius,
     &RoundCornersPatch::convex_radius, 0, 10000, 0},
    {"round_corners.concave_radius", "Concave Radius", &RoundCornersSettings::concave_radius,
     &RoundCornersPatch::concave_radius, 0, 10000, 0},
}};
void apply_round_corners_patch(RoundCornersSettings&, const RoundCornersPatch&);
[[nodiscard]] bool valid_round_corners(const RoundCornersSettings&) noexcept;
} // namespace vecto::core
