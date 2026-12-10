#include "thickness_analysis.hpp"
#include "curvature_region.hpp"
#include "thickness_query.hpp"
#include <algorithm>
#include <cmath>
#include <list>

namespace vecto::core {
namespace {
constexpr std::size_t kCacheBytes = std::size_t(64) << 20;
struct Cache final {
  std::mutex mutex;
  std::list<std::shared_ptr<const ThicknessAnalysis>> entries;
  std::size_t bytes{};
};
}  // namespace

std::vector<thickness::Edge> thickness_edges(const std::vector<std::shared_ptr<const CanonicalPath>>& regions) {
  // region_segments returns each closed contour as consecutive segments with the
  // fill on their left; a contour ends where it returns to its first vertex.
  const auto segments = curvature::region_segments(regions);
  std::vector<thickness::Edge> edges;
  edges.reserve(segments.size());
  std::size_t start = 0;
  const auto close = [&](std::size_t end) {
    const auto count = end - start;
    if (count >= 3)
      for (std::size_t i = 0; i < count; ++i) {
        edges[start + i].previous = std::uint32_t(start + (i + count - 1) % count);
        edges[start + i].next = std::uint32_t(start + (i + 1) % count);
      }
    else edges.resize(start);
    start = edges.size();
  };
  for (const auto& segment : segments) {
    if (segment.a == segment.b) continue;
    edges.push_back({segment.a, segment.b});
    if (edges.back().b == edges[start].a) close(edges.size());
  }
  close(edges.size());
  return edges;
}

double thickness_cache_radius(double radius_limit) noexcept {
  if (!(radius_limit > 0) || !std::isfinite(radius_limit)) return radius_limit;
  return std::pow(2.0, std::ceil(std::log2(radius_limit) * 2) / 2);
}

std::shared_ptr<const ThicknessAnalysis> ThicknessAnalysis::analyze(
    const std::vector<std::shared_ptr<const CanonicalPath>>& regions, double radius_limit) {
  radius_limit = thickness_cache_radius(radius_limit);
  if (regions.empty() || !(radius_limit > 0) || !std::isfinite(radius_limit)) return {};
  ContentHasher hasher;
  hasher << std::string_view("thickness-medial-1") << radius_limit << regions.size();
  for (const auto& path : regions) hasher << (path ? path_fingerprint(*path) : ContentFingerprint{});
  const auto key = hasher.finish();
  static Cache cache;
  {
    const std::scoped_lock lock(cache.mutex);
    for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it)
      if ((*it)->key_ == key) {
        auto found = *it;
        cache.entries.splice(cache.entries.begin(), cache.entries, it);
        return found;
      }
  }
  auto edges = thickness_edges(regions);
  if (edges.empty()) return {};
  auto result = std::make_shared<ThicknessAnalysis>();
  double x0 = edges[0].a.x, y0 = edges[0].a.y, x1 = x0, y1 = y0;
  for (const auto& e : edges) {
    x0 = std::min(x0, e.a.x); y0 = std::min(y0, e.a.y); x1 = std::max(x1, e.a.x); y1 = std::max(y1, e.a.y);
  }
  result->bounds_ = {x0, y0, x1 - x0, y1 - y0};
  result->edges_ = std::move(edges);
  result->radius_limit_ = radius_limit;
  result->key_ = key;
  const std::scoped_lock lock(cache.mutex);
  cache.bytes += result->bytes();
  cache.entries.push_front(result);
  while (cache.entries.size() > 1 && cache.bytes > kCacheBytes) {
    cache.bytes -= cache.entries.back()->bytes();
    cache.entries.pop_back();
  }
  return result;
}

const thickness::Medial& ThicknessAnalysis::medial() const {
  std::call_once(built_, [this] { medial_ = thickness::build_medial(edges_, radius_limit_); });
  return medial_;
}

double ThicknessAnalysis::thickness(Point point) const {
  return thickness::thickness_at(medial(), point);
}

std::size_t ThicknessAnalysis::bytes() const noexcept {
  // The lazily built medial is bounded by the edge count (a few records per site).
  return edges_.size() * (sizeof(thickness::Edge) + 8 * sizeof(thickness::Record) + 48 * sizeof(thickness::Piece));
}

}  // namespace vecto::core
