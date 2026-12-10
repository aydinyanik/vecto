#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>

#include "vecto/core/blend_spline.hpp"

namespace vecto::core {

// Nearest Edges connects each consecutive pair of child objects at the closest
// locations on their evaluated curves.
enum class LoomConnection : std::uint8_t { point_ids, pivots, nearest_edges };

[[nodiscard]] constexpr std::string_view loom_connection_name(LoomConnection value) noexcept {
  switch (value) {
    case LoomConnection::point_ids: return "point-ids";
    case LoomConnection::pivots: return "pivots";
    case LoomConnection::nearest_edges: return "nearest-edges";
  }
  return {};
}

[[nodiscard]] constexpr std::optional<LoomConnection> parse_loom_connection(std::string_view value) noexcept {
  for (auto mode : {LoomConnection::point_ids, LoomConnection::pivots, LoomConnection::nearest_edges})
    if (loom_connection_name(mode) == value) return mode;
  return {};
}

// Point Loom strands reuse Blend's spline modes (Linear, Cubic, Akima, Monotone),
// applied per axis through the matched knots.
using LoomSpline = BlendSpline;

}  // namespace vecto::core
