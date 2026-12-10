#pragma once

#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/blend_spline.hpp"
#include "vecto/core/color.hpp"
#include <span>
#include <vector>

namespace vecto::core {

// Prepared coordinates are reused for every step (and as GPU uniforms for solids).
struct BlendColorInterpolator final {
  Color from, to;
  BlendColorSpace space;
  std::array<double, 4> a, b;
  BlendColorInterpolator(Color from, Color to, BlendColorSpace space,
                         bool longest_hue_route = false) noexcept;
  [[nodiscard]] Color sample(double t) const noexcept;
  // Spline variables: alpha-weighted coordinates (the hue of polar spaces is not
  // weighted) and alpha. Linear sampling is a straight line in these variables.
  [[nodiscard]] std::array<double, 4> start_variables() const noexcept;
  [[nodiscard]] std::array<double, 4> end_variables() const noexcept;
  // Cubic Hermite through the endpoints with the segment's Color Spline tangents.
  [[nodiscard]] Color sample(double t, const BlendColorSplineSegment& spline) const noexcept;
};

// Color Spline tangents for each segment of a chain of source colors (one fewer
// than `colors`); empty for Linear or fewer than three colors.
[[nodiscard]] std::vector<BlendColorSplineSegment> blend_color_spline(
    std::span<const Color> colors, BlendColorSpace space, bool longest_hue_route, BlendSpline mode);

// Interpolation coordinates of a color in `space` (polar spaces: L, C, hue in
// degrees) with straight alpha last. Shared by CPU ramps and GPU stop packing.
[[nodiscard]] std::array<double, 4> blend_color_coordinates(Color color, BlendColorSpace space) noexcept;
[[nodiscard]] Color blend_color_from_coordinates(std::array<double, 4> coordinates,
                                                 BlendColorSpace space) noexcept;

class BlendColorInterpolationCache final {
 public:
  explicit BlendColorInterpolationCache(BlendColorSpace space, bool longest_hue_route = false)
      : space_(space), longest_hue_route_(longest_hue_route) {}
  [[nodiscard]] Color sample(Color a, Color b, double t);
  [[nodiscard]] Color sample(Color a, Color b, double t, const BlendColorSplineSegment* spline);
 private:
  BlendColorSpace space_;
  bool longest_hue_route_{};
  std::vector<BlendColorInterpolator> pairs_;
};

}  // namespace vecto::core
