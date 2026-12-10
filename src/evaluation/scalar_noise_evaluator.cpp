#include "scalar_noise_evaluator.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace vecto::core {
namespace {
constexpr double kPi = 3.1415926535897932384626433832795;
constexpr double kTwoPi = kPi * 2.0;
constexpr std::int64_t kMaxLattice = 1'073'741'823;
constexpr double kSimplexF2 = (1.7320508075688772935 - 1.0) / 2.0;
constexpr double kSimplexG2 = (3.0 - 1.7320508075688772935) / 6.0;
constexpr double kSimplexRadius = 0.7071067811865475244;
const double kSimplexBound = 3.0 * (kSimplexRadius / 3.0) *
    std::pow(8.0 * kSimplexRadius * kSimplexRadius / 9.0, 4.0);
constexpr double kGaborSupport = 3.0;
constexpr double kGaborTaperStart = 2.5;

double clamp(double value, double low, double high) noexcept {
  return std::max(low, std::min(high, value));
}
std::uint32_t hash_uint(std::int32_t x, std::int32_t y, std::int32_t seed,
                        std::uint32_t salt = 0) noexcept {
  std::uint32_t hash = static_cast<std::uint32_t>(x) * 0x1f123bb5u ^
      static_cast<std::uint32_t>(y) * 0x5f356495u ^ static_cast<std::uint32_t>(seed) ^ salt;
  hash = (hash ^ (hash >> 16)) * 0x7feb352du;
  hash = (hash ^ (hash >> 15)) * 0x846ca68bu;
  return hash ^ (hash >> 16);
}
double hash_unit(std::int32_t x, std::int32_t y, std::int32_t seed,
                 std::uint32_t salt = 0) noexcept {
  return (static_cast<double>(hash_uint(x, y, seed, salt)) + 0.5) / 4294967296.0;
}
double hash_signed(std::int32_t x, std::int32_t y, std::int32_t seed,
                   std::uint32_t salt = 0) noexcept {
  return hash_unit(x, y, seed, salt) * 2.0 - 1.0;
}
bool lattice(double x, double y, std::int32_t& left, std::int32_t& top,
             std::int32_t radius = 1) noexcept {
  const double lx = std::floor(x), ty = std::floor(y);
  if (!std::isfinite(lx) || !std::isfinite(ty) || std::abs(lx) > kMaxLattice - radius ||
      std::abs(ty) > kMaxLattice - radius) return false;
  left = static_cast<std::int32_t>(lx); top = static_cast<std::int32_t>(ty); return true;
}
double fade(double value) noexcept { return value * value * value * (value * (value * 6.0 - 15.0) + 10.0); }
std::optional<double> value_noise(double x, double y, std::int32_t seed) noexcept {
  std::int32_t left{}, top{}; if (!lattice(x, y, left, top)) return std::nullopt;
  const double fx = x - left, fy = y - top, u = fade(fx), v = fade(fy);
  const double tl = hash_signed(left, top, seed), tr = hash_signed(left + 1, top, seed);
  const double bl = hash_signed(left, top + 1, seed), br = hash_signed(left + 1, top + 1, seed);
  const double upper = tl + (tr - tl) * u, lower = bl + (br - bl) * u;
  return upper + (lower - upper) * v;
}
Point gradient(std::int32_t x, std::int32_t y, std::int32_t seed) noexcept {
  static const auto directions = [] {
    std::array<Point, 16> result;
    for (std::size_t i = 0; i < result.size(); ++i) {
      const double angle = static_cast<double>(i) * kTwoPi / 16.0;
      result[i] = {std::cos(angle), std::sin(angle)};
    }
    return result;
  }();
  return directions[hash_uint(x, y, seed) & 15u];
}
std::optional<double> perlin(double x, double y, std::int32_t seed) noexcept {
  std::int32_t left{}, top{}; if (!lattice(x, y, left, top)) return std::nullopt;
  const double fx = x - left, fy = y - top, u = fade(fx), v = fade(fy);
  const auto dot = [&](std::int32_t cx, std::int32_t cy, double dx, double dy) {
    const auto g = gradient(cx, cy, seed);
    return g.x*dx+g.y*dy;
  };
  const double upper = dot(left, top, fx, fy) * (1.0 - u) + dot(left + 1, top, fx - 1.0, fy) * u;
  const double lower = dot(left, top + 1, fx, fy - 1.0) * (1.0 - u) +
      dot(left + 1, top + 1, fx - 1.0, fy - 1.0) * u;
  return clamp((upper * (1.0 - v) + lower * v) / std::sqrt(2.0), -1.0, 1.0);
}
std::optional<double> simplex(double x, double y, std::int32_t seed) noexcept {
  const double skew = (x + y) * kSimplexF2;
  const double raw_i = std::floor(x + skew), raw_j = std::floor(y + skew);
  if (std::abs(raw_i) > kMaxLattice - 2 || std::abs(raw_j) > kMaxLattice - 2) return std::nullopt;
  const auto i = static_cast<std::int32_t>(raw_i), j = static_cast<std::int32_t>(raw_j);
  const double unskew = (i + j) * kSimplexG2, x0 = x - (i - unskew), y0 = y - (j - unskew);
  const int i1 = x0 > y0 ? 1 : 0, j1 = x0 > y0 ? 0 : 1;
  const auto contribution = [&](int cx, int cy, double dx, double dy) {
    const double radius = 0.5 - dx * dx - dy * dy;
    if (radius <= 0.0) return 0.0;
    const auto g = gradient(cx, cy, seed); return std::pow(radius, 4.0) * (g.x * dx + g.y * dy);
  };
  const double total = contribution(i, j, x0, y0) +
      contribution(i + i1, j + j1, x0 - i1 + kSimplexG2, y0 - j1 + kSimplexG2) +
      contribution(i + 1, j + 1, x0 - 1.0 + 2.0 * kSimplexG2, y0 - 1.0 + 2.0 * kSimplexG2);
  return clamp(total / kSimplexBound, -1.0, 1.0);
}
int gabor_radius(const ScalarNoiseSettings& noise) noexcept {
  return static_cast<int>(std::ceil(kGaborSupport * noise.gabor_bandwidth)) + 1;
}
// Axis-aligned half extents of the anisotropic kernel support ellipse
// (along^2 + (anisotropy*across)^2 < support^2); the third axis is unscaled.
Point gabor_extent(const ScalarNoiseSettings& noise, double cosine, double sine) noexcept {
  const double support = kGaborSupport * noise.gabor_bandwidth * (1.0 + 1e-9);
  const double a = noise.gabor_anisotropy * noise.gabor_anisotropy;
  return {support * std::sqrt(cosine * cosine + sine * sine / a),
          support * std::sqrt(sine * sine + cosine * cosine / a)};
}
// Lattice cells whose jittered feature, anywhere in [cell, cell+1), can lie
// within extent of coordinate. Clamped to the original search window.
struct CellSpan { int low{}, high{}; };
CellSpan cell_span(double coordinate, double extent, int cell, int radius) noexcept {
  return {std::max(cell - radius, static_cast<int>(std::floor(coordinate - extent))),
          std::min(cell + radius, static_cast<int>(std::floor(coordinate + extent)))};
}
std::optional<double> gabor(double x, double y, const ScalarNoiseSettings& noise, std::int32_t seed) noexcept {
  std::int32_t left{}, top{}; const int radius = gabor_radius(noise);
  if (!lattice(x, y, left, top, radius)) return std::nullopt;
  const double angle = noise.gabor_angle * kPi / 180.0, cosine = std::cos(angle), sine = std::sin(angle);
  const auto extent = gabor_extent(noise, cosine, sine);
  const auto xs = cell_span(x, extent.x, left, radius), ys = cell_span(y, extent.y, top, radius);
  // Anisotropy only narrows the kernel, so its isotropic support rejects
  // cells and features before the second hash and the kernel evaluation.
  const double reach = kGaborSupport * noise.gabor_bandwidth * (1.0 + 1e-9), reach2 = reach * reach;
  const auto gap = [](double v, int cell) { const double g = std::max({cell - v, 0.0, v - cell - 1}); return g * g; };
  double total = 0.0;
  for (int cy = ys.low; cy <= ys.high; ++cy) {
    const double gy = gap(y, cy); if (gy >= reach2) continue;
    for (int cx = xs.low; cx <= xs.high; ++cx) {
      if (gy + gap(x, cx) >= reach2) continue;
      const double dx = x - (cx + hash_unit(cx, cy, seed, 0x68bc21ebu)); if (dx * dx + gy >= reach2) continue;
      const double dy = y - (cy + hash_unit(cx, cy, seed, 0x02e5be93u));
      const double along = cosine * dx + sine * dy, across = -sine * dx + cosine * dy;
      const double normalized = std::hypot(along / noise.gabor_bandwidth,
          across * noise.gabor_anisotropy / noise.gabor_bandwidth);
      if (normalized >= kGaborSupport) continue;
      const double taper = normalized <= kGaborTaperStart ? 1.0 :
          fade((kGaborSupport - normalized) / (kGaborSupport - kGaborTaperStart));
      const double phase = hash_unit(cx, cy, seed, 0x967a889bu) * kTwoPi;
      total += std::exp(-kPi * normalized * normalized) * taper *
          std::cos(kTwoPi * noise.gabor_frequency * along + phase);
    }
  }
  // Random-phase Gaussian kernels have variance bandwidth^2/(4*anisotropy).
  // Normalize by three standard deviations, not the mostly empty search area.
  const double normalization = 1.5 * noise.gabor_bandwidth / std::sqrt(noise.gabor_anisotropy);
  return clamp(total / normalization, -1.0, 1.0);
}
double cell_distance(double dx, double dy, ScalarNoiseCellularMetric metric, double exponent) noexcept {
  const double ax = std::abs(dx), ay = std::abs(dy);
  if (metric == ScalarNoiseCellularMetric::manhattan) return ax + ay;
  if (metric == ScalarNoiseCellularMetric::chebyshev) return std::max(ax, ay);
  if (metric == ScalarNoiseCellularMetric::euclidean) return std::hypot(ax, ay);
  const double maximum = std::max(ax, ay);
  return maximum == 0.0 ? 0.0 : maximum * std::pow(std::pow(ax / maximum, exponent) +
      std::pow(ay / maximum, exponent), 1.0 / exponent);
}
struct Cellular { double first{}, second{}; std::int32_t x{}, y{}; double fx{}, fy{}; };
std::array<double, 3> cell_bounds(const ScalarNoiseSettings& noise) noexcept {
  if (noise.cellular_metric == ScalarNoiseCellularMetric::manhattan) return {2.0, 3.0, 3.0};
  if (noise.cellular_metric == ScalarNoiseCellularMetric::chebyshev) return {1.0, 2.0, 2.0};
  if (noise.cellular_metric == ScalarNoiseCellularMetric::minkowski)
    return {std::pow(2.0, 1.0 / noise.minkowski_exponent),
      std::pow(std::pow(2.0, noise.minkowski_exponent) + 1.0, 1.0 / noise.minkowski_exponent), 3.0};
  return {std::sqrt(2.0), std::sqrt(5.0), 3.0};
}
Point feature(std::int32_t x, std::int32_t y, std::int32_t seed) noexcept {
  return {x + hash_unit(x, y, seed, 0x51ed270bu), y + hash_unit(x, y, seed, 0x1b873593u)};
}
std::optional<Cellular> nearest(double x, double y, const ScalarNoiseSettings& noise, std::int32_t seed) noexcept {
  std::int32_t left{}, top{}; const int radius = static_cast<int>(cell_bounds(noise)[2]);
  if (!lattice(x, y, left, top, radius)) return std::nullopt;
  Cellular result{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
  const auto visit = [&](int cx, int cy) {
    const auto p = feature(cx, cy, seed);
    const double distance = cell_distance(p.x - x, p.y - y, noise.cellular_metric, noise.minkowski_exponent);
    if (distance < result.first) {
      result.second = result.first; result.first = distance; result.x = cx; result.y = cy; result.fx = p.x; result.fy = p.y;
    } else if (distance < result.second) result.second = distance;
  };
  for (int cy = top - 1; cy <= top + 1; ++cy) for (int cx = left - 1; cx <= left + 1; ++cx) visit(cx, cy);
  // Every metric is at least the largest axis offset, so only features within
  // F2 per axis can still change F1/F2. Exact, but usually no outer cells.
  const auto xs = cell_span(x, result.second, left, radius), ys = cell_span(y, result.second, top, radius);
  for (int cy = ys.low; cy <= ys.high; ++cy) for (int cx = xs.low; cx <= xs.high; ++cx)
    if (std::abs(cx - left) > 1 || std::abs(cy - top) > 1) visit(cx, cy);
  return result;
}
double signed_distance(double value, double bound) noexcept { return 2.0 * clamp(value / bound, 0.0, 1.0) - 1.0; }
std::optional<double> cellular(double x, double y, const ScalarNoiseSettings& noise, std::int32_t seed) noexcept {
  const auto found = nearest(x, y, noise, seed); if (!found) return std::nullopt;
  const auto bounds = cell_bounds(noise);
  switch (noise.cellular_output) {
    case ScalarNoiseCellularOutput::f1: return signed_distance(found->first, bounds[0]);
    case ScalarNoiseCellularOutput::f2: return signed_distance(found->second, bounds[1]);
    case ScalarNoiseCellularOutput::f2_minus_f1: return signed_distance(found->second - found->first, bounds[1]);
    case ScalarNoiseCellularOutput::cell_value: return hash_signed(found->x, found->y, seed, 0x7f4a7c15u);
    case ScalarNoiseCellularOutput::smooth_f1: {
      const double smoothing = noise.cellular_smoothness * bounds[0];
      const double correction = smoothing > 0.0 ? std::pow(std::max(smoothing - (found->second - found->first), 0.0), 2.0) / (4.0 * smoothing) : 0.0;
      return signed_distance(std::max(0.0, found->first - correction), bounds[0]);
    }
    case ScalarNoiseCellularOutput::distance_to_edge: {
      std::int32_t left{}, top{}; if (!lattice(x, y, left, top, 6)) return std::nullopt;
      const double winner_dx = found->fx - x, winner_dy = found->fy - y;
      const double winner_squared = winner_dx * winner_dx + winner_dy * winner_dy;
      double edge = std::numeric_limits<double>::infinity();
      const auto visit = [&](int cx, int cy) {
        if (cx == found->x && cy == found->y) return;
        const auto p = feature(cx, cy, seed); const double dx = p.x - x, dy = p.y - y;
        const double separation = std::hypot(p.x - found->fx, p.y - found->fy);
        if (separation > 1e-12) edge = std::min(edge, (dx * dx + dy * dy - winner_squared) / (2.0 * separation));
      };
      for (int cy = top - 1; cy <= top + 1; ++cy) for (int cx = left - 1; cx <= left + 1; ++cx) visit(cx, cy);
      if (edge > 0.0) {
        // A bisector is at least (|b|-|a|)/2 away, so only features nearer
        // than |a| + 2*edge can still shorten the edge distance.
        const double reach = std::sqrt(winner_squared) + 2.0 * edge;
        const auto xs = cell_span(x, reach, left, 6), ys = cell_span(y, reach, top, 6);
        for (int cy = ys.low; cy <= ys.high; ++cy) for (int cx = xs.low; cx <= xs.high; ++cx)
          if (std::abs(cx - left) > 1 || std::abs(cy - top) > 1) visit(cx, cy);
      }
      return signed_distance(std::max(0.0, edge), (std::sqrt(2.0) + std::sqrt(5.0)) / 2.0);
    }
    case ScalarNoiseCellularOutput::n_sphere_radius: {
      const int radius = static_cast<int>(bounds[2]); double distance = std::numeric_limits<double>::infinity();
      const auto visit = [&](int cx, int cy) {
        if (cx == found->x && cy == found->y) return;
        const auto p = feature(cx, cy, seed);
        distance = std::min(distance, cell_distance(p.x - found->fx, p.y - found->fy,
            noise.cellular_metric, noise.minkowski_exponent));
      };
      for (int cy = found->y - 1; cy <= found->y + 1; ++cy) for (int cx = found->x - 1; cx <= found->x + 1; ++cx) visit(cx, cy);
      const auto xs = cell_span(found->fx, distance, found->x, radius), ys = cell_span(found->fy, distance, found->y, radius);
      for (int cy = ys.low; cy <= ys.high; ++cy) for (int cx = xs.low; cx <= xs.high; ++cx)
        if (std::abs(cx - found->x) > 1 || std::abs(cy - found->y) > 1) visit(cx, cy);
      return signed_distance(distance / 2.0, bounds[1] / 2.0);
    }
  }
  return std::nullopt;
}
#include "scalar_noise_3d.inc"
} // namespace
bool identity_noise_profile(const std::vector<SplineProfilePoint>& profile) noexcept {
  return profile.empty() || (profile.size() == 2 && profile[0].position == 0.0 && profile[0].value == -1.0 &&
      profile[0].out_handle.x == 1.0 / 3.0 && profile[0].out_handle.y == 2.0 / 3.0 &&
      profile[1].position == 1.0 && profile[1].value == 1.0 &&
      profile[1].in_handle.x == -1.0 / 3.0 && profile[1].in_handle.y == -2.0 / 3.0);
}

static std::size_t signal_sample_work(const ScalarNoiseSettings& noise) noexcept {
  if(noise.family==ScalarNoiseFamily::white)return 1;
  if(noise.family==ScalarNoiseFamily::box)return noise.box_softness>0?(noise.use_w?8:4):(noise.use_w?2:1);
  if(noise.family==ScalarNoiseFamily::ripple)return noise.use_w?125:25;
  if(noise.family==ScalarNoiseFamily::scratches)return std::size_t(noise.octaves)*8*(noise.use_w?2:1);
  if(noise.family==ScalarNoiseFamily::paper||noise.family==ScalarNoiseFamily::wave)return std::size_t(noise.octaves)*2;
  if(noise.family==ScalarNoiseFamily::stone)return std::size_t(noise.octaves)*4;
  if(noise.family==ScalarNoiseFamily::sparse)return noise.use_w?27:9;
  if(noise.family==ScalarNoiseFamily::phasor){const auto side=std::size_t(gabor_radius(noise)*2+1);return noise.octaves*side*side*(noise.use_w?side:1)*2;}
  const std::size_t remap = identity_noise_profile(noise.remap) ? 0U : 4U;
  if(noise.use_w) {
    if(noise.family==ScalarNoiseFamily::cellular)return 343+(noise.cellular_output==ScalarNoiseCellularOutput::distance_to_edge?2197:noise.cellular_output==ScalarNoiseCellularOutput::n_sphere_radius?343:0)+remap;
    if(noise.family==ScalarNoiseFamily::gabor){const auto side=std::size_t(gabor_radius(noise)*2+1);return noise.octaves*side*side*side+remap;}
    // A 2D lattice octave (four corners) counts one unit; a 3D octave reads
    // eight corners, i.e. twice that work, not eight units.
    return noise.octaves*2+remap;
  }
  if (noise.family == ScalarNoiseFamily::gabor) {
    const auto side = static_cast<std::size_t>(gabor_radius(noise) * 2 + 1);
    return static_cast<std::size_t>(noise.octaves) * side * side + remap;
  }
  if (noise.family == ScalarNoiseFamily::cellular) {
    const auto radius = static_cast<std::size_t>(cell_bounds(noise)[2]);
    const auto side = radius * 2 + 1, nearest_work = side * side;
    const auto work = noise.cellular_output == ScalarNoiseCellularOutput::distance_to_edge
        ? nearest_work + 169U : noise.cellular_output == ScalarNoiseCellularOutput::n_sphere_radius
            ? nearest_work * 2U : nearest_work;
    return work + remap;
  }
  return static_cast<std::size_t>(noise.octaves) + remap;
}

std::size_t scalar_noise_sample_work(const ScalarNoiseSettings& noise) noexcept {
  return signal_sample_work(noise);
}

std::optional<double> evaluate_spline_profile(const std::vector<SplineProfilePoint>& profile,
                                               double position) noexcept {
  if (profile.size() < 2 || !std::isfinite(position)) return std::nullopt;
  const double clamped = clamp(position, 0.0, 1.0);
  if (clamped <= profile.front().position) return profile.front().value;
  if (clamped >= profile.back().position) return profile.back().value;
  // The authored default is a straight cubic. Its exact closed form avoids
  // inverting the same identity curve at every Field sample during simulation.
  if (profile.size() == 2 && profile.front().position == 0.0 && profile.back().position == 1.0) {
    const auto& a = profile.front(); const auto& b = profile.back();
    const double delta = b.value - a.value;
    if (a.out_handle == Point{1.0 / 3.0, delta / 3.0} &&
        b.in_handle == Point{-1.0 / 3.0, -delta / 3.0})
      return a.value + delta * clamped;
  }
  auto end = std::ranges::find_if(profile, [&](const auto& point) { return point.position >= clamped; });
  if (end == profile.begin()) return profile.front().value;
  if (end == profile.end()) end = std::prev(profile.end());
  const auto& start = *std::prev(end);
  const auto cubic = [](double a, double b, double c, double d, double t) {
    const double i = 1.0 - t; return i * i * i * a + 3.0 * i * i * t * b + 3.0 * i * t * t * c + t * t * t * d;
  };
  const double span = end->position - start.position;
  if (!(span > 0.0)) return std::nullopt;
  const double x = (clamped - start.position) / span;
  double t = x;
  // Equally spaced X handles need no inversion, including nonlinear Y profiles.
  if (start.out_handle.x != span / 3.0 || end->in_handle.x != -span / 3.0) {
    const double c = 3.0 * start.out_handle.x / span;
    const double b = 3.0 * (1.0 + end->in_handle.x / span) - 2.0 * c;
    const double a = 1.0 - b - c;
    double low = 0.0, high = 1.0;
    // Newton usually converges in a few steps. A bracket and bounded bisection
    // fallback retain precision for vertical/flat or strongly shaped handles.
    for (int iteration = 0; iteration < 40; ++iteration) {
      const double error = ((a * t + b) * t + c) * t - x;
      if (error == 0.0) break;
      if (error < 0.0) low = t; else high = t;
      const double derivative = (3.0 * a * t + 2.0 * b) * t + c;
      double next = (low + high) / 2.0;
      if (iteration < 8 && derivative > 0.0) {
        const double candidate = t - error / derivative;
        if (candidate > low && candidate < high) next = candidate;
      }
      const bool converged = std::abs(next - t) <= 1.0e-12;
      t = next;
      if (converged) break;
    }
  }
  return cubic(start.value, start.value + start.out_handle.y,
               end->value + end->in_handle.y, end->value, t);
}

std::optional<double> sample_scalar_noise(const ScalarNoiseSettings& noise, Point size,
                                           Point point) noexcept {
  return sample_scalar_noise(noise, size, point, noise.seed);
}

std::optional<double> sample_scalar_noise(const ScalarNoiseSettings& noise, Point size,
                                           Point point, std::int32_t seed) noexcept {
  return sample_scalar_noise(noise, size, point, seed, scalar_noise_domain(noise));
}

std::optional<double> sample_scalar_noise(const ScalarNoiseSettings& noise, Point size,
    Point point, std::int32_t seed, const ScalarNoiseDomain& domain) noexcept {
  const auto base = scalar_noise_lattice_point(domain, {point.x / size.x, point.y / size.y});
  const double base_x = base.x;
  const double base_y = base.y;
  if (!std::isfinite(base_x) || !std::isfinite(base_y)) return std::nullopt;
  std::optional<double> sampled;
  if (noise.use_w) sampled = signal3(noise, base_x, base_y, noise.w, seed);
  else if (noise.family == ScalarNoiseFamily::cellular) sampled = cellular(base_x, base_y, noise, seed);
  else if (single_noise_family(noise.family)) sampled=extended_noise({base_x,base_y,0},noise,seed,false);
  else {
    double amplitude = 1.0, scale = 1.0, sum = 0.0, total = 0.0;
    for (std::uint32_t octave = 0; octave < noise.octaves; ++octave) {
      std::optional<double> value;
      if (noise.family == ScalarNoiseFamily::perlin) value = perlin(base_x * scale, base_y * scale, seed);
      else if (noise.family == ScalarNoiseFamily::simplex) value = simplex(base_x * scale, base_y * scale, seed);
      else if (noise.family == ScalarNoiseFamily::gabor) value = gabor(base_x * scale, base_y * scale, noise, seed);
      else if (noise.family == ScalarNoiseFamily::phasor) value = extended_noise({base_x*scale,base_y*scale,0},noise,seed,false);
      else value = value_noise(base_x * scale, base_y * scale, seed);
      if (!value) return std::nullopt;
      total += (noise.family == ScalarNoiseFamily::turbulence ? std::abs(*value) :
          noise.family == ScalarNoiseFamily::ridged ? 1.0 - std::abs(*value) : *value) * amplitude;
      sum += amplitude; amplitude *= noise.roughness; scale *= 2.0;
    }
    if (sum <= 0.0) return std::nullopt;
    sampled = noise.family == ScalarNoiseFamily::turbulence || noise.family == ScalarNoiseFamily::ridged
        ? 2.0 * total / sum - 1.0 : total / sum;
  }
  if (!sampled) return std::nullopt;
  const double bounded = clamp(*sampled * noise.contrast, -1.0, 1.0);
  if (identity_noise_profile(noise.remap)) return bounded;
  const auto remapped = evaluate_spline_profile(noise.remap, (bounded + 1.0) / 2.0);
  return remapped ? std::optional<double>{clamp(*remapped, -1.0, 1.0)} : std::nullopt;
}

std::optional<double> sample_scalar_noise_volume(const ScalarNoiseSettings& noise,
    std::array<double,3> q, bool center_force, std::optional<std::int32_t> seed,
    const ScalarNoiseDomain* domain) noexcept {
  // Rotation and Scale X/Y act in the XY plane; Z keeps Frequency alone.
  const auto shape=domain?*domain:scalar_noise_domain(noise);
  const auto base=scalar_noise_lattice_point(shape,{q[0],q[1]});
  const double base_z=q[2]*shape.frequency+(noise.use_w?noise.w:0);
  const auto sampled=signal3(noise,base.x,base.y,base_z,seed.value_or(noise.seed));
  if(!sampled)return std::nullopt;
  double value=*sampled;
  const auto family=noise.family;
  if(center_force&&(family==ScalarNoiseFamily::turbulence||family==ScalarNoiseFamily::ridged||
      family==ScalarNoiseFamily::cellular||family==ScalarNoiseFamily::sparse||
      family==ScalarNoiseFamily::scratches||family==ScalarNoiseFamily::stone)) {
    // Bounded scalar textures need not have mean zero. An exchangeable pair of
    // same-family streams removes their DC bias without fitted family constants.
    // XOR is involutive: swapping seeds exactly negates the pre-remap signal.
    const auto paired=signal3(noise,base.x,base.y,base_z,
        std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(noise.seed)^0x6a09e667u));
    if(!paired)return std::nullopt;
    value=(value-*paired)*.5;
  }
  const double bounded=clamp(value*noise.contrast,-1.,1.);
  if(identity_noise_profile(noise.remap))return bounded;
  const auto remapped=evaluate_spline_profile(noise.remap,(bounded+1.)/2.);
  return remapped?std::optional{clamp(*remapped,-1.,1.)}:std::nullopt;
}

}  // namespace vecto::core
