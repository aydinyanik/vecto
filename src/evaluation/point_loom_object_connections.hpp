#pragma once

#include "point_loom_closest.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <unordered_map>

namespace vecto::core {

namespace loom_detail {

inline void add_path_curves(CurveTree& tree, const CanonicalPath& path, EvaluationQuality quality) {
  const auto table = geometry::build_arc_length_table(path, quality);
  for (const auto& contour : table.contours)
    for (const auto& segment : contour.segments) {
      auto cubic = segment.cubic;
      const bool linear = segment.kind == geometry::ArcLengthSegmentKind::line;
      if (linear) { // Chord parameters must also be Bezier parameters.
        cubic[1] = mix(cubic[0], cubic[3], 1.0 / 3);
        cubic[2] = mix(cubic[0], cubic[3], 2.0 / 3);
      }
      tree.add(cubic, linear);
    }
}

// Point-only paths contribute their points; drawable paths their curves.
inline void add_source_path(CurveTree& tree, const CanonicalPath& path, EvaluationQuality quality) {
  if (path_has_only_points(path)) {
    for (const auto& element : path.elements) {
      const auto p = element.points[0];
      tree.add({p, p, p, p}, true);
    }
    return;
  }
  add_path_curves(tree, path, quality);
}

// Nearest Edges: one two-knot strand between each consecutive pair of sources,
// each finished and non-empty. Nullopt: the shared work budget was exceeded.
inline std::optional<std::vector<std::vector<Point>>> closest_connections(
    std::span<const CurveTree> sources, EvaluationQuality quality) {
  std::vector<std::vector<Point>> result;
  std::size_t work_left = 200000;
  const double tolerance = quality == EvaluationQuality::final ? .001 : .02;
  for (std::size_t i = 1; i < sources.size(); ++i) {
    const auto pair = closest(sources[i - 1], sources[i], tolerance, work_left);
    if (!pair) return std::nullopt;
    result.push_back({pair->first, pair->second});
  }
  return result;
}

}  // namespace loom_detail

inline std::vector<std::vector<Point>> loom_object_connections(
    const Document& document, const GenerateModifierIntent& loom,
    std::span<const DrawItem> inputs, EvaluationQuality quality,
    std::optional<EvaluationWarning>& warning) {
  struct Source { Uuid id; Point pivot; loom_detail::CurveTree curves; };
  std::vector<Source> sources;
  std::unordered_map<Uuid, std::size_t> indices;
  bool overflow{};
  const auto collect = [&](auto&& self, const Uuid& id) -> void {
    if (overflow) return;
    const auto* generator = document.find_generate_modifier(id);
    if (generator && !generator->enabled) {
      for (const auto& child : generator->children) self(self, child);
      return;
    }
    if (!document.enabled_of(id).value_or(false) || document.find_effector(id) || document.find_field(id) ||
        document.masks.find(id)) return;
    const auto world = document.world_matrix(id);
    const auto* transform = document.transform_of(id);
    if (!world || !transform) return;
    if (sources.size() >= 50000) { overflow = true; return; }
    indices.emplace(id, sources.size());
    sources.push_back({id, transform_point(*world, transform->origin), {}});
  };
  for (const auto& child : loom.children) collect(collect, child);
  const auto exceeded = [&]() -> std::vector<std::vector<Point>> {
    warning = EvaluationWarning{loom.id, "Point Loom exceeded its closest-connection evaluation budget", false};
    return {};
  };
  if (overflow) return exceeded();
  if (sources.size() < 2) return {};
  std::vector<std::vector<Point>> result;
  if (loom.loom_connection == LoomConnection::pivots) {
    auto& knots = result.emplace_back();
    for (const auto& source : sources) knots.push_back(source.pivot);
    return result;
  }
  const auto source_index = [&](Uuid id) -> std::optional<std::size_t> {
    while (!id.text().empty() && id != loom.id) {
      if (const auto found = indices.find(id); found != indices.end()) return found->second;
      const auto parent = document.parent_of(id);
      if (!parent) break;
      id = *parent;
    }
    return {};
  };
  std::size_t elements_left = 100000;
  for (const auto& input : inputs) {
    if (!input.path || input.path->elements.empty()) continue;
    auto index = source_index(input.source);
    if (!index) index = source_index(input.owner);
    if (!index) continue;
    if (input.path->elements.size() > elements_left) return exceeded();
    elements_left -= input.path->elements.size();
    auto& tree = sources[*index].curves;
    loom_detail::add_source_path(tree, *transform_canonical_path(input.path, input.world_matrix), quality);
  }
  for (auto& source : sources) {
    // Objects without a curve (including empty Groups) still expose their pivot.
    if (source.curves.nodes.empty()) {
      const auto p = source.pivot;
      source.curves.add({p, p, p, p}, true);
    }
    source.curves.finish();
  }
  std::vector<loom_detail::CurveTree> curves;
  curves.reserve(sources.size());
  for (auto& source : sources) curves.push_back(std::move(source.curves));
  auto connections = loom_detail::closest_connections(curves, quality);
  if (!connections) return exceeded();
  return std::move(*connections);
}

}  // namespace vecto::core
