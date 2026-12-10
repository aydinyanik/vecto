#include "graph_ray_roots.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
constexpr double kRootTolerance = 1.e-11;
constexpr double kDegenerate = 1.e-14;
}

GraphRayParameters graph_ray_cubic_roots(std::array<double, 4> b) {
  double scale = 0;
  for (const double v : b) scale = std::max(scale, std::abs(v));
  // Collinear overlap is not an isolated hit.
  if (scale < 1.e-12) return {};

  // Convex hull: Bernstein coefficients of one sign, clear of the root acceptance
  // below (with margin for the power-basis evaluation), have no root in [0, 1].
  // Written as "all greater", so NaN still takes the full solve.
  const double margin = 2. * kRootTolerance * scale;
  const bool all_positive = std::ranges::all_of(b, [&](double v) { return v > margin; });
  const bool all_negative = std::ranges::all_of(b, [&](double v) { return -v > margin; });
  if (all_positive || all_negative) return {};

  for (auto& v : b) v /= scale;
  const double a = -b[0] + 3 * b[1] - 3 * b[2] + b[3];
  const double q = 3 * (b[0] - 2 * b[1] + b[2]);
  const double c = 3 * (b[1] - b[0]);
  const double d = b[0];
  const auto f = [&](double t) { return ((a * t + q) * t + c) * t + d; };

  GraphRayParameters cuts, result;
  cuts.push_back(0);
  cuts.push_back(1);
  const auto cut = [&](double t) {
    if (t > 0 && t < 1) cuts.push_back(t);
  };
  if (std::abs(a) < kDegenerate) {
    if (std::abs(q) > kDegenerate) cut(-c / (2 * q));
  } else {
    const double discriminant = q * q - 3 * a * c;
    if (discriminant >= 0) {
      cut((-q - std::sqrt(discriminant)) / (3 * a));
      cut((-q + std::sqrt(discriminant)) / (3 * a));
    }
  }
  cuts.sort();

  for (const double t : cuts) {
    if (std::abs(f(t)) < kRootTolerance) result.push_back(t);
  }
  for (std::size_t i = 1; i < cuts.count; ++i) {
    double lo = cuts.values[i - 1], hi = cuts.values[i];
    double flo = f(lo);
    const double fhi = f(hi);
    const bool at_cut = std::abs(flo) < kRootTolerance || std::abs(fhi) < kRootTolerance;
    if (at_cut || std::signbit(flo) == std::signbit(fhi)) continue;
    for (int step = 0; step < 48; ++step) {
      const double mid = (lo + hi) * .5;
      const double fm = f(mid);
      if (std::signbit(fm) == std::signbit(flo)) {
        lo = mid;
        flo = fm;
      } else {
        hi = mid;
      }
    }
    result.push_back((lo + hi) * .5);
  }

  result.sort();
  const auto unique_end = std::unique(result.begin(), result.end(),
      [](double x, double y) { return std::abs(x - y) < 1.e-9; });
  result.count = static_cast<std::size_t>(unique_end - result.begin());
  return result;
}
} // namespace vecto::core
