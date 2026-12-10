#include "vecto/core/lens_model.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {
constexpr double kInfinity = std::numeric_limits<double>::infinity();
bool radial_only(const LensTerms& t) noexcept { return t.p1 == 0 && t.p2 == 0; }
// The ideal radius r of a projected radius rho (theta = atan r < 90 degrees; infinity at and past 90).
double radius_of(LensModelKind model, double rho) noexcept {
  double r{};
  return lens_projection_radius(model, rho, r) ? r : kInfinity;
}
// The largest rho the projection reaches (rays at 90 degrees).
double rho_end(LensModelKind model) noexcept {
  return model == LensModelKind::brown_conrady ? kInfinity
       : model == LensModelKind::fisheye_equidistant ? std::numbers::pi / 2 : std::numbers::sqrt2;
}
double radial_raw(const LensTerms& t, double rho) noexcept { return lens_radial_raw(t.k1, t.k2, t.k3, rho); }
// The smallest positive root u of 1 + c1 u + c2 u^2 + c3 u^3, infinity when none (closed form, each
// candidate polished by Newton on the original polynomial).
double smallest_positive_root(double c1, double c2, double c3) noexcept {
  const auto value = [&](double u) { return 1 + u * (c1 + u * (c2 + u * c3)); };
  const auto slope = [&](double u) { return c1 + u * (2 * c2 + 3 * u * c3); };
  // A positive cubic coefficient can hide the finite quadratic-like fold
  // when normalization by c3 loses the smaller roots. A negative endpoint
  // certifies exactly one positive root before it: a positive-leading cubic
  // starting at 1 has either zero or two positive roots (with multiplicity).
  if (c3 > 0) {
    double endpoint = kInfinity;
    if (c2 < 0) {
      const double discriminant = c1 * c1 - 4 * c2;
      const double q = -.5 * (c1 + std::copysign(std::sqrt(discriminant), c1));
      endpoint = 2 * (q < 0 ? q / c2 : 1 / q);
    } else if (c2 > 0 && c1 < 0) {
      endpoint = -c1 / (2 * c2);
    } else if (c2 == 0 && c1 < 0) {
      endpoint = -2 / c1;
    }
    if (std::isfinite(endpoint) && endpoint > 0) {
      const double magnitude = 1 + endpoint * (std::abs(c1) +
          endpoint * (std::abs(c2) + endpoint * std::abs(c3)));
      const double error = 32 * std::numeric_limits<double>::epsilon() * magnitude;
      if (std::isfinite(magnitude) && value(endpoint) < -error) {
        double low = 0, high = endpoint;
        for (int iteration = 0; iteration < 1100; ++iteration) {
          const double middle = low + (high - low) / 2;
          if (middle == low || middle == high) break;
          const double sample = value(middle);
          if (sample == 0) return middle;
          if (sample > 0) low = middle;
          else high = middle;
        }
        return high;
      }
    }
  }
  std::array<double, 3> roots{kInfinity, kInfinity, kInfinity};
  std::size_t count = 0;
  if (c3 == 0) {
    if (c2 == 0) { if (c1 < 0) roots[count++] = -1 / c1; }
    else {
      const double disc = c1 * c1 - 4 * c2;
      if (disc >= 0) {
        const double root = std::sqrt(disc);
        roots[count++] = (-c1 - root) / (2 * c2); roots[count++] = (-c1 + root) / (2 * c2);
      }
    }
  } else {
    // u^3 + a u^2 + b u + c = 0; u = t - a / 3: t^3 + p t + q = 0.
    const double a = c2 / c3, b = c1 / c3, c = 1 / c3;
    const double p = b - a * a / 3, q = 2 * a * a * a / 27 - a * b / 3 + c;
    const double disc = q * q / 4 + p * p * p / 27;
    if (disc > 0) {
      const double root = std::sqrt(disc);
      roots[count++] = std::cbrt(-q / 2 + root) + std::cbrt(-q / 2 - root) - a / 3;
    } else if (p < 0) {
      const double m = 2 * std::sqrt(-p / 3), angle = std::acos(std::clamp(3 * q / (p * m), -1., 1.)) / 3;
      for (int k = 0; k < 3; ++k) roots[count++] = m * std::cos(angle - 2 * std::numbers::pi * k / 3) - a / 3;
    } else {
      roots[count++] = -a / 3;
    }
  }
  double best = kInfinity;
  for (std::size_t i = 0; i < count; ++i) {
    double u = roots[i];
    if (!std::isfinite(u)) continue;
    for (int iteration = 0; iteration < 8; ++iteration) {
      const double d = slope(u);
      if (d == 0) break;
      const double next = u - value(u) / d;
      if (!std::isfinite(next) || next == u) break;
      u = next;
    }
    if (u > 0 && u < best) best = u;
  }
  return best;
}
// The radial domain: rho below the first critical radius of rho R and below the projection's end.
double rho_limit(LensModelKind model, const LensTerms& t) noexcept {
  const double u = smallest_positive_root(3 * t.k1, 5 * t.k2, 7 * t.k3);
  return std::min(std::sqrt(u), rho_end(model));
}
double det(const std::array<double, 4>& j) noexcept { return j[0] * j[3] - j[1] * j[2]; }
} // namespace

