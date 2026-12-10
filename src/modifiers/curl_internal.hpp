#pragma once

#include "curl.hpp"
#include "../geometry/point_math.hpp"

#include <array>
#include <optional>
#include <vector>

namespace vecto::core::curl_detail {

inline constexpr double kEpsilon = 1.0e-9;
inline constexpr std::size_t kMaximumSegments = 100'000;
inline constexpr std::array<double, 8> kGaussAbscissae{
    -0.9602898564975363, -0.7966664774136267, -0.525532409916329,
    -0.1834346424956498, 0.1834346424956498, 0.525532409916329,
    0.7966664774136267, 0.9602898564975363};
inline constexpr std::array<double, 8> kGaussWeights{
    0.1012285362903763, 0.2223810344533745, 0.3137066458778873,
    0.362683783378362, 0.362683783378362, 0.3137066458778873,
    0.2223810344533745, 0.1012285362903763};

struct CubicSegment final { Point control1{}, control2{}, end{}; };
struct Contour final {
  Point start{};
  std::vector<CubicSegment> segments;
  std::vector<PathElement> original;
  bool closed{};
};
struct Piece final { Point start{}; std::vector<CubicSegment> segments; };
struct Metric final { std::vector<double> lengths; double total{}; };

using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::include_point;
Point mix(Point left, Point right, double amount) noexcept;
std::vector<Contour> parse_contours(const CanonicalPath& path);
double cubic_arc_length(Point start, const CubicSegment& segment, double parameter = 1.0) noexcept;
double parameter_at_length(Point start, const CubicSegment& segment, double target, double total) noexcept;
Piece reverse_piece(const Piece& source);
double curl_heading(double total_turn, double coil, double parameter) noexcept;
void append_original(CanonicalPath& output, const Contour& contour, Rect& bounds, bool& first);

}  // namespace vecto::core::curl_detail
