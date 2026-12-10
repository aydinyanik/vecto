#pragma once
#include "vecto/core/camera_intent.hpp"
#include <array>
#include <cstdint>
#include <vector>
namespace vecto::renderer::particles3d {
// The camera iris for Aperture bokeh (particles-3d.md 8.4): the Depth of Field FX's shape
// (focus_blur_iris.hlsli). A convex region inside the unit disc given by its gauge g,
// homogeneous of degree 1, so the region at radius R is { o : g(o) <= R }. Sides are circular
// arcs through the corners of the regular polygon: straight at Curvature 0, the circle at 1.
// Coordinates are image pixels with y down; Rotation 0 has a corner pointing up.
struct ApertureShape final {
  double sides{};   // 0: no corners
  double cosine{1}; // Rotation
  double sine{};
  double squeeze_x{1}, squeeze_y{1}; // Aspect: scale per image axis, at most 1
  double apothem{1}; // polygon's distance to a side's middle, cos(pi / sides)
  double middle{1};  // arc's distance at a side's middle
  double centre{};   // arc centre along the side's axis, <= 0; 0 for a straight side
};
// Moments J(t) = integral over the angle of r(theta)^(2 - 2t), t = k / (kApertureMoments - 1),
// with r the iris's radial extent; they normalise the per-direction kernel (tiles.comp).
inline constexpr std::size_t kApertureMoments = 17;
// The GPU block: the 8 shape words, then the moments; padded to 32 words.
inline constexpr std::uint32_t kApertureWords = 32;
[[nodiscard]] ApertureShape aperture_shape(const core::CameraIntent&) noexcept;
[[nodiscard]] double aperture_gauge(const ApertureShape&, double x, double y) noexcept;
// The iris's radial extent along the direction of (x, y); (0, -1) at the origin.
[[nodiscard]] double aperture_radial(const ApertureShape&, double x, double y) noexcept;
[[nodiscard]] std::array<double, kApertureMoments> aperture_moments(const ApertureShape&);
[[nodiscard]] std::array<float, kApertureWords> aperture_block(const ApertureShape&);
// Area-uniform points of the iris for sampled output: u picks the angle through the iris's
// cumulative angular area, v the radius as sqrt(v) of the extent there. Deterministic.
class ApertureSampler final {
public:
  explicit ApertureSampler(const ApertureShape&);
  [[nodiscard]] std::array<float, 2> point(double u, double v) const noexcept;

private:
  ApertureShape shape_;
  std::vector<double> cumulative_; // Area fraction at the end of each angular step.
};
} // namespace vecto::renderer::particles3d
