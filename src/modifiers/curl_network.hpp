#pragma once

#include "curl_internal.hpp"

#include <limits>
#include <string>

namespace vecto::core::curl_detail {

inline constexpr auto kNoConnection = std::numeric_limits<std::size_t>::max();
struct NetworkNode final {
  Point point{};
  std::vector<std::size_t> edges;
  std::size_t parent_edge{kNoConnection}, component{kNoConnection}, source_element{};
  double distance{};
};
struct NetworkEdge final {
  std::size_t start{}, end{};
  CubicSegment segment;
  double length{};
};
struct NetworkComponent final {
  std::vector<std::size_t> order;  // Root first, then parents before children.
  double length{};
  bool cyclic{};
};
struct CurlNetwork final {
  std::vector<PathElement> source_elements;
  std::vector<Contour> contours;
  std::vector<std::vector<std::size_t>> contour_edges;
  std::vector<NetworkNode> nodes;
  std::vector<NetworkEdge> edges;
  std::vector<NetworkComponent> components;
  std::size_t memory_bytes{};
  std::string warning;
};

// Shared by Curl and Trim: a geometry-content-keyed LRU independent of settings and quality.
// Each evaluation thread retains at most eight entries / 32 MiB.
std::shared_ptr<const CurlNetwork> prepare_curl_network(const CanonicalPath& input);
BendEvaluationResult evaluate_curl_network(const std::shared_ptr<const CanonicalPath>& input,
    const BendIntent& intent, const BendEvaluationContext& context);

}  // namespace vecto::core::curl_detail
