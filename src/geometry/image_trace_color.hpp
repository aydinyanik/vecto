#pragma once
#include "image_trace_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace vecto::geometry::image_trace_detail {
inline constexpr std::size_t bins = 64*64*64;
struct Lab final { float l{}, a{}, b{}; };
inline Lab perceptual(double r, double g, double b) {
  const auto l = std::cbrt(.4122214708*r + .5363325363*g + .0514459929*b);
  const auto m = std::cbrt(.2119034982*r + .6806995451*g + .1073969566*b);
  const auto s = std::cbrt(.0883024619*r + .2817188376*g + .6299787005*b);
  return {float(.2104542553*l + .7936177850*m - .0040720468*s),
          float(1.9779984951*l - 2.4285922050*m + .4505937099*s),
          float(.0259040371*l + .7827717662*m - .8086757660*s)};
}
inline float distance(Lab a, Lab b) {
  return (a.l-b.l)*(a.l-b.l) + (a.a-b.a)*(a.a-b.a) + (a.b-b.b)*(a.b-b.b);
}
inline std::array<double, 4> straight(const std::array<float, 4>& pixel) {
  const auto alpha = std::clamp(double(pixel[3]), 0., 1.);
  if (!(alpha > 0)) return {};
  return {std::clamp(double(pixel[0])/alpha, 0., 1.),
          std::clamp(double(pixel[1])/alpha, 0., 1.),
          std::clamp(double(pixel[2])/alpha, 0., 1.), alpha};
}
inline std::uint32_t bin(const std::array<double, 4>& c) {
  const auto q = [](double v) { return std::uint32_t(std::sqrt(v)*63.+.5); };
  return q(c[0]) | (q(c[1]) << 6) | (q(c[2]) << 12);
}
struct TracePalette final {
  std::vector<std::uint16_t> mapping;
  std::vector<Lab> samples, centers;
  std::vector<std::array<double, 3>> colors;
  std::vector<float> separation;
};
void refine_color_labels(std::uint32_t width, std::uint32_t height,
    std::span<const std::uint32_t> pixel_bins, const TracePalette&,
    std::vector<std::uint16_t>& codes, const ImageTraceParallel&);
} // namespace vecto::geometry::image_trace_detail
