#include "curl_network.hpp"
#include "vecto/core/point_population.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <unordered_map>

namespace vecto::core::curl_detail {
namespace {

struct PointHash final {
  std::size_t operator()(Point point) const noexcept {
    const auto x = std::hash<double>{}(point.x), y = std::hash<double>{}(point.y);
    return x ^ (y + 0x9e3779b9 + (x << 6) + (x >> 2));
  }
};

std::size_t fingerprint(const CanonicalPath& path) noexcept {
  std::size_t hash = path.elements.size();
  const auto append = [&](std::size_t value) { hash ^= value + 0x9e3779b9 + (hash << 6) + (hash >> 2); };
  for (const auto& element : path.elements) {
    append(static_cast<std::size_t>(element.verb));
    for (const auto point : element.points) append(PointHash{}(point));
  }
  return hash;
}

std::shared_ptr<CurlNetwork> build_network(const CanonicalPath& input) {
  auto network = std::make_shared<CurlNetwork>();
  network->source_elements = input.elements;
  network->contours = parse_contours(input);
  network->contour_edges.resize(network->contours.size());
  std::unordered_map<Point, std::size_t, PointHash> points;
  const auto node = [&](Point point, std::size_t element) {
    const auto [found, added] = points.emplace(point, network->nodes.size());
    if (added) network->nodes.push_back({point, {}, kNoConnection, kNoConnection, element});
    return found->second;
  };
  std::size_t source_element = 0, segments = 0;
  for (std::size_t c = 0; c < network->contours.size(); ++c) {
    const auto& contour = network->contours[c];
    const auto first_element = source_element;
    source_element += contour.original.size();
    segments += contour.segments.size();
    if (segments > kMaximumSegments) {
      network->warning = "Connected Network exceeds 100000 input segments; input is passed through";
      return network;
    }
    if (contour.closed || contour.segments.empty()) continue;
    auto previous = node(contour.start, first_element);
    for (std::size_t s = 0; s < contour.segments.size(); ++s) {
      const auto& segment = contour.segments[s];
      const auto next = node(segment.end, first_element + s + 1);
      const auto length = cubic_arc_length(network->nodes[previous].point, segment);
      if (!is_finite(length) || !is_finite(segment.end.x) || !is_finite(segment.end.y)) {
        network->warning = "Connected Network requires finite curve geometry; input is passed through";
        return network;
      }
      const auto edge = network->edges.size();
      network->edges.push_back({previous, next, segment, length});
      network->contour_edges[c].push_back(edge);
      network->nodes[previous].edges.push_back(edge);
      network->nodes[next].edges.push_back(edge);
      previous = next;
    }
  }
  // Input order determines each component's root. No sorting or nearest-pair search.
  for (std::size_t root = 0; root < network->nodes.size(); ++root) {
    if (network->nodes[root].component != kNoConnection) continue;
    const auto component_index = network->components.size();
    network->components.push_back({{root}});
    auto& component = network->components.back();
    network->nodes[root].component = component_index;
    for (std::size_t i = 0; i < component.order.size(); ++i) {
      const auto current = component.order[i];
      const auto& parent = network->nodes[current];
      for (const auto edge_index : parent.edges) {
        if (edge_index == parent.parent_edge) continue;
        const auto& edge = network->edges[edge_index];
        const auto next = edge.start == current ? edge.end : edge.start;
        auto& child = network->nodes[next];
        if (child.component != kNoConnection) { component.cyclic = true; continue; }
        child.component = component_index;
        child.parent_edge = edge_index;
        child.distance = parent.distance + edge.length;
        component.length = std::max(component.length, child.distance);
        component.order.push_back(next);
      }
    }
  }
  network->memory_bytes = sizeof(CurlNetwork) + network->source_elements.capacity() * sizeof(PathElement) +
      network->nodes.capacity() * sizeof(NetworkNode) + network->edges.capacity() * sizeof(NetworkEdge) +
      network->contours.capacity() * sizeof(Contour) +
      network->components.capacity() * sizeof(NetworkComponent) +
      network->contour_edges.capacity() * sizeof(std::vector<std::size_t>);
  for (const auto& contour : network->contours)
    network->memory_bytes += contour.original.capacity() * sizeof(PathElement) +
                             contour.segments.capacity() * sizeof(CubicSegment);
  for (const auto& edges : network->contour_edges) network->memory_bytes += edges.capacity() * sizeof(std::size_t);
  for (const auto& point : network->nodes) network->memory_bytes += point.edges.capacity() * sizeof(std::size_t);
  for (const auto& component : network->components) network->memory_bytes += component.order.capacity() * sizeof(std::size_t);
  return network;
}

}  // namespace

std::shared_ptr<const CurlNetwork> prepare_curl_network(const CanonicalPath& input) {
  if (input.elements.size() > 2 * kMaximumSegments) {
    auto result = std::make_shared<CurlNetwork>();
    result->warning = "Connected Network exceeds its input budget; input is passed through";
    return result;
  }
  struct Entry final { std::size_t hash{}; std::shared_ptr<const CurlNetwork> network; };
  struct Cache final { std::deque<Entry> entries; std::size_t bytes{}; };
  thread_local Cache cache;
  const auto hash = fingerprint(input);
  for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
    if (it->hash != hash || it->network->source_elements != input.elements) continue;
    const auto found = *it;
    cache.entries.erase(it); cache.entries.push_front(found);
    return found.network;
  }
  auto result = build_network(input);
  constexpr std::size_t budget = 32 * 1024 * 1024;
  if (result->warning.empty() && result->memory_bytes <= budget) {
    while (!cache.entries.empty() &&
           (cache.entries.size() >= 8 || cache.bytes + result->memory_bytes > budget)) {
      cache.bytes -= cache.entries.back().network->memory_bytes;
      cache.entries.pop_back();
    }
    cache.bytes += result->memory_bytes;
    cache.entries.push_front({hash, result});
  }
  return result;
}

}  // namespace vecto::core::curl_detail
