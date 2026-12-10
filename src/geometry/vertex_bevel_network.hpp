#pragma once

#include "vecto/geometry/generate.hpp"
#include "vecto/geometry/path_gradient.hpp"

namespace vecto::geometry::vertex_bevel {

inline constexpr double kJoinTolerance = 1e-6;
struct Node final {
  core::Point point;
  std::vector<std::size_t> arms; // Edge * 2 + end (0 = start, 1 = end).
};
struct Edge final {
  std::size_t source{}, contour{}, segment{}, element{};
  std::array<std::size_t, 2> nodes{};
  double start{}, end{}, length{}; // Normalized source-contour arc coordinates.
  double parameter_start{}, parameter_end{};
};
struct Network final {
  std::vector<ArcLengthTable> tables;
  std::vector<Node> nodes;
  std::vector<Edge> edges;
  std::optional<std::string> warning;
};

// All geometry is modifier-local. Chords only locate intersections; output uses
// native source-curve intervals, including at newly discovered crossings.
[[nodiscard]] Network build_network(const std::vector<core::CanonicalPath>& input,
                                    core::EvaluationQuality quality);
[[nodiscard]] core::Point arm_tangent(const Network& network, std::size_t arm, double cut = 0);
[[nodiscard]] double arm_coordinate(const Edge& edge, std::size_t arm, double cut);

} // namespace vecto::geometry::vertex_bevel
