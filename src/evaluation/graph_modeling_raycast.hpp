#pragma once
#include "graph_modeling_proximity.hpp"

#include <cstdint>

namespace vecto::core {
inline constexpr std::int64_t kGraphRayBounces = 32;

// One ray against the curves of a proximity index, in its (owner-local) coordinates.
struct GraphRayQuery final {
  Point origin, direction;
  // Longest total path, bounces included.
  double reach{};
  // Which crossing of the last stretch to report, nearest first.
  std::int64_t hit_index{};
  // Reflections off the nearest curve before the reported stretch.
  std::int64_t bounces{};
  // Count every crossing of the last stretch, not only as many as `hit_index` needs.
  bool count_hits{};
};

struct GraphRayResult final {
  bool hit{};
  // Without a hit: where the ray ran out of reach, and the direction it was travelling in.
  Point position, normal, tangent, reflection;
  // Path length from the query origin to `position`.
  double distance{}, factor{};
  std::int64_t curve{-1}, hit_count{}, bounce_count{};
};

// Follows the ray through its bounces and reports the requested crossing of its last stretch.
// A stretch ignores crossings closer than 1e-6 to its start, so a ray that starts on a curve
// (or has just bounced off one) does not hit that same spot again. `hit_count` is complete
// only with `count_hits`. Query steps are added to `work` and fail with `error` past `budget`.
[[nodiscard]] GraphRayResult graph_trace_ray(const GraphProximityIndex&, const GraphRayQuery&,
    std::size_t& work, std::size_t budget, std::string& error);
} // namespace vecto::core
