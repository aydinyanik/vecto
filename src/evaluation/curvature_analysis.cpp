#include "curvature_analysis.hpp"

#include <array>
#include <list>
#include <mutex>

namespace vecto::core {
namespace {
constexpr double kTolerance = 0.05;
constexpr std::size_t kCacheBytes = std::size_t(64) << 20;
struct Cache final {
  std::mutex mutex;
  std::list<std::shared_ptr<const curvature::Visibility>> entries;
  std::size_t bytes{};
};
double erf_approx(double x) noexcept {
  const double t = 1 / (1 + 0.3275911 * std::abs(x));
  const double y = 1 - (((((1.061405429 * t - 1.453152027) * t + 1.421413741) * t
      - 0.284496736) * t + 0.254829592) * t) * std::exp(-x * x);
  return x == 0 ? 0 : std::copysign(y, x);
}
}  // namespace

std::shared_ptr<const CurvatureAnalysis> CurvatureAnalysis::analyze(const CurvatureAnalysisInput& input) {
  if (!valid_curvature_settings(input.settings) || input.sources.empty()) return {};
  ContentHasher hasher;
  hasher << std::string_view("curvature-visibility-2") << kTolerance;
  for (const auto* paths : {&input.sources, &input.occluders}) {
    hasher << paths->size();
    for (const auto& path : *paths) hasher << (path ? path_fingerprint(*path) : ContentFingerprint{});
  }
  const auto key = hasher.finish();
  // Geometry-only cache: every authored AO parameter is a sampling uniform.
  static Cache cache;
  std::shared_ptr<const curvature::Visibility> visibility;
  {
    const std::scoped_lock lock(cache.mutex);
    for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it)
      if ((*it)->key == key) {
        visibility = *it; cache.entries.splice(cache.entries.begin(), cache.entries, it); break;
      }
  }
  if (!visibility) {
    const auto source = curvature::region_segments(input.sources);
    if (source.empty()) return {};
    const auto other = curvature::region_segments(input.occluders, input.sources);
    visibility = curvature::Visibility::build(source, other, key);
    if (visibility->bytes() <= kCacheBytes) {
      const std::scoped_lock lock(cache.mutex);
      while (!cache.entries.empty() && cache.bytes + visibility->bytes() > kCacheBytes) {
        cache.bytes -= cache.entries.back()->bytes(); cache.entries.pop_back();
      }
      cache.bytes += visibility->bytes(); cache.entries.push_front(visibility);
    }
  }
  auto result = std::make_shared<CurvatureAnalysis>();
  result->visibility_ = std::move(visibility);
  result->rays_ = input.quality == EvaluationQuality::final ? curvature::kFinalRays : curvature::kPreviewRays;
  return result;
}

CurvatureLobes CurvatureAnalysis::lobes(Point p, const CurvatureSettings& s, double band) const noexcept {
  if (s.occlusion_distance <= s.bias || s.threshold >= 1) return {};
  const auto surface = visibility_->nearest(p, s.occlusion_distance);
  if (!surface) return {};
  const double side = curvature_side(surface->inside ? surface->distance : -surface->distance, s, band);
  if (side <= 0) return {};
  const int count = s.spread == 0 ? 1 : rays_;
  // Point consumers and composite Field fallbacks share a tiny per-thread cone
  // cache. Parameter changes replace it; sampling never allocates or reads a GPU.
  struct Cone { double spread{-1}; int count{}; std::array<Point, curvature::kFinalRays> directions{}; };
  thread_local Cone cone;
  if (cone.spread != s.spread || cone.count != count) {
    cone.spread = s.spread; cone.count = count;
    for (int i = 0; i < count; ++i) cone.directions[std::size_t(i)] = curvature::ray_direction(i, count, s.spread);
  }
  // Integrate surface-relative ray fans, keeping their normals separate. A single
  // nearest/averaged normal creates diagonal medial-axis seams inside the shape.
  const double distance = s.occlusion_distance, sigma = std::max(0.5, distance * 0.5);
  const double root = sigma * std::sqrt(2.0), bias = std::max(s.bias, 1e-5);
  double weights = 0;
  CurvatureLobes sum;
  for (std::size_t edge = 0; edge < visibility_->edges.size(); ++edge) {
    const auto& source = visibility_->edges[edge];
    if (!source.source) continue;
    const auto& e = source.boundary;
    const double length = std::hypot(e.b.x - e.a.x, e.b.y - e.a.y);
    if (length <= 0) continue;
    const Point t{(e.b.x - e.a.x) / length, (e.b.y - e.a.y) / length}, n{t.y, -t.x};
    const Point delta{p.x - e.a.x, p.y - e.a.y};
    const double along = delta.x * t.x + delta.y * t.y, perpendicular = delta.x * n.x + delta.y * n.y;
    const double inset = std::min(0.001, length * 0.25);
    const double projected = std::clamp(along, inset, length - inset);
    const Point q{e.a.x + t.x * projected, e.a.y + t.y * projected};
    const double offset = std::hypot(p.x - q.x, p.y - q.y);
    const double weight = std::max(0.0, std::exp(-0.5 * perpendicular * perpendicular / (sigma * sigma)) *
        (erf_approx((length - along) / root) + erf_approx(along / root)));
    weights += weight;
    if (weight < 1e-5 || offset >= distance) continue;
    const double reach = std::sqrt(std::max(0.0, distance * distance - offset * offset));
    const auto sample = [&](bool inverted) {
      double response = 0;
      for (int i = 0; i < count; ++i) {
        const auto v = cone.directions[std::size_t(i)];
        const double sign = inverted ? -1 : 1;
        const Point d{sign * (n.x * v.x + t.x * v.y), sign * (n.y * v.x + t.y * v.y)};
        const double hit = visibility_->ray(q, d, bias, reach, inverted,
            s.occlusion_sources != CurvatureOcclusionSources::other_sources,
            s.occlusion_sources != CurvatureOcclusionSources::self, edge);
        const double value = std::max(0.0, 1 - std::hypot(offset, hit) / distance);
        response += s.falloff == 1 ? value : std::pow(value, s.falloff);
      }
      return weight * response / count;
    };
    if (s.mode != CurvatureMode::convex && s.concave_strength > 0) sum.concave += sample(false);
    if (s.mode != CurvatureMode::concave && s.convex_strength > 0) sum.convex += sample(true);
  }
  const auto finish = [&](double value, double strength) {
    const double response = std::clamp((value / std::max(weights, 1e-20) - s.threshold) / (1 - s.threshold), 0.0, 1.0);
    return std::clamp(response * strength, 0.0, 1.0) * side;
  };
  return {finish(sum.concave, s.concave_strength), finish(sum.convex, s.convex_strength)};
}

double curvature_side(double distance, const CurvatureSettings& s, double band) noexcept {
  band = std::max(band, 1e-9);
  if (s.side == CurvatureSide::inside) return std::clamp(0.5 + distance / band, 0.0, 1.0);
  if (s.side == CurvatureSide::outside) return std::clamp(0.5 - distance / band, 0.0, 1.0);
  return 1.0;
}
}  // namespace vecto::core