LensSample lens_sample(LensModelKind model, const LensTerms& t, double x, double y) noexcept {
  LensSample s;
  double j[4]{};
  lens_distort_jacobian(model, t.k1, t.k2, t.k3, t.p1, t.p2, x, y, s.u, s.v, j);
  s.jacobian = {j[0], j[1], j[2], j[3]};
  return s;
}

double lens_ideal_limit(LensModelKind model, const LensTerms& t) noexcept {
  const double radial = radius_of(model, rho_limit(model, t));
  if (radial_only(t)) return radial;
  // Tangential terms: the walk below costs ~25,600 evaluations, so every caller (renderer layers,
  // overlays, hit tests, the inverse) shares its result through a small per-thread cache keyed by
  // the exact terms (review m1/m3: one domain bound for every path, computed once per lens).
  struct Entry final { LensModelKind model; LensTerms terms; double limit; };
  thread_local std::array<Entry, 8> cache{};
  thread_local std::size_t used = 0, next = 0;
  for (std::size_t i = 0; i < used; ++i)
    if (cache[i].model == model && cache[i].terms == t) return cache[i].limit;
  // Walk 64 rays outward (uniform in the ray angle up to the radial limit or 89.5 degrees) until the
  // Jacobian stops being regular or the raw radius stops increasing.
  const double end = std::atan(std::min(radial, std::tan(89.5 * std::numbers::pi / 180)));
  constexpr int kRays = 64, kSteps = 400;
  double limit = std::tan(end);
  for (int ray = 0; ray < kRays; ++ray) {
    const double a = 2 * std::numbers::pi * ray / kRays, cx = std::cos(a), cy = std::sin(a);
    for (int step = 1; step <= kSteps; ++step) {
      const double r = std::tan(end * step / kSteps);
      if (r >= limit) break;
      const auto s = lens_sample(model, t, r * cx, r * cy);
      const double outward = s.u * (s.jacobian[0] * cx + s.jacobian[1] * cy) + s.v * (s.jacobian[2] * cx + s.jacobian[3] * cy);
      if (!(det(s.jacobian) > 1e-9) || !(outward > 0)) { limit = std::min(limit, std::tan(end * (step - 1) / kSteps)); break; }
    }
  }
  cache[next] = {model, t, limit};
  next = (next + 1) % cache.size(); used = std::max(used, next == 0 ? cache.size() : next);
  return limit;
}

std::optional<std::array<double, 2>> lens_undistort(LensModelKind model, const LensTerms& t, double u, double v,
                                                    std::optional<double> limit) noexcept {
  if (!std::isfinite(u) || !std::isfinite(v)) return std::nullopt;
  if (lens_identity(model, t)) return std::array{u, v};
  // One domain for every caller (review m3): the walked limit with tangential terms (cached).
  const double bound = limit ? *limit : lens_ideal_limit(model, t);
  double x{}, y{};
  if (!lens_undistort_normalised(model, t.k1, t.k2, t.k3, t.p1, t.p2, u, v, rho_limit(model, t), bound, x, y)) return std::nullopt;
  return std::array{x, y};
}

double lens_radial_domain(LensModelKind model, const LensTerms& t) noexcept { return rho_limit(model, t); }

double lens_raw_reach(LensModelKind model, const LensTerms& t) noexcept {
  const double rho = rho_limit(model, t);
  return std::isfinite(rho) ? radial_raw(t, rho) : kInfinity;
}

bool valid_lens_terms(LensModelKind model, const LensTerms& t) noexcept {
  if (static_cast<std::size_t>(model) >= kLensModelIds.size()) return false;
  for (const double k : {t.k1, t.k2, t.k3}) if (!std::isfinite(k) || std::abs(k) > kLensRadialLimit) return false;
  for (const double p : {t.p1, t.p2}) if (!std::isfinite(p) || std::abs(p) > kLensTangentialLimit) return false;
  return true;
}
} // namespace vecto::core
